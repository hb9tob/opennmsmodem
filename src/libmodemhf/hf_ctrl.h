/**
 * @file hf_ctrl.h
 * @brief VARA HF control frames: code numbers, the three tone formats, codebooks, lead-in grids and tone synthesis.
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

#ifndef LIBMODEMHF_HF_CTRL_H
#define LIBMODEMHF_HF_CTRL_H

#include "hf_level.h"
#include "opennmsmodem_common.h"
#include "rnd.h"

#define OPENNMSMODEM_HC_ACK_STAY 1            ///< Acknowledge, stay at the level.
#define OPENNMSMODEM_HC_NACK 2                ///< Negative acknowledge.
#define OPENNMSMODEM_HC_QRT 3                 ///< Disconnect (with CW identification).
#define OPENNMSMODEM_HC_ACK_UP2 5             ///< Acknowledge, two levels up.
#define OPENNMSMODEM_HC_ACK_DOWN 6            ///< Acknowledge, one level down.
#define OPENNMSMODEM_HC_ACK_UP1 7             ///< Acknowledge, one level up.
#define OPENNMSMODEM_HC_ACK_UP3 8             ///< Acknowledge, three levels up.
#define OPENNMSMODEM_HC_ACK_UP4 9             ///< Acknowledge, four levels up.
#define OPENNMSMODEM_HC_ACK_SECOND_ONLY 10    ///< Only the second frame was received.
#define OPENNMSMODEM_HC_ACK_FIRST_ONLY 11     ///< Only the first frame was received.
#define OPENNMSMODEM_HC_ACK_REQ_0 12          ///< Acknowledge request, phase 0.
#define OPENNMSMODEM_HC_ACK_REQ_1 13          ///< Acknowledge request, phase 1.
#define OPENNMSMODEM_HC_GO_AHEAD 14           ///< Turn granted.
#define OPENNMSMODEM_HC_CONNECT_REPLY_2300 15 ///< First 2300 Hz connect reply (quality 1..4).
#define OPENNMSMODEM_HC_NACK_MISSED 19        ///< Negative acknowledge after a missed frame.
#define OPENNMSMODEM_HC_NO_TRAFFIC 21         ///< Nothing to send.
#define OPENNMSMODEM_HC_CONNECT_REPLY_500 22  ///< First 500 Hz connect reply.
#define OPENNMSMODEM_HC_CONNECT_REQ_2300 26   ///< First 2300 Hz connect request (alias 0..4).
#define OPENNMSMODEM_HC_CONNECT_REQ_500 31    ///< First 500 Hz connect request.
#define OPENNMSMODEM_HC_CONNECT_REQ_2750 36   ///< First 2750 Hz connect request.
#define OPENNMSMODEM_HC_CONNECT_REPLY_2750 41 ///< First 2750 Hz connect reply.
#define OPENNMSMODEM_HC_REJECT 43             ///< Connection rejected.
#define OPENNMSMODEM_HC_KISS_L1 45            ///< Unproto announcement at level 1.
#define OPENNMSMODEM_HC_QRT_NO_CWID 46        ///< Disconnect without CW identification.
#define OPENNMSMODEM_HC_KISS_L2 47            ///< Unproto announcement at level 2.
#define OPENNMSMODEM_HC_CQ 48                 ///< CQ frame announcement.
#define OPENNMSMODEM_HC_BREAK 49              ///< Break (request the turn).
#define OPENNMSMODEM_HC_IDLE 50               ///< Idle poll.
#define OPENNMSMODEM_HC_START_LEVEL 50        ///< Base of the start-level codes (51..57).
#define OPENNMSMODEM_HC_KISS_L4 58            ///< Unproto announcement at level 4.
#define OPENNMSMODEM_HC_ALIASES 5             ///< Call sign aliases per connect request family.
#define OPENNMSMODEM_HC_QUALITIES 4           ///< Qualities per connect reply family.
#define OPENNMSMODEM_HC_START_LEVELS 7        ///< Start-level codes.

#define OPENNMSMODEM_HC_SYMBOL_SAMPLES 2048 ///< Samples per control symbol at 48 kHz.
#define OPENNMSMODEM_HC_NUM_CODES 58        ///< Number of control codes.
#define OPENNMSMODEM_HC_TONE_BIN 64         ///< Bin of the tuning tone.
#define OPENNMSMODEM_HC_COMB 14             ///< Tones per comb block.
#define OPENNMSMODEM_TUNE_BACKOFF_DB 6.4    ///< Back-off of the tuning tone.
#define OPENNMSMODEM_CWID_BACKOFF_DB 9.6    ///< Back-off of the CW identification.

/** @brief Control frame formats (more tones, shorter frames for better links). */
typedef enum {
    OPENNMSMODEM_FMT0 = 0, ///< 31 symbols, one tone.
    OPENNMSMODEM_FMT1 = 1, ///< 15 symbols, one tone.
    OPENNMSMODEM_FMT2 = 2, ///< 7 symbols, two tones.
} opennmsmodem_fmt;

