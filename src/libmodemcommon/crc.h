/**
 * @file crc.h
 * @brief CRC-16/GENIBUS used to protect every VARA frame.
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

#ifndef LIBMODEMCOMMON_CRC_H
#define LIBMODEMCOMMON_CRC_H

#include "opennmsmodem_common.h"

/**
 * @brief CRC-16/GENIBUS (poly 0x1021, init 0xFFFF, final xor 0xFFFF, no reflection).
 * @param data Bytes.
 * @param n Number of bytes.
 * @return CRC value (check value of "123456789" is 0xD64E).
 */
uint16_t opennmsmodem_crc16_genibus(const uint8_t *data, size_t n);

/**
 * @brief Checks that the last two bytes of a frame are the big-endian CRC of the rest.
 * @param frame Frame bytes.
 * @param n Frame length (at least 3 for a valid frame).
 * @return True when the CRC matches.
 */
bool opennmsmodem_crc_ok(const uint8_t *frame, size_t n);

/**
 * @brief Appends the big-endian CRC of the first n bytes of a frame.
 * @param frame Frame bytes; the two bytes after the first n receive the CRC.
 * @param n Length of the covered bytes.
 */
void opennmsmodem_crc_seal(uint8_t *frame, size_t n);

#endif // LIBMODEMCOMMON_CRC_H
