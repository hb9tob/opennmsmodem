/// @file hf_tx.c
/// @brief VARA HF data transmitter: frame encoding and the FSK, PSK and OFDM modulators.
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

#include "hf_tx.h"
#include "hf_constellation.h"
#include "symbol_bits.h"
#include "dsp.h"
#include "fec.h"
#include "hf_ctrl.h"
#include "ofdm.h"
#include "hf_dat.h"

#include <pthread.h>

#define PSK_SCALE 178.0

const uint32_t OPENNMSMODEM_FSK_GRAY[16] = {0, 1, 3, 2, 7, 6, 4, 5, 15, 14, 12, 13, 8, 9, 11, 10};

// Pilot phasors, built on first use.
static pthread_mutex_t phasor_lock = PTHREAD_MUTEX_INITIALIZER;
static cpx *psk_ph, *ofdm_ph;

static cpx *to_phasors(uint8_t *p, size_t n) {
    cpx *ph = opennmsmodem_malloc(n * sizeof *ph);
    for (size_t i = 0; i < n; i++)
        ph[i] = opennmsmodem_polar(1.0, 2.0 * M_PI * (double) p[i] / 128.0);
    opennmsmodem_free(p);
    return ph;
}

static void build_phasors(void) {
    pthread_mutex_lock(&phasor_lock);
    if (!psk_ph) {
        ofdm_ph = to_phasors(opennmsmodem_ofdm_phasor_index(), OPENNMSMODEM_OFDM_BINS * OPENNMSMODEM_OFDM_SYMBOLS);
        psk_ph = to_phasors(opennmsmodem_psk_phasor_index(), OPENNMSMODEM_PSK_CARRIERS * OPENNMSMODEM_PSK_SYMBOLS);
    }
    pthread_mutex_unlock(&phasor_lock);
}

void opennmsmodem_hf_phasors_cache_free(void) {
    pthread_mutex_lock(&phasor_lock);
    opennmsmodem_free(psk_ph);
    opennmsmodem_free(ofdm_ph);
    psk_ph = NULL;
    ofdm_ph = NULL;
    pthread_mutex_unlock(&phasor_lock);
}

const cpx *opennmsmodem_hf_psk_phasors(void) {
    build_phasors();
    return psk_ph;
}

const cpx *opennmsmodem_hf_ofdm_phasors(void) {
    build_phasors();
    return ofdm_ph;
}

void opennmsmodem_hf_warm(opennmsmodem_bw bw) {
    opennmsmodem_hf_tables(bw);
    opennmsmodem_hf_whitening();
    opennmsmodem_hf_psk_phasors();
}

void opennmsmodem_hf_modulator_init(opennmsmodem_hf_modulator *m, opennmsmodem_bw bw) {
    m->bw = bw;
    m->tables = opennmsmodem_hf_tables(bw);
}

uint8_t *opennmsmodem_hf_encode(const opennmsmodem_hf_modulator *m, int record, const uint8_t *frame, size_t n) {
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(m->bw, record);
    const opennmsmodem_rtab *t = &m->tables[record - 1];
    uint8_t *info = opennmsmodem_frame_bits(frame, n, l->k);
    opennmsmodem_whiten(info, l->k, opennmsmodem_hf_whitening());
    uint8_t *coded = opennmsmodem_turbo_encode(info, l->k, t->turbo, opennmsmodem_hfl_puncture_period(l), opennmsmodem_hfl_n(l));
    uint8_t *tx = opennmsmodem_interleave(coded, t->chan, opennmsmodem_hfl_n(l));
    opennmsmodem_free(coded);
    opennmsmodem_free(info);
    return tx;
}

