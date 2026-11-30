/// @file hf_rx_engines.c
/// @brief HF frame engines: FSK, PSK and OFDM detection and decoding.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.
///
/// @par Origin
/// Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
/// credited here out of respect for the original author.

#include "hf_constellation.h"
#include "demap.h"
#include "hf_rx_int.h"
#include "hf_tx.h"
#include "ofdm.h"
#include "hf_dat.h"

opennmsmodem_frame_out opennmsmodem_hf_framedec_decode(const opennmsmodem_hf_framedec *d, int record, const double *llr, size_t n) {
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(d->bw, record);
    return opennmsmodem_decode_frame(d->kind, &d->tables[record - 1], l->k, opennmsmodem_hfl_n(l), opennmsmodem_hfl_puncture_period(l), d->white, d->early, llr,
                                     n);
}

double opennmsmodem_hf_snr_normalise(double raw, const opennmsmodem_hf_level *l) {
    return raw - (OPENNMSMODEM_SNR_REF_DB - (double) l->papr_db);
}

double opennmsmodem_hf_phase_error_snr(const cpx *prods, size_t n, const opennmsmodem_hf_level *l, double k_db) {
    cpx *u = opennmsmodem_malloc((n ? n : 1) * sizeof *u);
    cpx s = 0.0;
    for (size_t i = 0; i < n; i++) {
        double m = opennmsmodem_norm(prods[i]);
        u[i] = m > 0.0 ? prods[i] / m : prods[i];
        s += u[i];
    }
    cpx r = opennmsmodem_polar(1.0, -carg(s));
    double *v = opennmsmodem_malloc((n ? n : 1) * sizeof *v);
    for (size_t i = 0; i < n; i++)
        v[i] = fabs(cimag(u[i] * r));
    double med = opennmsmodem_median(v, n);
    opennmsmodem_free(v);
    opennmsmodem_free(u);
    return 10.0 * opennmsmodem_lg(64.0 / (double) opennmsmodem_hfl_sps(l)) + 10.0 * opennmsmodem_lg((double) opennmsmodem_hfl_nc(l)) -
           20.0 * opennmsmodem_lg(med) - k_db + (double) l->snr_corr_db;
}

static void fill_frame(opennmsmodem_rxframe *o, int record, size_t index, int64_t t, int64_t t_end, opennmsmodem_frame_out *fo) {
    memset(o, 0, sizeof *o);
    o->record = record;
    o->index = index;
    o->t = t;
    o->t_end = t_end;
    o->ok = fo->ok;
    o->bytes = fo->bytes;
    o->nbytes = fo->n;
    o->iterations = fo->iterations;
}

// FSK engine.

#define FSK_HOP 4
#define FSK_MIN_HITS 14
// A candidate that the hold blocks inside the span of a released one is kept as a second chance when it lies in the first half of that
// span and its pilot fraction exceeds the released candidate's by this factor.
#define FSK_SECOND_GAIN 1.2

static const double FRACTIONS[7] = {-0.375, -0.25, -0.125, 0.0, 0.125, 0.25, 0.375};

typedef struct {
    int record;
    const opennmsmodem_hf_level *l;
    size_t sps, nrow, tones;
    int64_t span, hop_rows;
    double binhz;
    uint16_t *base;
    bool *is_pilot;
    size_t *pilot_rows, npilot;
    size_t *pilot_bins;
    size_t *pilot_tones;
    const opennmsmodem_fft *fft;
    opennmsmodem_window win;
    opennmsmodem_track energy;
    int64_t stft_next, search_next;
    opennmsmodem_hold hold;
    opennmsmodem_hold second;
    bool has_last;
    int64_t last_pos;
    double last_metric;
    double *row;
} fsk_engine;

static void fsk_init(fsk_engine *e, opennmsmodem_bw bw, int record, const uint16_t *other) {
    memset(e, 0, sizeof *e);
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(bw, record);
    e->record = record;
    e->l = l;
    e->sps = l->sps_fsk;
    e->nrow = l->spf - 1;
    e->tones = (size_t) 1 << l->bps;
    e->base = opennmsmodem_malloc(e->nrow * sizeof *e->base);
    memcpy(e->base, other, e->nrow * sizeof *e->base);
    const uint16_t *pairs = other + e->nrow + OPENNMSMODEM_FSK_PILOTS;
    e->is_pilot = opennmsmodem_calloc(e->nrow, sizeof *e->is_pilot);
    e->pilot_rows = opennmsmodem_malloc(e->nrow * sizeof *e->pilot_rows);
    e->pilot_bins = opennmsmodem_malloc(e->nrow * sizeof *e->pilot_bins);
    e->pilot_tones = opennmsmodem_malloc(e->nrow * e->tones * sizeof *e->pilot_tones);
    for (size_t i = 0; i < e->nrow; i++) {
        e->is_pilot[i] = pairs[2 * i] != 0;
        if (!e->is_pilot[i])
            continue;
        size_t n = e->npilot++;
        e->pilot_rows[n] = i;
        e->pilot_bins[n] = opennmsmodem_fsk_bin(l, e->base[i], pairs[2 * i + 1]);
        for (size_t t = 0; t < e->tones; t++)
            e->pilot_tones[n * e->tones + t] = opennmsmodem_fsk_bin(l, e->base[i], (uint32_t) t);
    }
    e->hop_rows = (int64_t) e->sps / FSK_HOP;
    e->span = (int64_t) (e->nrow * e->sps);
    e->binhz = OPENNMSMODEM_FS3 / (double) e->sps;
    e->fft = opennmsmodem_fft_get(e->sps, false);
    opennmsmodem_window_init(&e->win, e->sps);
    opennmsmodem_track_init(&e->energy, e->sps * sizeof(double), e->nrow * (size_t) e->hop_rows + 64 * (size_t) e->hop_rows);
    opennmsmodem_hold_init(&e->hold, 4, ((int64_t) e->nrow - 2) * e->hop_rows);
    opennmsmodem_hold_init(&e->second, 4, ((int64_t) e->nrow) * e->hop_rows);
    e->row = opennmsmodem_malloc(e->sps * sizeof *e->row);
}

static void fsk_free(fsk_engine *e) {
    opennmsmodem_free(e->base);
    opennmsmodem_free(e->is_pilot);
    opennmsmodem_free(e->pilot_rows);
    opennmsmodem_free(e->pilot_bins);
    opennmsmodem_free(e->pilot_tones);
    opennmsmodem_window_free(&e->win);
    opennmsmodem_track_free(&e->energy);
    opennmsmodem_free(e->row);
}

static void fsk_start_at(fsk_engine *e, int64_t start) {
    e->stft_next = opennmsmodem_div_euclid(start, FSK_HOP);
    e->search_next = e->stft_next;
    e->has_last = false;
}

static void fsk_stft(fsk_engine *e, const opennmsmodem_track *buf) {
    int64_t j_hi = opennmsmodem_div_euclid(opennmsmodem_track_end(buf) - (int64_t) e->sps, FSK_HOP);
    if (j_hi < e->stft_next)
        return;
    int64_t lo = opennmsmodem_div_euclid(buf->base + FSK_HOP - 1, FSK_HOP);
    if (lo > e->stft_next)
        e->stft_next = lo;
    for (int64_t j = e->stft_next; j <= j_hi; j++) {
        const cpx *s = opennmsmodem_window_at(&e->win, buf, j * FSK_HOP, e->sps);
        for (size_t k = 0; k < e->sps; k++)
            e->row[k] = opennmsmodem_norm2(s[k]);
        opennmsmodem_track_append(&e->energy, j, e->row, 1);
    }
    e->stft_next = j_hi + 1;
}

static void fsk_metric(const fsk_engine *e, int64_t j, int64_t d, double *frac, size_t *hits_out) {
    double pe = 0.0, ce = 0.0;
    size_t hits = 0;
    int64_t top = (int64_t) e->sps - 1;
    for (size_t n = 0; n < e->npilot; n++) {
        const double *row = opennmsmodem_track_at(&e->energy, j + (int64_t) e->pilot_rows[n] * e->hop_rows);
        double p = row[opennmsmodem_clamp_i64((int64_t) e->pilot_bins[n] + d, 0, top)];
        double cmax = -INFINITY;
        for (size_t t = 0; t < e->tones; t++) {
            double v = row[opennmsmodem_clamp_i64((int64_t) e->pilot_tones[n * e->tones + t] + d, 0, top)];
            ce += v;
            cmax = fmax(cmax, v);
        }
        pe += p;
        if (p >= cmax && p > 1e-9)
            hits++;
    }
    *frac = pe / (ce + 1e-30);
    *hits_out = hits;
}

