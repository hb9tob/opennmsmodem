/// @file turbo.c
/// @brief Turbo decoder: trellis, input split, kernels and dispatch.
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

#include "turbo.h"
#include "crc.h"
#include "turbo_lanes.h"

#include <pthread.h>
#include <stdatomic.h>

#define TURBO_LEN 1024
#define TURBO_SEGMENTS 4

// Smallest code block length (bits) that is decoded by more than one thread. Thread start-up and the three barriers per
// iteration cost more than they save on short blocks. The value is overridable at build time.
#ifndef OPENNMSMODEM_TURBO_MT_MIN_K
#define OPENNMSMODEM_TURBO_MT_MIN_K 4096
#endif

static int next_state[8][2];
static bool parity[8][2];
static int edge_s[8][2], edge_g[8][2];
static int gi_tab[8][2];
static pthread_once_t trellis_once = PTHREAD_ONCE_INIT;
static atomic_int thread_limit;

static void build_trellis(void) {
    for (int s = 0; s < 8; s++) {
        int r0 = (s >> 2) & 1, r1 = (s >> 1) & 1, r2 = s & 1;
        for (int u = 0; u < 2; u++) {
            int a = u ^ r0 ^ r1;
            parity[s][u] = (a ^ r2 ^ r0) == 1;
            next_state[s][u] = (r1 << 2) | (r2 << 1) | a;
        }
    }
    for (int s = 0; s < 8; s++)
        for (int u = 0; u < 2; u++) {
            gi_tab[s][u] = (u << 1) | (int) parity[s][u];
            int n = next_state[s][u];
            edge_s[n][s >> 2] = s;
            edge_g[n][s >> 2] = gi_tab[s][u];
        }
}

static int opennmsmodem_turbo_threads(void) {
    int lim = atomic_load(&thread_limit);
    int c = opennmsmodem_cores();
    return lim > 0 && lim < c ? lim : c;
}

opennmsmodem_turbo_kind opennmsmodem_turbo_default(void) {
#if defined(OPENNMSMODEM_TURBO_FORCE_FIXED)
    return OPENNMSMODEM_TURBO_FIXED;
#elif defined(OPENNMSMODEM_TURBO_FORCE_FLOAT)
    return OPENNMSMODEM_TURBO_FLOAT;
#elif (defined(__arm__) || defined(__aarch64__)) || defined(__SSE2__)
    return OPENNMSMODEM_TURBO_FIXED;
#else
    return OPENNMSMODEM_TURBO_FLOAT;
#endif
}

uint32_t opennmsmodem_puncture_period(uint32_t rate) {
    switch (rate) {
        case 2:
            return 1;
        case 3:
            return 2;
        case 4:
            return 4;
        case 5:
            return 6;
        case 6:
            return 8;
        case 7:
            return 10;
        default:
            opennmsmodem_fatal("bad code rate index %u", rate);
    }
}

void opennmsmodem_turbo_split_make(const double *llr, const uint32_t *perm, size_t k, size_t p, opennmsmodem_turbo_split *out) {
    size_t t_len = k + 3;
    out->k = k;
    out->ls = opennmsmodem_calloc(t_len, sizeof(double));
    out->lp1 = opennmsmodem_calloc(t_len, sizeof(double));
    out->ls2 = opennmsmodem_calloc(t_len, sizeof(double));
    out->lp2 = opennmsmodem_calloc(t_len, sizeof(double));
    size_t i = 0;
#define NEXT() (isfinite(llr[i]) ? llr[i++] : (i++, 0.0))
    for (size_t t = 0; t < k; t++) {
        out->ls[t] = NEXT();
        if (p == 1 || t % p == 0)
            out->lp1[t] = NEXT();
        if (p == 1 || t % p == p / 2)
            out->lp2[t] = NEXT();
    }
    for (size_t t = k; t < t_len; t++) {
        out->ls[t] = NEXT();
        out->lp1[t] = NEXT();
        out->ls2[t] = NEXT();
        out->lp2[t] = NEXT();
    }
#undef NEXT
    for (size_t j = 0; j < k; j++)
        out->ls2[j] = out->ls[perm[j]];
}

