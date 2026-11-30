/// @file hf_rx_ctrl.c
/// @brief HF control frame detector: 256-point spectra every 16 baseband samples, comb-normalised tone scoring.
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

#include "hf_rx_int.h"

#define HOP 16
#define NS 128
#define ROWS (NS / HOP)
#define COMB_TONES OPENNMSMODEM_HC_COMB
#define CNFFT 256
#define NBLK (CNFFT - 26)
#define HB_HZ (OPENNMSMODEM_FS3 / CNFFT)
#define MIN_SCORE 0.15
#define REF_2500_DB 13.8

// Largest frequency offset, in bins, that the detector tries. The power and comb maximum arrays carry that many copies of their
// first and last element on each side, so that a bin index shifted by an offset reads the clamped bin without clamping.
#define PAD 10

typedef struct {
    float power_pad[PAD + CNFFT + PAD];
    float comb_sum[NBLK];
    float comb_max_pad[PAD + NBLK + PAD];
} spectra;

#define POWER(row) ((row)->power_pad + PAD)
#define COMB_MAX(row) ((row)->comb_max_pad + PAD)

typedef struct {
    size_t k;
    int64_t t2, b2;
} cell;

typedef struct {
    uint32_t code;
    size_t tag;
    size_t nsym, ntones;
    uint32_t tones[32][2];
    uint32_t blocks[32][2];
    cell *cells;
    size_t ncells;
} entry;

typedef struct {
    size_t symbols, tones, min_hits;
    entry *e;
    size_t n;
} table;

struct opennmsmodem_hf_ctrldet {
    opennmsmodem_bw bw;
    table tabs[3];
    bool has_tabs;
    opennmsmodem_window win;
    opennmsmodem_track spec;
    int64_t stft_next;
    bool has_search[3];
    int64_t search_next[3];
    opennmsmodem_hold holds[3];
    uint32_t *gates;
    size_t gates_cap;
    spectra row;
};

static size_t clamp_bin(int64_t i, size_t n) {
    return (size_t) opennmsmodem_clamp_i64(i, 0, (int64_t) n - 1);
}

static void free_tables(table *t) {
    for (int f = 0; f < 3; f++) {
        for (size_t i = 0; i < t[f].n; i++)
            opennmsmodem_free(t[f].e[i].cells);
        opennmsmodem_free(t[f].e);
        t[f].e = NULL;
        t[f].n = 0;
    }
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *) a, y = *(const uint32_t *) b;
    return (x > y) - (x < y);
}

static bool same_tones(const entry *a, const entry *b) {
    if (a->nsym != b->nsym || a->ntones != b->ntones)
        return false;
    for (size_t k = 0; k < a->nsym; k++)
        for (size_t i = 0; i < a->ntones; i++)
            if (a->tones[k][i] != b->tones[k][i])
                return false;
    return true;
}

static void build_tables(opennmsmodem_hf_ctrldet *d, const opennmsmodem_ctrl_entry *src, size_t n, table *out) {
    for (int f = 0; f < 3; f++) {
        const opennmsmodem_format *fm = opennmsmodem_fmt_params((opennmsmodem_fmt) f);
        table *tb = &out[f];
        tb->symbols = fm->nsym - 1;
        tb->tones = fm->ntones;
        tb->min_hits = fm->min_hits;
        tb->e = NULL;
        tb->n = 0;
        size_t *idx = opennmsmodem_malloc((n ? n : 1) * sizeof *idx);
        size_t m = 0;
        for (size_t i = 0; i < n; i++)
            if ((int) src[i].fmt == f)
                idx[m++] = i;
        // Stable sort by code.
        for (size_t i = 1; i < m; i++) {
            size_t v = idx[i], j = i;
            while (j > 0 && src[idx[j - 1]].code > src[v].code) {
                idx[j] = idx[j - 1];
                j--;
            }
            idx[j] = v;
        }
        tb->e = opennmsmodem_calloc(m ? m : 1, sizeof *tb->e);
        for (size_t q = 0; q < m; q++) {
            const opennmsmodem_ctrl_entry *ce = &src[idx[q]];
            entry e;
            memset(&e, 0, sizeof e);
            e.code = ce->code;
            e.tag = ce->tag;
            e.nsym = ce->cw->n;
            e.ntones = e.nsym ? ce->cw->s[0].n : 0;
            for (size_t k = 0; k < e.nsym; k++) {
                uint32_t t[2] = {ce->cw->s[k].t[0], ce->cw->s[k].t[1]};
                qsort(t, ce->cw->s[k].n, sizeof t[0], cmp_u32);
                e.tones[k][0] = t[0];
                e.tones[k][1] = t[1];
            }
            bool dup = false;
            for (size_t j = 0; j < tb->n; j++)
                if (tb->e[j].code == e.code && same_tones(&tb->e[j], &e))
                    dup = true;
            if (dup)
                continue;
            uint32_t nb, comb0;
            opennmsmodem_hc_family_comb(opennmsmodem_hc_family(e.code, d->bw), &nb, &comb0);
            size_t ncell = e.nsym * e.ntones;
            e.cells = opennmsmodem_malloc((ncell > 0 ? ncell : 1) * sizeof *e.cells);
            for (size_t k = 0; k < e.nsym; k++)
                for (size_t i = 0; i < e.ntones; i++) {
                    e.blocks[k][i] = comb0 + COMB_TONES * ((e.tones[k][i] - comb0) / COMB_TONES);
                    e.cells[e.ncells].k = k;
                    e.cells[e.ncells].t2 = 2 * (int64_t) e.tones[k][i];
                    e.cells[e.ncells].b2 = 2 * (int64_t) e.blocks[k][i];
                    e.ncells++;
                }
            tb->e[tb->n++] = e;
        }
        opennmsmodem_free(idx);
    }
}

