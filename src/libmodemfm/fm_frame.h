/**
 * @file fm_frame.h
 * @brief Byte layout of VARA FM frames: data payload, control byte, trailers, record 0 (connect, autotune, ping) and CRC.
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

#ifndef LIBMODEMFM_FM_FRAME_H
#define LIBMODEMFM_FM_FRAME_H

#include "arq_core.h"
#include "call.h"
#include "opennmsmodem_common.h"

#define OPENNMSMODEM_RECORD0_LEN 39 ///< Length of an FM record 0 (connect) frame.

/** @brief Control byte of an FM data frame. */
typedef struct {
    bool compressed; ///< Payload is text-compressed.
    uint8_t hint;    ///< Queue hint.
    bool last;       ///< Last frame of the turn.
    bool full;       ///< Payload fills the frame.
} opennmsmodem_fm_control;

/**
 * @brief Encodes an FM control byte.
 * @param c Control fields.
 * @return Control byte.
 */
static inline uint8_t opennmsmodem_fm_control_byte(opennmsmodem_fm_control c) {
    return (uint8_t) (((c.compressed ? 1 : 0) << 5) | ((c.hint & 7) << 2) | ((c.last ? 1 : 0) << 1) | (c.full ? 1 : 0));
}

/**
 * @brief Decodes an FM control byte.
 * @param b Control byte.
 * @return Control fields.
 */
static inline opennmsmodem_fm_control opennmsmodem_fm_control_from(uint8_t b) {
    opennmsmodem_fm_control c = {(b & 0x20) != 0, (uint8_t) ((b >> 2) & 7), (b & 2) != 0, (b & 1) != 0};
    return c;
}

/** @brief Trailer of an FM data frame. */
typedef struct {
    uint8_t lead_report; ///< Lead-in rows heard of the peer's last control frame.
    uint8_t level;       ///< Level (start record only).
    bool has_chain_snr;  ///< chain_snr is present (digipeated link).
    uint8_t chain_snr;   ///< SNR of the previous hop.
} opennmsmodem_fm_trailer;

/**
 * @brief Payload room of an FM frame.
 * @param record Record.
 * @param frame_len Frame length.
 * @param vias A chain SNR byte is present.
 * @param out Receives the room.
 * @return False when the frame is too short.
 */
bool opennmsmodem_fm_payload_len(int record, size_t frame_len, bool vias, size_t *out);

/**
 * @brief Reads the trailer of an FM frame.
 * @param record Record (not the connect record).
 * @param frame Frame.
 * @param n Frame length.
 * @param vias A chain SNR byte is present.
 * @param t Receives the trailer.
 * @return False when the frame is too short or is a connect frame.
 */
bool opennmsmodem_fm_trailer_read(int record, const uint8_t *frame, size_t n, bool vias, opennmsmodem_fm_trailer *t);

/**
 * @brief Rewrites the trailer of an FM frame and reseals it.
 * @param t New trailer.
 * @param record Record.
 * @param frame Frame.
 * @param n Frame length.
 * @param out Receives the new frame (released by the caller).
 * @return False when the frame is too short.
 */
bool opennmsmodem_fm_trailer_restamp(opennmsmodem_fm_trailer t, int record, const uint8_t *frame, size_t n, opennmsmodem_bytes *out);

/**
 * @brief Builds an FM data frame.
 * @param record Record (not the connect record).
 * @param frame_len Frame length.
 * @param data Payload (may be NULL when n is 0).
 * @param n Payload length (truncated to the room).
 * @param compressed Payload is text-compressed.
 * @param hint Queue hint.
 * @param last Last frame of the turn.
 * @param t Trailer.
 * @param out Receives frame_len bytes.
 */
void opennmsmodem_fm_build_data(int record, size_t frame_len, const uint8_t *data, size_t n, bool compressed, uint8_t hint, bool last,
                                opennmsmodem_fm_trailer t, uint8_t *out);

/** @brief Parsed FM data frame. */
typedef struct {
    const uint8_t *data;             ///< Payload (points into the frame).
    size_t n;                        ///< Payload length.
    opennmsmodem_fm_control control; ///< Control byte.
    opennmsmodem_fm_trailer trailer; ///< Trailer.
} opennmsmodem_fm_data;

/**
 * @brief Parses an FM data frame.
 * @param record Record.
 * @param frame Frame.
 * @param n Frame length.
 * @param vias A chain SNR byte is present.
 * @param out Receives the fields.
 * @return False when the CRC fails or the layout is invalid.
 */
bool opennmsmodem_fm_parse_data(int record, const uint8_t *frame, size_t n, bool vias, opennmsmodem_fm_data *out);

/** @brief Kind of an FM record 0 frame. */
typedef enum {
    OPENNMSMODEM_R0_CONNECT = 0,  ///< Connect request.
    OPENNMSMODEM_R0_AUTOTUNE = 1, ///< Automatic tuning.
    OPENNMSMODEM_R0_PING = 2,     ///< Ping.
    OPENNMSMODEM_R0_REPLY = 3,    ///< Ping reply.
} opennmsmodem_r0_kind;