void opennmsmodem_turbo_split_free(opennmsmodem_turbo_split *s) {
    opennmsmodem_free(s->ls);
    opennmsmodem_free(s->lp1);
    opennmsmodem_free(s->ls2);
    opennmsmodem_free(s->lp2);
    memset(s, 0, sizeof *s);
}

void opennmsmodem_crc_check_bytes(const opennmsmodem_crc_check *c, const uint8_t *bits, uint8_t *out) {
    for (size_t i = 0; i < c->nbytes; i++) {
        uint8_t v = 0;
        for (int b = 0; b < 8; b++)
            v = (uint8_t) ((v << 1) | ((bits[8 * i + (size_t) b] ^ c->white[8 * i + (size_t) b]) & 1));
        out[i] = v;
    }
}

// Floating-point kernel.

typedef struct {
    double scale;
} fk_t;

typedef struct {
    double v[8];
} fst_t;

#define F_NEG (-1e9)

static inline double mx(double a, double b) {
    return a > b ? a : b;
}

static inline void f_term(fst_t *s) {
    s->v[0] = 0.0;
    for (int i = 1; i < 8; i++)
        s->v[i] = F_NEG;
}

static inline void f_zero(fst_t *s) {
    memset(s, 0, sizeof *s);
}

static fst_t f_alpha(const fk_t *k, const double *x, const double *p, size_t n, fst_t a, fst_t *cells) {
    (void) k;
    for (size_t t = 0; t < n; t++) {
        cells[t] = a;
        double ga = 0.5 * (x[t] + p[t]), gb = 0.5 * (x[t] - p[t]);
        double g[4] = {ga, gb, -gb, -ga};
        fst_t nx;
        for (int d = 0; d < 8; d++)
            nx.v[d] = mx(a.v[edge_s[d][0]] + g[edge_g[d][0]], a.v[edge_s[d][1]] + g[edge_g[d][1]]);
        for (int d = 0; d < 8; d++)
            a.v[d] = nx.v[d] - nx.v[0];
    }
    return a;
}

static fst_t f_beta(const fk_t *k, const double *x, const double *p, size_t n, fst_t b, const fst_t *cells, double *out, size_t nout) {
    for (size_t t = n; t-- > 0;) {
        double ga = 0.5 * (x[t] + p[t]), gb = 0.5 * (x[t] - p[t]);
        double g[4] = {ga, gb, -gb, -ga};
        double bs[8][2];
        for (int s = 0; s < 8; s++) {
            bs[s][0] = b.v[next_state[s][0]] + g[gi_tab[s][0]];
            bs[s][1] = b.v[next_state[s][1]] + g[gi_tab[s][1]];
        }
        if (t < nout) {
            const fst_t *a = &cells[t];
            double m0 = -INFINITY, m1 = -INFINITY;
            for (int s = 0; s < 8; s++) {
                m0 = mx(m0, a->v[s] + bs[s][0]);
                m1 = mx(m1, a->v[s] + bs[s][1]);
            }
            out[t] = k->scale * ((m0 - m1) - x[t]);
        }
        fst_t nx;
        for (int s = 0; s < 8; s++)
            nx.v[s] = mx(bs[s][0], bs[s][1]);
        for (int s = 0; s < 8; s++)
            b.v[s] = nx.v[s] - nx.v[0];
    }
    return b;
}

#define ENG engine_float
#define KT fk_t
#define V double
#define ST fst_t
#define CT fst_t
#define K_TERM(s) f_term(s)
#define K_ZERO(s) f_zero(s)
#define K_ADD(a, b) ((a) + (b))
#define K_ALPHA f_alpha
#define K_BETA f_beta
#include "turbo_engine.h"
#undef ENG
#undef KT
#undef V
#undef ST
#undef CT
#undef K_TERM
#undef K_ZERO
#undef K_ADD
#undef K_ALPHA
#undef K_BETA

// Fixed-point kernel.

typedef struct {
    double sc;
    int32_t es;
} xk_t;

typedef struct {
    int16_t v[8];
} xst_t;

#define X_NEG (-8192)
#define X_TARGET 24.0
#define X_CLAMP 127

static inline void x_term(xst_t *s) {
    s->v[0] = 0;
    for (int i = 1; i < 8; i++)
        s->v[i] = X_NEG;
}