opennmsmodem_hf_ctrldet *opennmsmodem_hf_ctrldet_new(opennmsmodem_bw bw, const opennmsmodem_ctrl_entry *e, size_t n) {
    opennmsmodem_hf_ctrldet *d = opennmsmodem_calloc(1, sizeof *d);
    d->bw = bw;
    opennmsmodem_window_init(&d->win, CNFFT);
    opennmsmodem_track_init(&d->spec, sizeof(spectra), ROWS * 40);
    for (int f = 0; f < 3; f++)
        opennmsmodem_hold_init(&d->holds[f], 2, 4 * ((int64_t) opennmsmodem_fmt_params((opennmsmodem_fmt) f)->nsym - 1));
    opennmsmodem_hf_ctrldet_set_entries(d, e, n);
    return d;
}

void opennmsmodem_hf_ctrldet_free(opennmsmodem_hf_ctrldet *d) {
    if (!d)
        return;
    free_tables(d->tabs);
    opennmsmodem_free(d->gates);
    opennmsmodem_window_free(&d->win);
    opennmsmodem_track_free(&d->spec);
    opennmsmodem_free(d);
}

void opennmsmodem_hf_ctrldet_set_entries(opennmsmodem_hf_ctrldet *d, const opennmsmodem_ctrl_entry *e, size_t n) {
    table old[3];
    memcpy(old, d->tabs, sizeof old);
    bool had = d->has_tabs;
    build_tables(d, e, n, d->tabs);
    d->has_tabs = true;
    size_t most = 1;
    for (int f = 0; f < 3; f++)
        if (d->tabs[f].n > most)
            most = d->tabs[f].n;
    if (most > d->gates_cap) {
        d->gates = opennmsmodem_realloc(d->gates, most * sizeof *d->gates);
        d->gates_cap = most;
    }
    if (had) {
        for (int f = 0; f < 3; f++) {
            opennmsmodem_hold *h = &d->holds[f];
            if (!h->has)
                continue;
            const entry *oe = &old[f].e[h->x.b];
            bool found = false;
            for (size_t i = 0; i < d->tabs[f].n; i++) {
                if (d->tabs[f].e[i].code == oe->code && same_tones(&d->tabs[f].e[i], oe)) {
                    h->x.b = (int64_t) i;
                    found = true;
                    break;
                }
            }
            if (!found)
                h->has = false;
        }
        free_tables(old);
    }
}

void opennmsmodem_hf_ctrldet_start_at(opennmsmodem_hf_ctrldet *d, int64_t start) {
    d->stft_next = opennmsmodem_div_euclid(start, HOP);
    for (int f = 0; f < 3; f++)
        d->has_search[f] = false;
}

static void stft_update(opennmsmodem_hf_ctrldet *d, const opennmsmodem_track *buf) {
    int64_t j_hi = opennmsmodem_div_euclid(opennmsmodem_track_end(buf) - NS, HOP);
    int64_t lo = opennmsmodem_div_euclid(buf->base + HOP - 1, HOP);
    if (lo > d->stft_next)
        d->stft_next = lo;
    if (j_hi < d->stft_next)
        return;
    for (int64_t j = d->stft_next; j <= j_hi; j++) {
        const cpx *seg = opennmsmodem_window_at(&d->win, buf, j * HOP, NS);
        spectra *r = &d->row;
        for (size_t k = 0; k < CNFFT; k++)
            POWER(r)[k] = (float) opennmsmodem_norm2(seg[k]);
        // Each block sums and maxes COMB_TONES bins spaced two apart. The loop runs over tones first so that every block
        // accumulates in tone order while the inner loop stays contiguous and vectorisable.
        for (size_t h = 0; h < NBLK; h++) {
            r->comb_sum[h] = 0.0f;
            COMB_MAX(r)[h] = -INFINITY;
        }
        for (size_t i = 0; i < COMB_TONES; i++) {
            const float *p = POWER(r) + 2 * i;
            for (size_t h = 0; h < NBLK; h++) {
                float v = p[h];
                r->comb_sum[h] += v;
                COMB_MAX(r)[h] = v > COMB_MAX(r)[h] ? v : COMB_MAX(r)[h];
            }
        }
        for (size_t i = 0; i < PAD; i++) {
            r->power_pad[i] = POWER(r)[0];
            POWER(r)[CNFFT + i] = POWER(r)[CNFFT - 1];
            r->comb_max_pad[i] = COMB_MAX(r)[0];
            COMB_MAX(r)[NBLK + i] = COMB_MAX(r)[NBLK - 1];
        }
        opennmsmodem_track_append(&d->spec, j, r, 1);
    }
    d->stft_next = j_hi + 1;
}

