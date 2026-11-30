/**
 * @file arq_core.h
 * @brief Shared ARQ building blocks: time base, bit strings, PRNG, host events, compression, text compression and CQ frames.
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

#ifndef LIBMODEMCOMMON_ARQ_CORE_H
#define LIBMODEMCOMMON_ARQ_CORE_H

#include "bandwidth.h"
#include "call.h"
#include "modem_features.h"
#include "opennmsmodem_common.h"

/** @brief Time in 48 kHz samples. */
typedef int64_t opennmsmodem_time;

#define OPENNMSMODEM_SECOND ((opennmsmodem_time) 48000)   ///< One second.
#define OPENNMSMODEM_IDLE_POLL (10 * OPENNMSMODEM_SECOND) ///< Interval of the idle poll.
#define OPENNMSMODEM_IDLE_POLL_LIMIT 7u                   ///< Idle polls before the link is dropped.
#define OPENNMSMODEM_DISC_TIMEOUT_LIMIT 3u                ///< Disconnect timeouts before giving up.
#define OPENNMSMODEM_NO_SNR 1e35f                         ///< SNR value meaning "not measured".
#define OPENNMSMODEM_NO_TIME INT64_MAX                    ///< Unset timer.

/**
 * @brief Rounds to the nearest integer with ties to even.
 * @param x Value.
 * @return Rounded value.
 */
static inline int64_t opennmsmodem_rint(double x) {
    return (int64_t) opennmsmodem_round_even(x);
}

/**
 * @brief Rounds a float to one decimal (half away from zero).
 * @param x Value.
 * @return Rounded value.
 */
static inline double opennmsmodem_dec1(float x) {
    return round((double) x * 10.0) / 10.0;
}

/**
 * @brief Returns true and clears the timer when it is due.
 * @param t Timer (OPENNMSMODEM_NO_TIME when unset).
 * @param now Current time.
 * @return True when the timer fired.
 */
static inline bool opennmsmodem_fired(opennmsmodem_time *t, opennmsmodem_time now) {
    if (*t != OPENNMSMODEM_NO_TIME && now >= *t) {
        *t = OPENNMSMODEM_NO_TIME;
        return true;
    }
    return false;
}

/**
 * @brief Earliest of two timers.
 * @param a Timer.
 * @param b Timer.
 * @return Earliest (OPENNMSMODEM_NO_TIME when both are unset).
 */
static inline opennmsmodem_time opennmsmodem_tmin(opennmsmodem_time a, opennmsmodem_time b) {
    return a < b ? a : b;
}

/** @brief Growable bit string, one bit per byte (0 or 1). */
typedef OPENNMSMODEM_VEC(uint8_t) opennmsmodem_bits;

/**
 * @brief Appends the n low bits of v, most significant first.
 * @param b Bits.
 * @param v Value.
 * @param n Bit count.
 */
void opennmsmodem_bits_push(opennmsmodem_bits *b, uint64_t v, size_t n);

/**
 * @brief Appends v in n bits, keeping its n most significant bits when it is wider.
 * @param b Bits.
 * @param v Value.
 * @param n Bit count.
 */
void opennmsmodem_bits_push_bfi(opennmsmodem_bits *b, uint64_t v, size_t n);

/**
 * @brief Appends 7-bit characters followed by a byte-aligning pad that differs from the last bit.
 * @param b Bits.
 * @param data Characters.
 * @param n Number of characters.
 */
void opennmsmodem_bits_push_text7(opennmsmodem_bits *b, const uint8_t *data, size_t n);

/**
 * @brief Appends one bit.
 * @param b Bits.
 * @param v Bit.
 */
static inline void opennmsmodem_bits_bit(opennmsmodem_bits *b, bool v) {
    opennmsmodem_vec_push(b, (uint8_t) (v ? 1 : 0));
}

/**
 * @brief Packs bits into bytes, MSB first; the last byte is zero filled.
 * @param b Bits.
 * @param out Receives the bytes (appended).
 */
void opennmsmodem_bits_pack(const opennmsmodem_bits *b, opennmsmodem_bytes *out);

/**
 * @brief Unpacks bytes into bits, MSB first.
 * @param bytes Bytes.
 * @param n Number of bytes.
 * @param out Receives the bits (replaced).
 */
void opennmsmodem_bits_unpack(const uint8_t *bytes, size_t n, opennmsmodem_bits *out);

/** @brief Sequential reader of a bit string. */
typedef struct {
    const uint8_t *bits; ///< Bits (0 or 1).
    size_t n;            ///< Number of bits.
    size_t pos;          ///< Read position.
} opennmsmodem_reader;