static inline void x_zero(xst_t *s) {
    memset(s, 0, sizeof *s);
}

static inline int16_t x_ext(const xk_t *k, int32_t d, int16_t x) {
    int64_t v = (((int64_t) d - 2 * (int64_t) x) * (int64_t) k->es) >> 7;
    if (v > X_CLAMP)
        v = X_CLAMP;
    if (v < -X_CLAMP)
        v = -X_CLAMP;
    return (int16_t) v;
}

#define FIXED_KERNEL(P, L, LT)                                                                                                                                 \
    typedef struct {                                                                                                                                           \
        LT a, g;                                                                                                                                               \
    } P##_cell;                                                                                                                                                \
    static xst_t P##_alpha(const xk_t *k, const int16_t *x, const int16_t *p, size_t n, xst_t a0, P##_cell *cells) {                                           \
        (void) k;                                                                                                                                              \
        LT a = L##_load(a0.v);                                                                                                                                 \
        for (size_t t = 0; t < n; t++) {                                                                                                                       \
            LT g = L##_gamma((int16_t) (x[t] + p[t]), (int16_t) (x[t] - p[t]));                                                                                \
            cells[t].a = a;                                                                                                                                    \
            cells[t].g = g;                                                                                                                                    \
            a = L##_norm(L##_max(L##_adds(L##_zip_lo(a), g), L##_subs(L##_zip_hi(a), g)));                                                                     \
        }                                                                                                                                                      \
        xst_t r;                                                                                                                                               \
        L##_store(a, r.v);                                                                                                                                     \
        return r;                                                                                                                                              \
    }                                                                                                                                                          \
    static xst_t P##_beta(const xk_t *k, const int16_t *x, const int16_t *p, size_t n, xst_t b0, const P##_cell *cells, int16_t *out, size_t nout) {           \
        (void) p;                                                                                                                                              \
        LT b = L##_load(b0.v);                                                                                                                                 \
        for (size_t t = n; t-- > nout;) {                                                                                                                      \
            LT g = cells[t].g;                                                                                                                                 \
            b = L##_norm(L##_pairmax(L##_adds(b, g), L##_subs(b, g)));                                                                                         \
        }                                                                                                                                                      \
        for (size_t t = nout; t-- > 0;) {                                                                                                                      \
            LT a = cells[t].a, g = cells[t].g;                                                                                                                 \
            LT s0 = L##_adds(b, g), s1 = L##_subs(b, g);                                                                                                       \
            out[t] = x_ext(k, L##_llr(L##_adds(L##_zip_lo(a), s0), L##_adds(L##_zip_hi(a), s1)), x[t]);                                                        \
            b = L##_norm(L##_pairmax(s0, s1));                                                                                                                 \
        }                                                                                                                                                      \
        xst_t r;                                                                                                                                               \
        L##_store(b, r.v);                                                                                                                                     \
        return r;                                                                                                                                              \
    }

FIXED_KERNEL(xn, nl, opennmsmodem_nl)
FIXED_KERNEL(xs, sl, opennmsmodem_sl)

#define KT xk_t
#define V int16_t
#define ST xst_t
#define K_TERM(s) x_term(s)
#define K_ZERO(s) x_zero(s)
#define K_ADD(a, b) ((int16_t) ((a) + (b)))

#define ENG engine_fixed_native
#define CT xn_cell
#define K_ALPHA xn_alpha
#define K_BETA xn_beta
#include "turbo_engine.h"
#undef ENG
#undef CT
#undef K_ALPHA
#undef K_BETA

#define ENG engine_fixed_scalar
#define CT xs_cell
#define K_ALPHA xs_alpha
#define K_BETA xs_beta
#include "turbo_engine.h"
#undef ENG
#undef CT
#undef K_ALPHA
#undef K_BETA

static void fixed_params(const opennmsmodem_turbo_split *sp, double scale, xk_t *k) {
    size_t t_len = sp->k + 3;
    size_t n = 3 * t_len;
    double sum = 0.0;
    for (size_t i = 0; i < t_len; i++)
        sum += fabs(sp->ls[i]);
    for (size_t i = 0; i < t_len; i++)
        sum += fabs(sp->lp1[i]);
    for (size_t i = 0; i < t_len; i++)
        sum += fabs(sp->lp2[i]);
    double mean = sum / (double) (n ? n : 1) + 1e-12;
    k->sc = X_TARGET / mean;
    k->es = (int32_t) round(scale * 64.0);
}