/** @brief Parameters of a control format. */
typedef struct {
    uint32_t nsym;        ///< Symbols including the reference.
    size_t ntones;        ///< Tones per symbol.
    double lead_long_ms;  ///< Lead-in of long-lead codes.
    double lead_short_ms; ///< Lead-in of other codes.
    uint32_t min_hits;    ///< Tone hits needed for a detection.
    float snr_db;         ///< SNR threshold.
    float k_db;           ///< Power correction.
} opennmsmodem_format;

/** @brief Which side of the link sends a codeword. */
typedef enum {
    OPENNMSMODEM_ANSWERER = 0, ///< Station that answered the call.
    OPENNMSMODEM_CALLER = 1,   ///< Station that placed the call.
} opennmsmodem_role;

/** @brief One control symbol: one or two tone bins. */
typedef struct {
    uint32_t t[2]; ///< Tone bins.
    uint8_t n;     ///< Number of tones.
} opennmsmodem_sym;

/** @brief Codeword of up to 31 symbols. */
typedef struct {
    opennmsmodem_sym s[32]; ///< Symbols.
    uint8_t n;              ///< Number of symbols.
} opennmsmodem_codeword;

/** @brief Receive and transmit codewords of every code and format for one link. */
typedef struct {
    opennmsmodem_bw bw;                                               ///< Bandwidth the codebook was built for.
    opennmsmodem_codeword codes[2][3][OPENNMSMODEM_HC_NUM_CODES + 1]; ///< [0 = rx, 1 = tx][format][code].
} opennmsmodem_codebook;

/** @brief Lead-in grids: 100 symbols per format. */
typedef struct {
    opennmsmodem_sym s[3][100]; ///< [format][symbol].
} opennmsmodem_leadin;

/**
 * @brief Parameters of a format.
 * @param f Control frame format.
 * @return Static parameters of the format.
 */
const opennmsmodem_format *opennmsmodem_fmt_params(opennmsmodem_fmt f);
/**
 * @brief Waveform normalisation of a format (sqrt 2 for one tone, 2 for two).
 * @param f Control frame format.
 * @return Normalisation divisor applied to the waveform of the format.
 */
double opennmsmodem_fmt_norm(opennmsmodem_fmt f);
/**
 * @brief Next more robust format.
 * @param f Control frame format.
 * @return OPENNMSMODEM_FMT1 for OPENNMSMODEM_FMT2, OPENNMSMODEM_FMT0 for any other format.
 */
opennmsmodem_fmt opennmsmodem_fmt_more_robust(opennmsmodem_fmt f);
/**
 * @brief Format from the two reply bits of a frame.
 * @param r Reply bits (0, 1 or 2; any larger value maps to OPENNMSMODEM_FMT2).
 * @return Format selected by the bits.
 */
opennmsmodem_fmt opennmsmodem_fmt_from_bits(uint8_t r);
/**
 * @brief Other side of a role.
 * @param r Own role.
 * @return Role of the other station of the link.
 */
static inline opennmsmodem_role opennmsmodem_role_peer(opennmsmodem_role r) {
    return r == OPENNMSMODEM_ANSWERER ? OPENNMSMODEM_CALLER : OPENNMSMODEM_ANSWERER;
}

/**
 * @brief Connect request code of a bandwidth and alias.
 * @param bw Bandwidth requested.
 * @param alias Alias index of the call, 0 to OPENNMSMODEM_HC_ALIASES - 1.
 * @return Control code of the connect request.
 */
