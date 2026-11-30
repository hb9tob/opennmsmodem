/// @file seq.c
/// @brief Pseudo-random sequences shared by transmitter and receiver: whitening and pilot phase indices.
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

#include "seq.h"
#include "rnd.h"

uint8_t *opennmsmodem_whitening(double seed) {
    opennmsmodem_rnd r = opennmsmodem_rnd_stream(seed);
    uint8_t *w = opennmsmodem_malloc(OPENNMSMODEM_WHITENING_LEN);
    for (size_t i = 0; i < OPENNMSMODEM_WHITENING_LEN; i++)
        w[i] = (uint8_t) opennmsmodem_rnd_int(&r, 1);
    return w;
}
