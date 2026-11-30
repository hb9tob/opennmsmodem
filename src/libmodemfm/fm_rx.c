/// @file fm_rx.c
/// @brief FM receiver: 481-tap complex front end to 6 kHz, control detectors, OFDM engines and transmission assembly.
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

#include "fm_rx.h"

#include "fm_constellation.h"
#include "fm_dat.h"
#include "demap.h"
#include "fm_code.h"
#include "turbo.h"

#define NF 128
#define CP 16
#define SYMLEN ((int64_t) (NF + CP))
#define FE_TAPS 481
#define FE_D ((FE_TAPS - 1) / 2)

// Front end.

typedef struct {
    cpx h[FE_TAPS];
    opennmsmodem_track x;
    int64_t out_next;
} frontend;

static void fe_init(frontend *fe) {
    double *lp = opennmsmodem_kaiser_lowpass(FE_TAPS, 3000.0, 48000.0, 6.76);
    for (int i = 0; i < FE_TAPS; i++)
        fe->h[i] = lp[i] * opennmsmodem_polar(1.0, 2.0 * M_PI * 3000.0 * (double) (i - FE_D) / 48000.0);
    opennmsmodem_free(lp);
    opennmsmodem_track_init(&fe->x, sizeof(double), 4 * FE_TAPS);
    fe->out_next = 0;
}

static int64_t fe_process(frontend *fe, const double *x, size_t n, opennmsmodem_cpxv *out) {
    opennmsmodem_track_append(&fe->x, opennmsmodem_track_end(&fe->x), x, n);
    int64_t m0 = fe->out_next;
    int64_t m_hi = opennmsmodem_div_euclid(opennmsmodem_track_end(&fe->x) - 1 - FE_D, OPENNMSMODEM_FM_DEC);
    out->n = 0;
    if (m_hi < m0)
        return m0;
    size_t cnt = (size_t) (m_hi - m0 + 1);
    opennmsmodem_vec_resize(out, cnt);
    const double *buf = (const double *) fe->x.buf;
    for (size_t k = 0; k < cnt; k++) {
        int64_t c = OPENNMSMODEM_FM_DEC * (m0 + (int64_t) k) + FE_D;
        double re = 0.0, im = 0.0;
        for (int i = 0; i < FE_TAPS; i++) {
            int64_t m = c - i;
            if (m >= fe->x.base) {
                double v = buf[m - fe->x.base];
                re += creal(fe->h[i]) * v;
                im += cimag(fe->h[i]) * v;
            }
        }
        out->v[k] = CMPLX(re, im);
    }
    fe->out_next = m0 + (int64_t) cnt;
    return m0;
}

// Control detector.

#define CHOP 16
#define CROW 8
#define MIN_HITS 18
#define NO_LEAD_HITS 22
#define CHOLD 4
#define TOP 64
#define CSPAN ((int64_t) CROW * (OPENNMSMODEM_FC_CODE_ROWS - 1))
#define CKEEP (8 * (OPENNMSMODEM_FC_LEAD_ROWS + OPENNMSMODEM_FC_CODE_ROWS + 4))

typedef struct {
    float power[TOP];
    bool peak[TOP];
} spec;

typedef struct {
    opennmsmodem_fc_codebook cb;
    uint32_t *enabled;
    size_t nenabled;
    opennmsmodem_window win;
    opennmsmodem_track spec;
    int64_t stft_next, erased;
    bool has_best;
    double b_energy;
    int64_t b_j;
    uint32_t b_code;
    size_t b_hits;
    uint32_t hold;
} ctrldet;

static ctrldet *ctrl_new(const opennmsmodem_fc_codebook *cb, const uint32_t *codes, size_t n) {
    ctrldet *d = opennmsmodem_calloc(1, sizeof *d);
    d->cb = *cb;
    d->enabled = opennmsmodem_memdup(codes, n * sizeof *codes);
    d->nenabled = n;
    opennmsmodem_window_init(&d->win, NF);
    opennmsmodem_track_init(&d->spec, sizeof(spec), CKEEP);
    d->erased = INT64_MIN;
    return d;
}

static void ctrl_free(ctrldet *d) {
    if (!d)
        return;
    opennmsmodem_free(d->enabled);
    opennmsmodem_window_free(&d->win);
    opennmsmodem_track_free(&d->spec);
    opennmsmodem_free(d);
}

static void ctrl_set_enabled(ctrldet *d, const uint32_t *codes, size_t n) {
    opennmsmodem_free(d->enabled);
    d->enabled = opennmsmodem_memdup(codes, n * sizeof *codes);
    d->nenabled = n;
    d->has_best = false;
    d->hold = 0;
}

static void ctrl_start_at(ctrldet *d, int64_t m) {
    d->stft_next = OPENNMSMODEM_MAX(d->stft_next, opennmsmodem_div_euclid(m, CHOP));
}

static void ctrl_spectrum(ctrldet *d, const opennmsmodem_track *buf, int64_t j, spec *s) {
    const cpx *seg = opennmsmodem_window_at(&d->win, buf, j * CHOP, NF);
    for (int k = 0; k < TOP; k++)
        s->power[k] = (float) opennmsmodem_norm2(seg[k]);
    memset(s->peak, 0, sizeof s->peak);
    for (int b = OPENNMSMODEM_FC_CODE_BLOCK0; b < OPENNMSMODEM_FC_CODE_BLOCK0 + 7 * OPENNMSMODEM_FC_BLOCK; b += OPENNMSMODEM_FC_BLOCK) {
        float m = 0.0f;
        for (int i = 0; i < OPENNMSMODEM_FC_BLOCK; i++)
            m = fmaxf(m, s->power[b + i]);
        for (int i = 0; i < OPENNMSMODEM_FC_BLOCK; i++)
            s->peak[b + i] = m > 0.0f && s->power[b + i] == m;
    }
}