uint32_t opennmsmodem_hc_connect_req(opennmsmodem_bw bw, uint32_t alias);
/**
 * @brief Decodes a connect request code into its bandwidth and alias.
 * @param code Control code.
 * @param bw Receives the bandwidth (may be NULL).
 * @param alias Receives the alias index (may be NULL).
 * @return True when the code is a connect request.
 */
bool opennmsmodem_hc_connect_req_alias(uint32_t code, opennmsmodem_bw *bw, uint32_t *alias);
/**
 * @brief Connect reply code of a bandwidth and quality (1..4).
 * @param bw Bandwidth of the link.
 * @param q Reported quality, 1 to 4.
 * @return Control code of the connect reply.
 */
uint32_t opennmsmodem_hc_connect_reply(opennmsmodem_bw bw, uint32_t q);
/**
 * @brief Decodes a connect reply code into its bandwidth and quality.
 * @param code Control code.
 * @param bw Receives the bandwidth (may be NULL).
 * @param q Receives the quality (may be NULL).
 * @return True when the code is a connect reply.
 */
bool opennmsmodem_hc_connect_reply_q(uint32_t code, opennmsmodem_bw *bw, uint32_t *q);
/**
 * @brief Start-level code for level n (1..7).
 * @param n Start level, 1 to 7.
 * @return Control code announcing the start level.
 */
static inline uint32_t opennmsmodem_hc_start_level_code(uint32_t n) {
    return OPENNMSMODEM_HC_START_LEVEL + n;
}
/**
 * @brief Level of a start-level code, 0 when the code is not one.
 * @param code Control code.
 * @return Start level 1 to 7, or 0 when the code is not a start-level code.
 */
uint32_t opennmsmodem_hc_start_level(uint32_t code);
/**
 * @brief True for a code that uses the long lead-in.
 * @param code Control code.
 * @return True when the code is sent with the long lead-in.
 */
bool opennmsmodem_hc_long_leadin(uint32_t code);
/**
 * @brief True for a KISS announcement code.
 * @param code Control code.
 * @return True when the code announces KISS unproto frames.
 */
bool opennmsmodem_hc_is_kiss(uint32_t code);

/**
 * @brief Comb family of a code (1 = 500 Hz layout, 2 = 2300 Hz, 3 = 2750 Hz).
 * @param code Control code.
 * @param bw Bandwidth of the link, used for codes that do not carry their own.
 * @return Comb family: 1 for KISS announcements and CQ, the family of the encoded bandwidth for connect codes (a 2750 Hz request uses family 2), the family of
 *         bw otherwise.
 */
uint32_t opennmsmodem_hc_family(uint32_t code, opennmsmodem_bw bw);
/**
 * @brief Comb family of a bandwidth.
 * @param bw Bandwidth.
 * @return 1 for 500 Hz, 2 for 2300 Hz, 3 for 2750 Hz.
 */
uint32_t opennmsmodem_hc_bw_family(opennmsmodem_bw bw);
/**
 * @brief Comb of a family: number of blocks minus one and offset of the first block.
 * @param v Family.
 * @param n Receives the number of blocks minus one.
 * @param off Receives the first bin.
 */
void opennmsmodem_hc_family_comb(uint32_t v, uint32_t *n, uint32_t *off);

/**
 * @brief Draws one codeword.
 * @param r Generator.
 * @param f Format.
 * @param v Comb family.
 * @param out Codeword.
 */
void opennmsmodem_hc_gen_code(opennmsmodem_rnd *r, opennmsmodem_fmt f, uint32_t v, opennmsmodem_codeword *out);

/**
 * @brief Builds the codebook of a link.
 *
 * Every codeword group is seeded with opennmsmodem_rnd_seed_wide().
 *
 * @param seed_value Link seed (hash of the answerer's call, 0 while listening).
 * @param mycall_hashes Hashes of the local call signs.
 * @param role Local role.
 * @param bw Bandwidth.
 * @return Codebook, released with opennmsmodem_free().
 */
opennmsmodem_codebook *opennmsmodem_codebook_new(uint32_t seed_value, const uint32_t mycall_hashes[5], opennmsmodem_role role, opennmsmodem_bw bw);

