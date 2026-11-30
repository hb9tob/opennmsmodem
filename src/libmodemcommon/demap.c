/// @file demap.c
/// @brief Soft demapping (max-log LLRs) and the pilot-interpolating equaliser of the coherent QAM waveforms.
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

#include "demap.h"

#include <pthread.h>

#define CAND 4
#define DEMAP_PRUNE_MIN 48 // Smallest constellation that uses the pruned nearest-point search.

struct opennmsmodem_demapper {
    const cpx *cst;
    size_t len;
    uint32_t bps;
    uint8_t (*cand)[CAND];
    uint32_t *by_re; // Constellation indices ordered by real part, then by index.
    double *re;      // Real parts in that order.
    bool cached;     // Owned by the cache for the life of the process; otherwise the caller frees it.
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static opennmsmodem_demapper *cache[32];
static size_t ncache;

static const cpx *sort_ref;
static cpx sort_h;

static int by_distance(const void *a, const void *b) {
    double x = opennmsmodem_norm2(sort_ref[*(const uint32_t *) a] - sort_h), y = opennmsmodem_norm2(sort_ref[*(const uint32_t *) b] - sort_h);
    if (x < y)
        return -1;
    if (x > y)
        return 1;
    uint32_t i = *(const uint32_t *) a, j = *(const uint32_t *) b;
    return (i > j) - (i < j);
}

static int by_real(const void *a, const void *b) {
    double x = creal(sort_ref[*(const uint32_t *) a]), y = creal(sort_ref[*(const uint32_t *) b]);
    if (x < y)
        return -1;
    if (x > y)
        return 1;
    uint32_t i = *(const uint32_t *) a, j = *(const uint32_t *) b;
    return (i > j) - (i < j);
}

static opennmsmodem_demapper *build(const cpx *cst, size_t len) {
    opennmsmodem_demapper *d = opennmsmodem_calloc(1, sizeof *d);
    d->cst = cst;
    d->len = len;
    uint32_t bps = 0;
    while (((size_t) 1 << bps) < len)
        bps++;
    d->bps = bps;
    d->cand = opennmsmodem_malloc(len * bps * sizeof *d->cand);
    d->by_re = opennmsmodem_malloc(len * sizeof *d->by_re);
    d->re = opennmsmodem_malloc(len * sizeof *d->re);
    for (size_t i = 0; i < len; i++)
        d->by_re[i] = (uint32_t) i;
    sort_ref = cst;
    qsort(d->by_re, len, sizeof *d->by_re, by_real);
    for (size_t i = 0; i < len; i++)
        d->re[i] = creal(cst[d->by_re[i]]);
    uint32_t *c = opennmsmodem_malloc(len * sizeof *c);
    for (size_t h = 0; h < len; h++) {
        for (uint32_t b = 0; b < bps; b++) {
            uint32_t sh = bps - 1 - b;
            size_t m = 0;
            for (size_t j = 0; j < len; j++)
                if (((j ^ h) >> sh) & 1)
                    c[m++] = (uint32_t) j;
            sort_ref = cst;
            sort_h = cst[h];
            qsort(c, m, sizeof *c, by_distance);
            for (int i = 0; i < CAND; i++)
                d->cand[h * bps + b][i] = (uint8_t) c[(size_t) i < m ? (size_t) i : m - 1];
        }
    }
    opennmsmodem_free(c);
    return d;
}

const opennmsmodem_demapper *opennmsmodem_demapper_get(const cpx *cst, size_t len) {
    pthread_mutex_lock(&lock);
    for (size_t i = 0; i < ncache; i++)
        if (cache[i]->cst == cst && cache[i]->len == len) {
            opennmsmodem_demapper *d = cache[i];
            pthread_mutex_unlock(&lock);
            return d;
        }
    opennmsmodem_demapper *d = build(cst, len);
    if (ncache < OPENNMSMODEM_LEN(cache)) {
        d->cached = true;
        cache[ncache++] = d;
    }
    pthread_mutex_unlock(&lock);
    return d;
}

void opennmsmodem_demapper_cache_free(void) {
    pthread_mutex_lock(&lock);
    for (size_t i = 0; i < ncache; i++) {
        opennmsmodem_free(cache[i]->cand);
        opennmsmodem_free(cache[i]->by_re);
        opennmsmodem_free(cache[i]->re);
        opennmsmodem_free(cache[i]);
        cache[i] = NULL;
    }
    ncache = 0;
    pthread_mutex_unlock(&lock);
}

void opennmsmodem_demapper_put(const opennmsmodem_demapper *d) {
    if (!d || d->cached)
        return;
    opennmsmodem_demapper *m = (opennmsmodem_demapper *) d;
    opennmsmodem_free(m->cand);
    opennmsmodem_free(m->by_re);
    opennmsmodem_free(m->re);
    opennmsmodem_free(m);
}

size_t opennmsmodem_demapper_nearest(const opennmsmodem_demapper *d, cpx z, double *dist) {
    size_t best = 0;
    double bd = INFINITY;
    if (d->len < DEMAP_PRUNE_MIN) {
        // Few points: a plain scan is faster than the search below.
        for (size_t i = 0; i < d->len; i++) {
            double v = opennmsmodem_norm2(z - d->cst[i]);
            if (v < bd) {
                bd = v;
                best = i;
            }
        }
        *dist = bd;
        return best;
    }
    // Visit the points in order of their distance along the real axis, outwards from the real part of z. A side stops
    // once its real distance alone exceeds the best distance, so only the nearest columns of the constellation are
    // evaluated. Equal distances resolve to the lowest index, like a scan in index order.
    size_t lo = 0, hi = d->len;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (d->re[mid] < creal(z))
            lo = mid + 1;
        else
            hi = mid;
    }
    size_t left = lo, right = lo; // Candidates are [0, left) walking down and [right, len) walking up.
    bool left_open = true, right_open = true;
    while (left_open || right_open) {
        if (left_open) {
            if (left == 0) {
                left_open = false;
            } else {
                size_t k = left - 1;
                double dx = creal(z) - d->re[k];
                if (dx * dx > bd) {
                    left_open = false;
                } else {
                    uint32_t i = d->by_re[k];
                    double v = opennmsmodem_norm2(z - d->cst[i]);
                    if (v < bd || (v == bd && i < best)) {
                        bd = v;
                        best = i;
                    }
                    left = k;
                }
            }
        }
        if (right_open) {
            if (right == d->len) {
                right_open = false;
            } else {
                double dx = d->re[right] - creal(z);
                if (dx * dx > bd) {
                    right_open = false;
                } else {
                    uint32_t i = d->by_re[right];
                    double v = opennmsmodem_norm2(z - d->cst[i]);
                    if (v < bd || (v == bd && i < best)) {
                        bd = v;
                        best = i;
                    }
                    right++;
                }
            }
        }
    }
    *dist = bd;
    return best;
}