/** @brief FM record 0 (connect, ping) frame. */
typedef struct {
    opennmsmodem_r0_kind kind;          ///< Kind.
    uint8_t hop;                        ///< Digipeater hop.
    bool registered;                    ///< Registered station.
    bool wide;                          ///< Wide mode requested.
    char source[OPENNMSMODEM_CALL_MAX]; ///< Caller.
    char via1[OPENNMSMODEM_CALL_MAX];   ///< First digipeater.
    char via2[OPENNMSMODEM_CALL_MAX];   ///< Second digipeater.
    char target[OPENNMSMODEM_CALL_MAX]; ///< Called station.
    bool aes;                           ///< Encryption flag (connect requests).
    uint8_t compression;                ///< Compression bits (connect requests).
    uint8_t control;                    ///< Control byte.
    uint8_t chain_snr;                  ///< Chain SNR.
    uint8_t info; ///< Byte 33: 0 in a connect request, the frame index 1..10 of an autotune burst, the S/N byte (opennmsmodem_snr_byte()) of a reply.
    uint8_t aux;  ///< Byte 34 of a frame other than a connect request (where it holds the flags): in a reply, the VU level of a ping or the autotune verdict
                  ///< (best index x 4 + OPENNMSMODEM_AUTOTUNE_*).
} opennmsmodem_record0;

#define OPENNMSMODEM_AUTOTUNE_FRAMES 10 ///< Frames of an autotune burst, sent with rising drive.
#define OPENNMSMODEM_AUTOTUNE_NONE 0    ///< Autotune verdict: the best frame is neither the first nor the last heard.
#define OPENNMSMODEM_AUTOTUNE_LOWEST 1  ///< Autotune verdict: the best frame is the lowest index heard.
#define OPENNMSMODEM_AUTOTUNE_HIGHEST 2 ///< Autotune verdict: the best frame is the last of the burst (index 10).

/**
 * @brief Initialises the reply to a ping or to an autotune burst, as VARA FM 4.4.1 builds it (0x0053A2A0, 0x00539B90).
 *
 * The reply goes from the station that was called (the target of the request, as it was written there) back to the
 * caller, through the digipeaters of the request in reverse order, with hop 0.
 *
 * @param r Reply.
 * @param req Received ping or autotune frame.
 * @param registered The replying station is registered.
 * @param wide The replying station runs FM wide.
 * @param info S/N byte (opennmsmodem_snr_byte()).
 * @param aux VU level of a ping (dB below full scale, 0..255) or the autotune verdict.
 */
void opennmsmodem_record0_reply(opennmsmodem_record0 *r, const opennmsmodem_record0 *req, bool registered, bool wide, uint8_t info, uint8_t aux);

/**
 * @brief Initialises a connect record 0.
 * @param r Record.
 * @param source Caller.
 * @param target Called station.
 * @param via1 First digipeater (may be empty).
 * @param via2 Second digipeater (may be empty).
 * @param registered Registered station.
 * @param wide Wide mode requested.
 */
void opennmsmodem_record0_connect(opennmsmodem_record0 *r, const char *source, const char *target, const char *via1, const char *via2, bool registered,
                                  bool wide);

/**
 * @brief Number of digipeaters of a record 0.
 * @param r Record.
 * @return 0, 1 or 2.
 */
static inline size_t opennmsmodem_record0_vias(const opennmsmodem_record0 *r) {
    return (r->via1[0] ? 1u : 0u) + (r->via2[0] ? 1u : 0u);
}

/**
 * @brief Serialises a record 0.
 * @param r Record.
 * @param out Receives OPENNMSMODEM_RECORD0_LEN bytes.
 * @return False when a call does not fit.
 */
bool opennmsmodem_record0_to_bytes(const opennmsmodem_record0 *r, uint8_t out[OPENNMSMODEM_RECORD0_LEN]);

/**
 * @brief Rewrites the head, flags and chain SNR of a received record 0 and reseals it.
 * @param r Record with the new fields.
 * @param raw Received frame.
 * @param out Receives OPENNMSMODEM_RECORD0_LEN bytes.
 */
void opennmsmodem_record0_restamp(const opennmsmodem_record0 *r, const uint8_t *raw, uint8_t out[OPENNMSMODEM_RECORD0_LEN]);

/**
 * @brief Parses a record 0.
 * @param f Frame.
 * @param n Frame length.
 * @param r Receives the record.
 * @return False on a bad length or CRC.
 */
bool opennmsmodem_record0_parse(const uint8_t *f, size_t n, opennmsmodem_record0 *r);

/**
 * @brief SNR byte of a chain report: 7 per dB, 0..35 dB, at least 1.
 * @param snr_db SNR in dB.
 * @return SNR byte, 1 to 245.
 */
uint8_t opennmsmodem_snr_byte(double snr_db);

#endif // LIBMODEMFM_FM_FRAME_H