static const spectra *row_at(const opennmsmodem_hf_ctrldet *d, int64_t j) {
    return (const spectra *) opennmsmodem_track_at(&d->spec, j);
}

// Largest number of frequency offsets examined per frame position.
#define MAX_OFFSETS (2 * PAD + 1)

// Evaluates the hit gate of one entry for every frequency offset in [-max_offset, max_offset] at once. Bit i of the result
// is set when offset i - max_offset leaves the entry with no more misses than the table allows. Cells whose bins stay inside
// the spectra for the whole offset range take a branch-free loop over the offsets; the remaining cells clamp each bin.
static uint32_t gate_offsets(const spectra *const *rows, const table *tb, int64_t max_offset, const entry *e) {
    size_t total = tb->symbols * tb->tones;
    int allowed = (int) (total > tb->min_hits ? total - tb->min_hits : 0);
    int n_off = (int) (2 * max_offset + 1);
    int budget[MAX_OFFSETS];
    for (int i = 0; i < n_off; i++)
        budget[i] = allowed;
    for (size_t c = 0; c < e->ncells; c++) {
        const spectra *row = rows[e->cells[c].k];
        int64_t t2 = e->cells[c].t2, b2 = e->cells[c].b2;
        if (t2 >= 0 && t2 < (int64_t) CNFFT && b2 >= 0 && b2 < (int64_t) NBLK) {
            const float *p = POWER(row) + (t2 - max_offset);
            const float *m = COMB_MAX(row) + (b2 - max_offset);
            for (int i = 0; i < n_off; i++) {
                float v = p[i];
                budget[i] -= !(v >= m[i] && v > 1e-9f);
            }
        } else {
            for (int i = 0; i < n_off; i++) {
                int64_t offset = i - max_offset;
                float v = POWER(row)[clamp_bin(t2 + offset, CNFFT)];
                budget[i] -= !(v >= COMB_MAX(row)[clamp_bin(b2 + offset, NBLK)] && v > 1e-9f);
            }
        }
        int alive = 0;
        for (int i = 0; i < n_off; i++)
            alive |= budget[i] >= 0;
        if (!alive)
            return 0;
    }
    uint32_t mask = 0;
    for (int i = 0; i < n_off; i++)
        mask |= (uint32_t) (budget[i] >= 0) << i;
    return mask;
}

static void score(const opennmsmodem_hf_ctrldet *d, const table *tb, int64_t j, int64_t offset, const entry *e, double *sc, size_t *hits_out, double *energy) {
    double q = 0.0, en = 0.0;
    size_t hits = 0;
    for (size_t k = 0; k < tb->symbols; k++) {
        const spectra *row = row_at(d, j - ROWS * (int64_t) (tb->symbols - 1 - k));
        for (size_t i = 0; i < tb->tones; i++) {
            size_t ht = clamp_bin(2 * (int64_t) e->tones[k][i] + offset, CNFFT);
            size_t hb = clamp_bin(2 * (int64_t) e->blocks[k][i] + offset, NBLK);
            float v = POWER(row)[ht];
            q += (double) (v / (row->comb_sum[hb] + 1e-30f));
            if (v >= COMB_MAX(row)[hb] && v > 1e-9f)
                hits++;
            en += (double) v;
        }
    }
    *sc = q / (double) (tb->symbols * tb->tones);
    *hits_out = hits;
    *energy = en;
}