#if OPENNMSMODEM_HAVE_GUI
void opennmsmodem_hf_tx_symbols(const opennmsmodem_hf_modulator *m, int record, const uint8_t *frame, size_t n, opennmsmodem_cst *out) {
    memset(out, 0, sizeof *out);
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(m->bw, record);
    if (l->wf == OPENNMSMODEM_WF_FSK || l->bps == 0)
        return;
    uint8_t *tx = opennmsmodem_hf_encode(m, record, frame, n);
    size_t clen;
    const cpx *cst = opennmsmodem_hf_constellation(l->bps, &clen);
    size_t nbits = opennmsmodem_hfl_n(l);
    size_t nsym = nbits / l->bps;
    cpx *z = opennmsmodem_malloc((nsym ? nsym : 1) * sizeof *z);
    size_t ptr = 0;
    for (size_t i = 0; i < nsym; i++)
        z[i] = cst[opennmsmodem_take_bits(tx, nbits, &ptr, l->bps)];
    opennmsmodem_cst_fill(out, z, nsym, l->bps);
    opennmsmodem_free(z);
    opennmsmodem_free(tx);
}
#endif // OPENNMSMODEM_HAVE_GUI

double opennmsmodem_hf_modulator_gain(const opennmsmodem_hf_modulator *m, int record, double drive_db) {
    return opennmsmodem_hf_gain((double) opennmsmodem_hf_level_get(m->bw, record)->papr_db, drive_db);
}

uint32_t opennmsmodem_fsk_bin(const opennmsmodem_hf_level *l, uint16_t base, uint32_t t) {
    uint32_t nb = l->last - l->first + 1;
    return l->first + ((uint32_t) base + l->step * t - l->first) % nb;
}

static void fsk_modulate(const opennmsmodem_hf_level *l, const uint16_t *other, uint8_t **txs, size_t ntx, opennmsmodem_rand_fn rnd, void *ctx,
                         opennmsmodem_f64v *out) {
    size_t lead = opennmsmodem_hfl_lead_in(l);
    size_t n = l->spf - 1;
    opennmsmodem_u32v bins = {0};
    for (size_t k = 0; k < ntx; k++) {
        bins.n = 0;
        for (size_t i = 0; i < lead; i++)
            opennmsmodem_vec_push(&bins, opennmsmodem_fsk_bin(l, other[i + 1], rnd(ctx, 1u << l->bps)));
    }
    const uint16_t *hop = other;
    const uint16_t *pairs = other + n + OPENNMSMODEM_FSK_PILOTS;
    for (size_t k = 0; k < ntx; k++) {
        size_t ptr = 0;
        for (size_t i = 0; i < n; i++) {
            uint32_t t;
            if (pairs[2 * i] != 0)
                t = pairs[2 * i + 1];
            else
                t = OPENNMSMODEM_FSK_GRAY[opennmsmodem_take_bits(txs[k], opennmsmodem_hfl_n(l), &ptr, l->bps)];
            opennmsmodem_vec_push(&bins, opennmsmodem_fsk_bin(l, hop[i], t));
        }
        if (ptr != opennmsmodem_hfl_n(l)) {
            opennmsmodem_fatal("FSK frame used %zu of %u bits", ptr, opennmsmodem_hfl_n(l));
        }
    }
    size_t nsamp = 16 * (size_t) l->sps_fsk;
    size_t at = out->n;
    opennmsmodem_vec_reserve(out, at + bins.n * nsamp);
    for (size_t i = 0; i < bins.n; i++) {
        const double *s = opennmsmodem_sine(bins.v[i], nsamp);
        for (size_t j = 0; j < nsamp; j++)
            out->v[out->n++] = 2.0 * s[j];
    }
    size_t nf = nsamp / 32;
    if (out->n - at >= nf) {
        double *f = opennmsmodem_fall(nf);
        size_t tail = out->n - nf;
        for (size_t j = 0; j < nf; j++)
            out->v[tail + j] *= f[j];
        opennmsmodem_free(f);
    }
    opennmsmodem_vec_free(&bins);
}

static double f32r(double x) {
    return (double) (float) x;
}