static const spec *ctrl_row(const ctrldet *d, int64_t j) {
    if (j > d->erased && j >= d->spec.base && j < opennmsmodem_track_end(&d->spec))
        return opennmsmodem_track_at(&d->spec, j);
    return NULL;
}

static bool ctrl_correlate(const ctrldet *d, int64_t j, const opennmsmodem_fc_codeword *cw, size_t *hits_out, double *energy_out) {
    size_t hits = 0;
    double energy = 0.0;
    for (int r = 0; r < OPENNMSMODEM_FC_CODE_ROWS; r++) {
        const spec *s = ctrl_row(d, j - CROW * (OPENNMSMODEM_FC_CODE_ROWS - 1 - r));
        if (!s)
            continue;
        for (int i = 0; i < 3; i++) {
            uint32_t k = cw->r[r].t[i];
            energy += (double) s->power[k];
            hits += s->peak[k] ? 1 : 0;
        }
    }
    *hits_out = hits;
    *energy_out = energy;
    return hits >= MIN_HITS;
}

static uint8_t ctrl_lead_row(const ctrldet *d, int64_t j) {
    const opennmsmodem_fc_tones *li = opennmsmodem_fc_lead_in();
    size_t start = 0, run = 0;
    for (size_t r = 1; r <= OPENNMSMODEM_FC_LEAD_ROWS; r++) {
        int64_t jj = j - CSPAN - CROW * ((int64_t) OPENNMSMODEM_FC_NO_LEAD_ROW - (int64_t) r);
        const spec *s = ctrl_row(d, jj);
        bool ok = s && s->peak[li[r - 1].t[0]] && s->peak[li[r - 1].t[1]] && s->peak[li[r - 1].t[2]];
        if (ok) {
            if (start == 0)
                start = r;
            run++;
            if (run == 4)
                break;
        } else {
            start = 0;
            run = 0;
        }
    }
    return start == 0 ? OPENNMSMODEM_FC_NO_LEAD_ROW : (uint8_t) start;
}

static void ctrl_step(ctrldet *d, const opennmsmodem_track *buf, opennmsmodem_side side, opennmsmodem_rxevents *ev) {
    int64_t j_hi = opennmsmodem_div_euclid(opennmsmodem_track_end(buf) - NF, CHOP);
    d->stft_next = OPENNMSMODEM_MAX(d->stft_next, opennmsmodem_div_euclid(buf->base + CHOP - 1, CHOP));
    while (d->stft_next <= j_hi) {
        int64_t j = d->stft_next;
        spec s;
        ctrl_spectrum(d, buf, j, &s);
        opennmsmodem_track_append(&d->spec, j, &s, 1);
        d->stft_next++;
        for (size_t i = 0; i < d->nenabled; i++) {
            uint32_t c = d->enabled[i];
            size_t hits;
            double energy;
            if (ctrl_correlate(d, j, opennmsmodem_fc_code(&d->cb, c), &hits, &energy) && (!d->has_best || energy >= d->b_energy)) {
                d->has_best = true;
                d->b_energy = energy;
                d->b_j = j;
                d->b_code = c;
                d->b_hits = hits;
                d->hold = CHOLD;
            }
        }
        if (d->hold > 0) {
            d->hold--;
        } else if (d->has_best) {
            d->has_best = false;
            uint8_t lead_row = ctrl_lead_row(d, d->b_j);
            if (lead_row > OPENNMSMODEM_FC_LEAD_ROWS && d->b_hits < NO_LEAD_HITS)
                continue;
            opennmsmodem_rxevent e;
            memset(&e, 0, sizeof e);
            e.kind = OPENNMSMODEM_RXE_CTRL;
            e.ctrl.code = d->b_code;
            e.ctrl.hits = d->b_hits;
            e.ctrl.lead_row = lead_row;
            e.ctrl.t_end = d->b_j * CHOP + NF;
            e.ctrl.side = (int) side;
            opennmsmodem_vec_push(ev, e);
            d->erased = j;
        }
    }
}

// Shared spectra.

#define HOP 4
#define SYM (SYMLEN / HOP)
#define MK_FRAC 0.25
#define MIN_COHERENCE 0.45
#define CP_MID 10
#define PP OPENNMSMODEM_FM_PILOT_PERIOD
#define MAX_DAT 600
#define REFINE 3
#define SN_BW_HZ 2500.0
#define CATCH_UP 256

typedef struct {
    opennmsmodem_window win;
    opennmsmodem_track spectra; // One cpxf per used bin.
    opennmsmodem_track diff;    // One cpxf per used bin.
    int64_t stft_next;
    size_t nused;
    uint8_t used[NF]; // FFT bins that some record of the bandwidth carries, ascending.
    int16_t slot[NF]; // Position of a bin in a stored row, -1 for a bin no record uses.
} stft;

// Only the carriers' bins are stored: the spectra and their products are never read anywhere else.
static void stft_init(stft *s, size_t max_spf, opennmsmodem_fmbw bw) {
    bool in_use[NF] = {false};
    for (int r = 0; r < OPENNMSMODEM_FM_RECORDS; r++) {
        opennmsmodem_fm_level l = opennmsmodem_fm_level_get(bw, r);
        for (size_t c = 0; c < opennmsmodem_fml_nc(&l); c++) {
            size_t bin = opennmsmodem_fml_bin(&l, c);
            if (bin < NF)
                in_use[bin] = true;
        }
    }
    s->nused = 0;
    for (size_t k = 0; k < NF; k++) {
        s->slot[k] = -1;
        if (in_use[k]) {
            s->slot[k] = (int16_t) s->nused;
            s->used[s->nused++] = (uint8_t) k;
        }
    }
    opennmsmodem_window_init(&s->win, NF);
    opennmsmodem_track_init(&s->spectra, s->nused * sizeof(cpxf), 2 * SYM + 8);
    opennmsmodem_track_init(&s->diff, s->nused * sizeof(cpxf), (size_t) SYM * max_spf + 64);
    // Both tracks grow up to their trim limit; allocate that at once (the pages are used as the rows arrive).
    opennmsmodem_track_reserve(&s->spectra, OPENNMSMODEM_TRACK_LIMIT(s->spectra.keep) + 1);
    opennmsmodem_track_reserve(&s->diff, OPENNMSMODEM_TRACK_LIMIT(s->diff.keep) + 1);
    s->stft_next = 0;
}