static opennmsmodem_ctrl_det emit(const opennmsmodem_hf_ctrldet *d, int f, const opennmsmodem_hold_out *o) {
    const table *tb = &d->tabs[f];
    int64_t j = o->pos, offset = o->x.a;
    const entry *e = &tb->e[o->x.b];
    double y[3];
    for (int64_t trial = offset - 1; trial <= offset + 1; trial++) {
        double sc, en;
        size_t h;
        score(d, tb, j, trial, e, &sc, &h, &en);
        y[trial - offset + 1] = en;
    }
    double den = y[0] - 2.0 * y[1] + y[2];
    double dlt = den < 0.0 ? 0.5 * (y[0] - y[2]) / den : 0.0;
    double df = ((double) offset + opennmsmodem_clamp(dlt, -0.5, 0.5)) * HB_HZ;
    double ratio = 0.0;
    for (size_t k = 0; k < tb->symbols; k++) {
        const spectra *row = row_at(d, j - ROWS * (int64_t) (tb->symbols - 1 - k));
        for (size_t i = 0; i < tb->tones; i++) {
            double et = (double) POWER(row)[clamp_bin(2 * (int64_t) e->tones[k][i] + offset, CNFFT)];
            double bs = (double) row->comb_sum[clamp_bin(2 * (int64_t) e->blocks[k][i] + offset, NBLK)];
            ratio += et / ((bs - et) / (double) (COMB_TONES - 1) + 1e-30);
        }
    }
    ratio /= (double) (tb->symbols * tb->tones);
    double snr = 10.0 * log10(ratio > 1e-12 ? ratio : 1e-12) + 10.0 * log10((double) tb->tones) + 10.0 * log10(0.5) - REF_2500_DB;
    opennmsmodem_ctrl_det det;
    memset(&det, 0, sizeof det);
    det.code = e->code;
    det.fmt = f;
    det.hits = (size_t) o->x.c;
    det.tag = e->tag;
    det.t_end = j * HOP + NS;
    det.df_hz = df;
    det.snr = snr;
    det.snr_norm = snr - (OPENNMSMODEM_SNR_REF_DB - (double) opennmsmodem_fmt_params((opennmsmodem_fmt) f)->k_db);
    return det;
}

void opennmsmodem_hf_ctrldet_step(opennmsmodem_hf_ctrldet *d, const opennmsmodem_track *buf, bool linked, opennmsmodem_ctrl_dets *out) {
    stft_update(d, buf);
    int64_t max_offset = linked ? 3 : PAD;
    const spectra *rows[32];
    for (int f = 0; f < 3; f++) {
        const table *tb = &d->tabs[f];
        if (tb->n == 0)
            continue;
        int64_t lo_ok = d->spec.base + ROWS * ((int64_t) tb->symbols - 1);
        int64_t hi = opennmsmodem_track_end(&d->spec) - 1;
        int64_t lo = d->has_search[f] ? d->search_next[f] : lo_ok;
        if (lo < lo_ok)
            lo = lo_ok;
        if (hi < lo)
            continue;
        for (int64_t j = lo; j <= hi; j++) {
            for (size_t k = 0; k < tb->symbols; k++)
                rows[k] = row_at(d, j - ROWS * (int64_t) (tb->symbols - 1 - k));
            bool has = false;
            double best = 0.0;
            opennmsmodem_hold_x bx = {0, 0, 0, 0.0};
            for (size_t idx = 0; idx < tb->n; idx++)
                d->gates[idx] = gate_offsets(rows, tb, max_offset, &tb->e[idx]);
            for (int64_t offset = -max_offset; offset <= max_offset; offset++) {
                for (size_t idx = 0; idx < tb->n; idx++) {
                    const entry *e = &tb->e[idx];
                    if (!((d->gates[idx] >> (offset + max_offset)) & 1u))
                        continue;
                    double sc, en;
                    size_t hits;
                    score(d, tb, j, offset, e, &sc, &hits, &en);
                    if (hits >= tb->min_hits && sc >= MIN_SCORE && (!has || sc > best)) {
                        has = true;
                        best = sc;
                        bx.a = offset;
                        bx.b = (int64_t) idx;
                        bx.c = (int64_t) hits;
                    }
                }
            }
            opennmsmodem_hold_out o;
            if (opennmsmodem_hold_offer(&d->holds[f], j, has && best > 0.0, best, bx, &o)) {
                opennmsmodem_ctrl_det det = emit(d, f, &o);
                opennmsmodem_vec_push(out, det);
            }
        }
        d->has_search[f] = true;
        d->search_next[f] = hi + 1;
    }
}

void opennmsmodem_rx_entries(const opennmsmodem_codebook *cb, size_t tag, opennmsmodem_ctrl_entries *out) {
    for (int f = 0; f < 3; f++)
        for (uint32_t code = 1; code <= OPENNMSMODEM_HC_NUM_CODES; code++) {
            opennmsmodem_ctrl_entry e = {code, (opennmsmodem_fmt) f, tag, opennmsmodem_codebook_rx(cb, (opennmsmodem_fmt) f, code)};
            opennmsmodem_vec_push(out, e);
        }
}