/**
 * @brief Bits left to read.
 * @param r Reader.
 * @return Remaining bits.
 */
static inline size_t opennmsmodem_reader_remaining(const opennmsmodem_reader *r) {
    return r->n > r->pos ? r->n - r->pos : 0;
}

/**
 * @brief Reads one bit.
 * @param r Reader.
 * @param out Receives the bit.
 * @return False at the end.
 */
bool opennmsmodem_reader_bit(opennmsmodem_reader *r, bool *out);

/**
 * @brief Reads n bits as an MSB-first integer.
 * @param r Reader.
 * @param n Bit count (at most 64).
 * @param out Receives the value.
 * @return False when fewer than n bits remain.
 */
bool opennmsmodem_reader_take(opennmsmodem_reader *r, size_t n, uint64_t *out);

/**
 * @brief Reads 7-bit characters up to the trailing pad.
 * @param r Reader.
 * @param out Receives the characters (appended).
 * @return False when the bit string is empty.
 */
bool opennmsmodem_reader_text7(opennmsmodem_reader *r, opennmsmodem_bytes *out);

/**
 * @brief Reads n bits as a string of '0' and '1'.
 * @param r Reader.
 * @param n Bit count.
 * @param out Receives n characters and a terminator.
 * @return False when fewer than n bits remain.
 */
bool opennmsmodem_reader_text(opennmsmodem_reader *r, size_t n, char *out);

/**
 * @brief VB Val() of a digit string: skips spaces, stops at the first non-digit, saturates.
 * @param s Characters.
 * @param n Number of characters.
 * @return Numeric value of the leading digits, 0 when there are none, UINT64_MAX on overflow.
 */
uint64_t opennmsmodem_vb_val(const uint8_t *s, size_t n);

/** @brief Xorshift64 generator. */
typedef struct {
    uint64_t s; ///< State.
} opennmsmodem_xorshift;

/**
 * @brief Seeds a generator (the seed is forced odd).
 * @param seed Seed.
 * @return Generator state ready for use.
 */
static inline opennmsmodem_xorshift opennmsmodem_xorshift_new(uint64_t seed) {
    opennmsmodem_xorshift x = {seed | 1};
    return x;
}

/**
 * @brief Next 64-bit output.
 * @param x Generator.
 * @return Next pseudo-random 64-bit value.
 */
static inline uint64_t opennmsmodem_xorshift_next(opennmsmodem_xorshift *x) {
    x->s ^= x->s << 13;
    x->s ^= x->s >> 7;
    x->s ^= x->s << 17;
    return x->s;
}

/**
 * @brief Uniform integer in [0, n].
 * @param x Generator.
 * @param n Upper bound.
 * @return Pseudo-random integer from 0 to n inclusive.
 */
static inline uint64_t opennmsmodem_xorshift_upto(opennmsmodem_xorshift *x, uint64_t n) {
    return opennmsmodem_xorshift_next(x) % (n + 1);
}

/**
 * @brief Uniform integer in [0, n).
 * @param x Generator.
 * @param n Bound (0 behaves as 1).
 * @return Pseudo-random integer from 0 to n - 1.
 */
static inline uint32_t opennmsmodem_xorshift_below(opennmsmodem_xorshift *x, uint32_t n) {
    return (uint32_t) ((opennmsmodem_xorshift_next(x) >> 11) % (uint64_t) (n ? n : 1));
}

/**
 * @brief Uniform double in [0, 1).
 * @param x Generator.
 * @return Pseudo-random double in [0, 1).
 */
static inline double opennmsmodem_xorshift_uniform(opennmsmodem_xorshift *x) {
    return (double) (opennmsmodem_xorshift_next(x) >> 11) / (double) (1ULL << 53);
}

/** @brief Watches host data for the B2F "FS" proposal answer and the "FQ" quit command. */
typedef struct {
    bool fs;   ///< An FS line was seen.
    bool quit; ///< An FQ line was seen.
} opennmsmodem_b2f;

/**
 * @brief Observes one block of host data.
 * @param b Snooper.
 * @param block Data.
 * @param n Length.
 */
void opennmsmodem_b2f_observe(opennmsmodem_b2f *b, const uint8_t *block, size_t n);

/** @brief Compression mode of a link. */
typedef enum {
    OPENNMSMODEM_COMP_OFF = 0,   ///< No compression.
    OPENNMSMODEM_COMP_TEXT = 1,  ///< VARA text compression.
    OPENNMSMODEM_COMP_FILES = 2, ///< Deflate chunks (B2F binary).
} opennmsmodem_compression;