static void stft_free(stft *s) {
    opennmsmodem_window_free(&s->win);
    opennmsmodem_track_free(&s->spectra);
    opennmsmodem_track_free(&s->diff);
}

static void stft_update(stft *s, const opennmsmodem_track *buf) {
    int64_t j_hi = opennmsmodem_div_euclid(opennmsmodem_track_end(buf) - NF, HOP);
    int64_t j0 = OPENNMSMODEM_MAX(s->stft_next, opennmsmodem_div_euclid(buf->base + HOP - 1, HOP));
    cpxf row[NF], g[NF];
    for (int64_t j = j0; j <= j_hi; j++) {
        const cpx *seg = opennmsmodem_window_at(&s->win, buf, j * HOP, NF);
        for (size_t u = 0; u < s->nused; u++) {
            size_t k = s->used[u];
            row[u] = CMPLXF((float) creal(seg[k]), (float) cimag(seg[k]));
        }
        if (j - SYM >= s->spectra.base && j - SYM < opennmsmodem_track_end(&s->spectra)) {
            const cpxf *prev = opennmsmodem_track_at(&s->spectra, j - SYM);
            for (size_t u = 0; u < s->nused; u++) {
                float ar = crealf(row[u]), ai = cimagf(row[u]), br = crealf(prev[u]), bi = -cimagf(prev[u]);
                float pr = ar * br - ai * bi, pi = ar * bi + ai * br;
                float d = hypotf(pr, pi) + 1e-30f;
                g[u] = CMPLXF(pr / d, pi / d);
            }
        } else {
            memset(g, 0, s->nused * sizeof *g);
        }
        opennmsmodem_track_append(&s->spectra, j, row, 1);
        opennmsmodem_track_append(&s->diff, j, g, 1);
    }
    s->stft_next = OPENNMSMODEM_MAX(s->stft_next, j_hi + 1);
}

// OFDM engine.

typedef struct {
    size_t row, carrier, slot; // slot: position of the carrier's bin in a stored spectrum row.
    cpxf ref;
} cell;

typedef struct {
    int record;
    opennmsmodem_fm_level l;
    const opennmsmodem_rtab *tab; // Record tables of the receiver.
    size_t nc, nsym;
    bool qam;
    bool *map;
    size_t *bins;
    cpx *phasors;
    const opennmsmodem_fm_phasors *ph;
    cell *markers, *data;
    size_t nmarkers, ndata;
    int64_t span;
    const opennmsmodem_fft *fft;
    bool has_search;
    int64_t search_next;
    opennmsmodem_hold hold;
} engine;

typedef struct {
    int record;
    int64_t t;
    double metric;
} fmdet;

typedef OPENNMSMODEM_VEC(fmdet) fmdets;

static inline cpxf mulf(cpxf a, cpxf b) {
    float ar = crealf(a), ai = cimagf(a), br = crealf(b), bi = cimagf(b);
    return CMPLXF(ar * br - ai * bi, ar * bi + ai * br);
}

static engine *engine_new(opennmsmodem_fmbw bw, int record, uint32_t key, const stft *st) {
    engine *e = opennmsmodem_calloc(1, sizeof *e);
    e->record = record;
    e->tab = &opennmsmodem_fm_tables(bw)[record];
    e->l = opennmsmodem_fm_level_get(bw, record);
    const opennmsmodem_fm_level *l = &e->l;
    e->nc = opennmsmodem_fml_nc(l);
    e->nsym = opennmsmodem_fml_nsym(l);
    e->qam = opennmsmodem_fml_is_qam(l);
    e->map = opennmsmodem_marker_map(e->tab->other, e->nc, l->layout.markers, e->nsym);
    e->bins = opennmsmodem_malloc(e->nc * sizeof *e->bins);
    for (size_t c = 0; c < e->nc; c++)
        e->bins[c] = opennmsmodem_fml_bin(l, c);
    e->ph = opennmsmodem_fm_record_phasors(record, key);
    e->phasors = opennmsmodem_malloc(e->nsym * e->nc * sizeof *e->phasors);
    for (size_t r = 0; r < e->nsym; r++)
        for (size_t c = 0; c < e->nc; c++)
            e->phasors[r * e->nc + c] = e->ph->p[e->bins[c] * OPENNMSMODEM_FM_PHASOR_ROWS + r];
    size_t cap = e->nc * e->nsym;
    e->markers = opennmsmodem_malloc(cap * sizeof *e->markers);
    cell *data = opennmsmodem_malloc(cap * sizeof *data);
    size_t ndata_all = 0;
    for (size_t c = 0; c < e->nc; c++)
        for (size_t r = 1; r < e->nsym; r++) {
            cpx q = e->phasors[r * e->nc + c] * conj(e->phasors[(r - 1) * e->nc + c]);
            if (e->map[c * e->nsym + r]) {
                cell m = {r, c, (size_t) st->slot[e->bins[c]], CMPLXF((float) creal(q), (float) cimag(q))};
                e->markers[e->nmarkers++] = m;
            } else if (!e->qam) {
                cpx q4 = opennmsmodem_powi(q, 4);
                cell d = {r, c, (size_t) st->slot[e->bins[c]], CMPLXF((float) creal(q4), (float) cimag(q4))};
                data[ndata_all++] = d;
            }
        }
    e->ndata = OPENNMSMODEM_MIN(ndata_all, (size_t) MAX_DAT);
    e->data = opennmsmodem_malloc((e->ndata ? e->ndata : 1) * sizeof *e->data);
    for (size_t i = 0; i < e->ndata; i++)
        e->data[i] = data[opennmsmodem_thin_index(i, ndata_all, MAX_DAT)];
    opennmsmodem_free(data);
    e->span = (int64_t) e->nsym * SYMLEN;
    e->fft = opennmsmodem_fft_get(NF, false);
    opennmsmodem_hold_init(&e->hold, SYM / 2, SYM * ((int64_t) e->nsym - 2));
    return e;
}

