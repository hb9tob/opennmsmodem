/// @file crc.c
/// @brief CRC-16/GENIBUS computation and frame CRC check.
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

#include "crc.h"

uint16_t opennmsmodem_crc16_genibus(const uint8_t *data, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        c ^= (uint16_t) (data[i] << 8);
        for (int k = 0; k < 8; k++)
            c = (c & 0x8000) ? (uint16_t) ((c << 1) ^ 0x1021) : (uint16_t) (c << 1);
    }
    return c ^ 0xFFFF;
}

bool opennmsmodem_crc_ok(const uint8_t *frame, size_t n) {
    if (n < 3)
        return false;
    uint16_t c = opennmsmodem_crc16_genibus(frame, n - 2);
    return frame[n - 2] == (uint8_t) (c >> 8) && frame[n - 1] == (uint8_t) c;
}

void opennmsmodem_crc_seal(uint8_t *frame, size_t n) {
    uint16_t crc = opennmsmodem_crc16_genibus(frame, n);
    frame[n] = (uint8_t) (crc >> 8);
    frame[n + 1] = (uint8_t) crc;
}
