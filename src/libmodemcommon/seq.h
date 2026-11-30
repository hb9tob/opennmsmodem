/**
 * @file seq.h
 * @brief Whitening bit sequence shared by the transmitter and the receiver of both modes.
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

#ifndef LIBMODEMCOMMON_SEQ_H
#define LIBMODEMCOMMON_SEQ_H

#include "opennmsmodem_common.h"

#define OPENNMSMODEM_WHITENING_LEN 150000 ///< Length of a whitening sequence in bits.

/**
 * @brief Builds the whitening bit sequence of a mode.
 * @param seed Randomize seed of the mode.
 * @return OPENNMSMODEM_WHITENING_LEN bits (0 or 1), released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_whitening(double seed);

#endif // LIBMODEMCOMMON_SEQ_H