static void engine_free(engine *e) {
    if (!e)
        return;
    opennmsmodem_free(e->map);
    opennmsmodem_free(e->bins);
    opennmsmodem_free(e->phasors);
    opennmsmodem_fm_phasors_release(e->ph);
    opennmsmodem_free(e->markers);
    opennmsmodem_free(e->data);
    opennmsmodem_free(e);
}

static void engine_start_at(engine *e, int64_t j) {
    int64_t s = e->has_search ? e->search_next : j;
    e->search_next = OPENNMSMODEM_MAX(s, j);
    e->has_search = true;
}

typedef struct {
    double marker_chi, data_chi;
} terms_t;

// Computes the marker and data terms at position j. The data term only matters for positions whose marker term reaches
// marker_min, so it is left at zero for the others and the caller treats those positions as non-candidates.
static terms_t engine_terms(const engine *e, const stft *st, int64_t j, double marker_min) {
    cpxf a = 0.0f;
    for (size_t i = 0; i < e->nmarkers; i++) {
        const cell *m = &e->markers[i];
        const cpxf *row = opennmsmodem_track_at(&st->diff, j + SYM * (int64_t) m->row);
        a += mulf(row[m->slot], m->ref);
    }
    float an = crealf(a) * crealf(a) + cimagf(a) * cimagf(a);
    terms_t t;
    t.marker_chi = (double) an / (double) e->nmarkers;
    t.data_chi = 0.0;
    if (!(t.marker_chi >= marker_min) || e->ndata == 0)
        return t;
    cpxf b = 0.0f;
    for (size_t i = 0; i < e->ndata; i++) {
        const cell *d = &e->data[i];
        const cpxf *row = opennmsmodem_track_at(&st->diff, j + SYM * (int64_t) d->row);
        b += mulf(opennmsmodem_powif(row[d->slot], 4), d->ref);
    }
    float bn = crealf(b) * crealf(b) + cimagf(b) * cimagf(b);
    t.data_chi = (double) bn / (double) e->ndata;
    return t;
}

typedef struct {
    const engine *e;
    const stft *st;
    int64_t lo;
    double marker_min;
    terms_t *out;
} terms_job;

static void terms_worker(void *ctx, size_t i) {
    terms_job *j = ctx;
    j->out[i] = engine_terms(j->e, j->st, j->lo + (int64_t) i, j->marker_min);
}

static void engine_step(engine *e, const stft *st, fmdets *out) {
    int64_t need = SYM * ((int64_t) e->nsym - 1);
    int64_t hi = opennmsmodem_track_end(&st->diff) - 1 - need - 2 * REFINE;
    int64_t lo = OPENNMSMODEM_MAX(e->has_search ? e->search_next : st->diff.base, st->diff.base);
    if (hi < lo)
        return;
    double marker_min = fmax(MK_FRAC * (double) e->nmarkers, 6.0);
    size_t n = (size_t) (hi - lo + 1);
    terms_t *terms = opennmsmodem_malloc(n * sizeof *terms);
    if (hi - lo >= CATCH_UP) {
        terms_job job = {e, st, lo, marker_min, terms};
        opennmsmodem_par_for(n, terms_worker, &job);
    } else {
        for (size_t i = 0; i < n; i++)
            terms[i] = engine_terms(e, st, lo + (int64_t) i, marker_min);
    }
    opennmsmodem_hold_x none = {0, 0, 0, 0.0};
    for (size_t i = 0; i < n; i++) {
        int64_t j = lo + (int64_t) i;
        double chi = terms[i].marker_chi + terms[i].data_chi;
        bool cand = terms[i].marker_chi >= marker_min && chi >= OPENNMSMODEM_CHI_MIN;
        opennmsmodem_hold_out o;
        if (opennmsmodem_hold_offer(&e->hold, j, cand, chi, none, &o)) {
            fmdet d = {e->record, o.pos * HOP, o.metric};
            opennmsmodem_vec_push(out, d);
        }
    }
    opennmsmodem_free(terms);
    e->has_search = true;
    e->search_next = hi + 1;
}

static cpx *engine_cells(const engine *e, const opennmsmodem_track *buf, int64_t t, size_t rows) {
    size_t len = rows * (size_t) SYMLEN;
    cpx *seg = opennmsmodem_malloc((len ? len : 1) * sizeof *seg);
    opennmsmodem_track_fill(buf, t, t + (int64_t) len, seg);
    size_t ncell = rows * e->nc;
    cpx *c = opennmsmodem_malloc((ncell > 0 ? ncell : 1) * sizeof *c);
    cpx w[NF];
    for (size_t r = 0; r < rows; r++) {
        memcpy(w, seg + r * (size_t) SYMLEN, sizeof w);
        opennmsmodem_fft_run(e->fft, w);
        for (size_t k = 0; k < e->nc; k++)
            c[r * e->nc + k] = w[e->bins[k]] * e->phasors[r * e->nc + k];
    }
    opennmsmodem_free(seg);
    return c;
}

static double engine_coherence(const engine *e, const cpx *c, cpx *s_out) {
    cpx s = 0.0;
    for (size_t i = 0; i < e->nmarkers; i++) {
        const cell *m = &e->markers[i];
        s += opennmsmodem_unit(conj(c[(m->row - 1) * e->nc + m->carrier]) * c[m->row * e->nc + m->carrier]);
    }
    *s_out = s;
    return opennmsmodem_norm(s) / (double) e->nmarkers;
}

