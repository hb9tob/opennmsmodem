/// @file hf_frame.c
/// @brief Byte layout of VARA HF data frames: payload, terminator, control byte, header and CRC.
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

#include "hf_frame.h"

#include "crc.h"

uint8_t opennmsmodem_term_marker(const uint8_t *caller, size_t n) {
    uint8_t m = (uint8_t) (opennmsmodem_crc16_genibus(caller, n) >> 8);
    return m == 0x00 || m == OPENNMSMODEM_TERMINATOR ? 0x01 : m;
}

void opennmsmodem_build_frame(size_t frame_len, const uint8_t *data, size_t n, opennmsmodem_hf_control ctrl, bool has_last, uint8_t last, uint8_t marker,
                              uint8_t *out) {
    size_t room = opennmsmodem_payload_capacity(frame_len, has_last);
    bool full = n >= room;
    size_t k = OPENNMSMODEM_MIN(n, room);
    if (k)
        memcpy(out, data, k);
    if (!full) {
        out[k++] = OPENNMSMODEM_TERMINATOR;
        if (k < room)
            out[k++] = marker;
        memset(out + k, 0, room - k);
        k = room;
    }
    if (has_last)
        out[k++] = last;
    out[k++] = opennmsmodem_hf_control_byte(ctrl, has_last, full);
    opennmsmodem_crc_seal(out, k);
}

void opennmsmodem_hf_header_frame(const opennmsmodem_hf_header *h, size_t frame_len, uint8_t hint, uint8_t marker, uint8_t *out) {
    uint8_t p[8];
    opennmsmodem_pack_call((const uint8_t *) h->call, strlen(h->call), p);
    p[6] = 0;
    p[7] = (uint8_t) ((h->valid ? 0x80 : 0) | ((h->enc_slot & 3) << 4) | ((h->comp & 3) << 1) | (h->registered ? 1 : 0));
    opennmsmodem_hf_control c = {h->reply, false, hint};
    opennmsmodem_build_frame(frame_len, p, 8, c, true, h->offer, marker, out);
}

bool opennmsmodem_hf_header_parse(const uint8_t *b, size_t n, opennmsmodem_hf_header *h) {
    if (n < 11)
        return false;
    bool last;
    opennmsmodem_hf_control c = opennmsmodem_hf_control_from(b[n - 3], &last, NULL);
    if (!last || c.compressed)
        return false;
    uint8_t flags = b[7];
    // VARA HF 4.9.1 sends byte 6 and flag bits 3 and 6 as 0. Another value comes from a later VARA: the header is still
    // read, and the values are kept for the log.
    h->spare = b[6];
    h->spare_flags = flags & 0x48;
    opennmsmodem_unpack_call(b, h->call);
    h->valid = (flags & 0x80) != 0;
    h->registered = (flags & 1) != 0;
    h->comp = (flags >> 1) & 3;
    h->enc_slot = (flags >> 4) & 3;
    h->reply = c.reply;
    h->offer = b[n - 4];
    return true;
}