double *opennmsmodem_psk_pulse_taps(const opennmsmodem_hf_level *l, size_t *n) {
    double *h;
    if (l->pulse == OPENNMSMODEM_PULSE_RC) {
        double t = (double) (OPENNMSMODEM_PSK_SPS / 2);
        *n = 33;
        h = opennmsmodem_malloc(33 * sizeof *h);
        for (int i = -16; i <= 16; i++) {
            double v, nn = (double) i;
            if (nn == 0.0)
                v = 1.0;
            else if (fabs(nn) == t / 2.0)
                v = 0.5 * sin(M_PI / 2.0);
            else {
                double x = nn / t;
                v = sin(M_PI * x) * cos(M_PI * x) / (x * M_PI * (1.0 - 4.0 * x * x));
            }
            h[i + 16] = f32r(v);
        }
    } else {
        double t = (double) OPENNMSMODEM_PSK_SPS;
        int half = (int) round(t * (double) l->span);
        *n = (size_t) (2 * half + 1);
        h = opennmsmodem_malloc(*n * sizeof *h);
        for (int i = -half; i <= half; i++) {
            double v, nn = (double) i;
            if (nn == 0.0)
                v = 4.0 / M_PI;
            else if (fabs(nn) == t / 4.0)
                v = 1.0 / sqrt(2.0) * ((1.0 + 2.0 / M_PI) * sin(M_PI / 4.0) + (1.0 - 2.0 / M_PI) * cos(M_PI / 4.0));
            else {
                double x = nn / t;
                double q = 4.0 * x;
                v = 4.0 * x * cos(M_PI * x * 2.0) / (M_PI * x * (1.0 - q * q));
            }
            h[i + half] = f32r(v);
        }
    }
    return h;
}

static void interp16_taps(double h[32]) {
    double f2 = 125.0 / 48000.0;
    for (int i = 0; i < 32; i++) {
        double m = (double) i - 16.0;
        double v = m == 0.0 ? 2.0 * f2 : sin(2.0 * M_PI * f2 * m) / (M_PI * m);
        double w = f32r(0.54 - 0.46 * cos(2.0 * M_PI * (double) i / 32.0));
        h[i] = f32r(v * w);
    }
}

size_t opennmsmodem_psk_stagger(size_t c, size_t nc) {
    static const size_t s3[3] = {0, 11, 21};
    if (nc == 3)
        return s3[c];
    return c % 2 == 1 ? 16 : 0;
}

typedef struct {
    const cpx *x;
    size_t nx;
    uint32_t fc;
    size_t delay;
    const double *hp;
    size_t nhp;
    const double *hi;
    opennmsmodem_f64v out;
} carrier_job;

static void carrier_audio(void *ctx, size_t idx) {
    carrier_job *j = &((carrier_job *) ctx)[idx];
    size_t len3 = j->nx * OPENNMSMODEM_PSK_SPS + j->delay;
    size_t ny = len3 + j->nhp - 1;
    size_t sc = (j->nx - 1) * OPENNMSMODEM_PSK_SPS + j->delay + 1 + j->nhp - 1;
    size_t alloc = OPENNMSMODEM_MAX(ny, sc);
    cpx *y3 = opennmsmodem_calloc(alloc, sizeof *y3);
    for (size_t i = 0; i < j->nx; i++) {
        cpx v = j->x[i];
        if (v == 0.0)
            continue;
        size_t base = j->delay + i * OPENNMSMODEM_PSK_SPS;
        for (size_t k = 0; k < j->nhp; k++)
            y3[base + k] += v * j->hp[k];
    }
    const size_t nhi = 32;
    size_t n = ny * 16 + nhi - 1;
    float step = (float) (2.0 * M_PI * (double) j->fc / 48000.0);
    const float tau = (float) (2.0 * M_PI);
    float phi = 0.0f;
    opennmsmodem_vec_resize(&j->out, n);
    for (size_t t = 0; t < n; t++) {
        phi += step;
        if (phi > tau)
            phi -= tau;
        size_t lo = (t + 1) > nhi ? opennmsmodem_div_ceil(t + 1 - nhi, 16) : 0;
        size_t hi = OPENNMSMODEM_MIN(t / 16, ny - 1);
        cpx v = 0.0;
        for (size_t i = lo; i <= hi; i++)
            if (y3[i] != 0.0)
                v += y3[i] * j->hi[t - 16 * i];
        j->out.v[t] = creal(v) * cos((double) phi) - cimag(v) * sin((double) phi);
    }
    opennmsmodem_free(y3);
}

