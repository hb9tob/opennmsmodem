/**
 * @file hf_frame.h
 * @brief Byte layout of VARA HF data frames: payload, terminator, control byte, header and CRC.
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

#ifndef LIBMODEMHF_HF_FRAME_H
#define LIBMODEMHF_HF_FRAME_H

#include "arq_core.h"
#include "call.h"
#include "opennmsmodem_common.h"

/** @brief Control byte of an HF frame. */
typedef struct {
    uint8_t reply;   ///< Reply code (2 bits).
    bool compressed; ///< Payload is text-compressed.
    uint8_t hint;    ///< Queue hint (3 bits).
} opennmsmodem_hf_control;

/**
 * @brief Encodes an HF control byte.
 * @param c Control fields.
 * @param last A trailing offer byte precedes the control byte.
 * @param full The payload fills the frame (no terminator).
 * @return Control byte.
 */
static inline uint8_t opennmsmodem_hf_control_byte(opennmsmodem_hf_control c, bool last, bool full) {
    return (uint8_t) ((c.reply << 6) | ((c.compressed ? 1 : 0) << 5) | ((c.hint & 7) << 2) | ((last ? 1 : 0) << 1) | (full ? 1 : 0));
}

/**
 * @brief Decodes an HF control byte.
 * @param b Control byte.
 * @param last Receives the trailing-byte flag (may be NULL).
 * @param full Receives the full-payload flag (may be NULL).
 * @return Control fields.
 */
static inline opennmsmodem_hf_control opennmsmodem_hf_control_from(uint8_t b, bool *last, bool *full) {
    opennmsmodem_hf_control c = {(uint8_t) (b >> 6), (b & 0x20) != 0, (uint8_t) ((b >> 2) & 7)};
    if (last)
        *last = (b & 2) != 0;
    if (full)
        *full = (b & 1) != 0;
    return c;
}

/**
 * @brief Marker byte written after the terminator, derived from the caller's call.
 * @param caller Call bytes.
 * @param n Number of bytes.
 * @return Marker (never 0x00 or the terminator).
 */
uint8_t opennmsmodem_term_marker(const uint8_t *caller, size_t n);

/**
 * @brief Payload room of an HF frame.
 * @param frame_len Frame length.
 * @param last A trailing offer byte is present.
 * @return Payload capacity in bytes.
 */
static inline size_t opennmsmodem_payload_capacity(size_t frame_len, bool last) {
    size_t o = 3 + (last ? 1 : 0);
    return frame_len > o ? frame_len - o : 0;
}

/**
 * @brief Builds an HF frame.
 * @param frame_len Frame length.
 * @param data Payload (may be NULL when n is 0).
 * @param n Payload length (truncated to the room).
 * @param ctrl Control fields.
 * @param has_last Append the trailing offer byte.
 * @param last Trailing offer byte.
 * @param marker Marker after the terminator.
 * @param out Receives frame_len bytes.
 */
void opennmsmodem_build_frame(size_t frame_len, const uint8_t *data, size_t n, opennmsmodem_hf_control ctrl, bool has_last, uint8_t last, uint8_t marker,
                              uint8_t *out);

/** @brief HF session header frame (first frame of a connect exchange). */
typedef struct {
    char call[OPENNMSMODEM_CALL_MAX]; ///< Station call.
    bool valid;                       ///< Header valid flag.
    bool registered;                  ///< Station is registered.
    uint8_t comp;                     ///< Compression bits.
    uint8_t enc_slot;    ///< Encryption key slot of the sender (bits 4-5 of the flags byte): 0 for a clear link, 1-3 for a link VARA encrypts with AES.
    uint8_t reply;       ///< Reply code.
    uint8_t offer;       ///< Offered level.
    uint8_t spare;       ///< Byte 6 of the header: 0 in VARA HF 4.9.1, kept so that another value can be reported.
    uint8_t spare_flags; ///< Bits 3 and 6 of the flags byte: 0 in VARA HF 4.9.1, kept so that they can be reported.
} opennmsmodem_hf_header;

/**
 * @brief Builds a header frame.
 * @param h Header.
 * @param frame_len Frame length.
 * @param hint Queue hint.
 * @param marker Terminator marker.
 * @param out Receives frame_len bytes.
 */
void opennmsmodem_hf_header_frame(const opennmsmodem_hf_header *h, size_t frame_len, uint8_t hint, uint8_t marker, uint8_t *out);

/**
 * @brief Parses a header frame.
 *
 * Byte 6 and flag bits 3 and 6 are not checked: they are returned in opennmsmodem_hf_header::spare and
 * opennmsmodem_hf_header::spare_flags, so that a header of a later VARA with other values there is still read.
 *
 * @param b Frame.
 * @param n Frame length.
 * @param h Receives the header.
 * @return False when the frame is not a header (shorter than 11 bytes, no last-level byte, or a compressed control
 *         byte).
 */
bool opennmsmodem_hf_header_parse(const uint8_t *b, size_t n, opennmsmodem_hf_header *h);

#endif // LIBMODEMHF_HF_FRAME_H