static bool engine_early_coherence(const engine *e, const opennmsmodem_track *buf, int64_t t0, size_t rows, double *out) {
    rows = OPENNMSMODEM_MIN(rows, e->nsym);
    if (t0 + (int64_t) rows * SYMLEN + REFINE > opennmsmodem_track_end(buf) || t0 - REFINE < buf->base)
        return false;
    bool have = false;
    double best = 0.0;
    for (int64_t t = t0 - REFINE; t <= t0 + REFINE; t++) {
        cpx *c = engine_cells(e, buf, t, rows);
        cpx s = 0.0;
        size_t cnt = 0;
        for (size_t r = 1; r < rows; r++)
            for (size_t k = 0; k < e->nc; k++) {
                if (e->qam && !e->map[k * e->nsym + r])
                    continue;
                cpx d = conj(c[(r - 1) * e->nc + k]) * c[r * e->nc + k];
                s += opennmsmodem_unit(e->qam ? d : opennmsmodem_powi(d, 4));
                cnt++;
            }
        opennmsmodem_free(c);
        double v = opennmsmodem_norm(s) / (double) (cnt ? cnt : 1);
        if (!have || v >= best) {
            best = v;
            have = true;
        }
    }
    *out = best;
    return true;
}

#if OPENNMSMODEM_HAVE_GUI
#define CST_PARAM , opennmsmodem_cst *cs
#define CST_ARG(x) , x
#else
#define CST_PARAM
#define CST_ARG(x)
#endif

static double dpsk_llr(const engine *e, const cpx *c, cpx s, opennmsmodem_f64v *llr CST_PARAM) {
    size_t nc = e->nc;
    cpx rot = opennmsmodem_unit(conj(s));
    cpx *d = opennmsmodem_eq_diff(c, e->nsym, nc, rot);
    size_t *mi = opennmsmodem_malloc((e->nmarkers ? e->nmarkers : 1) * sizeof *mi), *mj = opennmsmodem_malloc((e->nmarkers ? e->nmarkers : 1) * sizeof *mj);
    for (size_t i = 0; i < e->nmarkers; i++) {
        mi[i] = e->markers[i].row - 1;
        mj[i] = e->markers[i].carrier;
    }
    double nvar = opennmsmodem_dpsk_nvar(d, (e->nsym - 1) * nc, nc, 1e-30, mi, mj, e->nmarkers);
    opennmsmodem_free(mi);
    opennmsmodem_free(mj);
    size_t clen;
    const cpx *cst = opennmsmodem_fm_constellation(2, &clen);
    cpx *obs = opennmsmodem_malloc(e->nsym * sizeof *obs);
#if OPENNMSMODEM_HAVE_GUI
    cpx *all = opennmsmodem_malloc((nc * e->nsym + 1) * sizeof *all);
    size_t nall = 0;
#endif
    for (size_t b = 0; b < nc; b++) {
        size_t no = 0;
        for (size_t r = 1; r < e->nsym; r++)
            if (!e->map[b * e->nsym + r])
                obs[no++] = d[(r - 1) * nc + b];
#if OPENNMSMODEM_HAVE_GUI
        for (size_t q = 0; q < no; q++)
            all[nall++] = obs[q];
#endif
        opennmsmodem_soft_bits(obs, no, cst, clen, nvar, llr);
    }
#if OPENNMSMODEM_HAVE_GUI
    opennmsmodem_cst_fill(cs, all, nall, 2);
    opennmsmodem_free(all);
#endif
    opennmsmodem_free(obs);
    opennmsmodem_free(d);
    return 2.0 / nvar;
}

static double qam_llr(const engine *e, const cpx *c0, opennmsmodem_f64v *llr CST_PARAM) {
    size_t nc = e->nc, nsy = e->nsym;
#define KNOWN(b, r) (opennmsmodem_fm_qam_pilot(e->bins[b], (r) + 2) || e->map[(b) * nsy + (r)])
    cpx v = 0.0;
    for (size_t b = 0; b < nc; b++)
        for (size_t r = 0; r + PP < nsy; r++)
            if (opennmsmodem_fm_qam_pilot(e->bins[b], r + 2))
                v += conj(c0[r * nc + b]) * c0[(r + PP) * nc + b];
    double thd = carg(v) / (double) PP;
    cpx *c = opennmsmodem_memdup(c0, nsy * nc * sizeof *c);
    opennmsmodem_eq_derotate(c, nsy, nc, thd);
    size_t clen;
    const cpx *cst = opennmsmodem_fm_constellation(e->l.layout.bps, &clen);
    double es = 0.0;
    for (size_t i = 0; i < clen; i++)
        es += opennmsmodem_norm2(cst[i]);
    es /= (double) clen;
    opennmsmodem_eq eq = {{0}, {0}};
    size_t *ks = opennmsmodem_malloc(nsy * sizeof *ks);
    cpx *hs = opennmsmodem_malloc(nsy * sizeof *hs);
    for (size_t b = 0; b < nc; b++) {
        size_t nk = 0;
        for (size_t r = 0; r < nsy; r++)
            if (KNOWN(b, r)) {
                ks[nk] = r;
                hs[nk++] = c[r * nc + b];
            }
        for (size_t r = 0; r < nsy; r++)
            if (!KNOWN(b, r))
                opennmsmodem_eq_push(&eq, c[r * nc + b], (double) r, ks, hs, nk);
    }
#undef KNOWN
    opennmsmodem_free(ks);
    opennmsmodem_free(hs);
    double nvar = opennmsmodem_eq_llrs(&eq, cst, clen, 1e-4, llr);
#if OPENNMSMODEM_HAVE_GUI
    opennmsmodem_cst_fill(cs, eq.zs.v, eq.zs.n, e->l.layout.bps);
#endif
    opennmsmodem_eq_free(&eq);
    opennmsmodem_free(c);
    return es / nvar;
}