static void fsk_step(fsk_engine *e, const opennmsmodem_hfctx *ctx, opennmsmodem_hfdets *out) {
    fsk_stft(e, ctx->buf);
    int64_t need = ((int64_t) e->nrow - 1) * e->hop_rows;
    int64_t c_hi = opennmsmodem_track_end(&e->energy) - 1 - need;
    int64_t lo = OPENNMSMODEM_MAX(e->search_next, e->energy.base);
    int64_t dmax = (int64_t) ceil(ctx->search_hz / e->binhz);
    if (dmax < 1)
        dmax = 1;
    if (c_hi < lo)
        return;
    for (int64_t j = lo; j <= c_hi; j++) {
        bool has = false;
        double best = 0.0;
        int64_t bd = 0;
        for (int64_t d = -dmax; d <= dmax; d++) {
            double frac;
            size_t hits;
            fsk_metric(e, j, d, &frac, &hits);
            if (hits >= FSK_MIN_HITS && (!has || frac > best)) {
                has = true;
                best = frac;
                bd = d;
            }
        }
        opennmsmodem_hold_x x = {bd, 0, 0, 0.0};
        opennmsmodem_hold_out o;
        bool cand = has && best > 0.0;
        // The hold blocks every position until the span of the released candidate has passed. A candidate inside that span that is
        // clearly stronger than the released one is held apart and released too: the assembler decodes it when the first one fails.
        bool again =
            cand && e->has_last && j < e->hold.block && j - e->last_pos <= e->hop_rows * (int64_t) e->nrow / 2 && best > FSK_SECOND_GAIN * e->last_metric;
        if (opennmsmodem_hold_offer(&e->hold, j, cand, best, x, &o)) {
            opennmsmodem_hfdet det = {e->record, o.pos * FSK_HOP, OPENNMSMODEM_HINT_FSK, o.x.a, 0.0};
            opennmsmodem_vec_push(out, det);
            opennmsmodem_hold_init(&e->second, 4, ((int64_t) e->nrow) * e->hop_rows);
            e->has_last = true;
            e->last_pos = o.pos;
            e->last_metric = o.metric;
        }
        if (opennmsmodem_hold_offer(&e->second, j, again, best, x, &o)) {
            opennmsmodem_hfdet det = {e->record, o.pos * FSK_HOP, OPENNMSMODEM_HINT_FSK, o.x.a, 0.0};
            opennmsmodem_vec_push(out, det);
        }
    }
    e->search_next = c_hi + 1;
}

static double *fsk_rows_at(const fsk_engine *e, const opennmsmodem_track *buf, int64_t t, double shift) {
    size_t n = (size_t) e->span;
    cpx *seg = opennmsmodem_malloc(n * sizeof *seg);
    opennmsmodem_track_fill(buf, t, t + e->span, seg);
    if (shift != 0.0)
        opennmsmodem_hf_rot_mul(seg, seg, n, t, shift);
    double *rows = opennmsmodem_malloc(n * sizeof *rows);
    for (size_t r = 0; r < e->nrow; r++) {
        opennmsmodem_fft_run(e->fft, seg + r * e->sps);
        for (size_t k = 0; k < e->sps; k++)
            rows[r * e->sps + k] = opennmsmodem_norm2(seg[r * e->sps + k]);
    }
    opennmsmodem_free(seg);
    return rows;
}

static double fsk_pilot_frac(const fsk_engine *e, const double *rows) {
    double pe = 0.0, ce = 0.0;
    for (size_t n = 0; n < e->npilot; n++) {
        const double *row = rows + e->pilot_rows[n] * e->sps;
        pe += row[e->pilot_bins[n]];
        double s = 0.0;
        for (size_t t = 0; t < e->tones; t++)
            s += row[e->pilot_tones[n * e->tones + t]];
        ce += s;
    }
    return pe / (ce + 1e-30);
}

static double fsk_raw_snr(const fsk_engine *e, const double *rows) {
    double *ratios = opennmsmodem_malloc((e->npilot ? e->npilot : 1) * sizeof *ratios);
    for (size_t n = 0; n < e->npilot; n++) {
        const double *row = rows + e->pilot_rows[n] * e->sps;
        double p = row[e->pilot_bins[n]];
        double s = 0.0;
        for (size_t t = 0; t < e->tones; t++)
            s += row[e->pilot_tones[n * e->tones + t]];
        double other = (s - p) / (double) (e->tones - 1);
        ratios[n] = other > 0.0 ? p / other : 0.0;
    }
    double m = opennmsmodem_median(ratios, e->npilot);
    opennmsmodem_free(ratios);
    return 10.0 * opennmsmodem_lg(m) + 10.0 * opennmsmodem_lg(64.0 / (double) e->sps) - OPENNMSMODEM_FSK_K_DB;
}

static void fsk_demap(const fsk_engine *e, const double *rows, opennmsmodem_f64v *llr) {
    size_t first = e->l->first;
    size_t nb = e->nrow * first;
    double *below = opennmsmodem_malloc((nb ? nb : 1) * sizeof *below);
    for (size_t r = 0; r < e->nrow; r++)
        memcpy(below + r * first, rows + r * e->sps, first * sizeof *below);
    double noise = opennmsmodem_median(below, nb) + 1e-12;
    opennmsmodem_free(below);
    double m[16];
    for (size_t r = 0; r < e->nrow; r++) {
        if (e->is_pilot[r])
            continue;
        const double *row = rows + r * e->sps;
        for (size_t v = 0; v < e->tones; v++)
            m[v] = row[opennmsmodem_fsk_bin(e->l, e->base[r], OPENNMSMODEM_FSK_GRAY[v])] / (noise * 10.0);
        opennmsmodem_energy_llrs(m, e->l->bps, llr);
    }
}

static bool fsk_decode(fsk_engine *e, const opennmsmodem_track *buf, const opennmsmodem_hf_framedec *dec, int64_t t0, int64_t d, size_t index,
                       opennmsmodem_rxframe *out) {
    const int64_t refine = FSK_HOP;
    if (t0 + e->span + refine > opennmsmodem_track_end(buf) || t0 - refine < buf->base)
        return false;
    double sh0 = (double) d * e->binhz;
    double vals[2 * FSK_HOP - 1];
    int64_t ts[2 * FSK_HOP - 1];
    size_t nt = 0;
    for (int64_t t = t0 - refine + 1; t < t0 + refine; t++) {
        double *rows = fsk_rows_at(e, buf, t, sh0);
        ts[nt] = t;
        vals[nt++] = fsk_pilot_frac(e, rows);
        opennmsmodem_free(rows);
    }
    int64_t t = ts[opennmsmodem_argmax(vals, nt)];
    double metric = -INFINITY, sh = sh0;
    double *rows = NULL;
    for (int i = 0; i < 7; i++) {
        double s = sh0 + FRACTIONS[i] * e->binhz;
        double *cand = fsk_rows_at(e, buf, t, s);
        double v = fsk_pilot_frac(e, cand);
        if (v > metric || (v == metric && s > sh)) {
            metric = v;
            sh = s;
            opennmsmodem_free(rows);
            rows = cand;
        } else {
            opennmsmodem_free(cand);
        }
    }
    opennmsmodem_f64v llr = {0};
    fsk_demap(e, rows, &llr);
    opennmsmodem_frame_out fo = opennmsmodem_hf_framedec_decode(dec, e->record, llr.v, llr.n);
    opennmsmodem_vec_free(&llr);
    double raw = fsk_raw_snr(e, rows);
    opennmsmodem_free(rows);
    double sv = 0.0;
    const int64_t dd[3] = {-2, -1, 1};
    for (int i = 0; i < 3; i++) {
        double *r2 = fsk_rows_at(e, buf, t + dd[i], sh);
        sv += opennmsmodem_hf_snr_normalise(fsk_raw_snr(e, r2), e->l);
        opennmsmodem_free(r2);
    }
    sv += opennmsmodem_hf_snr_normalise(raw, e->l);
    fill_frame(out, e->record, index, t, t + e->span, &fo);
    out->raw_snr_db = raw;
    out->snr_db = opennmsmodem_hf_snr_normalise(raw, e->l);
    out->has_avg = true;
    out->snr_avg_db = sv / 4.0;
    out->afc_res = sh;
    out->metric = metric;
    return true;
}

