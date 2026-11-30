/// @file fec.c
/// @brief Transmit-side channel coding: bit expansion, whitening, rate-1/3 punctured turbo encoder and channel
///        interleaver.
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

#include "fec.h"

uint8_t *opennmsmodem_frame_bits(const uint8_t *frame, size_t n, size_t k) {
    uint8_t *bits = opennmsmodem_calloc(k ? k : 1, 1);
    for (size_t i = 0; i < n && 8 * i < k; i++)
        for (int b = 0; b < 8 && 8 * i + (size_t) b < k; b++)
            bits[8 * i + (size_t) b] = (frame[i] >> (7 - b)) & 1;
    return bits;
}

void opennmsmodem_whiten(uint8_t *bits, size_t n, const uint8_t *w) {
    for (size_t i = 0; i < n; i++)
        bits[i] ^= w[i];
}

static void rsc(const uint8_t *in, const uint32_t *perm, size_t k, uint8_t *x, uint8_t *p) {
    uint8_t r0 = 0, r1 = 0, r2 = 0;
    for (size_t t = 0; t < k + 3; t++) {
        uint8_t u;
        if (t < k)
            u = perm ? in[perm[t]] : in[t];
        else
            u = r0 ^ r1;
        uint8_t a = u ^ r0 ^ r1;
        x[t] = u;
        p[t] = a ^ r2 ^ r0;
        r0 = r1;
        r1 = r2;
        r2 = a;
    }
}

uint8_t *opennmsmodem_turbo_encode(const uint8_t *info, size_t k, const uint32_t *perm, uint32_t p, size_t n) {
    uint8_t *x1 = opennmsmodem_malloc(k + 3), *p1 = opennmsmodem_malloc(k + 3), *x2 = opennmsmodem_malloc(k + 3), *p2 = opennmsmodem_malloc(k + 3);
    rsc(info, NULL, k, x1, p1);
    rsc(info, perm, k, x2, p2);
    size_t cap = OPENNMSMODEM_MAX(n, 3 * k + 12);
    uint8_t *out = opennmsmodem_calloc(cap ? cap : 1, 1);
    size_t o = 0;
    for (size_t t = 0; t < k; t++) {
        out[o++] = x1[t];
        if (p == 1 || t % p == 0)
            out[o++] = p1[t];
        if (p == 1 || t % p == p / 2)
            out[o++] = p2[t];
    }
    for (size_t t = k; t < k + 3; t++) {
        out[o++] = x1[t];
        out[o++] = p1[t];
        out[o++] = x2[t];
        out[o++] = p2[t];
    }
    if (o > n) {
        opennmsmodem_fatal("turbo output %zu exceeds N %zu", o, n);
    }
    opennmsmodem_free(x1);
    opennmsmodem_free(p1);
    opennmsmodem_free(x2);
    opennmsmodem_free(p2);
    return out;
}

uint8_t *opennmsmodem_interleave(const uint8_t *coded, const uint32_t *chan, size_t n) {
    uint8_t *out = opennmsmodem_malloc(n ? n : 1);
    for (size_t i = 0; i < n; i++)
        out[i] = coded[chan[i]];
    return out;
}