static bool engine_decode(const engine *e, const opennmsmodem_track *buf, opennmsmodem_turbo_kind kind, int64_t t0, size_t index, opennmsmodem_rxframe *out) {
    if (t0 + e->span + REFINE > opennmsmodem_track_end(buf) || t0 - REFINE < buf->base)
        return false;
    cpx *cand[2 * REFINE + 1];
    double vals[2 * REFINE + 1];
    cpx ss[2 * REFINE + 1];
    for (int i = 0; i <= 2 * REFINE; i++) {
        cand[i] = engine_cells(e, buf, t0 - REFINE + i, e->nsym);
        vals[i] = engine_coherence(e, cand[i], &ss[i]);
    }
    size_t i = opennmsmodem_peak_mid(vals, 2 * REFINE + 1, opennmsmodem_argmax(vals, 2 * REFINE + 1), 0.02);
    int64_t t = t0 - REFINE + (int64_t) i;
    opennmsmodem_f64v llr = {0};
#if OPENNMSMODEM_HAVE_GUI
    opennmsmodem_cst cs = {0};
#endif
    double esn0 = e->qam ? qam_llr(e, cand[i], &llr CST_ARG(&cs)) : dpsk_llr(e, cand[i], ss[i], &llr CST_ARG(&cs));
    for (int k = 0; k <= 2 * REFINE; k++)
        opennmsmodem_free(cand[k]);
    const opennmsmodem_fm_level *l = &e->l;
    opennmsmodem_frame_out fo = opennmsmodem_decode_frame(kind, e->tab, l->layout.k, opennmsmodem_fml_n(l), opennmsmodem_puncture_period(l->rate),
                                                          opennmsmodem_fm_whitening(), true, llr.v, llr.n);
    opennmsmodem_vec_free(&llr);
    double esn0_db = 10.0 * log10(fmax(esn0, 1e-6));
    memset(out, 0, sizeof *out);
    out->record = e->record;
    out->index = index;
    out->t = t;
    out->t_end = t - CP_MID + e->span;
    out->ok = fo.ok;
    out->bytes = fo.bytes;
    out->nbytes = fo.n;
    out->iterations = fo.iterations;
    out->esn0_db = esn0_db;
    out->snr_db = esn0_db + 10.0 * log10((double) e->nc * OPENNMSMODEM_FM_FS6 / (double) NF / SN_BW_HZ);
    out->coherence = vals[i];
#if OPENNMSMODEM_HAVE_GUI
    out->cst = cs;
#endif
    return true;
}

// Receiver.

// Seconds of 6 kHz baseband kept by a receiver (a track holds up to twice this before it is trimmed). A build for a small device
// may define OPENNMSMODEM_FM_BUF_SECONDS lower, down to the longest frame plus the search margin.
#ifndef OPENNMSMODEM_FM_BUF_SECONDS
#define OPENNMSMODEM_FM_BUF_SECONDS 12.0
#endif
#define BUF_SECONDS OPENNMSMODEM_FM_BUF_SECONDS
#define GRACE (2 * SYMLEN)
#define CONTINUE_AT (2 * SYMLEN)
#define NOISE_BLOCK 60
#define PROBE_ROWS 6

struct opennmsmodem_fmrx {
    opennmsmodem_fmbw bw;
    uint32_t key;
    frontend fe;
    opennmsmodem_track buf;
    stft st;
    engine *engines[OPENNMSMODEM_FM_RECORDS];
    opennmsmodem_assembly asm_;
    opennmsmodem_muted muted;
    ctrldet *ctrl[2];
    opennmsmodem_turbo_kind kind;
    bool has_probed;
    int64_t probed;
    opennmsmodem_fmrx_stats stats;
    opennmsmodem_cpxv y;
    fmdets dets;
};

static engine *make_engine(opennmsmodem_fmrx *rx, int record) {
    engine *e = engine_new(rx->bw, record, rx->key, &rx->st);
    int64_t span_hops = e->span / HOP;
    engine_start_at(e, OPENNMSMODEM_MAX(rx->st.diff.base, opennmsmodem_track_end(&rx->st.diff) - span_hops - (int64_t) OPENNMSMODEM_FM_FS6 / HOP));
    return e;
}

static int64_t rec_span(const opennmsmodem_fmrx *rx, int record) {
    opennmsmodem_fm_level l = opennmsmodem_fm_level_get(rx->bw, record);
    return (int64_t) opennmsmodem_fml_nsym(&l) * SYMLEN;
}

double opennmsmodem_fmrx_noise_floor(const opennmsmodem_fmrx *rx) {
    opennmsmodem_f64v p = {0};
    double v = 0.0;
    if (opennmsmodem_muted_quiet_blocks(&rx->muted, &rx->buf, OPENNMSMODEM_FM_FS6, NOISE_BLOCK, &p) && p.n > 0)
        v = p.v[p.n / 100];
    opennmsmodem_vec_free(&p);
    return v;
}

static bool continues_at(const opennmsmodem_fmrx *rx, int64_t end) {
    return opennmsmodem_continues(&rx->buf, end + CP, end + CONTINUE_AT, end - 2 * SYMLEN, end - CP, opennmsmodem_fmrx_noise_floor(rx));
}

static const opennmsmodem_track *op_track(void *p) {
    return &((opennmsmodem_fmrx *) p)->buf;
}

static bool op_has(void *p, int record) {
    return ((opennmsmodem_fmrx *) p)->engines[record] != NULL;
}

static int64_t op_span(void *p, int record) {
    return rec_span(p, record);
}

static bool op_decode(void *p, int record, int64_t t, size_t index, int hk, int64_t hd, double hf, opennmsmodem_rxframe *out) {
    (void) hk;
    (void) hd;
    (void) hf;
    opennmsmodem_fmrx *rx = p;
    engine *e = rx->engines[record];
    if (!e || !engine_decode(e, &rx->buf, rx->kind, t, index, out))
        return false;
    rx->stats.decode.decodes++;
    if (out->ok)
        rx->stats.decode.crc_ok++;
    return true;
}

