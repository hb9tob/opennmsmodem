/// @file rnd.c
/// @brief VB6-compatible 24-bit linear congruential generator: state = state * 0xFD43FD + 0xC39EC3 (mod 2^24).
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

#include "rnd.h"

#define MASK 0xFFFFFFu
#define MUL 0xFD43FDu
#define INC 0xC39EC3u

// Multiplicative inverse of MUL modulo 2^24.
#define MUL_INV 0x093155u
_Static_assert(((MUL * MUL_INV) & MASK) == 1u, "MUL_INV must invert MUL modulo 2^24");

static float value(const opennmsmodem_rnd *r) {
    return (float) r->state / 16777216.0f;
}

opennmsmodem_rnd opennmsmodem_rnd_new(void) {
    opennmsmodem_rnd r = {OPENNMSMODEM_RND_START_STATE};
    return r;
}

opennmsmodem_rnd opennmsmodem_rnd_stream(double seed) {
    opennmsmodem_rnd r = opennmsmodem_rnd_new();
    opennmsmodem_rnd_rnd(&r, -1.0f);
    opennmsmodem_rnd_randomize(&r, seed);
    return r;
}

void opennmsmodem_rnd_advance(opennmsmodem_rnd *r) {
    r->state = (r->state * MUL + INC) & MASK;
}

float opennmsmodem_rnd_rnd(opennmsmodem_rnd *r, float x) {
    if (x < 0.0f) {
        uint32_t b;
        memcpy(&b, &x, sizeof b);
        r->state = (b + (b >> 24)) & MASK;
    }
    if (x != 0.0f)
        opennmsmodem_rnd_advance(r);
    return value(r);
}

float opennmsmodem_rnd_next(opennmsmodem_rnd *r) {
    opennmsmodem_rnd_advance(r);
    return value(r);
}

void opennmsmodem_rnd_randomize(opennmsmodem_rnd *r, double d) {
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    uint32_t hi = (uint32_t) (bits >> 32);
    uint32_t mid = ((hi & 0xFFFFu) ^ (hi >> 16)) & 0xFFFFu;
    r->state = (r->state & 0xFF0000FFu) | (mid << 8);
}

uint32_t opennmsmodem_rnd_draw(opennmsmodem_rnd *r, uint32_t m) {
    float v = opennmsmodem_rnd_next(r) * (float) m;
    return (uint32_t) v;
}

uint32_t opennmsmodem_rnd_int(opennmsmodem_rnd *r, uint32_t n) {
    return opennmsmodem_rnd_draw(r, n + 1);
}

void opennmsmodem_rnd_seed_wide(opennmsmodem_rnd *r, uint64_t x) {
    opennmsmodem_rnd_rnd(r, -1.0f);
    opennmsmodem_rnd_randomize(r, (double) (x % 32768));
    uint64_t steps = x / 32768;
    for (uint64_t i = 0; i <= steps; i++)
        opennmsmodem_rnd_advance(r);
}