/**
 * @brief Compression mode from its 2-bit field.
 * @param b Field.
 * @return Compression mode encoded by the field.
 */
static inline opennmsmodem_compression opennmsmodem_comp_from_bits(uint8_t b) {
    return b == 1 ? OPENNMSMODEM_COMP_TEXT : b == 2 ? OPENNMSMODEM_COMP_FILES : OPENNMSMODEM_COMP_OFF;
}

/**
 * @brief Builds one files-mode chunk: a 2-byte header (deflate flag and length) and the body.
 * @param data Raw data.
 * @param n Length in bytes; at most 32767, the largest length the 15-bit length field of the header can carry. A larger
 *        value ends the program through opennmsmodem_fatal().
 * @param out Receives the chunk (appended).
 */
void opennmsmodem_files_chunk(const uint8_t *data, size_t n, opennmsmodem_bytes *out);

/**
 * @brief Replaces the queued raw data with files-mode chunks.
 * @param buf Queue.
 */
void opennmsmodem_chunk_queue(opennmsmodem_bytes *buf);

/** @brief Collects host data into files-mode chunks after a pause. */
typedef struct {
    opennmsmodem_bytes stage;   ///< Data not yet chunked.
    opennmsmodem_time flush_at; ///< Time the stage is flushed (OPENNMSMODEM_NO_TIME when unset).
} opennmsmodem_files_stager;

/**
 * @brief Initialises a stager.
 * @param s Stager.
 */
void opennmsmodem_files_stager_init(opennmsmodem_files_stager *s);

/**
 * @brief Releases a stager.
 * @param s Stager.
 */
void opennmsmodem_files_stager_free(opennmsmodem_files_stager *s);

/**
 * @brief Discards staged data.
 * @param s Stager.
 */
void opennmsmodem_files_stager_clear(opennmsmodem_files_stager *s);

/**
 * @brief Stages host data, chunking every full block.
 * @param s Stager.
 * @param now Current time.
 * @param data Data.
 * @param n Length.
 * @param out Queue receiving the chunks.
 */
void opennmsmodem_files_stager_push(opennmsmodem_files_stager *s, opennmsmodem_time now, const uint8_t *data, size_t n, opennmsmodem_bytes *out);

/**
 * @brief Chunks everything staged.
 * @param s Stager.
 * @param out Queue receiving the chunk.
 */
void opennmsmodem_files_stager_flush(opennmsmodem_files_stager *s, opennmsmodem_bytes *out);

/**
 * @brief Whether the flush time has passed.
 * @param s Stager.
 * @param now Current time.
 * @return True when due.
 */
static inline bool opennmsmodem_files_stager_due(const opennmsmodem_files_stager *s, opennmsmodem_time now) {
    return s->flush_at != OPENNMSMODEM_NO_TIME && now >= s->flush_at;
}

/** @brief Reassembles files-mode chunks from received data. */
typedef struct {
    opennmsmodem_bytes buf; ///< Data not yet forming a complete chunk.
    bool cancelled;         ///< A chunk could not be decoded: the transfer is cancelled and later data is discarded.
} opennmsmodem_files_reader;

/** @brief List of byte blocks. */
typedef OPENNMSMODEM_VEC(opennmsmodem_bytes) opennmsmodem_blocks;

/**
 * @brief Releases every block and the list.
 * @param b Blocks.
 */
void opennmsmodem_blocks_free(opennmsmodem_blocks *b);

/**
 * @brief Adds received data and returns the complete, inflated chunks.
 * @param r Reader.
 * @param data Data.
 * @param n Length.
 * @param out Receives the blocks (appended; empty blocks are dropped).
 * @return False once, when a chunk cannot be decoded: the chunk and the rest of the transfer are discarded, and every later
 *         call on this reader returns true without output.
 */
bool opennmsmodem_files_reader_push(opennmsmodem_files_reader *r, const uint8_t *data, size_t n, opennmsmodem_blocks *out);

#define OPENNMSMODEM_TC_START_STATE 1   ///< Initial text compression state.
#define OPENNMSMODEM_TC_MAX_PHRASE 39   ///< Longest dictionary phrase.
#define OPENNMSMODEM_TC_TRIAL_BYTES 150 ///< Bytes tried to decide whether a turn compresses.

/** @brief Result of a text compression. */
typedef struct {
    opennmsmodem_bytes bytes; ///< Compressed bytes.
    size_t consumed;          ///< Input bytes consumed.
    size_t end_state;         ///< State after the last phrase.
} opennmsmodem_tc_encoded;

