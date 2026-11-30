/// @file fm_constellation.c
/// @brief Constellations of the FM modem.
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

#include "fm_constellation.h"

#include <pthread.h>

static pthread_once_t once = PTHREAD_ONCE_INIT;
static cpx *fm_tab[9];
static size_t fm_len[9];

static uint32_t ginv(uint32_t n) {
    for (uint32_t s = 1; s < 8; s <<= 1)
        n ^= n >> s;
    return n;
}

static double amp(double p, double l, int x) {
    return (double) (float) (p * (double) x / (l * sqrt(2.0)));
}

static cpx *square(uint32_t bps, double p, double l) {
    uint32_t h = bps / 2;
    uint32_t m = (1u << h) - 1;
    cpx *t = opennmsmodem_malloc(((size_t) 1 << bps) * sizeof *t);
    for (uint32_t v = 0; v < (1u << bps); v++) {
        int ci = 2 * (int) ginv(v >> h) - (int) m;
        int cq = 2 * (int) ginv(v & m) - (int) m;
        t[v] = CMPLX(amp(p, l, ci), amp(p, l, cq));
    }
    return t;
}

static cpx signed_pt(uint32_t v, uint32_t si, uint32_t sq, int x, int y, double p, double l) {
    int sx = (v & si) ? -x : x;
    int sy = (v & sq) ? -y : y;
    return CMPLX(amp(p, l, sx), amp(p, l, sy));
}

static uint32_t bit(uint32_t v, uint32_t b) {
    return (v >> b) & 1;
}

static void build(void) {
    const double a = (double) (float) 0.70710678118654752440;
    fm_len[1] = 2;
    fm_tab[1] = opennmsmodem_malloc(2 * sizeof(cpx));
    fm_tab[1][0] = CMPLX(1.0, 0.0);
    fm_tab[1][1] = CMPLX(-1.0, 0.0);
    fm_len[2] = 4;
    fm_tab[2] = opennmsmodem_malloc(4 * sizeof(cpx));
    fm_tab[2][0] = CMPLX(1.0, 0.0);
    fm_tab[2][1] = CMPLX(0.0, 1.0);
    fm_tab[2][2] = CMPLX(0.0, -1.0);
    fm_tab[2][3] = CMPLX(-1.0, 0.0);
    static const int q8[8][2] = {{-1, -1}, {-1, 0}, {0, -1}, {-1, 1}, {1, 0}, {1, 1}, {1, -1}, {0, 1}};
    fm_len[3] = 8;
    fm_tab[3] = opennmsmodem_malloc(8 * sizeof(cpx));
    for (int k = 0; k < 8; k++)
        fm_tab[3][k] = CMPLX(a * (double) q8[k][0], a * (double) q8[k][1]);
    fm_len[4] = 16;
    fm_tab[4] = square(4, 1.1, 3.0);
    static const int q32[8][2] = {{1, 1}, {3, 1}, {3, 5}, {5, 1}, {1, 3}, {3, 3}, {1, 5}, {5, 3}};
    fm_len[5] = 32;
    fm_tab[5] = opennmsmodem_malloc(32 * sizeof(cpx));
    for (uint32_t v = 0; v < 32; v++)
        fm_tab[5][v] = signed_pt(v, 16, 8, q32[v & 7][0], q32[v & 7][1], 1.5, 5.0);
    fm_len[6] = 64;
    fm_tab[6] = square(6, 1.6, 7.0);
    fm_len[7] = 128;
    fm_tab[7] = opennmsmodem_malloc(128 * sizeof(cpx));
    for (uint32_t v = 0; v < 128; v++) {
        int x = 2 * (int) ginv(bit(v, 3) << 2 | bit(v, 2) << 1 | bit(v, 0)) + 1;
        int y = 2 * (int) ginv(bit(v, 4) << 1 | bit(v, 1)) + 1;
        if (x >= 13) {
            if (y <= 3) {
                x -= 8;
                y += 8;
            } else {
                x = 16 - x;
                y = 16 - y;
            }
        }
        fm_tab[7][v] = signed_pt(v, 64, 32, x, y, 1.8, 11.0);
    }
    fm_len[8] = 256;
    fm_tab[8] = opennmsmodem_malloc(256 * sizeof(cpx));
    for (uint32_t v = 0; v < 256; v++) {
        int x = 2 * (int) ginv(bit(v, 4) << 2 | bit(v, 2) << 1 | bit(v, 0)) + 1;
        int y = 2 * (int) ginv(bit(v, 5) << 2 | bit(v, 3) << 1 | bit(v, 1)) + 1;
        fm_tab[8][v] = signed_pt(v, 128, 64, x, y, 1.7, 15.0);
    }
}

void opennmsmodem_fm_constellation_cache_free(void) {
    for (size_t i = 0; i < OPENNMSMODEM_LEN(fm_tab); i++) {
        opennmsmodem_free(fm_tab[i]);
        fm_tab[i] = NULL;
        fm_len[i] = 0;
    }
    once = (pthread_once_t) PTHREAD_ONCE_INIT;
}

const cpx *opennmsmodem_fm_constellation(uint32_t bps, size_t *len) {
    pthread_once(&once, build);
    if (bps >= 9 || !fm_tab[bps]) {
        *len = 0;
        return NULL;
    }
    *len = fm_len[bps];
    return fm_tab[bps];
}