static void psk_modulate(const opennmsmodem_hf_level *l, const uint16_t *other, const cpx *ph, uint8_t **txs, size_t ntx, opennmsmodem_rand_fn rnd, void *ctx,
                         opennmsmodem_f64v *out) {
    size_t mlen;
    const cpx *cst = opennmsmodem_hf_constellation(l->bps, &mlen);
    uint32_t m = (uint32_t) mlen;
    size_t nsym = opennmsmodem_hfl_data_symbols(l);
    size_t nc = l->ncar;
    bool *map = opennmsmodem_marker_map(other, nc, l->markers, l->spf - 1);
    size_t nhp;
    double *hp = opennmsmodem_psk_pulse_taps(l, &nhp);
    hp[nhp - 1] = 0.0;
    double hi[32];
    interp16_taps(hi);
    cpx *refs = opennmsmodem_malloc(ntx * nc * sizeof *refs);
    for (size_t k = 0; k < ntx; k++)
        for (size_t c = 0; c < nc; c++)
            refs[k * nc + c] = cst[rnd(ctx, m)];
    size_t nlead = opennmsmodem_hfl_lead_in(l);
    cpx *lead = opennmsmodem_malloc((nlead ? nlead : 1) * nc * sizeof *lead);
    for (size_t k = 0; k < nlead; k++)
        for (size_t c = 0; c < nc; c++)
            lead[k * nc + c] = cst[rnd(ctx, m)];
    size_t *ptrs = opennmsmodem_calloc(ntx, sizeof *ptrs);
    size_t nx = nlead + ntx * nsym + 1;
    carrier_job *jobs = opennmsmodem_calloc(nc, sizeof *jobs);
    cpx *xs = opennmsmodem_calloc(nc * nx, sizeof *xs);
    for (size_t c = 0; c < nc; c++) {
        cpx *x = xs + c * nx;
        size_t q = 0;
        const cpx *pc = ph + c * OPENNMSMODEM_PSK_SYMBOLS;
        for (size_t k = 0; k < nlead; k++)
            x[q++] = lead[k * nc + c] * conj(pc[k]) * PSK_SCALE;
        for (size_t t = 0; t < ntx; t++) {
            cpx d = refs[t * nc + c];
            x[q++] = d * conj(pc[0]) * PSK_SCALE;
            for (size_t s = 1; s < nsym; s++) {
                if (!(s >= 2 && map[c * (l->spf - 1) + (s - 2)]))
                    d = d * cst[opennmsmodem_take_bits(txs[t], opennmsmodem_hfl_n(l), &ptrs[t], l->bps)];
                x[q++] = d * conj(pc[s]) * PSK_SCALE;
            }
        }
        x[q++] = 0.0;
        jobs[c].x = x;
        jobs[c].nx = q;
        jobs[c].fc = l->carriers[c];
        jobs[c].delay = opennmsmodem_psk_stagger(c, nc);
        jobs[c].hp = hp;
        jobs[c].nhp = nhp;
        jobs[c].hi = hi;
    }
    for (size_t t = 0; t < ntx; t++)
        if (ptrs[t] != opennmsmodem_hfl_n(l)) {
            opennmsmodem_fatal("PSK frame used %zu of %u bits", ptrs[t], opennmsmodem_hfl_n(l));
        }
    opennmsmodem_par_for(nc, carrier_audio, jobs);
    size_t total = 0;
    for (size_t c = 0; c < nc; c++)
        total = OPENNMSMODEM_MAX(total, jobs[c].out.n);
    size_t at = out->n;
    opennmsmodem_vec_resize(out, at + total);
    for (size_t c = 0; c < nc; c++) {
        for (size_t i = 0; i < jobs[c].out.n; i++)
            out->v[at + i] += jobs[c].out.v[i];
        opennmsmodem_vec_free(&jobs[c].out);
    }
    opennmsmodem_free(xs);
    opennmsmodem_free(jobs);
    opennmsmodem_free(ptrs);
    opennmsmodem_free(lead);
    opennmsmodem_free(refs);
    opennmsmodem_free(hp);
    opennmsmodem_free(map);
}

