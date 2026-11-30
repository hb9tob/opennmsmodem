/// @file hf_kiss.c
/// @brief KISS unproto of the HF modem.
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

#include "hf_kiss.h"

size_t opennmsmodem_kiss_payload_field(int level) {
    return level == OPENNMSMODEM_CQ_RECORD ? OPENNMSMODEM_CQ_PAYLOAD : opennmsmodem_hfl_payload(opennmsmodem_hf_level_get(OPENNMSMODEM_KISS_BW, level));
}

size_t opennmsmodem_kiss_frame_len(int level) {
    return opennmsmodem_hfl_frame_bytes(opennmsmodem_hf_level_get(OPENNMSMODEM_KISS_BW, level));
}

int opennmsmodem_kiss_choose_level(size_t total, opennmsmodem_aprs_type t) {
    size_t limit = opennmsmodem_aprs_has_position(t) ? 3 : 2;
    static const int cand[2] = {1, 2};
    for (int i = 0; i < 2; i++)
        if (opennmsmodem_kiss_frags_needed(total, opennmsmodem_kiss_payload_field(cand[i])) <= limit)
            return cand[i];
    return 4;
}

opennmsmodem_ax25_err opennmsmodem_kiss_fragments(const opennmsmodem_kiss_buffer *buf, int *level, opennmsmodem_blocks *out) {
    int l = opennmsmodem_kiss_choose_level(buf->bytes.n, buf->aprs_type);
    size_t field = opennmsmodem_kiss_payload_field(l);
    size_t count = opennmsmodem_kiss_count_for_field(buf->bytes.n, field);
    if (count > OPENNMSMODEM_KISS_MAX_FRAGMENTS)
        return OPENNMSMODEM_AX25_TOO_LONG;
    *level = l;
    opennmsmodem_kiss_split(buf->bytes.v, buf->bytes.n, count, field, OPENNMSMODEM_KISS_HF_CRC_MASK, out);
    return OPENNMSMODEM_AX25_OK;
}

void opennmsmodem_kiss_frame(const uint8_t *field, size_t n, int level, opennmsmodem_hf_control ctrl, uint8_t marker, opennmsmodem_bytes *out) {
    size_t len = opennmsmodem_kiss_frame_len(level);
    opennmsmodem_vec_resize(out, len);
    opennmsmodem_build_frame(len, field, n, ctrl, false, 0, marker, out->v);
}

opennmsmodem_push opennmsmodem_reassembler_push(opennmsmodem_reassembler *r, const uint8_t *f, size_t n, int level, opennmsmodem_bytes *out) {
    size_t field = opennmsmodem_kiss_payload_field(level);
    if (n != opennmsmodem_kiss_frame_len(level) || n < 3)
        return OPENNMSMODEM_PUSH_DROPPED;
    bool full;
    opennmsmodem_hf_control_from(f[n - 3], NULL, &full);
    size_t m = field;
    if (!full) {
        m = 0;
        for (size_t i = OPENNMSMODEM_MIN(field, n); i-- > 0;)
            if (f[i] == OPENNMSMODEM_TERMINATOR) {
                m = i;
                break;
            }
    }
    return opennmsmodem_reassembler_join(r, f, n, m, out);
}