// PSK engine.

#define PSK_STEP 2
#define PSK_MAX_DAT 1500
#define SPS ((int64_t) OPENNMSMODEM_PSK_SPS)

typedef struct {
    double fc;
    int64_t stagger;
    cpx *phasors;
    size_t *pilots, npilots;
    size_t *data, ndata;
    size_t *data_all, ndata_all;
    cpx *pilot_ref, *data_ref;
    size_t *marker_syms, nmarkers;
    opennmsmodem_track filtered, diff, diff_pow;
} psk_carrier;

typedef struct {
    int record;
    const opennmsmodem_hf_level *l;
    size_t nsym;
    int order;
    double *taps;
    size_t ntaps;
    int64_t delay, span, tail, max_stagger;
    size_t pilot_count, data_count;
    psk_carrier *car;
    size_t nc;
    int64_t filter_next;
    bool has_search;
    int64_t search_next;
    opennmsmodem_hold hold;
} psk_engine;

static void psk_init(psk_engine *e, opennmsmodem_bw bw, int record, const uint16_t *other, const cpx *ph) {
    memset(e, 0, sizeof *e);
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(bw, record);
    e->record = record;
    e->l = l;
    size_t nc = l->ncar;
    e->nc = nc;
    size_t nsym = opennmsmodem_hfl_data_symbols(l);
    e->nsym = nsym;
    e->order = 1 << l->bps;
    bool *map = opennmsmodem_marker_map(other, nc, l->markers, l->spf - 1);
    size_t nhp;
    double *hp = opennmsmodem_psk_pulse_taps(l, &nhp);
    double hs = 0.0;
    for (size_t i = 0; i < nhp; i++)
        hs += hp[i];
    for (size_t i = 0; i < nhp; i++)
        hp[i] /= hs;
    e->taps = hp;
    e->ntaps = nhp;
    e->delay = ((int64_t) nhp - 1) / 2;
#define PILOT(c, s) ((s) >= 2 && map[(c) * (l->spf - 1) + (s) - 2])
    size_t ndat_all = 0;
    for (size_t c = 0; c < nc; c++)
        for (size_t s = 1; s < nsym; s++)
            if (!PILOT(c, s))
                ndat_all++;
    double keep = (double) PSK_MAX_DAT / (double) (ndat_all ? ndat_all : 1);
    if (keep > 1.0)
        keep = 1.0;
    e->car = opennmsmodem_calloc(nc, sizeof *e->car);
    for (size_t c = 0; c < nc; c++) {
        psk_carrier *k = &e->car[c];
        k->fc = (double) l->carriers[c];
        k->stagger = (int64_t) opennmsmodem_psk_stagger(c, nc);
        if (k->stagger > e->max_stagger)
            e->max_stagger = k->stagger;
        k->phasors = opennmsmodem_malloc(nsym * sizeof *k->phasors);
        memcpy(k->phasors, ph + c * OPENNMSMODEM_PSK_SYMBOLS, nsym * sizeof *k->phasors);
        k->pilots = opennmsmodem_malloc(nsym * sizeof *k->pilots);
        k->data_all = opennmsmodem_malloc(nsym * sizeof *k->data_all);
        for (size_t s = 1; s < nsym; s++) {
            if (PILOT(c, s))
                k->pilots[k->npilots++] = s;
            else
                k->data_all[k->ndata_all++] = s;
        }
        size_t n = (size_t) ((double) k->ndata_all * keep);
        if (n < 1)
            n = 1;
        if (n > k->ndata_all)
            n = k->ndata_all;
        k->data = opennmsmodem_malloc((n ? n : 1) * sizeof *k->data);
        k->ndata = n;
        for (size_t i = 0; i < n; i++)
            k->data[i] = k->data_all[opennmsmodem_thin_index(i, k->ndata_all, n)];
        k->pilot_ref = opennmsmodem_malloc((k->npilots ? k->npilots : 1) * sizeof *k->pilot_ref);
        for (size_t i = 0; i < k->npilots; i++) {
            size_t s = k->pilots[i];
            k->pilot_ref[i] = k->phasors[s] * conj(k->phasors[s - 1]);
        }
        k->data_ref = opennmsmodem_malloc((n ? n : 1) * sizeof *k->data_ref);
        for (size_t i = 0; i < n; i++) {
            size_t s = k->data[i];
            k->data_ref[i] = opennmsmodem_powi(k->phasors[s] * conj(k->phasors[s - 1]), e->order);
        }
        k->nmarkers = l->markers;
        k->marker_syms = opennmsmodem_malloc(l->markers * sizeof *k->marker_syms);
        for (size_t i = 0; i < l->markers; i++)
            k->marker_syms[i] = other[c * l->markers + i];
        size_t keepn = nsym * (size_t) SPS + 4096;
        opennmsmodem_track_init(&k->filtered, sizeof(cpx), keepn);
        opennmsmodem_track_init(&k->diff, sizeof(cpx), keepn);
        opennmsmodem_track_init(&k->diff_pow, sizeof(cpx), keepn);
        e->pilot_count += k->npilots;
        e->data_count += k->ndata;
    }
#undef PILOT
    opennmsmodem_free(map);
    e->span = (int64_t) nsym * SPS;
    e->tail = e->max_stagger + e->delay;
    opennmsmodem_hold_init(&e->hold, 8, e->span - 4 * SPS);
}

static void psk_free(psk_engine *e) {
    for (size_t c = 0; c < e->nc; c++) {
        psk_carrier *k = &e->car[c];
        opennmsmodem_free(k->phasors);
        opennmsmodem_free(k->pilots);
        opennmsmodem_free(k->data);
        opennmsmodem_free(k->data_all);
        opennmsmodem_free(k->pilot_ref);
        opennmsmodem_free(k->data_ref);
        opennmsmodem_free(k->marker_syms);
        opennmsmodem_track_free(&k->filtered);
        opennmsmodem_track_free(&k->diff);
        opennmsmodem_track_free(&k->diff_pow);
    }
    opennmsmodem_free(e->car);
    opennmsmodem_free(e->taps);
}

static void psk_start_at(psk_engine *e, int64_t start) {
    e->filter_next = start + e->delay;
    for (size_t c = 0; c < e->nc; c++) {
        opennmsmodem_track_restart(&e->car[c].filtered, e->filter_next);
        opennmsmodem_track_restart(&e->car[c].diff, e->filter_next);
        opennmsmodem_track_restart(&e->car[c].diff_pow, e->filter_next);
    }
}

static void psk_filter(psk_engine *e, const opennmsmodem_track *buf) {
    int64_t m_hi = opennmsmodem_track_end(buf) - 1 - e->delay;
    if (m_hi < e->filter_next)
        return;
    if (e->filter_next < buf->base + e->delay)
        psk_start_at(e, buf->base);
    if (m_hi < e->filter_next)
        return;
    int64_t a = e->filter_next - e->delay;
    size_t len = (size_t) (m_hi + e->delay + 1 - a);
    cpx *seg = opennmsmodem_malloc(len * sizeof *seg);
    opennmsmodem_track_fill(buf, a, m_hi + e->delay + 1, seg);
    cpx *v = opennmsmodem_malloc(len * sizeof *v);
    size_t ny = (size_t) (m_hi - e->filter_next + 1);
    cpx *y = opennmsmodem_malloc(ny * sizeof *y);
    cpx *dd = opennmsmodem_malloc(ny * sizeof *dd);
    for (size_t c = 0; c < e->nc; c++) {
        psk_carrier *k = &e->car[c];
        opennmsmodem_hf_rot_mul(v, seg, len, a, k->fc);
        for (size_t i = 0; i < ny; i++) {
            double re = 0.0, im = 0.0;
            for (size_t j = 0; j < e->ntaps; j++) {
                re += creal(v[i + j]) * e->taps[j];
                im += cimag(v[i + j]) * e->taps[j];
            }
            y[i] = CMPLX(re, im);
        }
        opennmsmodem_track_append(&k->filtered, e->filter_next, y, ny);
        for (size_t i = 0; i < ny; i++) {
            int64_t n = e->filter_next + (int64_t) i;
            if (n - SPS >= k->filtered.base)
                dd[i] = opennmsmodem_unit(opennmsmodem_ctrack_get(&k->filtered, n) * conj(opennmsmodem_ctrack_get(&k->filtered, n - SPS)));
            else
                dd[i] = 0.0;
        }
        for (size_t i = 0; i < ny; i++)
            y[i] = opennmsmodem_powi(dd[i], e->order);
        opennmsmodem_track_append(&k->diff_pow, e->filter_next, y, ny);
        opennmsmodem_track_append(&k->diff, e->filter_next, dd, ny);
    }
    opennmsmodem_free(dd);
    opennmsmodem_free(y);
    opennmsmodem_free(v);
    opennmsmodem_free(seg);
    e->filter_next = m_hi + 1;
}

