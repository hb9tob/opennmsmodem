/**
 * @file runtime.h
 * @brief Run-time helpers of the program: the sound-card sample grid and the per-run seed.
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

#ifndef MAINMODEM_RUNTIME_H
#define MAINMODEM_RUNTIME_H

#include "opennmsmodem_common.h"

/**
 * @brief Quantises a sample to the 16-bit grid of the sound card, rounding ties to even.
 * @param x Sample in [-1, 1] (clamped).
 * @return Sample on the grid k / 32767.
 */
double opennmsmodem_quantise(double x);

/**
 * @brief A 64-bit value that differs between runs of the program, for seeding a PRNG.
 *
 * Mixes the wall-clock time and the process ID with FNV-1a, so two instances started around the same moment on the
 * same host still draw independent values; it is not a cryptographic random source.
 *
 * @return A seed suitable for opennmsmodem_xorshift_new().
 */
uint64_t opennmsmodem_runtime_seed(void);

#endif // MAINMODEM_RUNTIME_H
