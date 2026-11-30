/// @file hf_constellation.c
/// @brief Constellations of the HF modem.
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

#include <pthread.h>

static pthread_once_t once = PTHREAD_ONCE_INIT;
static cpx *hf_tab[6];
static size_t hf_len[6];

static void build(void) {
    static const double qam16[4] = {-0.7778175, -0.2592725, 0.7778175, 0.2592725};
    static const double qam32[3] = {0.2121320, 0.6363961, 1.0606602};
    const double h = 0.70710678118654752440;
    hf_len[1] = 2;
    hf_tab[1] = opennmsmodem_malloc(2 * sizeof(cpx));
    hf_tab[1][0] = CMPLX(1.0, 0.0);
    hf_tab[1][1] = CMPLX(-1.0, 0.0);
    hf_len[2] = 4;
    hf_tab[2] = opennmsmodem_malloc(4 * sizeof(cpx));
    hf_tab[2][0] = CMPLX(1.0, 0.0);
    hf_tab[2][1] = CMPLX(0.0, 1.0);
    hf_tab[2][2] = CMPLX(0.0, -1.0);
    hf_tab[2][3] = CMPLX(-1.0, 0.0);
    hf_len[3] = 8;
    hf_tab[3] = opennmsmodem_malloc(8 * sizeof(cpx));
    const cpx p8[8] = {CMPLX(1.0, 0.0), CMPLX(h, h), CMPLX(-h, h), CMPLX(0.0, 1.0), CMPLX(h, -h), CMPLX(0.0, -1.0), CMPLX(-1.0, 0.0), CMPLX(-h, -h)};
    memcpy(hf_tab[3], p8, sizeof p8);
    hf_len[4] = 16;
    hf_tab[4] = opennmsmodem_malloc(16 * sizeof(cpx));
    for (int v = 0; v < 16; v++)
        hf_tab[4][v] = CMPLX(qam16[v >> 2], qam16[v & 3]);
    hf_len[5] = 32;
    hf_tab[5] = opennmsmodem_malloc(32 * sizeof(cpx));
    static const int base_iq[8][2] = {{0, 0}, {1, 0}, {1, 2}, {2, 0}, {0, 1}, {1, 1}, {0, 2}, {2, 1}};
    for (int k = 0; k < 8; k++) {
        cpx z = CMPLX(qam32[base_iq[k][0]], qam32[base_iq[k][1]]);
        hf_tab[5][k] = z;
        hf_tab[5][8 + k] = conj(z);
        hf_tab[5][16 + k] = -conj(z);
        hf_tab[5][24 + k] = -z;
    }
}

void opennmsmodem_hf_constellation_cache_free(void) {
    for (size_t i = 0; i < OPENNMSMODEM_LEN(hf_tab); i++) {
        opennmsmodem_free(hf_tab[i]);
        hf_tab[i] = NULL;
        hf_len[i] = 0;
    }
    once = (pthread_once_t) PTHREAD_ONCE_INIT;
}

const cpx *opennmsmodem_hf_constellation(uint32_t bps, size_t *len) {
    pthread_once(&once, build);
    if (bps >= 6 || !hf_tab[bps]) {
        *len = 0;
        return NULL;
    }
    *len = hf_len[bps];
    return hf_tab[bps];
}