static double psk_chi(const psk_engine *e, int64_t t, cpx *a_out) {
    cpx a = 0.0, b = 0.0;
    for (size_t c = 0; c < e->nc; c++) {
        const psk_carrier *k = &e->car[c];
        int64_t base = t + k->stagger;
        const cpx *df = (const cpx *) k->diff.buf, *dp = (const cpx *) k->diff_pow.buf;
        for (size_t i = 0; i < k->npilots; i++)
            a += df[base + SPS * (int64_t) k->pilots[i] - k->diff.base] * k->pilot_ref[i];
        for (size_t i = 0; i < k->ndata; i++)
            b += dp[base + SPS * (int64_t) k->data[i] - k->diff_pow.base] * k->data_ref[i];
    }
    double chi = opennmsmodem_norm2(a) / (double) e->pilot_count;
    if (e->data_count > 0)
        chi += opennmsmodem_norm2(b) / (double) e->data_count;
    if (a_out)
        *a_out = a;
    return chi;
}

static void psk_step(psk_engine *e, const opennmsmodem_hfctx *ctx, opennmsmodem_hfdets *out) {
    psk_filter(e, ctx->buf);
    const opennmsmodem_track *y0 = &e->car[0].filtered;
    int64_t lo_ok = y0->base + SPS;
    int64_t hi = opennmsmodem_track_end(y0) - 1 - e->max_stagger - SPS * ((int64_t) e->nsym - 1);
    int64_t lo = e->has_search ? e->search_next : lo_ok;
    if (lo < lo_ok)
        lo = lo_ok;
    lo += opennmsmodem_rem_euclid(-lo, PSK_STEP);
    if (hi < lo)
        return;
    int64_t t = lo;
    opennmsmodem_hold_x none = {0, 0, 0, 0.0};
    while (t <= hi) {
        double chi = psk_chi(e, t, NULL);
        opennmsmodem_hold_out o;
        if (opennmsmodem_hold_offer(&e->hold, t, chi >= OPENNMSMODEM_CHI_MIN, chi, none, &o)) {
            opennmsmodem_hfdet det = {e->record, o.pos, OPENNMSMODEM_HINT_PSK, 0, 0.0};
            opennmsmodem_vec_push(out, det);
        }
        t += PSK_STEP;
    }
    e->has_search = true;
    e->search_next = t;
}

static cpx *psk_symbols(const psk_engine *e, const opennmsmodem_track *buf, int64_t t, double df) {
    size_t nsym = e->nsym;
    cpx *z = opennmsmodem_malloc(e->nc * nsym * sizeof *z);
    if (df == 0.0) {
        for (size_t c = 0; c < e->nc; c++) {
            const psk_carrier *k = &e->car[c];
            for (size_t s = 0; s < nsym; s++)
                z[c * nsym + s] = opennmsmodem_ctrack_get(&k->filtered, t + k->stagger + SPS * (int64_t) s) * k->phasors[s];
        }
        return z;
    }
    int64_t a = t - e->delay - 1;
    int64_t b = t + e->max_stagger + SPS * ((int64_t) nsym - 1) + e->delay + 1;
    size_t len = (size_t) (b - a);
    cpx *seg = opennmsmodem_malloc(len * sizeof *seg);
    opennmsmodem_track_fill(buf, a, b, seg);
    cpx *v = opennmsmodem_malloc(len * sizeof *v);
    for (size_t c = 0; c < e->nc; c++) {
        const psk_carrier *k = &e->car[c];
        opennmsmodem_hf_rot_mul(v, seg, len, a, k->fc + df);
        for (size_t s = 0; s < nsym; s++) {
            size_t i = (size_t) (t + k->stagger + SPS * (int64_t) s - e->delay - a);
            cpx y = 0.0;
            for (size_t j = 0; j < e->ntaps; j++)
                y += v[i + j] * e->taps[j];
            z[c * nsym + s] = y * k->phasors[s];
        }
    }
    opennmsmodem_free(v);
    opennmsmodem_free(seg);
    return z;
}

static bool psk_decode(psk_engine *e, const opennmsmodem_track *buf, const opennmsmodem_hf_framedec *dec, int64_t t0, size_t index, opennmsmodem_rxframe *out) {
    const int64_t refine = 3;
    const opennmsmodem_track *y0 = &e->car[0].filtered;
    if (t0 + e->max_stagger + SPS * ((int64_t) e->nsym - 1) + refine > opennmsmodem_track_end(y0) - 1 || t0 - refine - SPS < y0->base)
        return false;
    double vals[7];
    cpx as[7];
    for (int i = 0; i < 7; i++)
        vals[i] = psk_chi(e, t0 - refine + i, &as[i]);
    size_t i = opennmsmodem_argmax(vals, 7);
    int64_t t = t0 - refine + (int64_t) i;
    double df = carg(as[i]) * OPENNMSMODEM_FS3 / (2.0 * M_PI * (double) SPS);
    if (!(fabs(df) > 1.0))
        df = 0.0;
    size_t nsym = e->nsym;
    cpx *z = psk_symbols(e, buf, t, df);
    cpx acc = 0.0;
    for (size_t c = 0; c < e->nc; c++)
        for (size_t p = 0; p < e->car[c].npilots; p++) {
            size_t s = e->car[c].pilots[p];
            acc += opennmsmodem_unit(z[c * nsym + s] * conj(z[c * nsym + s - 1]));
        }
    cpx r = opennmsmodem_unit(conj(acc));
    double df_tot = df - carg(r) * OPENNMSMODEM_FS3 / (2.0 * M_PI * (double) SPS);
    size_t nd = nsym - 1;
    cpx *ds = opennmsmodem_malloc(e->nc * nd * sizeof *ds);
    for (size_t c = 0; c < e->nc; c++)
        for (size_t s = 0; s < nd; s++)
            ds[c * nd + s] = z[c * nsym + s + 1] * conj(z[c * nsym + s]) * r;
    size_t nm = 0;
    for (size_t c = 0; c < e->nc; c++)
        nm += e->car[c].npilots;
    size_t *mi = opennmsmodem_malloc((nm ? nm : 1) * sizeof *mi), *mj = opennmsmodem_malloc((nm ? nm : 1) * sizeof *mj);
    nm = 0;
    for (size_t c = 0; c < e->nc; c++)
        for (size_t p = 0; p < e->car[c].npilots; p++) {
            mi[nm] = c;
            mj[nm++] = e->car[c].pilots[p] - 1;
        }
    double nvar = opennmsmodem_dpsk_nvar(ds, e->nc * nd, nd, 0.0, mi, mj, nm);
    size_t clen;
    const cpx *cst = opennmsmodem_hf_constellation(e->l->bps, &clen);
    opennmsmodem_f64v llr = {0};
    cpx *obs = opennmsmodem_malloc(nsym * sizeof *obs);
#if OPENNMSMODEM_HAVE_GUI
    cpx *all = opennmsmodem_malloc((e->nc * nd + 1) * sizeof *all);
    size_t nall = 0;
#endif
    for (size_t c = 0; c < e->nc; c++) {
        const psk_carrier *k = &e->car[c];
        for (size_t q = 0; q < k->ndata_all; q++) {
            obs[q] = ds[c * nd + k->data_all[q] - 1];
#if OPENNMSMODEM_HAVE_GUI
            all[nall++] = obs[q];
#endif
        }
        opennmsmodem_soft_bits(obs, k->ndata_all, cst, clen, nvar, &llr);
    }
    opennmsmodem_frame_out fo = opennmsmodem_hf_framedec_decode(dec, e->record, llr.v, llr.n);
    size_t np = 0;
    for (size_t c = 0; c < e->nc; c++)
        np += e->car[c].nmarkers;
    cpx *prods = opennmsmodem_malloc((np ? np : 1) * sizeof *prods);
    np = 0;
    for (size_t c = 0; c < e->nc; c++)
        for (size_t q = 0; q < e->car[c].nmarkers; q++) {
            size_t p = e->car[c].marker_syms[q];
            prods[np++] = conj(z[c * nsym + p - 1]) * z[c * nsym + p];
        }
    double raw = opennmsmodem_hf_phase_error_snr(prods, np, e->l, OPENNMSMODEM_PSK_K_DB);
    fill_frame(out, e->record, index, t, t + e->max_stagger + e->span, &fo);
    out->raw_snr_db = raw;
    out->snr_db = opennmsmodem_hf_snr_normalise(raw, e->l);
    out->afc_res = df_tot;
    out->metric = vals[i];
#if OPENNMSMODEM_HAVE_GUI
    opennmsmodem_cst_fill(&out->cst, all, nall, e->l->bps);
    opennmsmodem_free(all);
#endif
    opennmsmodem_free(prods);
    opennmsmodem_free(obs);
    opennmsmodem_vec_free(&llr);
    opennmsmodem_free(mi);
    opennmsmodem_free(mj);
    opennmsmodem_free(ds);
    opennmsmodem_free(z);
    return true;
}

