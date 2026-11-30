/**
 * @file fm_ctrl.h
 * @brief VARA FM control frames: code numbers, codebooks of three-tone symbols, lead-in rows, tone synthesis and the
 *        adaptive lead-in length.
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

#ifndef LIBMODEMFM_FM_CTRL_H
#define LIBMODEMFM_FM_CTRL_H

#include "opennmsmodem_common.h"

#define OPENNMSMODEM_FC_ACK_STAY 1              ///< Acknowledge, stay at the level.
#define OPENNMSMODEM_FC_NACK 2                  ///< Negative acknowledge.
#define OPENNMSMODEM_FC_QRT 3                   ///< Disconnect.
#define OPENNMSMODEM_FC_BREAK 4                 ///< Break (request the turn).
#define OPENNMSMODEM_FC_ACK_UP2 5               ///< Acknowledge, two levels up.
#define OPENNMSMODEM_FC_ACK_DOWN 6              ///< Acknowledge, one level down.
#define OPENNMSMODEM_FC_ACK_UP1 7               ///< Acknowledge, one level up.
#define OPENNMSMODEM_FC_ACK_UP3 8               ///< Acknowledge, three levels up.
#define OPENNMSMODEM_FC_ACK_UP6 9               ///< Acknowledge, six levels up.
#define OPENNMSMODEM_FC_ACK_SECOND_ONLY 10      ///< Only the second frame was received.
#define OPENNMSMODEM_FC_ACK_FIRST_ONLY 11       ///< Only the first frame was received.
#define OPENNMSMODEM_FC_ACK_REQ_0 12            ///< Acknowledge request, phase 0.
#define OPENNMSMODEM_FC_ACK_REQ_1 13            ///< Acknowledge request, phase 1.
#define OPENNMSMODEM_FC_GO_AHEAD 14             ///< Turn granted.
#define OPENNMSMODEM_FC_IDLE 20                 ///< Idle poll.
#define OPENNMSMODEM_FC_NO_TRAFFIC 21           ///< Nothing to send.
#define OPENNMSMODEM_FC_RELAY_FAILED 22         ///< A digipeater lost the frame.
#define OPENNMSMODEM_FC_CONNECT_REPLY_NARROW 23 ///< Connect reply, narrow.
#define OPENNMSMODEM_FC_CONNECT_REPLY_WIDE 24   ///< Connect reply, wide.

#define OPENNMSMODEM_FC_SYMBOL 1024    ///< Samples per control symbol.
#define OPENNMSMODEM_FC_CODE_ROWS 10   ///< Symbols per codeword.
#define OPENNMSMODEM_FC_LEAD_ROWS 28   ///< Lead-in rows.
#define OPENNMSMODEM_FC_NO_LEAD_ROW 29 ///< Lead row reported when no lead-in was heard.
#define OPENNMSMODEM_FC_BLOCK 7        ///< Bins per tone block.
#define OPENNMSMODEM_FC_CODE_BLOCK0 13 ///< First bin of the codeword blocks.
#define OPENNMSMODEM_FC_LEAD_BLOCK0 27 ///< First bin of the lead-in blocks.

/** @brief Three tone bins of one control symbol. */
typedef struct {
    uint32_t t[3]; ///< Tone bins.
} opennmsmodem_fc_tones;

/** @brief One FM codeword. */
typedef struct {
    opennmsmodem_fc_tones r[OPENNMSMODEM_FC_CODE_ROWS]; ///< Symbols.
} opennmsmodem_fc_codeword;

/** @brief FM codebook of a link: 22 data codes and the two connect replies. */
typedef struct {
    uint32_t key_d;                 ///< Downstream key (hash of the receiving station).
    uint32_t key_u;                 ///< Upstream key (hash of the sending station).
    opennmsmodem_fc_codeword c[24]; ///< Codewords of codes 1..24.
} opennmsmodem_fc_codebook;

/** @brief Which side of a digipeated link a control frame belongs to. */
typedef enum {
    OPENNMSMODEM_SIDE_SOURCE = 0, ///< Towards the caller.
    OPENNMSMODEM_SIDE_TARGET = 1, ///< Towards the answerer.
} opennmsmodem_side;

/** @brief Adaptive lead-in length reported by the peer. */
typedef struct {
    uint8_t len;        ///< Current lead-in rows.
    int32_t max_missed; ///< Largest number of rows the peer missed.
    uint32_t reports;   ///< Reports received in this session.
} opennmsmodem_leadin_fm;

/**
 * @brief Builds a codebook.
 *
 * The data codes are seeded from key_d + 10 and the connect replies from key_u + 199 with opennmsmodem_rnd_seed_wide().
 *
 * @param cb Output codebook.
 * @param key_d Downstream key.
 * @param key_u Upstream key.
 */
void opennmsmodem_fc_codebook_init(opennmsmodem_fc_codebook *cb, uint32_t key_d, uint32_t key_u);

/**
 * @brief Codeword of code c (1..24).
 * @param cb Codebook of the link.
 * @param c Code number, 1 to 24.
 * @return Codeword of the code (owned by the codebook).
 */
static inline const opennmsmodem_fc_codeword *opennmsmodem_fc_code(const opennmsmodem_fc_codebook *cb, uint32_t c) {
    return &cb->c[c - 1];
}

/**
 * @brief The 28 lead-in rows (built once).
 * @return Static table of the 28 lead-in rows.
 */
const opennmsmodem_fc_tones *opennmsmodem_fc_lead_in(void);

/**
 * @brief Output gain of control frames at a drive level.
 * @param drive_db Drive level in dB.
 * @return Amplitude gain.
 */
double opennmsmodem_fc_gain(double drive_db);

/**
 * @brief Audio of a control frame: the last `lead` lead-in rows and the codeword.
 * @param cb Codebook.
 * @param code Code 1..24.
 * @param lead Lead-in rows (0..28).
 * @param drive_db Drive level in dB.
 * @param out Receives the samples (appended).
 */
void opennmsmodem_fc_frame_audio(const opennmsmodem_fc_codebook *cb, uint32_t code, size_t lead, double drive_db, opennmsmodem_f64v *out);

/**
 * @brief Default lead-in state (28 rows).
 * @param l Lead-in state to initialise with the full 28-row lead-in.
 */
void opennmsmodem_leadin_fm_init(opennmsmodem_leadin_fm *l);
/**
 * @brief Restarts the report count at the start of a session.
 * @param l Lead-in state.
 */
static inline void opennmsmodem_leadin_fm_new_session(opennmsmodem_leadin_fm *l) {
    l->reports = 0;
}
/**
 * @brief Adapts the lead-in to the first lead row the peer heard.
 * @param l State.
 * @param row Reported row.
 * @return New lead-in length.
 */
uint8_t opennmsmodem_leadin_fm_report(opennmsmodem_leadin_fm *l, uint8_t row);
/**
 * @brief OFDM lead-in symbols of a data frame for c control rows.
 * @param c Number of control lead-in rows.
 * @return OFDM lead-in symbols of the data frame, ceil(8 * c / 9).
 */
static inline size_t opennmsmodem_fm_data_lead_in(uint8_t c) {
    return (8 * (size_t) c + 8) / 9;
}
/**
 * @brief OFDM lead-in symbols of a data frame for the current lead-in.
 * @param l Lead-in state.
 * @return OFDM lead-in symbols of a data frame for the current lead-in length.
 */
static inline size_t opennmsmodem_leadin_fm_data_symbols(const opennmsmodem_leadin_fm *l) {
    return opennmsmodem_fm_data_lead_in(l->len);
}

#endif // LIBMODEMFM_FM_CTRL_H