static bool op_pairs(void *p, const opennmsmodem_pending *cur, int record) {
    (void) p;
    (void) cur;
    return record != OPENNMSMODEM_FMR_BROADCAST;
}

static int64_t op_frame1_end(void *p, const opennmsmodem_pending *cur) {
    return cur->t + rec_span(p, cur->record);
}

static bool op_lost(void *p, int record, int64_t back, int64_t t, int64_t span, opennmsmodem_rxframe *out) {
    (void) t;
    opennmsmodem_fmrx *rx = p;
    if (!rx->asm_.has_tx_end48)
        return false;
    int64_t te = rx->asm_.tx_end48 / OPENNMSMODEM_FM_DEC;
    if (!(back - CP_MID >= te))
        return false;
    memset(out, 0, sizeof *out);
    out->record = record;
    out->t = back;
    out->t_end = back - CP_MID + span;
    out->missing = true;
    return true;
}

static bool op_keep(void *p, const opennmsmodem_rxframe *r) {
    opennmsmodem_fmrx *rx = p;
    bool k = r->ok || r->coherence >= MIN_COHERENCE;
    if (!k)
        rx->stats.discarded++;
    return k;
}

static void op_wait(void *p, int record, const opennmsmodem_rxframe *r, int hk, int64_t hd, double hf, opennmsmodem_pending *cur) {
    (void) p;
    (void) record;
    (void) r;
    (void) hk;
    (void) hd;
    (void) hf;
    (void) cur;
}

static size_t op_expected(void *p, const opennmsmodem_pending *cur) {
    (void) cur;
    size_t n = ((opennmsmodem_fmrx *) p)->asm_.nframes;
    return n > 1 ? n : 1;
}

static void op_finished(void *p, const opennmsmodem_rxframe *f, size_t nf) {
    (void) f;
    (void) nf;
    ((opennmsmodem_fmrx *) p)->stats.tx++;
}

static const opennmsmodem_asm_ops OPS = {
    .pair_tol = SYMLEN / 2,
    .emit_bad = false,
    .close_on_miss = true,
    .lost_needs_ok = true,
    .track = op_track,
    .has = op_has,
    .span = op_span,
    .decode = op_decode,
    .pairs = op_pairs,
    .frame1_end = op_frame1_end,
    .lost = op_lost,
    .wait = op_wait,
    .expected_frames = op_expected,
    .finished = op_finished,
    .holds = NULL,
    .keep = op_keep,
    .settled = NULL,
};

opennmsmodem_fmrx *opennmsmodem_fmrx_new(opennmsmodem_fmbw bw, uint32_t key, const int *records, size_t nrec, size_t nframes) {
    opennmsmodem_fmrx *rx = opennmsmodem_calloc(1, sizeof *rx);
    rx->bw = bw;
    rx->key = key;
    fe_init(&rx->fe);
    opennmsmodem_track_init(&rx->buf, sizeof(cpx), (size_t) (BUF_SECONDS * OPENNMSMODEM_FM_FS6));
    stft_init(&rx->st, OPENNMSMODEM_FM_MAX_SPF + 1, bw);
    opennmsmodem_assembly_init(&rx->asm_, nframes);
    rx->kind = opennmsmodem_turbo_default();
    opennmsmodem_fmrx_expect(rx, records, nrec, true, nframes);
    return rx;
}

void opennmsmodem_fmrx_free(opennmsmodem_fmrx *rx) {
    if (!rx)
        return;
    opennmsmodem_track_free(&rx->fe.x);
    opennmsmodem_track_free(&rx->buf);
    stft_free(&rx->st);
    for (int r = 0; r < OPENNMSMODEM_FM_RECORDS; r++)
        engine_free(rx->engines[r]);
    opennmsmodem_assembly_free(&rx->asm_);
    opennmsmodem_muted_free(&rx->muted);
    ctrl_free(rx->ctrl[0]);
    ctrl_free(rx->ctrl[1]);
    opennmsmodem_vec_free(&rx->y);
    opennmsmodem_vec_free(&rx->dets);
    opennmsmodem_free(rx);
}

void opennmsmodem_fmrx_expect(opennmsmodem_fmrx *rx, const int *records, size_t nrec, bool set_nframes, size_t nframes) {
    bool want[OPENNMSMODEM_FM_RECORDS] = {false};
    for (size_t i = 0; i < nrec; i++)
        if (records[i] >= 0 && records[i] < OPENNMSMODEM_FM_RECORDS)
            want[records[i]] = true;
    for (size_t i = 0; i < nrec; i++) {
        int r = records[i];
        if (r >= 0 && r < OPENNMSMODEM_FM_RECORDS && !rx->engines[r])
            rx->engines[r] = make_engine(rx, r);
    }
    for (int r = 0; r < OPENNMSMODEM_FM_RECORDS; r++)
        if (!want[r] && rx->engines[r]) {
            engine_free(rx->engines[r]);
            rx->engines[r] = NULL;
        }
    if (set_nframes)
        rx->asm_.nframes = nframes;
}

size_t opennmsmodem_fmrx_expected(const opennmsmodem_fmrx *rx, int *out, size_t max) {
    size_t n = 0;
    for (int r = 0; r < OPENNMSMODEM_FM_RECORDS; r++)
        if (rx->engines[r]) {
            if (n < max)
                out[n] = r;
            n++;
        }
    return n;
}

void opennmsmodem_fmrx_set_key(opennmsmodem_fmrx *rx, uint32_t key) {
    if (key == rx->key)
        return;
    rx->key = key;
    for (int r = 0; r < OPENNMSMODEM_FM_RECORDS; r++)
        if (rx->engines[r] && opennmsmodem_fmr_keyed(r)) {
            engine *e = make_engine(rx, r);
            engine_free(rx->engines[r]);
            rx->engines[r] = e;
        }
}

