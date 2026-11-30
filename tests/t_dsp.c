/// @file t_dsp.c
/// @brief t_dsp: edge cases of the physical-layer helpers: a front end shared by two receivers, the median of empty, odd and even arrays, HF and FM frames
///        built from an empty payload, and the parallel loop with and without its worker threads (run it under
///        -DOPENNMSMODEM_SANITIZE=address,undefined and thread to catch invalid reads, null-pointer copies and races).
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

#include <stdio.h>
#include <string.h>

#include "demap.h"
#include "dsp.h"
#include "frontend.h"
#include "mem.h"
#include "modem_features.h"
#if OPENNMSMODEM_HAVE_FM
#include "fm_frame.h"
#endif
#if OPENNMSMODEM_HAVE_HF
#include "hf_frame.h"
#endif

#define FRAME_LEN 32

static int failures;

#define CHECK(c)                                                                                                                                               \
    do {                                                                                                                                                       \
        if (!(c)) {                                                                                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                                                                \
            failures++;                                                                                                                                        \
        }                                                                                                                                                      \
    } while (0)

static void median(void) {
    const double odd[] = {5.0, -1.0, 3.0}, even[] = {4.0, 1.0, 3.0, 2.0}, one[] = {7.5};
    CHECK(opennmsmodem_median(NULL, 0) == 0.0);
    CHECK(opennmsmodem_median(one, 0) == 0.0);
    CHECK(opennmsmodem_median(one, 1) == 7.5);
    CHECK(opennmsmodem_median(odd, 3) == 3.0);
    CHECK(opennmsmodem_median(even, 4) == 2.5);
}

static void frames(void) {
    uint8_t a[FRAME_LEN + 2], b[FRAME_LEN + 2];
    memset(a, 0xAA, sizeof a);
    memset(b, 0x55, sizeof b);
    const uint8_t none = 0;
#if OPENNMSMODEM_HAVE_HF
    opennmsmodem_hf_control ctrl = {0, false, 0};
    opennmsmodem_build_frame(FRAME_LEN, NULL, 0, ctrl, false, 0, 0x33, a);
    opennmsmodem_build_frame(FRAME_LEN, &none, 0, ctrl, false, 0, 0x33, b);
    CHECK(!memcmp(a, b, FRAME_LEN));
    CHECK(a[0] == OPENNMSMODEM_TERMINATOR);
    opennmsmodem_build_frame(FRAME_LEN, NULL, 0, ctrl, true, 9, 0x33, a);
    opennmsmodem_build_frame(FRAME_LEN, &none, 0, ctrl, true, 9, 0x33, b);
    CHECK(!memcmp(a, b, FRAME_LEN));
#endif // OPENNMSMODEM_HAVE_HF
#if OPENNMSMODEM_HAVE_FM
    opennmsmodem_fm_trailer t;
    memset(&t, 0, sizeof t);
    memset(a, 0xAA, sizeof a);
    memset(b, 0x55, sizeof b);
    opennmsmodem_fm_build_data(1, FRAME_LEN, NULL, 0, false, 0, false, t, a);
    opennmsmodem_fm_build_data(1, FRAME_LEN, &none, 0, false, 0, false, t, b);
    CHECK(!memcmp(a, b, FRAME_LEN));
#endif // OPENNMSMODEM_HAVE_FM
}

#define PAR_ITEMS 1000

static void square(void *ctx, size_t i) {
    ((double *) ctx)[i] = (double) i * (double) i;
}

static bool squares_ok(const double *v) {
    for (size_t i = 0; i < PAR_ITEMS; i++)
        if (v[i] != (double) i * (double) i)
            return false;
    return true;
}

static void parallel(void) {
    static double v[PAR_ITEMS];
    memset(v, 0, sizeof v);
    opennmsmodem_par_for(PAR_ITEMS, square, v);
    CHECK(squares_ok(v));
    opennmsmodem_par_start();
    opennmsmodem_par_start();
    for (int round = 0; round < 50; round++) {
        memset(v, 0, sizeof v);
        opennmsmodem_par_for(PAR_ITEMS, square, v);
        CHECK(squares_ok(v));
    }
    memset(v, 0, sizeof v);
    opennmsmodem_par_for(1, square, v);
    opennmsmodem_par_for(0, square, v);
    CHECK(v[0] == 0.0);
    opennmsmodem_par_stop();
    memset(v, 0, sizeof v);
    opennmsmodem_par_for(PAR_ITEMS, square, v);
    CHECK(squares_ok(v));
}

static int cmp_ref(const void *a, const void *b) {
    double x = *(const double *) a, y = *(const double *) b;
    return (x > y) - (x < y);
}

// The median and the selection agree with a full sort for random arrays with many equal values.
static void select_vs_sort(void) {
    uint32_t seed = 777;
    double v[700], s[700], w[700];
    for (size_t n = 1; n <= 700; n += (n < 40 ? 1 : 13)) {
        for (int round = 0; round < 6; round++) {
            for (size_t i = 0; i < n; i++) {
                seed = seed * 1664525u + 1013904223u;
                v[i] = round < 3 ? (double) (int) (seed >> 24) / 8.0 - 16.0 : (double) (int32_t) seed / 65536.0;
            }
            memcpy(s, v, n * sizeof *v);
            qsort(s, n, sizeof *s, cmp_ref);
            double want = n % 2 == 1 ? s[n / 2] : 0.5 * (s[n / 2 - 1] + s[n / 2]);
            CHECK(opennmsmodem_median(v, n) == want);
            size_t k = (size_t) (seed >> 8) % n;
            memcpy(w, v, n * sizeof *v);
            CHECK(opennmsmodem_select(w, n, k) == s[k]);
        }
    }
}