// OFDM spectra and engine.

#define OHOP 4
#define NF (OPENNMSMODEM_NFFT / OPENNMSMODEM_FE_DEC)
#define SYMLEN ((int64_t) ((OPENNMSMODEM_NFFT + OPENNMSMODEM_NCP) / OPENNMSMODEM_FE_DEC))
#define OSYM (SYMLEN / OHOP)
#define PP ((size_t) OPENNMSMODEM_HF_PILOT_PERIOD)
#define PILOT_ROWS ((int64_t) OPENNMSMODEM_HF_PILOT_PERIOD)
#define RESUME_WINDOW ((PILOT_ROWS + 1) * SYMLEN)
#define GUARD 8
#define OFDM_MAX_DAT 2000

static const double HYPOTHESES[3] = {0.0, -23.4375, 23.4375};

struct opennmsmodem_ofdm_stft {
    double fh;
    const opennmsmodem_fft *fft;
    cpx *rows;
    size_t n, cap;
    size_t head;
    int64_t base;
};

opennmsmodem_ofdm_stft *opennmsmodem_ofdm_stft_new(size_t i) {
    opennmsmodem_ofdm_stft *s = opennmsmodem_calloc(1, sizeof *s);
    s->fh = HYPOTHESES[i];
    s->fft = opennmsmodem_fft_get(NF, false);
    return s;
}

void opennmsmodem_ofdm_stft_free(opennmsmodem_ofdm_stft *s) {
    if (!s)
        return;
    opennmsmodem_free(s->rows);
    opennmsmodem_free(s);
}

static int64_t stft_end(const opennmsmodem_ofdm_stft *s) {
    return s->base + (int64_t) s->n;
}

static const cpx *stft_row(const opennmsmodem_ofdm_stft *s, int64_t j) {
    if (s->cap == 0)
        return s->rows;
    size_t i = (s->head + (size_t) (j - s->base)) % s->cap;
    return s->rows + i * NF;
}

static void stft_reserve(opennmsmodem_ofdm_stft *s, size_t need) {
    if (need <= s->cap)
        return;
    size_t c = s->cap ? s->cap : 64;
    while (c < need)
        c *= 2;
    cpx *r = opennmsmodem_malloc(c * NF * sizeof *r);
    for (size_t i = 0; i < s->n; i++)
        memcpy(r + i * NF, s->rows + ((s->head + i) % s->cap) * NF, NF * sizeof *r);
    opennmsmodem_free(s->rows);
    s->rows = r;
    s->cap = c;
    s->head = 0;
}

static void stft_compute(const opennmsmodem_ofdm_stft *s, const opennmsmodem_track *buf, int64_t j, cpx *out) {
    int64_t a = j * OHOP;
    opennmsmodem_track_fill(buf, a, a + NF, out);
    if (s->fh != 0.0)
        opennmsmodem_hf_rot_mul(out, out, NF, a, s->fh);
    opennmsmodem_fft_run(s->fft, out);
}

void opennmsmodem_ofdm_stft_update(opennmsmodem_ofdm_stft *s, const opennmsmodem_track *buf, int64_t lo, int64_t hi) {
    if (s->n == 0 || lo > stft_end(s)) {
        s->n = 0;
        s->head = 0;
        s->base = lo;
    }
    while (s->base > lo) {
        stft_reserve(s, s->n + 1);
        s->head = (s->head + s->cap - 1) % s->cap;
        s->n++;
        s->base--;
        stft_compute(s, buf, s->base, s->rows + s->head * NF);
    }
    for (int64_t j = stft_end(s); j <= hi; j++) {
        stft_reserve(s, s->n + 1);
        size_t idx = (s->head + s->n) % s->cap;
        s->n++;
        stft_compute(s, buf, j, s->rows + idx * NF);
    }
}

void opennmsmodem_ofdm_stft_keep_from(opennmsmodem_ofdm_stft *s, bool has_j, int64_t j) {
    size_t n = s->n;
    if (has_j)
        n = (size_t) opennmsmodem_clamp_i64(j - s->base, 0, (int64_t) s->n);
    if (s->cap)
        s->head = (s->head + n) % s->cap;
    s->n -= n;
    s->base += (int64_t) n;
}

typedef struct {
    size_t s, b;
    cpx q;
} ocell;

typedef struct {
    int64_t off;
    size_t *b;
    cpx *q;
    size_t n;
} group;

typedef struct {
    cpx x, y;
} accp;

typedef struct {
    int64_t f_base, stft_next;
    accp *acc;
    size_t acc_n, acc_cap, acc_head;
    int64_t acc_base;
    opennmsmodem_track chi;
} scan;

typedef struct {
    int record;
    const opennmsmodem_hf_level *l;
    size_t nb, fb, spf, nsy;
    bool qam;
    int order;
    bool *map;
    cpx *phasors;
    ocell *markers, *data, *qam_pilots;
    size_t nmarkers, ndata, nqam;
    group *ga, *gb;
    size_t nga, ngb;
    int64_t span;
    const opennmsmodem_fft *fft;
    scan scans[3];
    bool has_search;
    int64_t search_next;
    opennmsmodem_hold hold;
    cpx *g1, *gbuf;
} ofdm_engine;

static void groups_make(const ocell *cells, size_t n, int64_t add, group **out, size_t *nout) {
    group *g = NULL;
    size_t ng = 0;
    for (size_t i = 0; i < n; i++) {
        int64_t o = (int64_t) cells[i].s + add;
        size_t k = 0;
        while (k < ng && g[k].off != o)
            k++;
        if (k == ng) {
            g = opennmsmodem_realloc(g, (ng + 1) * sizeof *g);
            g[ng].off = o;
            g[ng].b = NULL;
            g[ng].q = NULL;
            g[ng].n = 0;
            ng++;
        }
        g[k].b = opennmsmodem_realloc(g[k].b, (g[k].n + 1) * sizeof *g[k].b);
        g[k].q = opennmsmodem_realloc(g[k].q, (g[k].n + 1) * sizeof *g[k].q);
        g[k].b[g[k].n] = cells[i].b;
        g[k].q[g[k].n] = cells[i].q;
        g[k].n++;
    }
    *out = g;
    *nout = ng;
}

static void scan_restart(scan *sc, int64_t j) {
    sc->f_base = j;
    sc->stft_next = j;
    sc->acc_n = 0;
    sc->acc_head = 0;
    sc->acc_base = j;
    opennmsmodem_track_restart(&sc->chi, j);
}