/**
 * @brief Compresses text into at most cap bytes.
 * @param data Input.
 * @param n Input length.
 * @param cap Output capacity in bytes.
 * @param state Initial state (1..8, others use the start state).
 * @return Result (bytes released by the caller).
 */
opennmsmodem_tc_encoded opennmsmodem_tc_compress(const uint8_t *data, size_t n, size_t cap, size_t state);

/**
 * @brief Whether the beginning of the queue compresses.
 * @param q Queue.
 * @param n Length.
 * @return True when the compressed trial is shorter than its input.
 */
bool opennmsmodem_tc_turn_compresses(const uint8_t *q, size_t n);

/**
 * @brief Input bytes worth offering to fill a frame of the given room.
 * @param room Frame room.
 * @return Number of queued bytes to offer to the text compressor.
 */
static inline size_t opennmsmodem_tc_input_window(size_t room) {
    return 3 * room + OPENNMSMODEM_TC_MAX_PHRASE;
}

/**
 * @brief Compresses the start of the queue into one frame.
 * @param q Queue.
 * @param n Length.
 * @param room Frame room.
 * @param state Initial state.
 * @return Encoded frame bytes with the number of input bytes consumed and the compression state after them.
 */
opennmsmodem_tc_encoded opennmsmodem_tc_fill_frame(const uint8_t *q, size_t n, size_t room, size_t state);

/**
 * @brief Whether the queue fits in a number of frames.
 * @param q Queue.
 * @param n Length.
 * @param frames Frames (1 or 2).
 * @param room Room of a frame.
 * @param last_room Room of the last frame.
 * @param state Initial state.
 * @return True when it fits.
 */
bool opennmsmodem_tc_fits_frames(const uint8_t *q, size_t n, size_t frames, size_t room, size_t last_room, size_t state);

/**
 * @brief Largest text one text-compressed frame may inflate to.
 *
 * A frame carries at most 7302 payload bytes, the largest FM data payload. The densest dictionary entry expands 29 bytes
 * for 6 code bits, so 8 * 7302 payload bits inflate to at most 8 * 7302 * 29 / 6 = 282344 bytes.
 */
#define OPENNMSMODEM_TC_MAX_OUT 282344

/**
 * @brief Decompresses a payload.
 * @param payload Payload.
 * @param n Length.
 * @param out Receives the text (appended).
 * @param end_state Receives the final state (may be NULL).
 * @return False on an invalid payload, or when it would inflate beyond OPENNMSMODEM_TC_MAX_OUT (out is then left as it was).
 */
bool opennmsmodem_tc_decompress(const uint8_t *payload, size_t n, opennmsmodem_bytes *out, size_t *end_state);

/** @brief Bandwidth carried by a link event. */
typedef struct {
    bool fm;                ///< FM link.
    opennmsmodem_bw hf;     ///< HF bandwidth.
    opennmsmodem_fmbw fmbw; ///< FM bandwidth.
} opennmsmodem_link_bw;

/** @brief Settings the host applies to sessions. */
typedef struct {
    char mycalls[5][OPENNMSMODEM_CALL_MAX]; ///< Own calls as the host spelled them (the first is the primary).
    size_t nmycalls;                        ///< Number of calls.
    bool chat;                              ///< Chat mode.
    bool registered;                        ///< Registered licence.
    uint32_t retries;                       ///< Connect attempts.
    opennmsmodem_compression compression;   ///< Compression offered.
} opennmsmodem_host_settings;

/**
 * @brief Initialises settings with one call.
 * @param s Settings.
 * @param mycall Call, kept with its spelling.
 * @param retries Connect attempts.
 */
void opennmsmodem_host_settings_init(opennmsmodem_host_settings *s, const char *mycall, uint32_t retries);

/**
 * @brief Primary call.
 * @param s Settings.
 * @return Call ("" when none).
 */
static inline const char *opennmsmodem_host_primary_call(const opennmsmodem_host_settings *s) {
    return s->nmycalls ? s->mycalls[0] : "";
}

#define OPENNMSMODEM_QRT_RECEIVED "QRT Received" ///< Log line of a disconnect requested by the peer.

