/// @file hf_cq.c
/// @brief CQ frames of the HF modem: the 8-byte frame and its parser.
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

#include "hf_cq.h"

#include "crc.h"

static uint64_t bw_code(opennmsmodem_bw bw) {
    return bw == OPENNMSMODEM_BW500 ? 1 : bw == OPENNMSMODEM_BW2300 ? 2 : 3;
}

bool opennmsmodem_cq_frame(const char *call, opennmsmodem_bw bw, uint8_t out[8]) {
    size_t bl;
    uint8_t ssid;
    if (!opennmsmodem_call_parse(call, &bl, &ssid))
        return false;
    uint64_t v = 0;
    for (size_t i = 0; i < 7; i++) {
        char c = i < bl ? call[i] : ' ';
        const char *p = strchr(OPENNMSMODEM_CALL_ALPHABET, c);
        if (!p || !c)
            return false;
        v = (v << 6) | (uint64_t) (p - OPENNMSMODEM_CALL_ALPHABET);
    }
    v = (v << 6) | (bw_code(bw) * 16 + ssid);
    for (int i = 0; i < 6; i++)
        out[i] = (uint8_t) (v >> (8 * (5 - i)));
    uint16_t crc = opennmsmodem_crc16_genibus(out, 6);
    out[6] = (uint8_t) (crc >> 8);
    out[7] = (uint8_t) crc;
    return true;
}

bool opennmsmodem_cq_parse(const uint8_t *frame, size_t n, opennmsmodem_cq *out) {
    if (n < OPENNMSMODEM_CQ_PAYLOAD)
        return false;
    uint64_t v = 0;
    for (int i = 0; i < 6; i++)
        v = (v << 8) | frame[i];
    char call[16];
    size_t k = 0;
    for (int i = 0; i < 7; i++) {
        unsigned c = (unsigned) ((v >> (42 - 6 * i)) & 63);
        if (c >= 37)
            return false;
        call[k++] = OPENNMSMODEM_CALL_ALPHABET[c];
    }
    call[k] = 0;
    while (k > 0 && call[k - 1] == ' ')
        call[--k] = 0;
    unsigned x = (unsigned) (v & 63);
    if (x & 15)
        snprintf(out->call, sizeof out->call, "%s-%u", call, x & 15);
    else
        snprintf(out->call, sizeof out->call, "%s", call);
    out->has_bw = true;
    out->bw_known = false;
    for (int b = 0; b < 3; b++)
        if (bw_code((opennmsmodem_bw) b) == (x >> 4)) {
            out->bw_known = true;
            out->bw = (opennmsmodem_bw) b;
        }
    return true;
}
