/**
 * @file hf_cq.h
 * @brief CQ frames of the HF modem: the 8-byte frame and its parser.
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

#ifndef LIBMODEMHF_HF_CQ_H
#define LIBMODEMHF_HF_CQ_H

#include "arq_core.h"
#include "bandwidth.h"
#include "call.h"
#include "opennmsmodem_common.h"

#define OPENNMSMODEM_CQ_RECORD 15 ///< HF record carrying CQ frames.
#define OPENNMSMODEM_CQ_PAYLOAD 6 ///< Payload bytes of a CQ frame.

/**
 * @brief Builds the 8-byte CQ frame (payload and CRC).
 * @param call Call.
 * @param bw Bandwidth.
 * @param out Receives 8 bytes.
 * @return False for an invalid call.
 */
bool opennmsmodem_cq_frame(const char *call, opennmsmodem_bw bw, uint8_t out[8]);

/**
 * @brief Parses a CQ frame.
 * @param frame Frame.
 * @param n Length.
 * @param out Receives the CQ.
 * @return False when the frame is too short or a call character code is outside the call alphabet.
 */
bool opennmsmodem_cq_parse(const uint8_t *frame, size_t n, opennmsmodem_cq *out);

#endif // LIBMODEMHF_HF_CQ_H