void opennmsmodem_demapper_soft(const opennmsmodem_demapper *d, const cpx *z, size_t nz, double nvar, const double *w, opennmsmodem_f64v *out) {
    uint32_t bps = d->bps;
    opennmsmodem_vec_reserve(out, out->n + nz * bps);
    for (size_t i = 0; i < nz; i++) {
        double dh;
        size_t h = opennmsmodem_demapper_nearest(d, z[i], &dh);
        double s = (w ? w[i] : 1.0) / nvar;
        for (uint32_t b = 0; b < bps; b++) {
            const uint8_t *cd = d->cand[h * bps + b];
            double dalt = INFINITY;
            for (int j = 0; j < CAND; j++)
                dalt = fmin(dalt, opennmsmodem_norm2(z[i] - d->cst[cd[j]]));
            double v = (dalt - dh) * s;
            out->v[out->n++] = ((h >> (bps - 1 - b)) & 1) == 0 ? v : -v;
        }
    }
}

void opennmsmodem_energy_llrs(const double *m, uint32_t bps, opennmsmodem_f64v *out) {
    size_t n = (size_t) 1 << bps;
    for (uint32_t k = 0; k < bps; k++) {
        uint32_t sh = bps - 1 - k;
        double m0 = -INFINITY, m1 = -INFINITY;
        for (size_t idx = 0; idx < n; idx++) {
            if (((idx >> sh) & 1) == 0)
                m0 = fmax(m0, m[idx]);
            else
                m1 = fmax(m1, m[idx]);
        }
        opennmsmodem_vec_push(out, m0 - m1);
    }
}

void opennmsmodem_soft_bits(const cpx *z, size_t nz, const cpx *cst, size_t len, double nvar, opennmsmodem_f64v *out) {
    if (len > 2 * CAND) {
        const opennmsmodem_demapper *dm = opennmsmodem_demapper_get(cst, len);
        opennmsmodem_demapper_soft(dm, z, nz, nvar, NULL, out);
        opennmsmodem_demapper_put(dm);
        return;
    }
    uint32_t bps = 0;
    while (((size_t) 1 << bps) < len)
        bps++;
    double d[2 * CAND];
    for (size_t i = 0; i < nz; i++) {
        for (size_t j = 0; j < len; j++)
            d[j] = -opennmsmodem_norm2(z[i] - cst[j]) / nvar;
        opennmsmodem_energy_llrs(d, bps, out);
    }
}