void opennmsmodem_fmrx_set_bandwidth(opennmsmodem_fmrx *rx, opennmsmodem_fmbw bw) {
    if (bw == rx->bw)
        return;
    rx->bw = bw;
    int recs[OPENNMSMODEM_FM_RECORDS];
    size_t n = opennmsmodem_fmrx_expected(rx, recs, OPENNMSMODEM_FM_RECORDS);
    for (int r = 0; r < OPENNMSMODEM_FM_RECORDS; r++) {
        engine_free(rx->engines[r]);
        rx->engines[r] = NULL;
    }
    opennmsmodem_fmrx_expect(rx, recs, n, false, 0);
}

void opennmsmodem_fmrx_set_ctrl(opennmsmodem_fmrx *rx, opennmsmodem_side side, const opennmsmodem_fc_codebook *cb, const uint32_t *codes, size_t ncodes) {
    int64_t start = OPENNMSMODEM_MAX(rx->buf.base, opennmsmodem_track_end(&rx->buf) - 40 * 128);
    ctrldet **slot = &rx->ctrl[side];
    if (!cb) {
        ctrl_free(*slot);
        *slot = NULL;
    } else if (*slot) {
        if (memcmp(&(*slot)->cb, cb, sizeof *cb) != 0)
            (*slot)->cb = *cb;
        ctrl_set_enabled(*slot, codes, ncodes);
    } else {
        *slot = ctrl_new(cb, codes, ncodes);
        ctrl_start_at(*slot, start);
    }
}

void opennmsmodem_fmrx_mute(opennmsmodem_fmrx *rx, int64_t a48, int64_t b48) {
    opennmsmodem_muted_mute(&rx->muted, &rx->buf, OPENNMSMODEM_FM_FS6, a48 / OPENNMSMODEM_FM_DEC, b48 / OPENNMSMODEM_FM_DEC);
}

void opennmsmodem_fmrx_mark_tx_end(opennmsmodem_fmrx *rx, int64_t n48) {
    rx->asm_.has_tx_end48 = true;
    rx->asm_.tx_end48 = n48;
}

static void put_back(opennmsmodem_fmrx *rx, const opennmsmodem_pending *cur) {
    rx->asm_.cur = *cur;
    rx->asm_.has_cur = true;
}

static void pending(opennmsmodem_fmrx *rx, opennmsmodem_rxevents *ev) {
    if (!rx->asm_.has_cur)
        return;
    opennmsmodem_pending cur = rx->asm_.cur;
    rx->asm_.has_cur = false;
    if (!rx->engines[cur.record]) {
        opennmsmodem_asm_finish(&rx->asm_, &OPS, rx, &cur, ev);
        return;
    }
    int64_t span = rec_span(rx, cur.record);
    int64_t end1 = cur.t - CP_MID + span;
    int64_t end = opennmsmodem_track_end(&rx->buf);
    if (!cur.two) {
        if (end < end1 + CONTINUE_AT) {
            put_back(rx, &cur);
            return;
        }
        if (!(cur.f[0].ok && cur.record != OPENNMSMODEM_FMR_BROADCAST && continues_at(rx, end1))) {
            opennmsmodem_asm_finish(&rx->asm_, &OPS, rx, &cur, ev);
            return;
        }
        rx->stats.unexpected_frame2++;
        cur.two = true;
    }
    int64_t t2 = cur.t + span;
    int record = cur.record;
    bool guessed = rx->asm_.nframes != 2;
    if (guessed && !(rx->has_probed && rx->probed == t2)) {
        double c;
        if (!engine_early_coherence(rx->engines[record], &rx->buf, t2, PROBE_ROWS, &c)) {
            put_back(rx, &cur);
            return;
        }
        if (c < MIN_COHERENCE) {
            opennmsmodem_asm_finish(&rx->asm_, &OPS, rx, &cur, ev);
            return;
        }
        rx->has_probed = true;
        rx->probed = t2;
    }
    put_back(rx, &cur);
    if (end < t2 + span + GRACE)
        return;
    opennmsmodem_rxframe r;
    bool got = op_decode(rx, record, t2, 1, 0, 0, 0.0, &r);
    if (got && (!guessed || r.ok || r.coherence >= MIN_COHERENCE)) {
        opennmsmodem_asm_close(&rx->asm_, &OPS, rx, &r, false, ev);
        return;
    }
    if (got)
        opennmsmodem_rxframe_free(&r);
    opennmsmodem_asm_finalize(&rx->asm_, &OPS, rx, ev);
}

void opennmsmodem_fmrx_feed(opennmsmodem_fmrx *rx, const double *x, size_t n, opennmsmodem_rxevents *ev) {
    int64_t m0 = fe_process(&rx->fe, x, n, &rx->y);
    if (rx->y.n > 0)
        opennmsmodem_track_append(&rx->buf, m0, rx->y.v, rx->y.n);
    for (int s = 0; s < 2; s++)
        if (rx->ctrl[s])
            ctrl_step(rx->ctrl[s], &rx->buf, (opennmsmodem_side) s, ev);
    stft_update(&rx->st, &rx->buf);
    rx->dets.n = 0;
    for (int r = 0; r < OPENNMSMODEM_FM_RECORDS; r++)
        if (rx->engines[r])
            engine_step(rx->engines[r], &rx->st, &rx->dets);
    // Stable insertion sort by start, then by metric descending.
    for (size_t i = 1; i < rx->dets.n; i++) {
        fmdet v = rx->dets.v[i];
        size_t j = i;
        while (j > 0) {
            const fmdet *p = &rx->dets.v[j - 1];
            bool after = p->t > v.t || (p->t == v.t && p->metric < v.metric);
            if (!after)
                break;
            rx->dets.v[j] = *p;
            j--;
        }
        rx->dets.v[j] = v;
    }
    for (size_t i = 0; i < rx->dets.n; i++)
        opennmsmodem_asm_on_det(&rx->asm_, &OPS, rx, rx->dets.v[i].record, rx->dets.v[i].t, 0, 0, 0.0, ev);
    pending(rx, ev);
}
