/**
 * @file rnd.h
 * @brief VB6-compatible 24-bit linear congruential generator (Rnd / Randomize semantics) used to derive every
 *        table, codebook and scrambling sequence of the VARA waveforms.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 *
 * @par Origin
 * Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
 * credited here out of respect for the original author.
 */

#ifndef LIBMODEMCOMMON_RND_H
#define LIBMODEMCOMMON_RND_H

#include "opennmsmodem_common.h"

/** @brief Initial state of the generator before any seeding. */
#define OPENNMSMODEM_RND_START_STATE 0x050000u

/**
 * @brief Random draw callback.
 * @param ctx Opaque context given by the caller together with the callback.
 * @param m Exclusive upper bound of the value.
 * @return A value in [0, m).
 */
typedef uint32_t (*opennmsmodem_rand_fn)(void *ctx, uint32_t m);

/** @brief Generator state (24 significant bits). */
typedef struct {
    uint32_t state; ///< Current 24-bit state.
} opennmsmodem_rnd;

/**
 * @brief Returns a generator in its initial state.
 * @return Generator with state OPENNMSMODEM_RND_START_STATE.
 */
opennmsmodem_rnd opennmsmodem_rnd_new(void);

/**
 * @brief Returns a generator reseeded the way the VARA tables are: Rnd(-1) followed by Randomize(seed).
 * @param seed Randomize argument.
 * @return Seeded generator.
 */
opennmsmodem_rnd opennmsmodem_rnd_stream(double seed);

/**
 * @brief VB6 Rnd(x): a negative x reseeds from the float bits, a non-zero x advances.
 * @param r Generator.
 * @param x Argument.
 * @return Current value in [0, 1).
 */
float opennmsmodem_rnd_rnd(opennmsmodem_rnd *r, float x);

/**
 * @brief Advances and returns the next value in [0, 1).
 * @param r Generator.
 * @return Next value.
 */
float opennmsmodem_rnd_next(opennmsmodem_rnd *r);

/**
 * @brief VB6 Randomize(d): mixes the high word of the double into bits 8..23 of the state.
 * @param r Generator.
 * @param d Seed value.
 */
void opennmsmodem_rnd_randomize(opennmsmodem_rnd *r, double d);

/**
 * @brief Draws Int(Rnd * m) with single-precision arithmetic.
 * @param r Generator.
 * @param m Range (exclusive upper bound).
 * @return Value in [0, m).
 */
uint32_t opennmsmodem_rnd_draw(opennmsmodem_rnd *r, uint32_t m);

/**
 * @brief Draws Int(Rnd * (n + 1)).
 * @param r Generator.
 * @param n Inclusive upper bound.
 * @return Value in [0, n].
 */
uint32_t opennmsmodem_rnd_int(opennmsmodem_rnd *r, uint32_t n);

/**
 * @brief Seeds the way VARA derives per-link sequences: Rnd(-1), Randomize(x mod 32768), then x / 32768 + 1 steps.
 * @param r Generator.
 * @param x Seed value.
 */
void opennmsmodem_rnd_seed_wide(opennmsmodem_rnd *r, uint64_t x);

/**
 * @brief Advances the state by one step.
 * @param r Generator.
 */
void opennmsmodem_rnd_advance(opennmsmodem_rnd *r);

#endif // LIBMODEMCOMMON_RND_H
