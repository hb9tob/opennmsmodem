/**
 * @file symbol_bits.h
 * @brief Reading of the bits of a symbol from a bit array, shared by the transmitters of both modes.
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

#ifndef LIBMODEMCOMMON_SYMBOL_BITS_H
#define LIBMODEMCOMMON_SYMBOL_BITS_H

#include "opennmsmodem_common.h"

/**
 * @brief Reads n bits MSB first from a bit array, treating bits past the end as zero.
 * @param tx Bits (0 or 1).
 * @param ntx Number of bits.
 * @param ptr Read position, advanced by n.
 * @param n Number of bits.
 * @return The n bits read, the first one in the most significant position.
 */
size_t opennmsmodem_take_bits(const uint8_t *tx, size_t ntx, size_t *ptr, uint32_t n);

#endif // LIBMODEMCOMMON_SYMBOL_BITS_H