static int16_t *quant(const xk_t *k, const double *v, size_t n) {
    int16_t *q = opennmsmodem_malloc((n ? n : 1) * sizeof *q);
    for (size_t i = 0; i < n; i++) {
        double r = opennmsmodem_clamp(round(v[i] * k->sc), -127.0, 127.0);
        q[i] = (int16_t) (r == r ? r : 0.0);
    }
    return q;
}

static size_t run_fixed(bool native, const opennmsmodem_turbo_split *sp, const uint32_t *perm, size_t iters, double scale, const opennmsmodem_crc_check *early,
                        size_t min_iters, uint8_t *bits) {
    pthread_once(&trellis_once, build_trellis);
    xk_t k;
    fixed_params(sp, scale, &k);
    size_t t_len = sp->k + 3;
    int16_t *ls0 = quant(&k, sp->ls, t_len), *ls1 = quant(&k, sp->ls2, t_len);
    int16_t *lp0 = quant(&k, sp->lp1, t_len), *lp1 = quant(&k, sp->lp2, t_len);
    size_t ran = native ? engine_fixed_native(&k, ls0, ls1, lp0, lp1, perm, sp->k, iters, early, min_iters, bits)
                        : engine_fixed_scalar(&k, ls0, ls1, lp0, lp1, perm, sp->k, iters, early, min_iters, bits);
    opennmsmodem_free(ls0);
    opennmsmodem_free(ls1);
    opennmsmodem_free(lp0);
    opennmsmodem_free(lp1);
    return ran;
}

size_t opennmsmodem_turbo_decode(opennmsmodem_turbo_kind kind, const opennmsmodem_turbo_split *sp, const uint32_t *perm, size_t iters, double scale,
                                 const opennmsmodem_crc_check *early, size_t min_iters, uint8_t *bits) {
    pthread_once(&trellis_once, build_trellis);
    if (kind == OPENNMSMODEM_TURBO_FIXED)
        return run_fixed(true, sp, perm, iters, scale, early, min_iters, bits);
    fk_t k = {scale};
    return engine_float(&k, sp->ls, sp->ls2, sp->lp1, sp->lp2, perm, sp->k, iters, early, min_iters, bits);
}

opennmsmodem_frame_out opennmsmodem_decode_frame(opennmsmodem_turbo_kind kind, const opennmsmodem_rtab *t, size_t k, size_t n, size_t p, const uint8_t *white,
                                                 bool early, const double *llr_tx, size_t nllr) {
    if (nllr != t->nchan) {
        opennmsmodem_fatal("demapper produced %zu LLRs for a %zu-bit frame", nllr, t->nchan);
    }
    double *soft = opennmsmodem_calloc(n ? n : 1, sizeof *soft);
    for (size_t i = 0; i < t->nchan; i++)
        soft[t->chan[i]] = llr_tx[i];
    opennmsmodem_turbo_split sp;
    opennmsmodem_turbo_split_make(soft, t->turbo, k, p, &sp);
    opennmsmodem_crc_check check = {white, k / 8};
    uint8_t *bits = opennmsmodem_malloc(k ? k : 1);
    size_t it = opennmsmodem_turbo_decode(kind, &sp, t->turbo, OPENNMSMODEM_TURBO_ITERATIONS, OPENNMSMODEM_TURBO_EXTRINSIC, early ? &check : NULL,
                                          OPENNMSMODEM_TURBO_MIN_ITERATIONS, bits);
    opennmsmodem_frame_out out;
    out.n = k / 8;
    out.bytes = opennmsmodem_malloc(out.n ? out.n : 1);
    opennmsmodem_crc_check_bytes(&check, bits, out.bytes);
    out.ok = opennmsmodem_crc_ok(out.bytes, out.n);
    out.iterations = it;
    opennmsmodem_free(bits);
    opennmsmodem_turbo_split_free(&sp);
    opennmsmodem_free(soft);
    return out;
}
