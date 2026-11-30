/// @file fft.c
/// @brief Iterative radix-2 FFT with bit-reversal permutation and per-plan twiddle tables.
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

#include "fft.h"

#include <pthread.h>

struct opennmsmodem_fft {
    size_t n;
    unsigned log2n;
    uint32_t *rev;
    cpx *tw;
};

#define MAX_LOG2 16

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static opennmsmodem_fft *plans[2][MAX_LOG2 + 1];

static opennmsmodem_fft *build(size_t n, unsigned lg, bool inverse) {
    opennmsmodem_fft *p = opennmsmodem_calloc(1, sizeof *p);
    p->n = n;
    p->log2n = lg;
    p->rev = opennmsmodem_malloc(n * sizeof *p->rev);
    for (size_t i = 0; i < n; i++) {
        uint32_t r = 0;
        for (unsigned b = 0; b < lg; b++)
            if (i & ((size_t) 1 << b))
                r |= 1u << (lg - 1 - b);
        p->rev[i] = r;
    }
    p->tw = opennmsmodem_malloc((n / 2 + 1) * sizeof *p->tw);
    double s = inverse ? 1.0 : -1.0;
    for (size_t k = 0; k <= n / 2; k++) {
        double a = 2.0 * M_PI * (double) k / (double) n;
        p->tw[k] = CMPLX(cos(a), s * sin(a));
    }
    return p;
}

const opennmsmodem_fft *opennmsmodem_fft_get(size_t n, bool inverse) {
    unsigned lg = 0;
    while (((size_t) 1 << lg) < n)
        lg++;
    if (((size_t) 1 << lg) != n || lg == 0 || lg > MAX_LOG2) {
        opennmsmodem_fatal("no FFT of size %zu", n);
    }
    pthread_mutex_lock(&lock);
    opennmsmodem_fft *p = plans[inverse][lg];
    if (!p) {
        p = build(n, lg, inverse);
        plans[inverse][lg] = p;
    }
    pthread_mutex_unlock(&lock);
    return p;
}

void opennmsmodem_fft_cache_free(void) {
    pthread_mutex_lock(&lock);
    for (size_t d = 0; d < OPENNMSMODEM_LEN(plans); d++)
        for (size_t lg = 0; lg < OPENNMSMODEM_LEN(plans[d]); lg++) {
            opennmsmodem_fft *p = plans[d][lg];
            if (p) {
                opennmsmodem_free(p->rev);
                opennmsmodem_free(p->tw);
                opennmsmodem_free(p);
                plans[d][lg] = NULL;
            }
        }
    pthread_mutex_unlock(&lock);
}

size_t opennmsmodem_fft_len(const opennmsmodem_fft *p) {
    return p->n;
}

void opennmsmodem_fft_run(const opennmsmodem_fft *p, cpx *x) {
    size_t n = p->n;
    for (size_t i = 0; i < n; i++) {
        size_t j = p->rev[i];
        if (j > i) {
            cpx t = x[i];
            x[i] = x[j];
            x[j] = t;
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        size_t half = len >> 1, step = n / len;
        for (size_t i = 0; i < n; i += len) {
            cpx *a = x + i, *b = x + i + half;
            for (size_t k = 0; k < half; k++) {
                cpx w = p->tw[k * step];
                double br = creal(b[k]), bi = cimag(b[k]), wr = creal(w), wi = cimag(w);
                double tr = br * wr - bi * wi, ti = br * wi + bi * wr;
                double ar = creal(a[k]), ai = cimag(a[k]);
                a[k] = CMPLX(ar + tr, ai + ti);
                b[k] = CMPLX(ar - tr, ai - ti);
            }
        }
    }
}
