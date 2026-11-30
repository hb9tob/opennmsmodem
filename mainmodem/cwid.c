/// @file cwid.c
/// @brief Morse code identification sent after a disconnect.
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

#include "cwid.h"
#include "dsp.h"

#include <ctype.h>

static const char *morse(char c) {
    switch (c) {
        case 'A':
            return "10111";
        case 'B':
            return "111010101";
        case 'C':
            return "11101011101";
        case 'D':
            return "1110101";
        case 'E':
            return "1";
        case 'F':
            return "101011101";
        case 'G':
            return "111011101";
        case 'H':
            return "1010101";
        case 'I':
            return "101";
        case 'J':
            return "1011101110111";
        case 'K':
            return "111010111";
        case 'L':
            return "101110101";
        case 'M':
            return "1110111";
        case 'N':
            return "11101";
        case 'O':
            return "11101110111";
        case 'P':
            return "10111011101";
        case 'Q':
            return "1110111010111";
        case 'R':
            return "1011101";
        case 'S':
            return "10101";
        case 'T':
            return "111";
        case 'U':
            return "1010111";
        case 'V':
            return "101010111";
        case 'W':
            return "101110111";
        case 'X':
            return "11101010111";
        case 'Y':
            return "1110101110111";
        case 'Z':
            return "11101110101";
        case '1':
            return "10111011101110111";
        case '2':
            return "101011101110111";
        case '3':
            return "1010101110111";
        case '4':
            return "10101010111";
        case '5':
            return "101010101";
        case '6':
            return "11101010101";
        case '7':
            return "1110111010101";
        case '8':
            return "111011101110101";
        case '9':
            return "11101110111011101";
        case '0':
            return "1110111011101110111";
        default:
            return NULL;
    }
}

static void unit(bool on, bool lo, const double *s64, const double *s32, opennmsmodem_f64v *out) {
    double a = on ? 1.6 : 0.0, b = lo ? 0.8 : 0.0;
    size_t at = out->n;
    opennmsmodem_vec_resize(out, at + OPENNMSMODEM_CWID_UNIT);
    for (size_t i = 0; i < OPENNMSMODEM_CWID_UNIT; i++)
        out->v[at + i] = a * s64[i + 1] + b * s32[i + 1];
}

void opennmsmodem_cwid_synth(const char *call, uint32_t blanks, bool ra_board, opennmsmodem_f64v *out) {
    const double *s64 = opennmsmodem_sine(64, OPENNMSMODEM_CWID_UNIT), *s32 = opennmsmodem_sine(32, OPENNMSMODEM_CWID_UNIT);
    bool keyed = false;
    size_t len = strlen(call);
    for (size_t i = 0; i < blanks + len; i++) {
        char c = i < blanks ? ' ' : (char) toupper((unsigned char) call[i - blanks]);
        if (c == ' ') {
            for (int k = 0; k < 7; k++)
                unit(false, keyed && !ra_board, s64, s32, out);
            continue;
        }
        const char *m = morse(c);
        if (!m)
            continue;
        for (const char *p = m; *p; p++) {
            bool u = *p == '1';
            keyed |= u;
            unit(u, keyed && !ra_board, s64, s32, out);
        }
        for (int k = 0; k < 3; k++)
            unit(false, keyed && !ra_board, s64, s32, out);
    }
}
