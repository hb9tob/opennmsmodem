/**
 * @file ax25.h
 * @brief VARA compact encoding of AX.25 / APRS frames and KISS unproto fragmentation.
 *
 * VARA sends KISS frames as compressed buffers: AX.25 addresses become 6-bit tokens (with shortcuts for common
 * aliases and APRS destinations), APRS positions and messages are packed field by field and free text uses
 * 7-bit characters. Buffers are then split into fragments that fit the payload of the unproto records.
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

#ifndef LIBMODEMCOMMON_AX25_H
#define LIBMODEMCOMMON_AX25_H

#include "arq_core.h"

#define OPENNMSMODEM_UI_CTRL 0x03   ///< AX.25 UI control byte.
#define OPENNMSMODEM_PID_NO_L3 0xF0 ///< AX.25 "no layer 3" PID.

/** @brief KISS command of a buffer. */
typedef enum {
    OPENNMSMODEM_KISS_AX25 = 0,      ///< AX.25 frame with 6-character calls.
    OPENNMSMODEM_KISS_AX25_LONG = 1, ///< AX.25 frame with 7-character calls.
    OPENNMSMODEM_KISS_GENERIC = 2,   ///< Opaque data.
} opennmsmodem_kiss_cmd;

/** @brief APRS frame type. */
typedef enum {
    OPENNMSMODEM_APRS_TEXT = 0,        ///< Plain text.
    OPENNMSMODEM_APRS_BINARY = 1,      ///< 8-bit data.
    OPENNMSMODEM_APRS_POSITION = 2,    ///< Position report.
    OPENNMSMODEM_APRS_TS_POSITION = 3, ///< Timestamped position report.
    OPENNMSMODEM_APRS_MESSAGE = 4,     ///< Message.
    OPENNMSMODEM_APRS_THIRD_PARTY = 6, ///< Third-party (gated) frame.
} opennmsmodem_aprs_type;

/**
 * @brief Whether an APRS type carries a position.
 * @param t Type.
 * @return True for (timestamped) positions.
 */
static inline bool opennmsmodem_aprs_has_position(opennmsmodem_aprs_type t) {
    return t == OPENNMSMODEM_APRS_POSITION || t == OPENNMSMODEM_APRS_TS_POSITION;
}

/** @brief Error of an AX.25 encoding. */
typedef enum {
    OPENNMSMODEM_AX25_OK = 0,   ///< No error.
    OPENNMSMODEM_AX25_SHORT,    ///< Frame too short.
    OPENNMSMODEM_AX25_BAD_CALL, ///< Call with characters outside the call alphabet.
    OPENNMSMODEM_AX25_FORMAT,   ///< Malformed APRS field.
    OPENNMSMODEM_AX25_TOO_LONG, ///< Buffer needs too many fragments.
} opennmsmodem_ax25_err;

/** @brief Parsed AX.25 header. */
typedef struct {
    size_t call_len;                      ///< Call field width (6 or 7).
    char dest[OPENNMSMODEM_CALL_MAX];     ///< Destination.
    char src[OPENNMSMODEM_CALL_MAX];      ///< Source.
    char digis[8][OPENNMSMODEM_CALL_MAX]; ///< Digipeaters.
    bool h[8];                            ///< Has-been-repeated bits.
    size_t ndigis;                        ///< Number of digipeaters.
    uint8_t ctrl;                         ///< Control byte.
    uint8_t pid;                          ///< PID byte.
    size_t alias;                         ///< Index + 1 of the alias family of the path (0 = none).
    opennmsmodem_aprs_type aprs_type;     ///< APRS type.
} opennmsmodem_ax25_rec;

/**
 * @brief Parses an AX.25 frame header.
 * @param frame Frame.
 * @param n Length.
 * @param cmd KISS command.
 * @param rec Receives the header.
 * @return Error code.
 */
opennmsmodem_ax25_err opennmsmodem_ax25_parse(const uint8_t *frame, size_t n, opennmsmodem_kiss_cmd cmd, opennmsmodem_ax25_rec *rec);

/**
 * @brief Encodes an AX.25 frame into a VARA buffer.
 * @param frame Frame.
 * @param n Length.
 * @param cmd KISS command.
 * @param out Receives the buffer (appended).
 * @param rec Receives the header (may be NULL).
 * @return Error code.
 */
opennmsmodem_ax25_err opennmsmodem_ax25_encode(const uint8_t *frame, size_t n, opennmsmodem_kiss_cmd cmd, opennmsmodem_bytes *out, opennmsmodem_ax25_rec *rec);

/**
 * @brief Decodes a VARA buffer into an AX.25 frame.
 *
 * The command/response bits of the destination and source addresses are not carried by the encoding: they decode as 0.
 * @param buf Buffer.
 * @param n Length.
 * @param cmd Receives the KISS command.
 * @param out Receives the frame (appended).
 * @return False on an invalid buffer.
 */
bool opennmsmodem_ax25_decode(const uint8_t *buf, size_t n, opennmsmodem_kiss_cmd *cmd, opennmsmodem_bytes *out);

/**
 * @brief Encodes one address token.
 * @param call Call.
 * @param call_len Call field width.
 * @param out Bits.
 * @return Error code.
 */
opennmsmodem_ax25_err opennmsmodem_token_encode(const char *call, size_t call_len, opennmsmodem_bits *out);

/**
 * @brief Decodes one address token.
 * @param r Reader.
 * @param call_len Call field width.
 * @param out Receives the call.
 * @param cap Capacity of out.
 * @return False on a truncated token.
 */
