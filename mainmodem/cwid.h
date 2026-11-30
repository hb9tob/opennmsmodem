/**
 * @file cwid.h
 * @brief Morse code identification sent after a disconnect.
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

#ifndef MAINMODEM_CWID_H
#define MAINMODEM_CWID_H

#include "opennmsmodem_common.h"

/** @brief Samples per Morse unit at 48 kHz. */
#define OPENNMSMODEM_CWID_UNIT 2048

/**
 * @brief Synthesises the identification: blanks units of silence-words, then the call in Morse with a low
 *        companion tone (omitted for an RA board).
 * @param call Call sign.
 * @param blanks Leading word spaces.
 * @param ra_board True to send the main tone only.
 * @param out Receives the samples (appended).
 */
void opennmsmodem_cwid_synth(const char *call, uint32_t blanks, bool ra_board, opennmsmodem_f64v *out);

#endif // MAINMODEM_CWID_H