cpx *opennmsmodem_eq_diff(const cpx *c, size_t rows, size_t nb, cpx rot) {
    cpx *d = opennmsmodem_malloc((rows > 1 ? rows - 1 : 1) * (nb ? nb : 1) * sizeof *d);
    for (size_t r = 1; r < rows; r++)
        for (size_t b = 0; b < nb; b++)
            d[(r - 1) * nb + b] = c[r * nb + b] * conj(c[(r - 1) * nb + b]) * rot;
    return d;
}

double opennmsmodem_dpsk_nvar(cpx *d, size_t n, size_t stride, double eps, const size_t *mi, const size_t *mj, size_t nm) {
    double s = 0.0;
    for (size_t i = 0; i < n; i++)
        s += opennmsmodem_norm(d[i]);
    double g = s / (double) n + eps;
    for (size_t i = 0; i < n; i++)
        d[i] = d[i] / g;
    double acc = 0.0;
    for (size_t k = 0; k < nm; k++) {
        cpx v = d[mi[k] * stride + mj[k]];
        acc += opennmsmodem_norm2(v - opennmsmodem_norm(v));
    }
    double m = acc / (double) nm;
    return m > 1e-3 ? m : 1e-3;
}

void opennmsmodem_eq_derotate(cpx *c, size_t rows, size_t nb, double thd) {
    for (size_t r = 0; r < rows; r++) {
        cpx rr = opennmsmodem_polar(1.0, -thd * (double) r);
        for (size_t b = 0; b < nb; b++)
            c[r * nb + b] *= rr;
    }
}

static cpx interp(double x, const size_t *xs, const cpx *ys, size_t n) {
    if (n == 0)
        return 1.0;
    if (x <= (double) xs[0])
        return ys[0];
    if (x >= (double) xs[n - 1])
        return ys[n - 1];
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if ((double) xs[mid] <= x)
            lo = mid + 1;
        else
            hi = mid;
    }
    size_t i = lo - 1;
    double x0 = (double) xs[i], x1 = (double) xs[i + 1];
    double f = (x - x0) / (x1 - x0);
    return ys[i] * (1.0 - f) + ys[i + 1] * f;
}

void opennmsmodem_eq_push(opennmsmodem_eq *e, cpx y, double x, const size_t *xs, const cpx *ys, size_t n) {
    cpx h = interp(x, xs, ys, n);
    cpx z = y / h;
    opennmsmodem_vec_push(&e->zs, (isfinite(creal(z)) && isfinite(cimag(z))) ? z : 0.0);
    opennmsmodem_vec_push(&e->ws, opennmsmodem_norm2(h));
}

double opennmsmodem_eq_llrs(const opennmsmodem_eq *e, const cpx *cst, size_t len, double floor, opennmsmodem_f64v *llr) {
    size_t n = e->zs.n;
    double sw = 0.0;
    for (size_t i = 0; i < n; i++)
        sw += e->ws.v[i];
    double mw = sw / (double) (n ? n : 1) + 1e-30;
    double *wn = opennmsmodem_malloc((n ? n : 1) * sizeof *wn);
    for (size_t i = 0; i < n; i++)
        wn[i] = e->ws.v[i] / mw;
    const opennmsmodem_demapper *dm = opennmsmodem_demapper_get(cst, len);
    double err = 0.0;
    for (size_t i = 0; i < n; i++) {
        double d;
        opennmsmodem_demapper_nearest(dm, e->zs.v[i], &d);
        err += wn[i] * d;
    }
    double nvar = err / (double) (n ? n : 1);
    if (nvar < floor)
        nvar = floor;
    opennmsmodem_demapper_soft(dm, e->zs.v, n, nvar, wn, llr);
    opennmsmodem_demapper_put(dm);
    opennmsmodem_free(wn);
    return nvar;
}

void opennmsmodem_eq_free(opennmsmodem_eq *e) {
    opennmsmodem_vec_free(&e->zs);
    opennmsmodem_vec_free(&e->ws);
}

#if OPENNMSMODEM_HAVE_GUI
void opennmsmodem_cst_fill(opennmsmodem_cst *out, const cpx *z, size_t n, uint32_t bps) {
    memset(out, 0, sizeof *out);
    if (n == 0)
        return;
    size_t k = OPENNMSMODEM_MIN(n, (size_t) OPENNMSMODEM_CST_MAX);
    double p = 0.0;
    for (size_t i = 0; i < k; i++) {
        const cpx v = z[i * n / k];
        out->re[i] = creal(v);
        out->im[i] = cimag(v);
        p += out->re[i] * out->re[i] + out->im[i] * out->im[i];
    }
    if (!(p > 0.0) || !isfinite(p))
        return;
    const double g = sqrt((double) k / p);
    for (size_t i = 0; i < k; i++) {
        out->re[i] *= g;
        out->im[i] *= g;
    }
    out->n = k;
    out->bps = bps;
}
#endif // OPENNMSMODEM_HAVE_GUI