bool opennmsmodem_token_decode(opennmsmodem_reader *r, size_t call_len, char *out, size_t cap);

#define OPENNMSMODEM_KISS_RX_BUFFER 5000        ///< Largest reassembled buffer.
#define OPENNMSMODEM_KISS_RX_MAX_FRAGMENTS 255  ///< Most fragments reassembled.
#define OPENNMSMODEM_KISS_MAX_QUEUED_BYTES 5000 ///< Largest unproto queue.

/** @brief Encoded KISS buffer. */
typedef struct {
    opennmsmodem_bytes bytes;         ///< Buffer.
    opennmsmodem_aprs_type aprs_type; ///< APRS type (selects the level).
} opennmsmodem_kiss_buffer;

/**
 * @brief Encodes opaque data (7-bit text when possible).
 * @param data Data.
 * @param n Length.
 * @param out Receives the buffer (appended).
 */
void opennmsmodem_kiss_generic_encode(const uint8_t *data, size_t n, opennmsmodem_bytes *out);

/**
 * @brief Decodes opaque data.
 * @param buf Buffer.
 * @param n Length.
 * @param out Receives the data (appended).
 */
void opennmsmodem_kiss_generic_decode(const uint8_t *buf, size_t n, opennmsmodem_bytes *out);

/**
 * @brief Encodes a KISS frame.
 * @param cmd Command.
 * @param data Frame.
 * @param n Length.
 * @param out Receives the buffer.
 * @return Error code.
 */
opennmsmodem_ax25_err opennmsmodem_kiss_encode(opennmsmodem_kiss_cmd cmd, const uint8_t *data, size_t n, opennmsmodem_kiss_buffer *out);

/**
 * @brief Decodes a buffer into a KISS frame.
 * @param buf Buffer.
 * @param n Length.
 * @param cmd Receives the command.
 * @param out Receives the frame (appended).
 * @return False on an invalid buffer.
 */
bool opennmsmodem_kiss_decode(const uint8_t *buf, size_t n, opennmsmodem_kiss_cmd *cmd, opennmsmodem_bytes *out);

/**
 * @brief Fragments of a buffer that does not fit in one frame, the first one included.
 * @param total Buffer length.
 * @param field Field size.
 * @return Number of fragments.
 */
size_t opennmsmodem_kiss_frags_needed(size_t total, size_t field);

/**
 * @brief Fragments needed for a buffer at a payload field size.
 * @param total Buffer length.
 * @param field Field size.
 * @return Number of fragments.
 */
size_t opennmsmodem_kiss_count_for_field(size_t total, size_t field);

/**
 * @brief Masked high CRC bits of a buffer.
 * @param buf Buffer.
 * @param n Length.
 * @param mask Mask.
 * @return High CRC bits of the buffer masked by mask.
 */
uint8_t opennmsmodem_kiss_crc_bits(const uint8_t *buf, size_t n, uint8_t mask);

/**
 * @brief Splits a buffer into fragments.
 * @param b Buffer.
 * @param n Length.
 * @param count Fragment count.
 * @param field Payload field.
 * @param crc_mask CRC mask.
 * @param out Receives the fragments (empty when they do not fit).
 */
void opennmsmodem_kiss_split(const uint8_t *b, size_t n, size_t count, size_t field, uint8_t crc_mask, opennmsmodem_blocks *out);

/** @brief Result of adding a fragment. */
typedef enum {
    OPENNMSMODEM_PUSH_DROPPED, ///< Fragment rejected or buffer lost.
    OPENNMSMODEM_PUSH_MORE,    ///< More fragments expected.
    OPENNMSMODEM_PUSH_DONE,    ///< Buffer complete.
} opennmsmodem_push;

/** @brief Reassembles unproto fragments. */
typedef struct {
    opennmsmodem_bytes buf; ///< Buffer so far.
    size_t nfrag;           ///< Fragments joined.
    uint8_t count;          ///< Count and CRC byte of the first fragment.
    uint8_t crc_mask;       ///< CRC mask.
    bool overflow;          ///< Dropping the rest of an oversized buffer.
} opennmsmodem_reassembler;

/**
 * @brief Initialises a reassembler.
 * @param r Reassembler.
 * @param crc_mask CRC mask.
 */
void opennmsmodem_reassembler_init(opennmsmodem_reassembler *r, uint8_t crc_mask);

/**
 * @brief Releases a reassembler.
 * @param r Reassembler.
 */
void opennmsmodem_reassembler_free(opennmsmodem_reassembler *r);

/**
 * @brief Adds a fragment of known payload length.
 * @param r Reassembler.
 * @param f Fragment.
 * @param flen Bytes available in f.
 * @param n Payload length.
 * @param out Receives the buffer when done (replaced).
 * @return OPENNMSMODEM_PUSH_DONE when out holds a complete buffer, OPENNMSMODEM_PUSH_MORE when more fragments are expected,
 *         OPENNMSMODEM_PUSH_DROPPED when the fragment was rejected or the buffer lost.
 */
opennmsmodem_push opennmsmodem_reassembler_join(opennmsmodem_reassembler *r, const uint8_t *f, size_t flen, size_t n, opennmsmodem_bytes *out);

/**
 * @brief Clears a reassembler.
 * @param r Reassembler.
 */
void opennmsmodem_reassembler_reset(opennmsmodem_reassembler *r);

#endif // LIBMODEMCOMMON_AX25_H