static void scan_rows(const scan *sc, const opennmsmodem_track *buf, int64_t *j0, int64_t *j_hi) {
    int64_t lo = opennmsmodem_div_euclid(buf->base + OHOP - 1, OHOP);
    *j0 = sc->stft_next > lo ? sc->stft_next : lo;
    *j_hi = opennmsmodem_div_euclid(opennmsmodem_track_end(buf) - NF, OHOP);
}

static accp *acc_at(scan *sc, size_t k) {
    return &sc->acc[(sc->acc_head + k) % sc->acc_cap];
}

static void acc_push(scan *sc) {
    if (sc->acc_n == sc->acc_cap) {
        size_t c = sc->acc_cap ? sc->acc_cap * 2 : 256;
        accp *a = opennmsmodem_malloc(c * sizeof *a);
        for (size_t i = 0; i < sc->acc_n; i++)
            a[i] = *acc_at(sc, i);
        opennmsmodem_free(sc->acc);
        sc->acc = a;
        sc->acc_cap = c;
        sc->acc_head = 0;
    }
    accp z = {0.0, 0.0};
    sc->acc[(sc->acc_head + sc->acc_n) % sc->acc_cap] = z;
    sc->acc_n++;
}

static bool hf_qam_pilot(size_t bin, size_t s) {
    return bin % 2 == 0 ? s % PP == 2 : s % PP == 3;
}

static void ofdm_init(ofdm_engine *e, opennmsmodem_bw bw, int record, const uint16_t *other, const cpx *ph) {
    memset(e, 0, sizeof *e);
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(bw, record);
    e->record = record;
    e->l = l;
    e->fb = l->first;
    e->nb = l->nc_ofdm;
    e->spf = l->spf;
    e->nsy = e->spf - 1;
    e->qam = opennmsmodem_hfl_is_qam(l);
    e->order = 1 << l->bps;
    e->map = opennmsmodem_marker_map(other, e->nb, l->markers, e->spf - 1);
    e->phasors = opennmsmodem_malloc(e->nsy * e->nb * sizeof *e->phasors);
    for (size_t r = 0; r < e->nsy; r++)
        for (size_t bi = 0; bi < e->nb; bi++)
            e->phasors[r * e->nb + bi] = ph[(e->fb + bi) * OPENNMSMODEM_OFDM_SYMBOLS + r];
#define P(r, bi) e->phasors[(r) * e->nb + (bi)]
#define MARK(bi, s) e->map[(bi) * (e->spf - 1) + (s) - 2]
    size_t cap = e->nb * e->spf;
    e->markers = opennmsmodem_malloc(cap * sizeof *e->markers);
    ocell *data = opennmsmodem_malloc(cap * sizeof *data);
    e->qam_pilots = opennmsmodem_malloc(cap * sizeof *e->qam_pilots);
    size_t ndata_all = 0;
    for (size_t bi = 0; bi < e->nb; bi++) {
        for (size_t s = 3; s <= e->spf; s++) {
            cpx q = P(s - 2, bi) * conj(P(s - 3, bi));
            if (MARK(bi, s)) {
                ocell c = {s, bi, q};
                e->markers[e->nmarkers++] = c;
            } else if (!e->qam) {
                ocell c = {s, bi, opennmsmodem_powi(q, e->order)};
                data[ndata_all++] = c;
            }
        }
        if (e->qam)
            for (size_t s = 2; s <= e->spf; s++)
                if (hf_qam_pilot(e->fb + bi, s) && s + PP <= e->spf) {
                    ocell c = {s, bi, P(s - 2 + PP, bi) * conj(P(s - 2, bi))};
                    e->qam_pilots[e->nqam++] = c;
                }
    }
#undef P
#undef MARK
    e->ndata = OPENNMSMODEM_MIN(ndata_all, (size_t) OFDM_MAX_DAT);
    e->data = opennmsmodem_malloc((e->ndata ? e->ndata : 1) * sizeof *e->data);
    for (size_t i = 0; i < e->ndata; i++)
        e->data[i] = data[opennmsmodem_thin_index(i, ndata_all, OFDM_MAX_DAT)];
    opennmsmodem_free(data);
    groups_make(e->markers, e->nmarkers, -2, &e->ga, &e->nga);
    if (e->qam)
        groups_make(e->qam_pilots, e->nqam, 6, &e->gb, &e->ngb);
    else
        groups_make(e->data, e->ndata, -2, &e->gb, &e->ngb);
    e->span = (int64_t) e->nsy * SYMLEN;
    e->fft = opennmsmodem_fft_get(NF, false);
    for (int i = 0; i < 3; i++)
        opennmsmodem_track_init(&e->scans[i].chi, sizeof(double), 1024);
    opennmsmodem_hold_init(&e->hold, 2, OSYM * ((int64_t) e->nsy - 2));
    e->g1 = opennmsmodem_malloc(e->nb * sizeof *e->g1);
    e->gbuf = opennmsmodem_malloc(e->nb * sizeof *e->gbuf);
}

static void ofdm_free(ofdm_engine *e) {
    opennmsmodem_free(e->map);
    opennmsmodem_free(e->phasors);
    opennmsmodem_free(e->markers);
    opennmsmodem_free(e->data);
    opennmsmodem_free(e->qam_pilots);
    for (size_t i = 0; i < e->nga; i++) {
        opennmsmodem_free(e->ga[i].b);
        opennmsmodem_free(e->ga[i].q);
    }
    for (size_t i = 0; i < e->ngb; i++) {
        opennmsmodem_free(e->gb[i].b);
        opennmsmodem_free(e->gb[i].q);
    }
    opennmsmodem_free(e->ga);
    opennmsmodem_free(e->gb);
    for (int i = 0; i < 3; i++) {
        opennmsmodem_free(e->scans[i].acc);
        opennmsmodem_track_free(&e->scans[i].chi);
    }
    opennmsmodem_free(e->g1);
    opennmsmodem_free(e->gbuf);
}

static void ofdm_start_at(ofdm_engine *e, int64_t start) {
    for (int i = 0; i < 3; i++)
        if (e->scans[i].stft_next * OHOP < start - RESUME_WINDOW)
            scan_restart(&e->scans[i], opennmsmodem_div_euclid(start, OHOP));
}

static bool ofdm_rows_needed(const ofdm_engine *e, size_t i, const opennmsmodem_track *buf, int64_t *lo, int64_t *hi) {
    const scan *sc = &e->scans[i];
    int64_t j0, j_hi;
    scan_rows(sc, buf, &j0, &j_hi);
    if (j_hi < j0)
        return false;
    if (j0 != sc->stft_next)
        *lo = j0;
    else
        *lo = OPENNMSMODEM_MAX(sc->f_base, j0 - PILOT_ROWS * OSYM);
    *hi = j_hi;
    return true;
}

static int64_t ofdm_rows_kept(const ofdm_engine *e, size_t i) {
    const scan *sc = &e->scans[i];
    return OPENNMSMODEM_MAX(sc->f_base, sc->stft_next - PILOT_ROWS * OSYM);
}

static void lagged(const ofdm_engine *e, const opennmsmodem_ofdm_stft *st, const scan *sc, int64_t j, int64_t lag, cpx *out) {
    if (j - lag < sc->f_base) {
        memset(out, 0, e->nb * sizeof *out);
        return;
    }
    const cpx *row = stft_row(st, j) + e->fb, *prev = stft_row(st, j - lag) + e->fb;
    for (size_t b = 0; b < e->nb; b++)
        out[b] = opennmsmodem_unit(row[b] * conj(prev[b]));
}