static bool hf_qam_pilot(size_t bin, size_t s) {
    return bin % 2 == 0 ? s % OPENNMSMODEM_HF_PILOT_PERIOD == 2 : s % OPENNMSMODEM_HF_PILOT_PERIOD == 3;
}

typedef struct {
    cpx *rows;
    size_t nc;
    const cpx *ph;
} ofdm_put_ctx;

static void ofdm_put(void *ctx, size_t bi, size_t b, size_t r, cpx cell) {
    ofdm_put_ctx *p = ctx;
    p->rows[r * p->nc + bi] = cell * conj(p->ph[b * OPENNMSMODEM_OFDM_SYMBOLS + r]);
}

static void ofdm_modulate(const opennmsmodem_hf_level *l, const uint16_t *other, const cpx *ph, uint8_t **txs, size_t ntx, opennmsmodem_rand_fn rnd, void *ctx,
                          opennmsmodem_f64v *out) {
    size_t first = l->first, nc = l->nc_ofdm;
    size_t clen;
    const cpx *cst = opennmsmodem_hf_constellation(l->bps, &clen);
    size_t lead = opennmsmodem_hfl_lead_in(l);
    size_t nsets = ntx > 1 ? 3 : 1;
    size_t pick = nsets / 2;
    size_t nrows = lead + ntx * (l->spf - 1);
    cpx *rows = opennmsmodem_calloc(nrows * nc, sizeof *rows);
    for (size_t set = 0; set < nsets; set++) {
        for (size_t bi = 0; bi < nc; bi++) {
            for (size_t r = 0; r < lead; r++) {
                cpx v = cst[rnd(ctx, (uint32_t) clen)];
                if (set == pick)
                    rows[r * nc + bi] = v;
            }
        }
    }
    bool *map = opennmsmodem_marker_map(other, nc, l->markers, l->spf - 1);
    size_t *bins = opennmsmodem_malloc(nc * sizeof *bins);
    for (size_t bi = 0; bi < nc; bi++)
        bins[bi] = first + bi;
    opennmsmodem_ofdm_layout lay = {l->spf, l->bps, opennmsmodem_hfl_n(l), opennmsmodem_hfl_is_qam(l), cst, map};
    for (size_t t = 0; t < ntx; t++) {
        ofdm_put_ctx pc = {rows + (lead + t * (l->spf - 1)) * nc, nc, ph};
        opennmsmodem_ofdm_cells(&lay, bins, nc, hf_qam_pilot, txs[t], ofdm_put, &pc);
    }
    opennmsmodem_ofdm_synth(first, rows, nrows, nc, 1.0, out);
    opennmsmodem_free(bins);
    opennmsmodem_free(map);
    opennmsmodem_free(rows);
}

void opennmsmodem_hf_transmission(const opennmsmodem_hf_modulator *m, int record, const uint8_t *const *frames, const size_t *lens, size_t nframes,
                                  opennmsmodem_rand_fn rnd, void *ctx, opennmsmodem_f64v *out) {
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(m->bw, record);
    const uint16_t *other = m->tables[record - 1].other;
    uint8_t **txs = opennmsmodem_malloc((nframes ? nframes : 1) * sizeof *txs);
    for (size_t i = 0; i < nframes; i++)
        txs[i] = opennmsmodem_hf_encode(m, record, frames[i], lens[i]);
    size_t at = out->n;
    switch (l->wf) {
        case OPENNMSMODEM_WF_FSK:
            fsk_modulate(l, other, txs, nframes, rnd, ctx, out);
            break;
        case OPENNMSMODEM_WF_PSK:
            psk_modulate(l, other, opennmsmodem_hf_psk_phasors(), txs, nframes, rnd, ctx, out);
            break;
        default:
            ofdm_modulate(l, other, opennmsmodem_hf_ofdm_phasors(), txs, nframes, rnd, ctx, out);
            break;
    }
    double norm = opennmsmodem_hf_amp_norm(m->bw, record);
    for (size_t i = at; i < out->n; i++)
        out->v[i] /= norm;
    for (size_t i = 0; i < nframes; i++)
        opennmsmodem_free(txs[i]);
    opennmsmodem_free(txs);
}