/**
 * @brief Replaces the BREAK and IDLE codewords with the per-connection ones and returns the generator state used for
 *        the transmit random draws of the link.
 *
 * Seeded with opennmsmodem_rnd_seed_wide(), like opennmsmodem_codebook_new().
 *
 * @param cb Codebook.
 * @param seed_value Hash of the caller.
 * @param role Local role.
 * @return Generator positioned after the last codeword.
 */
opennmsmodem_rnd opennmsmodem_codebook_set_connect(opennmsmodem_codebook *cb, uint32_t seed_value, opennmsmodem_role role);

/**
 * @brief Receive codeword of a format and code.
 * @param cb Codebook of the link.
 * @param f Control frame format.
 * @param code Control code.
 * @return Codeword the receiver correlates against (owned by the codebook).
 */
static inline const opennmsmodem_codeword *opennmsmodem_codebook_rx(const opennmsmodem_codebook *cb, opennmsmodem_fmt f, uint32_t code) {
    return &cb->codes[0][f][code];
}
/**
 * @brief Transmit codeword of a format and code.
 * @param cb Codebook of the link.
 * @param f Control frame format.
 * @param code Control code.
 * @return Codeword the transmitter sends (owned by the codebook).
 */
static inline const opennmsmodem_codeword *opennmsmodem_codebook_tx(const opennmsmodem_codebook *cb, opennmsmodem_fmt f, uint32_t code) {
    return &cb->codes[1][f][code];
}

/**
 * @brief Builds the lead-in grids.
 * @param g Output grids.
 */
void opennmsmodem_leadin_grids(opennmsmodem_leadin *g);

/**
 * @brief Lead-in symbols of a code in a format, plus extra symbols.
 * @param f Control frame format.
 * @param code Control code, which selects the short or long lead-in.
 * @param extra Additional symbols appended to the lead-in.
 * @return Number of lead-in symbols.
 */
uint32_t opennmsmodem_leadin_symbols(opennmsmodem_fmt f, uint32_t code, uint32_t extra);

/**
 * @brief Synthesises lead-in and codeword symbols (each symbol is the mean of its tones).
 * @param lead Lead-in symbols.
 * @param nlead Number of lead-in symbols.
 * @param cw Codeword (may be NULL).
 * @param out Receives the samples (appended).
 */
void opennmsmodem_hc_synth(const opennmsmodem_sym *lead, size_t nlead, const opennmsmodem_codeword *cw, opennmsmodem_f64v *out);

/**
 * @brief Output gain of a control frame of a format at a drive level.
 * @param f Format.
 * @param drive_db Drive level in dB.
 * @return Amplitude gain.
 */
double opennmsmodem_hc_gain(opennmsmodem_fmt f, double drive_db);

/**
 * @brief Audio of a control frame before the output gain.
 * @param g Lead-in grids.
 * @param cb Codebook.
 * @param f Format.
 * @param code Code.
 * @param extra Extra lead-in symbols.
 * @param out Receives the samples (appended).
 */
void opennmsmodem_hc_frame_audio(const opennmsmodem_leadin *g, const opennmsmodem_codebook *cb, opennmsmodem_fmt f, uint32_t code, uint32_t extra,
                                 opennmsmodem_f64v *out);

/**
 * @brief Drive back-off of a waveform with a peak-to-average ratio u.
 * @param u Peak-to-average ratio of the waveform in dB.
 * @return Back-off in dB, u + 2 + (10 - u) / 5.
 */
static inline double opennmsmodem_hf_backoff_db(double u) {
    return u + 2.0 + (10.0 - u) / 5.0;
}
/**
 * @brief Output gain of a waveform with a peak-to-average ratio u at a drive level.
 * @param u Peak-to-average ratio of the waveform in dB.
 * @param drive_db Drive level in dB.
 * @return Amplitude gain, 10^((drive_db - back-off) / 20).
 */
static inline double opennmsmodem_hf_gain(double u, double drive_db) {
    return opennmsmodem_db_amp(drive_db - opennmsmodem_hf_backoff_db(u));
}

/**
 * @brief One symbol of the HF tuning tone.
 * @param drive_db Drive level in dB.
 * @param out Receives OPENNMSMODEM_HC_SYMBOL_SAMPLES samples (appended).
 */
void opennmsmodem_hf_tune_symbol(double drive_db, opennmsmodem_f64v *out);

#endif // LIBMODEMHF_HF_CTRL_H
