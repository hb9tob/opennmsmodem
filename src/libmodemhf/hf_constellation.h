/**
 * @file hf_constellation.h
 * @brief Constellations of the HF modem.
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

#ifndef LIBMODEMHF_HF_CONSTELLATION_H
#define LIBMODEMHF_HF_CONSTELLATION_H

#include "opennmsmodem_common.h"

/**
 * @brief HF constellation for a number of bits per symbol.
 * @param bps Bits per symbol (1..5).
 * @param len Receives the number of points (2^bps, 0 for an unknown size).
 * @return Points, valid until opennmsmodem_hf_constellation_cache_free().
 */
const cpx *opennmsmodem_hf_constellation(uint32_t bps, size_t *len);

/**
 * @brief Releases the HF constellation tables.
 *
 * The tables are built again on the next use. Every pointer returned by opennmsmodem_hf_constellation() becomes invalid, and no
 * thread may be using them while this runs.
 */
void opennmsmodem_hf_constellation_cache_free(void);

#endif // LIBMODEMHF_HF_CONSTELLATION_H
