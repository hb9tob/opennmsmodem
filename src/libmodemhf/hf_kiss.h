/**
 * @file hf_kiss.h
 * @brief KISS unproto of the HF modem: level choice, fragmentation into HF frames and reassembly of received frames.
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

#ifndef LIBMODEMHF_HF_KISS_H
#define LIBMODEMHF_HF_KISS_H

#include "ax25.h"
#include "hf_cq.h"
#include "hf_frame.h"
#include "hf_level.h"

#define OPENNMSMODEM_KISS_BW OPENNMSMODEM_BW500 ///< Bandwidth of HF unproto frames.
#define OPENNMSMODEM_KISS_MAX_FRAGMENTS 18      ///< Most fragments of an HF unproto buffer.
#define OPENNMSMODEM_KISS_HF_CRC_MASK 0xF0      ///< CRC bits carried by HF fragments.

/**
 * @brief Payload field of an unproto level (the CQ record has its own).
 * @param level Record.
 * @return Payload bytes carried by one frame of the level.
 */
size_t opennmsmodem_kiss_payload_field(int level);

/**
 * @brief Frame length of an unproto level.
 * @param level Record.
 * @return Frame length in bytes.
 */
size_t opennmsmodem_kiss_frame_len(int level);

/**
 * @brief Chooses the level of a buffer.
 * @param total Buffer length.
 * @param t APRS type.
 * @return Unproto level (record) used to send the buffer.
 */
int opennmsmodem_kiss_choose_level(size_t total, opennmsmodem_aprs_type t);

/**
 * @brief Fragments an HF buffer at its level.
 * @param buf Buffer.
 * @param level Receives the record.
 * @param out Receives the fragments.
 * @return Error code (OPENNMSMODEM_AX25_TOO_LONG past the fragment limit).
 */
opennmsmodem_ax25_err opennmsmodem_kiss_fragments(const opennmsmodem_kiss_buffer *buf, int *level, opennmsmodem_blocks *out);

/**
 * @brief Builds the frame carrying one fragment.
 * @param field Fragment.
 * @param n Length.
 * @param level Record.
 * @param ctrl Control fields.
 * @param marker Terminator marker.
 * @param out Receives the frame (replaced).
 */
void opennmsmodem_kiss_frame(const uint8_t *field, size_t n, int level, opennmsmodem_hf_control ctrl, uint8_t marker, opennmsmodem_bytes *out);

/**
 * @brief Adds an HF unproto frame.
 * @param r Reassembler.
 * @param f Frame.
 * @param n Length.
 * @param level Record.
 * @param out Receives the buffer when done (replaced).
 * @return OPENNMSMODEM_PUSH_DONE when out holds a complete buffer, OPENNMSMODEM_PUSH_MORE when more fragments are expected,
 *         OPENNMSMODEM_PUSH_DROPPED when the frame was rejected or the buffer lost.
 */
opennmsmodem_push opennmsmodem_reassembler_push(opennmsmodem_reassembler *r, const uint8_t *f, size_t n, int level, opennmsmodem_bytes *out);

#endif // LIBMODEMHF_HF_KISS_H
