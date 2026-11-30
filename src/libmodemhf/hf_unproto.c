/// @file hf_unproto.c
/// @brief Control-frame codebook of the HF unproto (KISS) frames.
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

#include "hf_unproto.h"

opennmsmodem_codebook *opennmsmodem_kiss_unproto_codebook(void) {
    uint32_t h[5] = {0, 0, 0, 0, 0};
    return opennmsmodem_codebook_new(0, h, OPENNMSMODEM_CALLER, OPENNMSMODEM_KISS_BW);
}

void opennmsmodem_kiss_unproto_entries(const opennmsmodem_codebook *cb, opennmsmodem_ctrl_entries *out) {
    static const uint32_t codes[4] = {OPENNMSMODEM_HC_KISS_L1, OPENNMSMODEM_HC_KISS_L2, OPENNMSMODEM_HC_KISS_L4, OPENNMSMODEM_HC_CQ};
    for (int f = 0; f < 3; f++)
        for (int i = 0; i < 4; i++) {
            opennmsmodem_ctrl_entry e = {codes[i], (opennmsmodem_fmt) f, 0, &cb->codes[1][f][codes[i]]};
            opennmsmodem_vec_push(out, e);
        }
}

uint32_t opennmsmodem_kiss_code_for_level(int level) {
    return level == 1 ? OPENNMSMODEM_HC_KISS_L1 : level == 2 ? OPENNMSMODEM_HC_KISS_L2 : OPENNMSMODEM_HC_KISS_L4;
}

int opennmsmodem_kiss_level_for_code(uint32_t code) {
    return code == OPENNMSMODEM_HC_KISS_L1 ? 1 : code == OPENNMSMODEM_HC_KISS_L2 ? 2 : code == OPENNMSMODEM_HC_KISS_L4 ? 4 : 0;
}