static void ofdm_update(ofdm_engine *e, size_t i, const opennmsmodem_track *buf, const opennmsmodem_ofdm_stft *st) {
    scan *sc = &e->scans[i];
    int64_t j0, j_hi;
    scan_rows(sc, buf, &j0, &j_hi);
    if (j_hi < j0)
        return;
    if (j0 != sc->stft_next)
        scan_restart(sc, j0);
    double na = (double) e->nmarkers, nbd = (double) (e->qam ? e->nqam : e->ndata);
    int64_t done = OSYM * ((int64_t) e->spf - 2);
    for (int64_t j = j0; j <= j_hi; j++) {
        lagged(e, st, sc, j, OSYM, e->g1);
        if (e->qam)
            lagged(e, st, sc, j, PILOT_ROWS * OSYM, e->gbuf);
        else
            for (size_t b = 0; b < e->nb; b++)
                e->gbuf[b] = opennmsmodem_powi(e->g1[b], e->order);
        acc_push(sc);
        for (int pass = 0; pass < 2; pass++) {
            const group *gs = pass == 0 ? e->ga : e->gb;
            size_t ng = pass == 0 ? e->nga : e->ngb;
            const cpx *g = pass == 0 ? e->g1 : e->gbuf;
            for (size_t gi = 0; gi < ng; gi++) {
                int64_t k = j - OSYM * gs[gi].off - sc->acc_base;
                if (k < 0)
                    continue;
                cpx v = 0.0;
                for (size_t c = 0; c < gs[gi].n; c++)
                    v += g[gs[gi].b[c]] * gs[gi].q[c];
                accp *a = acc_at(sc, (size_t) k);
                if (pass == 0)
                    a->x += v;
                else
                    a->y += v;
            }
        }
        while (sc->acc_base <= j - done) {
            accp p = *acc_at(sc, 0);
            sc->acc_head = (sc->acc_head + 1) % sc->acc_cap;
            sc->acc_n--;
            double chi = opennmsmodem_norm2(p.x) / na + opennmsmodem_norm2(p.y) / nbd;
            opennmsmodem_track_append(&sc->chi, sc->acc_base, &chi, 1);
            sc->acc_base++;
        }
    }
    sc->stft_next = j_hi + 1;
}

static void ofdm_step(ofdm_engine *e, const opennmsmodem_hfctx *ctx, opennmsmodem_hfdets *out) {
    size_t nh = ctx->linked ? 1 : 3;
    for (size_t i = 0; i < nh; i++)
        ofdm_update(e, i, ctx->buf, ctx->ofdm[i]);
    int64_t hi = INT64_MAX, lo_ok = INT64_MIN;
    for (size_t i = 0; i < nh; i++) {
        hi = OPENNMSMODEM_MIN(hi, opennmsmodem_track_end(&e->scans[i].chi));
        lo_ok = OPENNMSMODEM_MAX(lo_ok, e->scans[i].chi.base);
    }
    hi -= 1;
    lo_ok += e->qam ? PILOT_ROWS * OSYM : OSYM;
    int64_t lo = e->has_search ? e->search_next : lo_ok;
    if (lo < lo_ok)
        lo = lo_ok;
    if (hi < lo)
        return;
    for (int64_t j = lo; j <= hi; j++) {
        double chi = -INFINITY, fh = 0.0;
        for (size_t i = 0; i < nh; i++) {
            double v = *(const double *) opennmsmodem_track_at(&e->scans[i].chi, j);
            if (v > chi) {
                chi = v;
                fh = HYPOTHESES[i];
            }
        }
        opennmsmodem_hold_x x = {0, 0, 0, fh};
        opennmsmodem_hold_out o;
        if (opennmsmodem_hold_offer(&e->hold, j, chi >= OPENNMSMODEM_CHI_MIN, chi, x, &o)) {
            opennmsmodem_hfdet det = {e->record, o.pos * OHOP, OPENNMSMODEM_HINT_OFDM, 0, o.x.d};
            opennmsmodem_vec_push(out, det);
        }
    }
    e->has_search = true;
    e->search_next = hi + 1;
}

static cpx *ofdm_cells(const ofdm_engine *e, const opennmsmodem_track *buf, int64_t t, double df) {
    size_t n = (size_t) e->span;
    cpx *seg = opennmsmodem_malloc(n * sizeof *seg);
    opennmsmodem_track_fill(buf, t, t + e->span, seg);
    if (df != 0.0)
        opennmsmodem_hf_rot_mul(seg, seg, n, t, df);
    cpx *c = opennmsmodem_malloc(e->nsy * e->nb * sizeof *c);
    for (size_t r = 0; r < e->nsy; r++) {
        cpx *w = seg + r * (size_t) SYMLEN;
        opennmsmodem_fft_run(e->fft, w);
        for (size_t b = 0; b < e->nb; b++)
            c[r * e->nb + b] = w[e->fb + b] * e->phasors[r * e->nb + b];
    }
    opennmsmodem_free(seg);
    return c;
}

static double ofdm_coherence(const ofdm_engine *e, const cpx *c, cpx *s_out) {
    size_t nb = e->nb;
    cpx s = 0.0;
    for (size_t i = 0; i < e->nmarkers; i++) {
        const ocell *m = &e->markers[i];
        s += opennmsmodem_unit(conj(c[(m->s - 3) * nb + m->b]) * c[(m->s - 2) * nb + m->b]);
    }
    double m = opennmsmodem_norm(s) / (double) e->nmarkers;
    *s_out = s;
    if (e->qam) {
        cpx w = 0.0;
        for (size_t i = 0; i < e->nqam; i++) {
            const ocell *p = &e->qam_pilots[i];
            w += opennmsmodem_unit(conj(c[(p->s - 2) * nb + p->b]) * c[(p->s + 6) * nb + p->b]);
        }
        return m + opennmsmodem_norm(w) / (double) e->nqam;
    }
    return m;
}

