/**
 * @file fft.h
 * @brief In-place complex FFT for power-of-two sizes with cached, immutable plans.
 *
 * Forward transforms use e^(-i 2 pi k n / N) and neither direction is normalised.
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

#ifndef LIBMODEMCOMMON_FFT_H
#define LIBMODEMCOMMON_FFT_H

#include "opennmsmodem_common.h"

/** @brief Precomputed transform of one size and direction (shared and read-only once built). */
typedef struct opennmsmodem_fft opennmsmodem_fft;

/**
 * @brief Returns the cached plan for a size and direction, building it on first use (thread-safe).
 * @param n Transform size, a power of two between 2 and 65536.
 * @param inverse True for the inverse direction (e^(+i...)).
 * @return Plan, valid until opennmsmodem_fft_cache_free().
 */
const opennmsmodem_fft *opennmsmodem_fft_get(size_t n, bool inverse);

/**
 * @brief Releases every cached plan.
 *
 * Plans returned earlier by opennmsmodem_fft_get() become invalid, and no thread may be using one while this runs.
 */
void opennmsmodem_fft_cache_free(void);

/**
 * @brief Size of a plan.
 * @param p Plan.
 * @return Transform size.
 */
size_t opennmsmodem_fft_len(const opennmsmodem_fft *p);

/**
 * @brief Transforms a buffer in place.
 * @param p Plan.
 * @param x Buffer of opennmsmodem_fft_len(p) samples.
 */
void opennmsmodem_fft_run(const opennmsmodem_fft *p, cpx *x);

#endif // LIBMODEMCOMMON_FFT_H
