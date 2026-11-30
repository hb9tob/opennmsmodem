/**
 * @file hf_unproto.h
 * @brief Control-frame codebook of the HF unproto (KISS) frames.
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

#ifndef LIBMODEMHF_HF_UNPROTO_H
#define LIBMODEMHF_HF_UNPROTO_H

#include "hf_kiss.h"
#include "hf_ctrl.h"
#include "hf_rx.h"

/**
 * @brief Codebook of unproto control frames (no keys).
 * @return Codebook, released with opennmsmodem_free().
 */
opennmsmodem_codebook *opennmsmodem_kiss_unproto_codebook(void);

/**
 * @brief Control entries of the unproto codes for the detector.
 * @param cb Unproto codebook.
 * @param out Receives the entries (appended).
 */
void opennmsmodem_kiss_unproto_entries(const opennmsmodem_codebook *cb, opennmsmodem_ctrl_entries *out);

/**
 * @brief Control code announcing an unproto level.
 * @param level Record (1, 2 or 4).
 * @return Control code of the announcement.
 */
uint32_t opennmsmodem_kiss_code_for_level(int level);

/**
 * @brief Unproto level announced by a control code.
 * @param code Code.
 * @return Record, 0 when the code is not a KISS code.
 */
int opennmsmodem_kiss_level_for_code(uint32_t code);

#endif // LIBMODEMHF_HF_UNPROTO_H