static bool ofdm_decode(ofdm_engine *e, const opennmsmodem_track *buf, const opennmsmodem_hf_framedec *dec, int64_t t0, double fh, size_t index,
                        opennmsmodem_rxframe *out) {
    const int64_t refine = 3;
    if (t0 + e->span + refine > opennmsmodem_track_end(buf) || t0 - refine < buf->base)
        return false;
    double vals[7];
    cpx ss[7];
    for (int i = 0; i < 7; i++) {
        cpx *c = ofdm_cells(e, buf, t0 - refine + i, fh);
        vals[i] = ofdm_coherence(e, c, &ss[i]);
        opennmsmodem_free(c);
    }
    size_t i = opennmsmodem_peak_mid(vals, 7, opennmsmodem_argmax(vals, 7), 0.02);
    int64_t t = t0 - refine + (int64_t) i;
    double w = 2.0 * M_PI * (double) SYMLEN / OPENNMSMODEM_FS3;
    double f0 = fh + carg(ss[i]) / w;
    double best_coh = 0.0, best_df = 0.0;
    cpx best_s = 0.0;
    cpx *c = NULL;
    const double ks[3] = {0.0, -1.0, 1.0};
    for (int q = 0; q < 3; q++) {
        double df = f0 + ks[q] * OPENNMSMODEM_FS3 / (double) SYMLEN;
        cpx *cc = ofdm_cells(e, buf, t, df);
        cpx s;
        double coh = ofdm_coherence(e, cc, &s);
        if (q == 0 || coh > best_coh) {
            opennmsmodem_free(c);
            c = cc;
            best_coh = coh;
            best_df = df;
            best_s = s;
        } else {
            opennmsmodem_free(cc);
        }
    }
    double df = best_df;
    size_t nb = e->nb;
    size_t clen;
    const cpx *cst = opennmsmodem_hf_constellation(e->l->bps, &clen);
    opennmsmodem_f64v llr = {0};
#if OPENNMSMODEM_HAVE_GUI
    opennmsmodem_cst cs = {0};
#endif
    double df_tot;
    if (!e->qam) {
        cpx r = opennmsmodem_unit(conj(best_s));
        cpx *d = opennmsmodem_eq_diff(c, e->nsy, nb, r);
        size_t *mi = opennmsmodem_malloc((e->nmarkers ? e->nmarkers : 1) * sizeof *mi), *mj = opennmsmodem_malloc((e->nmarkers ? e->nmarkers : 1) * sizeof *mj);
        for (size_t k = 0; k < e->nmarkers; k++) {
            mi[k] = e->markers[k].s - 3;
            mj[k] = e->markers[k].b;
        }
        double nvar = opennmsmodem_dpsk_nvar(d, (e->nsy - 1) * nb, nb, 0.0, mi, mj, e->nmarkers);
        opennmsmodem_free(mi);
        opennmsmodem_free(mj);
        cpx *obs = opennmsmodem_malloc(e->spf * sizeof *obs);
#if OPENNMSMODEM_HAVE_GUI
        cpx *all = opennmsmodem_malloc((nb * e->spf + 1) * sizeof *all);
        size_t nall = 0;
#endif
        for (size_t bi = 0; bi < nb; bi++) {
            size_t no = 0;
            for (size_t s = 3; s <= e->spf; s++)
                if (!e->map[bi * (e->spf - 1) + s - 2])
                    obs[no++] = d[(s - 3) * nb + bi];
#if OPENNMSMODEM_HAVE_GUI
            for (size_t q = 0; q < no; q++)
                all[nall++] = obs[q];
#endif
            opennmsmodem_soft_bits(obs, no, cst, clen, nvar, &llr);
        }
#if OPENNMSMODEM_HAVE_GUI
        opennmsmodem_cst_fill(&cs, all, nall, e->l->bps);
        opennmsmodem_free(all);
#endif
        opennmsmodem_free(obs);
        opennmsmodem_free(d);
        df_tot = df - carg(r) / w;
    } else {
        cpx v = 0.0;
        for (size_t k = 0; k < e->nqam; k++) {
            const ocell *p = &e->qam_pilots[k];
            v += conj(c[(p->s - 2) * nb + p->b]) * c[(p->s - 2 + PP) * nb + p->b];
        }
        double thd = carg(v) / (double) PP;
        opennmsmodem_eq_derotate(c, e->nsy, nb, thd);
        df_tot = df + thd / w;
        opennmsmodem_eq eq = {{0}, {0}};
        size_t *ps = opennmsmodem_malloc(e->spf * sizeof *ps);
        cpx *hp = opennmsmodem_malloc(e->spf * sizeof *hp);
        for (size_t bi = 0; bi < nb; bi++) {
            size_t b = e->fb + bi, np = 0;
            for (size_t s = 2; s <= e->spf; s++)
                if (hf_qam_pilot(b, s)) {
                    ps[np] = s;
                    hp[np++] = c[(s - 2) * nb + bi];
                }
            for (size_t s = 2; s <= e->spf; s++)
                if (!hf_qam_pilot(b, s) && !e->map[bi * (e->spf - 1) + s - 2])
                    opennmsmodem_eq_push(&eq, c[(s - 2) * nb + bi], (double) s, ps, hp, np);
        }
        opennmsmodem_free(ps);
        opennmsmodem_free(hp);
        opennmsmodem_eq_llrs(&eq, cst, clen, 1e-3, &llr);
#if OPENNMSMODEM_HAVE_GUI
        opennmsmodem_cst_fill(&cs, eq.zs.v, eq.zs.n, e->l->bps);
#endif
        opennmsmodem_eq_free(&eq);
    }
    opennmsmodem_frame_out fo = opennmsmodem_hf_framedec_decode(dec, e->record, llr.v, llr.n);
    opennmsmodem_vec_free(&llr);
    cpx *prods = opennmsmodem_malloc((e->nmarkers ? e->nmarkers : 1) * sizeof *prods);
    for (size_t k = 0; k < e->nmarkers; k++) {
        const ocell *m = &e->markers[k];
        prods[k] = conj(c[(m->s - 3) * nb + m->b]) * c[(m->s - 2) * nb + m->b];
    }
    double raw = opennmsmodem_hf_phase_error_snr(prods, e->nmarkers, e->l, OPENNMSMODEM_OFDM_K_DB);
    opennmsmodem_free(prods);
    opennmsmodem_free(c);
    fill_frame(out, e->record, index, t, t + e->span - GUARD, &fo);
    out->raw_snr_db = raw;
    out->snr_db = opennmsmodem_hf_snr_normalise(raw, e->l);
    out->afc_res = df_tot;
    out->metric = best_coh;
#if OPENNMSMODEM_HAVE_GUI
    out->cst = cs;
#endif
    return true;
}

// Engine dispatch.

struct opennmsmodem_hf_engine {
    opennmsmodem_waveform wf;
    fsk_engine fsk;
    psk_engine psk;
    ofdm_engine ofdm;
};

opennmsmodem_hf_engine *opennmsmodem_hf_engine_new(opennmsmodem_bw bw, int record, const opennmsmodem_rtab *t) {
    opennmsmodem_hf_engine *e = opennmsmodem_calloc(1, sizeof *e);
    e->wf = opennmsmodem_hf_level_get(bw, record)->wf;
    switch (e->wf) {
        case OPENNMSMODEM_WF_FSK:
            fsk_init(&e->fsk, bw, record, t->other);
            break;
        case OPENNMSMODEM_WF_PSK:
            psk_init(&e->psk, bw, record, t->other, opennmsmodem_hf_psk_phasors());
            break;
        default:
            ofdm_init(&e->ofdm, bw, record, t->other, opennmsmodem_hf_ofdm_phasors());
            break;
    }
    return e;
}

void opennmsmodem_hf_engine_free(opennmsmodem_hf_engine *e) {
    if (!e)
        return;
    switch (e->wf) {
        case OPENNMSMODEM_WF_FSK:
            fsk_free(&e->fsk);
            break;
        case OPENNMSMODEM_WF_PSK:
            psk_free(&e->psk);
            break;
        default:
            ofdm_free(&e->ofdm);
            break;
    }
    opennmsmodem_free(e);
}

opennmsmodem_waveform opennmsmodem_hf_engine_wf(const opennmsmodem_hf_engine *e) {
    return e->wf;
}

int64_t opennmsmodem_hf_engine_span(const opennmsmodem_hf_engine *e) {
    switch (e->wf) {
        case OPENNMSMODEM_WF_FSK:
            return e->fsk.span;
        case OPENNMSMODEM_WF_PSK:
            return e->psk.span;
        default:
            return e->ofdm.span;
    }
}

int64_t opennmsmodem_hf_engine_tail(const opennmsmodem_hf_engine *e) {
    return e->wf == OPENNMSMODEM_WF_PSK ? e->psk.tail : 0;
}

void opennmsmodem_hf_engine_start_at(opennmsmodem_hf_engine *e, int64_t start) {
    switch (e->wf) {
        case OPENNMSMODEM_WF_FSK:
            fsk_start_at(&e->fsk, start);
            break;
        case OPENNMSMODEM_WF_PSK:
            psk_start_at(&e->psk, start);
            break;
        default:
            ofdm_start_at(&e->ofdm, start);
            break;
    }
}

void opennmsmodem_hf_engine_step(opennmsmodem_hf_engine *e, const opennmsmodem_hfctx *ctx, opennmsmodem_hfdets *out) {
    switch (e->wf) {
        case OPENNMSMODEM_WF_FSK:
            fsk_step(&e->fsk, ctx, out);
            break;
        case OPENNMSMODEM_WF_PSK:
            psk_step(&e->psk, ctx, out);
            break;
        default:
            ofdm_step(&e->ofdm, ctx, out);
            break;
    }
}

bool opennmsmodem_hf_engine_decode(opennmsmodem_hf_engine *e, const opennmsmodem_track *buf, const opennmsmodem_hf_framedec *dec, int64_t t, size_t index,
                                   int hk, int64_t hd, double hf, opennmsmodem_rxframe *out) {
    switch (e->wf) {
        case OPENNMSMODEM_WF_FSK:
            return fsk_decode(&e->fsk, buf, dec, t, hk == OPENNMSMODEM_HINT_FSK ? hd : 0, index, out);
        case OPENNMSMODEM_WF_PSK:
            return psk_decode(&e->psk, buf, dec, t, index, out);
        default:
            return ofdm_decode(&e->ofdm, buf, dec, t, hk == OPENNMSMODEM_HINT_OFDM ? hf : 0.0, index, out);
    }
}

bool opennmsmodem_hf_engine_rows_needed(const opennmsmodem_hf_engine *e, size_t i, const opennmsmodem_track *buf, int64_t *lo, int64_t *hi) {
    if (e->wf != OPENNMSMODEM_WF_OFDM)
        return false;
    return ofdm_rows_needed(&e->ofdm, i, buf, lo, hi);
}

int64_t opennmsmodem_hf_engine_rows_kept(const opennmsmodem_hf_engine *e, size_t i) {
    return ofdm_rows_kept(&e->ofdm, i);
}