/** @brief Kind of a host event. */
typedef enum {
    OPENNMSMODEM_HE_CONNECTED,         ///< Link up.
    OPENNMSMODEM_HE_DISCONNECTED,      ///< Link down.
    OPENNMSMODEM_HE_UNABLE_TO_CONNECT, ///< Connect attempts exhausted.
    OPENNMSMODEM_HE_TIMED_OUT,         ///< Link lost.
    OPENNMSMODEM_HE_PENDING,           ///< Incoming connect heard.
    OPENNMSMODEM_HE_CANCEL_PENDING,    ///< Incoming connect cancelled.
    OPENNMSMODEM_HE_UNENCRYPTED,       ///< Link is not encrypted.
    OPENNMSMODEM_HE_REGISTERED,        ///< Peer registration status.
    OPENNMSMODEM_HE_BUFFER,            ///< Bytes waiting to be sent.
    OPENNMSMODEM_HE_DATA,              ///< Data received.
    OPENNMSMODEM_HE_SN,                ///< SNR report.
    OPENNMSMODEM_HE_RX_FRAME,          ///< FM frame received.
    OPENNMSMODEM_HE_LOG,               ///< Log line.
} opennmsmodem_host_kind;

/** @brief Host event. */
typedef struct {
    opennmsmodem_host_kind kind;          ///< Kind.
    char caller[OPENNMSMODEM_CALL_MAX];   ///< OPENNMSMODEM_HE_CONNECTED: caller.
    char answerer[OPENNMSMODEM_CALL_MAX]; ///< OPENNMSMODEM_HE_CONNECTED: answerer.
    char vias[2][OPENNMSMODEM_CALL_MAX];  ///< OPENNMSMODEM_HE_CONNECTED: digipeaters.
    size_t nvias;                         ///< OPENNMSMODEM_HE_CONNECTED: number of digipeaters.
    opennmsmodem_link_bw bw;              ///< OPENNMSMODEM_HE_CONNECTED: bandwidth.
    bool flag;                            ///< OPENNMSMODEM_HE_REGISTERED: registered.
    size_t count;                         ///< OPENNMSMODEM_HE_BUFFER: bytes.
    double sn;                            ///< OPENNMSMODEM_HE_SN: SNR in dB.
    int record;                           ///< OPENNMSMODEM_HE_RX_FRAME: FM record.
    opennmsmodem_bytes data;              ///< OPENNMSMODEM_HE_DATA: data; OPENNMSMODEM_HE_LOG: text (owned, not terminated).
} opennmsmodem_host_event;

/**
 * @brief Releases the payload of a host event.
 * @param e Event.
 */
void opennmsmodem_host_event_free(opennmsmodem_host_event *e);

/**
 * @brief Creates a host event without payload.
 * @param kind Kind.
 * @return Event of the given kind with every other field cleared.
 */
opennmsmodem_host_event opennmsmodem_host_event_make(opennmsmodem_host_kind kind);

/**
 * @brief Creates a data or log event.
 * @param kind OPENNMSMODEM_HE_DATA or OPENNMSMODEM_HE_LOG.
 * @param data Payload.
 * @param n Length.
 * @return Event (payload copied).
 */
opennmsmodem_host_event opennmsmodem_host_event_bytes(opennmsmodem_host_kind kind, const uint8_t *data, size_t n);

/**
 * @brief Creates a formatted log event.
 * @param fmt printf format.
 * @return Log event owning the formatted text.
 */
opennmsmodem_host_event opennmsmodem_host_event_log(const char *fmt, ...) OPENNMSMODEM_PRINTF(1, 2);

#define OPENNMSMODEM_TERMINATOR 0x14 ///< Byte that ends a short payload of an HF or FM data frame.

#define OPENNMSMODEM_BC_DEFAULT_PERSISTENCE 0.3 ///< Default p-persistence of unproto transmissions (HF and FM).

/** @brief Decoded CQ frame. */
typedef struct {
    char call[OPENNMSMODEM_CALL_MAX]; ///< Calling station.
    bool has_bw;                      ///< The bandwidth field is present.
    bool bw_known;                    ///< The bandwidth code is valid.
    opennmsmodem_bw bw;               ///< Bandwidth.
} opennmsmodem_cq;

/** @brief Alphabet of 6-bit call characters. */
extern const char OPENNMSMODEM_CALL_ALPHABET[38];

/**
 * @brief Splits and validates a call: 1..7 uppercase letters or digits and an optional SSID 0..15.
 * @param call Call.
 * @param base_len Receives the length of the base (may be NULL).
 * @param ssid Receives the SSID (may be NULL).
 * @return True when valid.
 */
bool opennmsmodem_call_parse(const char *call, size_t *base_len, uint8_t *ssid);

/**
 * @brief Host line announcing a CQ.
 * @param cq CQ.
 * @param out Receives the line.
 * @param cap Capacity of out.
 */
void opennmsmodem_cq_host_line(const opennmsmodem_cq *cq, char *out, size_t cap);

#endif // LIBMODEMCOMMON_ARQ_CORE_H
