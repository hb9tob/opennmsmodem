/**
 * @file fec.h
 * @brief Channel coding of the transmitter: bit expansion, whitening, the rate-1/3 punctured turbo encoder and
 *        the channel interleaver.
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

#ifndef LIBMODEMCOMMON_FEC_H
#define LIBMODEMCOMMON_FEC_H

#include "opennmsmodem_common.h"

/**
 * @brief Expands bytes MSB first into k bits, zero padded.
 * @param frame Bytes.
 * @param n Number of bytes.
 * @param k Number of bits wanted.
 * @return k bits, released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_frame_bits(const uint8_t *frame, size_t n, size_t k);

/**
 * @brief XORs bits with a whitening sequence.
 * @param bits Bits, modified in place.
 * @param n Number of bits.
 * @param w Whitening sequence of at least n bits.
 */
void opennmsmodem_whiten(uint8_t *bits, size_t n, const uint8_t *w);

/**
 * @brief Turbo encoder: two 8-state recursive systematic coders, punctured with period p, trellis terminated.
 * @param info Information bits.
 * @param k Number of information bits.
 * @param perm Turbo interleaver of k entries.
 * @param p Puncturing period.
 * @param n Output length (coded bits per frame, zero padded).
 * @return n coded bits, released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_turbo_encode(const uint8_t *info, size_t k, const uint32_t *perm, uint32_t p, size_t n);

/**
 * @brief Channel interleaver: out[i] = coded[chan[i]].
 * @param coded Coded bits.
 * @param chan Interleaver.
 * @param n Number of bits.
 * @return n interleaved bits, released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_interleave(const uint8_t *coded, const uint32_t *chan, size_t n);

#endif // LIBMODEMCOMMON_FEC_H