// The pruned nearest-point search returns what a scan of all points returns, ties included.
static void nearest_vs_scan(void) {
    static cpx qam16[16], qam64[64], qam256[256], psk8[8], odd[40];
    for (int i = 0; i < 16; i++)
        qam16[i] = CMPLX(2 * (i % 4) - 3, 2 * (i / 4) - 3);
    for (int i = 0; i < 64; i++)
        qam64[i] = CMPLX(2 * (i % 8) - 7, 2 * (i / 8) - 7);
    for (int i = 0; i < 256; i++)
        qam256[i] = CMPLX(0.25 * ((i * 7) % 16) - 1.9, 0.25 * (i / 16) - 1.9);
    for (int i = 0; i < 8; i++)
        psk8[i] = CMPLX(cos(0.7853981633974483 * i), sin(0.7853981633974483 * i));
    for (int i = 0; i < 40; i++)
        odd[i] = CMPLX((double) ((i * 5) % 7) - 3.0, (double) ((i * 3) % 5) - 2.0); // Many duplicate points.
    const cpx *sets[] = {qam16, qam64, qam256, psk8, odd};
    const size_t lens[] = {16, 64, 256, 8, 40};
    uint32_t seed = 4242;
    for (size_t t = 0; t < 5; t++) {
        const opennmsmodem_demapper *d = opennmsmodem_demapper_get(sets[t], lens[t]);
        for (int n = 0; n < 4000; n++) {
            seed = seed * 1664525u + 1013904223u;
            double re = (double) (int32_t) seed / 2147483648.0 * 9.0;
            seed = seed * 1664525u + 1013904223u;
            double im = (double) (int32_t) seed / 2147483648.0 * 9.0;
            if (n % 3 == 0) {
                re = floor(re); // Exactly on a column or a decision boundary: many equal distances.
                im = floor(im);
            }
            cpx z = CMPLX(re, im);
            size_t best = 0;
            double bd = INFINITY;
            for (size_t i = 0; i < lens[t]; i++) {
                double v = opennmsmodem_norm2(z - sets[t][i]);
                if (v < bd) {
                    bd = v;
                    best = i;
                }
            }
            double dist;
            size_t got = opennmsmodem_demapper_nearest(d, z, &dist);
            CHECK(got == best && dist == bd);
        }
        opennmsmodem_demapper_put(d);
    }
}

// A track with reserved room holds the same samples as one that grows on demand.
static void track_reserve(void) {
    opennmsmodem_track a, b;
    opennmsmodem_track_init(&a, sizeof(double), 100);
    opennmsmodem_track_init(&b, sizeof(double), 100);
    opennmsmodem_track_reserve(&b, 201);
    double v[7];
    for (int round = 0; round < 300; round++) {
        for (int i = 0; i < 7; i++)
            v[i] = round * 7 + i;
        opennmsmodem_track_append(&a, round * 7, v, 7);
        opennmsmodem_track_append(&b, round * 7, v, 7);
        CHECK(a.base == b.base && a.n == b.n);
        CHECK(a.n == 0 || !memcmp(a.buf, b.buf, a.n * sizeof(double)));
    }
    opennmsmodem_track_free(&a);
    opennmsmodem_track_free(&b);
}

// Two holders of one front end, fed the same blocks with the same serials, get exactly what a front end of their own gives.
static void shared_frontend(void) {
    opennmsmodem_frontend *own = opennmsmodem_frontend_new();
    opennmsmodem_frontend *shared = opennmsmodem_frontend_new();
    CHECK(opennmsmodem_frontend_pristine(shared));
    opennmsmodem_frontend_retain(shared);
    opennmsmodem_cpxv want = {0}, a = {0}, b = {0};
    double x[600];
    uint32_t seed = 12345;
    const size_t sizes[] = {480, 1, 7, 480, 0, 33, 480, 480, 5};
    uint64_t serial = 0;
    for (int round = 0; round < 40; round++) {
        size_t n = sizes[round % (sizeof sizes / sizeof *sizes)];
        for (size_t i = 0; i < n; i++) {
            seed = seed * 1664525u + 1013904223u;
            x[i] = (double) (int32_t) seed / 2147483648.0;
        }
        int64_t m_want = opennmsmodem_frontend_process(own, x, n, &want);
        serial++;
        int64_t m_a = opennmsmodem_frontend_process_shared(shared, serial, x, n, &a);
        int64_t m_b = opennmsmodem_frontend_process_shared(shared, serial, x, n, &b);
        CHECK(m_a == m_want && m_b == m_want);
        CHECK(a.n == want.n && b.n == want.n);
        if (a.n == want.n && b.n == want.n && want.n > 0) {
            CHECK(!memcmp(a.v, want.v, want.n * sizeof *want.v));
            CHECK(!memcmp(b.v, want.v, want.n * sizeof *want.v));
        }
    }
    CHECK(!opennmsmodem_frontend_pristine(shared));
    opennmsmodem_vec_free(&want);
    opennmsmodem_vec_free(&a);
    opennmsmodem_vec_free(&b);
    opennmsmodem_frontend_free(shared);
    opennmsmodem_frontend_free(shared);
    opennmsmodem_frontend_free(own);
}

int main(void) {
    mm_mem_install();
    shared_frontend();
    track_reserve();
    select_vs_sort();
    nearest_vs_scan();
    median();
    frames();
    parallel();
    printf("%s\n", failures ? "FAIL" : "pass");
    return failures ? 1 : 0;
}
