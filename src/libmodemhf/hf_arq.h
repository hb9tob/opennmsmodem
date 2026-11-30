/**
 * @file hf_arq.h
 * @brief VARA HF ARQ: frame helpers, rate adaptation, timing, turn control, the session state machine and unproto broadcast.
 *
 * The session is a pure state machine: the station feeds it control detections, decoded transmissions, host
 * commands, transmit completions and the current time, and pops outputs (transmissions, receiver configurations
 * and host events). Time is counted in 48 kHz samples.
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

#ifndef LIBMODEMHF_HF_ARQ_H
#define LIBMODEMHF_HF_ARQ_H

#include "arq_link.h"
#include "hf_kiss.h"
#include "hf_frame.h"
#include "hf_ctrl.h"
#include "hf_unproto.h"

#define OPENNMSMODEM_HF_HINT_MAX 6                    ///< Largest queue hint.
#define OPENNMSMODEM_HF_UNREGISTERED_MAX_LEVEL 4      ///< Highest level of an unregistered station.
#define OPENNMSMODEM_HF_TICK ((opennmsmodem_time) 64) ///< Protocol tick in samples.

/**
 * @brief Normalised SNR threshold of a control format.
 * @param f Format.
 * @return Threshold in dB.
 */
double opennmsmodem_hf_ctrl_thr(opennmsmodem_fmt f);

/**
 * @brief Most compact control format usable at a level.
 * @param bw Bandwidth.
 * @param level Record.
 * @return Control frame format.
 */
opennmsmodem_fmt opennmsmodem_hf_format_for_level(opennmsmodem_bw bw, int level);

/** @brief Reply format tracker of the control frames heard. */
typedef struct {
    float prev_snr;     ///< Previous normalised SNR.
    size_t prev_missed; ///< Previous missed tones.
} opennmsmodem_reply_format;

/**
 * @brief Initialises a reply format tracker.
 * @param r Tracker.
 */
void opennmsmodem_reply_format_init(opennmsmodem_reply_format *r);

/**
 * @brief Updates the tracker with a control detection.
 * @param r Tracker.
 * @param snr_norm Normalised SNR.
 * @param hits Tones hit.
 * @param rx Format received.
 * @param snr Receives the SNR used.
 * @return Format to ask the peer to use.
 */
opennmsmodem_fmt opennmsmodem_reply_format_update(opennmsmodem_reply_format *r, double snr_norm, size_t hits, opennmsmodem_fmt rx, float *snr);

/**
 * @brief Payload room of a level.
 * @param bw Bandwidth.
 * @param level Record.
 * @return Payload bytes available to user data in one frame of the level.
 */
size_t opennmsmodem_hf_payload_len(opennmsmodem_bw bw, int level);

/**
 * @brief Queue hint for raw data.
 * @param bw Bandwidth.
 * @param level Record.
 * @param queued Bytes queued.
 * @return Queue hint telling the peer how much data is still waiting.
 */
uint8_t opennmsmodem_hf_queue_hint(opennmsmodem_bw bw, int level, size_t queued);

/**
 * @brief Queue hint for text-compressed data.
 * @param bw Bandwidth.
 * @param level Record.
 * @param q Queue.
 * @param n Length.
 * @param state Compression state.
 * @return Queue hint computed on the compressed size of the queue.
 */
uint8_t opennmsmodem_hf_queue_hint_text(opennmsmodem_bw bw, int level, const uint8_t *q, size_t n, size_t state);

/** @brief Parsed HF data frame. */
typedef struct {
    opennmsmodem_hf_control ctrl; ///< Control fields.
    bool last;                    ///< Last frame of the turn.
    bool full;                    ///< Payload fills the frame.
    bool has_next_level;          ///< next_level is present.
    uint8_t next_level;           ///< Level offered for the reply.
    bool has_data;                ///< data is valid.
    const uint8_t *data;          ///< Payload (points into the frame).
    size_t ndata;                 ///< Payload length.
} opennmsmodem_hf_parsed;

/**
 * @brief Parses a data frame.
 * @param frame Frame.
 * @param n Length.
 * @param marker Expected terminator marker.
 * @param out Receives the fields.
 * @return False when the frame is too short.
 */
bool opennmsmodem_hf_parse(const uint8_t *frame, size_t n, uint8_t marker, opennmsmodem_hf_parsed *out);

/**
 * @brief Highest start level of a turn.
 * @param bw Bandwidth.
 * @param registered Registered station.
 * @param fs A B2F proposal answer is pending.
 * @param text Text compression is active.
 * @param header_sent The header is out.
 * @return Highest level the turn may start at.
 */
int opennmsmodem_hf_start_level_cap(opennmsmodem_bw bw, bool registered, bool fs, bool text, bool header_sent);

/**
 * @brief Minimum hint of the first frame of a turn.
 * @param bw Bandwidth.
 * @param level Record.
 * @param text Text compression is active.
 * @return Smallest queue hint of the first frame.
 */
uint8_t opennmsmodem_hf_hint_table_minimum(opennmsmodem_bw bw, int level, bool text);

#define OPENNMSMODEM_ADAPT_DISABLED (-100.0) ///< Margin of a disabled step.
#define OPENNMSMODEM_SN_NORM_DB 9.4          ///< Reference PAPR of the SNR normalisation.

/**
 * @brief Normalised SNR threshold of a level.
 * @param l Level.
 * @return Threshold in dB.
 */
double opennmsmodem_hf_step_thr(const opennmsmodem_hf_level *l);

/**
 * @brief One level down, skipping the levels flagged for it.
 * @param bw Bandwidth.
 * @param level Record.
 * @return Next lower usable level.
 */
int opennmsmodem_hf_step_down(opennmsmodem_bw bw, int level);

/** @brief SNR trend smoother (rising values are averaged with the previous one). */
typedef struct {
    double prev; ///< Previous value.
} opennmsmodem_snr_trend;

/** @brief QAM history of the adaptation. */
typedef enum {
    OPENNMSMODEM_QAM_NONE,       ///< No QAM frame yet.
    OPENNMSMODEM_QAM_RECEIVED,   ///< A QAM frame was received.
    OPENNMSMODEM_QAM_LOST_FIRST, ///< The first QAM frame was lost.
} opennmsmodem_qam_state;

/** @brief Rate adaptation state. */
typedef struct {
    opennmsmodem_bw bw;         ///< Bandwidth.
    double margin;              ///< Current SNR margin.
    double margin_decay;        ///< Decay per good frame.
    double margin_prev;         ///< Margin before the last loss.
    uint32_t ok_run;            ///< Good frames in a row.
    opennmsmodem_qam_state qam; ///< QAM history.
    int last;                   ///< Last level.
    uint32_t failed_climbs;     ///< Failed climbs in a row.
    int last_good;              ///< Last level received well.
} opennmsmodem_adapt;

/** @brief Margins of the steps 0..4 up. */
typedef double opennmsmodem_margins[5];

/**
 * @brief Initialises an adaptation.
 * @param a Adaptation.
 * @param bw Bandwidth.
 */
void opennmsmodem_adapt_init(opennmsmodem_adapt *a, opennmsmodem_bw bw);

/**
 * @brief Records a good frame.
 * @param a Adaptation.
 * @param level Record.
 */
void opennmsmodem_adapt_frame_ok(opennmsmodem_adapt *a, int level);

/**
 * @brief Records a lost frame.
 * @param a Adaptation.
 * @param level Record.
 */
void opennmsmodem_adapt_frame_lost(opennmsmodem_adapt *a, int level);

/**
 * @brief Margins of the possible steps.
 * @param a Adaptation.
 * @param snr_db SNR.
 * @param level Record.
 * @param out Receives the margins.
 */
void opennmsmodem_adapt_margins(const opennmsmodem_adapt *a, double snr_db, int level, opennmsmodem_margins out);

/**
 * @brief Level for an SNR.
 * @param a Adaptation.
 * @param snr_db SNR.
 * @param hi Highest level.
 * @param margin Minimum margin.
 * @return Level chosen for the SNR and the adaptation state, at most hi.
 */
int opennmsmodem_adapt_level_from_snr(opennmsmodem_adapt *a, double snr_db, int hi, double margin);

/**
 * @brief Level to offer the peer.
 * @param a Adaptation.
 * @param snr_db SNR.
 * @param hi Highest level.
 * @return Level offered to the peer.
 */
int opennmsmodem_adapt_offer_level(opennmsmodem_adapt *a, double snr_db, int hi);

/** @brief Acknowledgement decision. */
typedef struct {
    uint32_t code;   ///< Control code.
    int level;       ///< New level.
    bool stay_reset; ///< Reset the stay counter.
} opennmsmodem_decision;

/**
 * @brief Chooses the acknowledgement of a received turn.
 * @param bw Bandwidth.
 * @param level Record.
 * @param m Margins.
 * @param hint Peer's queue hint.
 * @param complete All frames were received.
 * @param max Highest level allowed.
 * @return Acknowledgement code and the level of the next turn.
 */
opennmsmodem_decision opennmsmodem_ack_decision(opennmsmodem_bw bw, int level, const opennmsmodem_margins m, uint8_t hint, bool complete, int max);

/** @brief Measured turnaround timing of the peer. */
typedef struct {
    opennmsmodem_bw bw;                           ///< Bandwidth.
    int64_t base;                                 ///< Base allowance in ticks.
    int64_t ctrl_delay;                           ///< Control reply delay.
    int64_t ctrl_allowance;                       ///< Control reply allowance.
    int64_t ctrl_n, ctrl_sum;                     ///< Control delay statistics.
    int64_t ack_delay[OPENNMSMODEM_HF_RECORDS];   ///< Acknowledgement delay per level.
    int64_t ack_windows[OPENNMSMODEM_HF_RECORDS]; ///< Acknowledgement window per level.
    int64_t sum[OPENNMSMODEM_HF_RECORDS];         ///< Acknowledgement delay sums.
    int64_t count[OPENNMSMODEM_HF_RECORDS];       ///< Acknowledgement delay counts.
    size_t n;                                     ///< Levels of the bandwidth.
    bool unset;                                   ///< No measurement yet.
} opennmsmodem_hf_timing;

/**
 * @brief Initialises timing.
 * @param t Timing.
 * @param bw Bandwidth.
 * @param chat_or_p2p Chat or peer-to-peer allowance.
 */
void opennmsmodem_hf_timing_init(opennmsmodem_hf_timing *t, opennmsmodem_bw bw, bool chat_or_p2p);

/**
 * @brief Resets the measurements.
 * @param t Timing.
 * @param chat_or_p2p Chat or peer-to-peer allowance.
 */
void opennmsmodem_hf_timing_reset(opennmsmodem_hf_timing *t, bool chat_or_p2p);

/**
 * @brief Records a control reply delay.
 * @param t Timing.
 * @param ticks Delay in ticks (negative when unknown).
 * @param calling The delay belongs to the connect reply.
 */
void opennmsmodem_hf_timing_ctrl(opennmsmodem_hf_timing *t, int64_t ticks, bool calling);

/**
 * @brief Records an acknowledgement delay.
 * @param t Timing.
 * @param level Record.
 * @param ticks Delay in ticks.
 */
void opennmsmodem_hf_timing_ack(opennmsmodem_hf_timing *t, int level, int64_t ticks);

/**
 * @brief Changes the bandwidth.
 * @param t Timing.
 * @param bw Bandwidth.
 */
void opennmsmodem_hf_timing_set_bw(opennmsmodem_hf_timing *t, opennmsmodem_bw bw);

/** @brief Session configuration. */
typedef struct {
    opennmsmodem_bw bw;              ///< Bandwidth.
    opennmsmodem_host_settings host; ///< Host settings.
    bool p2p;                        ///< Peer-to-peer timing.
    bool cwid;                       ///< Send a CW identification at the end.
    uint64_t seed;                   ///< PRNG seed.
    int offer_level;                 ///< Fixed offered level (0 = adaptive).
} opennmsmodem_hf_config;

/**
 * @brief Initialises a configuration.
 * @param c Configuration.
 * @param bw Bandwidth.
 * @param mycall Own call.
 */
void opennmsmodem_hf_config_init(opennmsmodem_hf_config *c, opennmsmodem_bw bw, const char *mycall);

/** @brief Session state. */
typedef enum {
    OPENNMSMODEM_HFS_LISTEN,      ///< Waiting for a call.
    OPENNMSMODEM_HFS_ANSWERING,   ///< Answered a connect request.
    OPENNMSMODEM_HFS_CALLING,     ///< Sending connect requests.
    OPENNMSMODEM_HFS_HEADER_SENT, ///< Header frame sent.
    OPENNMSMODEM_HFS_RECEIVING,   ///< Receiving the peer's turn.
    OPENNMSMODEM_HFS_BREAK,       ///< Requesting the turn.
    OPENNMSMODEM_HFS_SENDING,     ///< Sending data.
    OPENNMSMODEM_HFS_QRT,         ///< Disconnect sent.
    OPENNMSMODEM_HFS_CLOSING,     ///< CW identification sent.
    OPENNMSMODEM_HFS_IDLE_SENT,   ///< Idle poll sent.
    OPENNMSMODEM_HFS_IDLE,        ///< Link idle.
    OPENNMSMODEM_HFS_FQ_WAIT,     ///< Waiting after the B2F quit.
} opennmsmodem_hfs_state;

/** @brief Kind of a transmission request. */
typedef enum {
    OPENNMSMODEM_HTX_CTRL, ///< Control frame.
    OPENNMSMODEM_HTX_DATA, ///< Data frames.
    OPENNMSMODEM_HTX_CWID, ///< CW identification.
} opennmsmodem_htx_kind;

/** @brief Transmission request. */
typedef struct {
    opennmsmodem_htx_kind kind;       ///< Kind.
    uint32_t code;                    ///< OPENNMSMODEM_HTX_CTRL: code.
    opennmsmodem_fmt fmt;             ///< OPENNMSMODEM_HTX_CTRL: format.
    uint32_t extra;                   ///< OPENNMSMODEM_HTX_CTRL: extra lead-in symbols.
    int level;                        ///< OPENNMSMODEM_HTX_DATA: record.
    opennmsmodem_blocks frames;       ///< OPENNMSMODEM_HTX_DATA: frames (owned).
    char call[OPENNMSMODEM_CALL_MAX]; ///< OPENNMSMODEM_HTX_CWID: call.
    uint32_t blanks;                  ///< OPENNMSMODEM_HTX_CWID: leading blanks.
} opennmsmodem_hf_tx;

/** @brief Codebook keys of the receiver and transmitter. */
typedef struct {
    uint32_t seed;                  ///< Codebook seed (hash of the keyed call).
    uint32_t mycalls[5];            ///< Hashes of the own calls.
    opennmsmodem_role role;         ///< Role.
    bool has_connect;               ///< A connect key is set.
    uint32_t connect;               ///< Connect key hash.
    opennmsmodem_role connect_role; ///< Role of the connect key.
} opennmsmodem_hf_keys;

/** @brief Receiver configuration requested by the session. */
typedef struct {
    opennmsmodem_bw bw;        ///< Bandwidth.
    opennmsmodem_hf_keys keys; ///< Codebook keys.
    uint32_t codes[64];        ///< Control codes accepted.
    size_t ncodes;             ///< Number of codes.
    int levels[8];             ///< Records expected.
    size_t nlevels;            ///< Number of records.
    size_t nframes;            ///< Frames per transmission.
    bool linked;               ///< Link is up.
} opennmsmodem_hf_listen;

/** @brief Session output. */
typedef struct {
    opennmsmodem_out_kind kind;    ///< Kind.
    opennmsmodem_hf_tx tx;         ///< OPENNMSMODEM_OUT_TX.
    opennmsmodem_hf_listen listen; ///< OPENNMSMODEM_OUT_LISTEN.
    opennmsmodem_host_event host;  ///< OPENNMSMODEM_OUT_HOST.
} opennmsmodem_hf_output;

/**
 * @brief Releases the payload of an output.
 * @param o Output.
 */
void opennmsmodem_hf_output_free(opennmsmodem_hf_output *o);

/** @brief Control detection fed to the session. */
typedef struct {
    uint32_t code;           ///< Code.
    opennmsmodem_fmt fmt;    ///< Format.
    size_t hits;             ///< Tones hit.
    double snr_norm;         ///< Normalised SNR.
    opennmsmodem_time t_end; ///< End time.
} opennmsmodem_hf_ctrl_in;

/** @brief One received frame. */
typedef struct {
    bool ok;              ///< CRC matched.
    const uint8_t *bytes; ///< Frame bytes.
    size_t n;             ///< Length.
    double snr_db;        ///< SNR.
} opennmsmodem_hf_frame_in;

/** @brief Received transmission fed to the session. */
typedef struct {
    int level;                          ///< Record.
    opennmsmodem_hf_frame_in frames[2]; ///< Frames.
    size_t nframes;                     ///< Number of frames.
    opennmsmodem_time t_end;            ///< End time.
} opennmsmodem_hf_data_in;

/** @brief Opaque HF ARQ session. */
typedef struct opennmsmodem_hf_session opennmsmodem_hf_session;

/**
 * @brief Creates a session (it announces its listen configuration).
 * @param cfg Configuration.
 * @return New session in the listen state, released with opennmsmodem_hf_session_free().
 */
opennmsmodem_hf_session *opennmsmodem_hf_session_new(const opennmsmodem_hf_config *cfg);

/**
 * @brief Releases a session.
 * @param s Session.
 */
void opennmsmodem_hf_session_free(opennmsmodem_hf_session *s);

/**
 * @brief Pops the next output.
 * @param s Session.
 * @param out Receives the output (owned by the caller).
 * @return False when none is pending.
 */
bool opennmsmodem_hf_session_pop(opennmsmodem_hf_session *s, opennmsmodem_hf_output *out);

/**
 * @brief Current state.
 * @param s Session.
 * @return Current state of the session state machine.
 */
opennmsmodem_hfs_state opennmsmodem_hf_session_state(const opennmsmodem_hf_session *s);
/**
 * @brief Connect headers sent so far.
 * @param s Session.
 * @return Number of headers sent for the current call: the first one after the answer and one more for each refusal
 *         of the answerer (at most RETRIES more before the call is given up).
 */
uint32_t opennmsmodem_hf_session_header_sends(const opennmsmodem_hf_session *s);
/**
 * @brief Bandwidth.
 * @param s Session.
 * @return Bandwidth of the session.
 */
opennmsmodem_bw opennmsmodem_hf_session_bandwidth(const opennmsmodem_hf_session *s);
/**
 * @brief Mutable configuration.
 * @param s Session.
 * @return Configuration of the session, which the caller may change in place.
 */
opennmsmodem_hf_config *opennmsmodem_hf_session_config(opennmsmodem_hf_session *s);
/**
 * @brief Resets the timing measurements.
 * @param s Session whose turnaround measurements restart from the configured timing.
 */
void opennmsmodem_hf_session_reset_timing(opennmsmodem_hf_session *s);
/**
 * @brief Bytes waiting to be sent.
 * @param s Session.
 * @return Bytes queued in the session that have not been sent yet.
 */
size_t opennmsmodem_hf_session_buffered(const opennmsmodem_hf_session *s);

/**
 * @brief Drops the queued host data that is not on the air yet (CLEANTXBUFFER).
 *
 * Bytes of frames sent and not acknowledged yet, and bytes the peer needs to complete its receive reordering, stay
 * queued, so the link keeps its byte stream consistent. As in VARA HF no OPENNMSMODEM_HE_BUFFER event follows: the next one comes
 * with the next acknowledgement.
 *
 * @param s Session.
 * @return False (and nothing dropped) when no link is up.
 */
bool opennmsmodem_hf_session_clear_tx(opennmsmodem_hf_session *s);
/**
 * @brief Earliest timer (OPENNMSMODEM_NO_TIME when none or transmitting).
 * @param s Session.
 * @return Time of the earliest timer, OPENNMSMODEM_NO_TIME when no timer runs or while transmitting.
 */
opennmsmodem_time opennmsmodem_hf_session_next_deadline(const opennmsmodem_hf_session *s);
/**
 * @brief Starts a call.
 * @param s Session.
 * @param now Current time.
 * @param mycall Own call to use (NULL for the primary).
 * @param remote Called station.
 */
void opennmsmodem_hf_session_connect(opennmsmodem_hf_session *s, opennmsmodem_time now, const char *mycall, const char *remote);

/**
 * @brief Queues host data.
 * @param s Session.
 * @param now Current time.
 * @param data Data.
 * @param n Length.
 */
void opennmsmodem_hf_session_send(opennmsmodem_hf_session *s, opennmsmodem_time now, const uint8_t *data, size_t n);

/**
 * @brief Requests a disconnect once the queue is empty.
 * @param s Session.
 * @param now Current time.
 */
void opennmsmodem_hf_session_disconnect(opennmsmodem_hf_session *s, opennmsmodem_time now);

/**
 * @brief Requests an immediate disconnect.
 * @param s Session.
 * @param now Current time.
 */
void opennmsmodem_hf_session_abort(opennmsmodem_hf_session *s, opennmsmodem_time now);

/**
 * @brief Drops the link without a disconnect exchange.
 * @param s Session.
 */
void opennmsmodem_hf_session_drop_link(opennmsmodem_hf_session *s);

/**
 * @brief Tells the session whether a signal is on the channel.
 *
 * A calling station keeps its next connect request back while a signal is sensed, so that a long reply is not
 * keyed over; it checks again every quarter second and sends the request at the latest 8 s after it was due.
 * @param s Session.
 * @param active True while a signal is sensed (opennmsmodem_busy_sensing()).
 */
void opennmsmodem_hf_session_set_channel(opennmsmodem_hf_session *s, bool active);

/**
 * @brief Forces the value of the next break back-off draw instead of drawing it at random.
 * @param s Session.
 * @param r Value used for the next draw (0..2).
 */
void opennmsmodem_hf_session_set_break_draw(opennmsmodem_hf_session *s, uint32_t r);

/**
 * @brief Reports the end of a transmission.
 * @param s Session.
 * @param now End time.
 */
void opennmsmodem_hf_session_on_tx_done(opennmsmodem_hf_session *s, opennmsmodem_time now);

/**
 * @brief Runs the timers.
 * @param s Session.
 * @param now Current time.
 */
void opennmsmodem_hf_session_poll(opennmsmodem_hf_session *s, opennmsmodem_time now);

/**
 * @brief Feeds a control detection.
 * @param s Session.
 * @param now Current time.
 * @param c Detection.
 */
void opennmsmodem_hf_session_on_ctrl(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_ctrl_in *c);

/**
 * @brief Feeds a received transmission.
 * @param s Session.
 * @param now Current time.
 * @param d Transmission.
 */
void opennmsmodem_hf_session_on_data(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_data_in *d);

/** @brief Unproto transmission plan. */
typedef struct {
    uint32_t code;              ///< Announcement code.
    int level;                  ///< Record.
    opennmsmodem_blocks frames; ///< Frames (owned).
} opennmsmodem_bc_plan;

/** @brief Kind of a broadcast event. */
typedef enum {
    OPENNMSMODEM_BCE_PENDING,        ///< Transmission starting.
    OPENNMSMODEM_BCE_CANCEL_PENDING, ///< Transmission finished.
    OPENNMSMODEM_BCE_SEND,           ///< Send a plan.
    OPENNMSMODEM_BCE_EXPECT,         ///< Expect frames of a level (0 = stop).
    OPENNMSMODEM_BCE_SN,             ///< SNR of a received frame.
    OPENNMSMODEM_BCE_KISS,           ///< KISS frame received.
    OPENNMSMODEM_BCE_CQ,             ///< CQ received.
} opennmsmodem_bce_kind;

/** @brief Broadcast event. */
typedef struct {
    opennmsmodem_bce_kind kind; ///< Kind.
    opennmsmodem_bc_plan plan;  ///< OPENNMSMODEM_BCE_SEND.
    int level;                  ///< OPENNMSMODEM_BCE_EXPECT.
    double sn;                  ///< OPENNMSMODEM_BCE_SN.
    opennmsmodem_kiss_cmd cmd;  ///< OPENNMSMODEM_BCE_KISS.
    opennmsmodem_bytes data;    ///< OPENNMSMODEM_BCE_KISS (owned).
    opennmsmodem_cq cq;         ///< OPENNMSMODEM_BCE_CQ.
} opennmsmodem_bc_event;

/**
 * @brief Releases the payload of an event.
 * @param e Event.
 */
void opennmsmodem_bc_event_free(opennmsmodem_bc_event *e);

/** @brief Poll context of the broadcast engine. */
typedef struct {
    bool idle;              ///< The session is idle.
    bool busy;              ///< The channel is busy (carrier sense applies at every bandwidth unless IGNOREKISSDCD is ON).
    opennmsmodem_fmt reply; ///< Reply format.
    uint8_t marker;         ///< Terminator marker.
    size_t queued;          ///< Bytes queued (for the hint).
} opennmsmodem_bc_ctx;

/** @brief Opaque broadcast engine. */
typedef struct opennmsmodem_hf_broadcast opennmsmodem_hf_broadcast;

/**
 * @brief Creates a broadcast engine.
 * @param seed Seed of the random generator drawing the persistence slots.
 * @return New idle engine with the default persistence, released with opennmsmodem_hf_broadcast_free().
 */
opennmsmodem_hf_broadcast *opennmsmodem_hf_broadcast_new(uint64_t seed);
/**
 * @brief Releases a broadcast engine.
 * @param b Engine to release, with its queue and reassembly buffers.
 */
void opennmsmodem_hf_broadcast_free(opennmsmodem_hf_broadcast *b);
/**
 * @brief Pops the next event (false when none).
 * @param b Engine.
 * @param out Receives the event; its payload is released with opennmsmodem_bc_event_free().
 * @return True when an event was popped, false when none is pending.
 */
bool opennmsmodem_hf_broadcast_pop(opennmsmodem_hf_broadcast *b, opennmsmodem_bc_event *out);
/**
 * @brief Whether nothing is in progress.
 * @param b Engine.
 * @return True when no unproto transmission or reception is in progress and no CQ is pending.
 */
bool opennmsmodem_hf_broadcast_idle(const opennmsmodem_hf_broadcast *b);
/**
 * @brief Sets the p-persistence of unproto transmissions.
 * @param b Engine.
 * @param p Probability, from 0 to 1, of transmitting at each free slot.
 */
void opennmsmodem_hf_broadcast_set_persistence(opennmsmodem_hf_broadcast *b, double p);
/**
 * @brief Ignores carrier sense.
 * @param b Engine.
 * @param on True to transmit without waiting for a free channel.
 */
void opennmsmodem_hf_broadcast_set_ignore_dcd(opennmsmodem_hf_broadcast *b, bool on);
/**
 * @brief Enables reception of KISS unproto frames.
 * @param b Engine.
 * @param on True to accept announcements of KISS unproto frames.
 */
void opennmsmodem_hf_broadcast_set_kiss_rx(opennmsmodem_hf_broadcast *b, bool on);
/**
 * @brief Whether KISS unproto frames are received.
 * @param b Engine.
 * @return True when KISS unproto frames are received.
 */
bool opennmsmodem_hf_broadcast_kiss_rx(const opennmsmodem_hf_broadcast *b);
/**
 * @brief Enables reception of CQ frames.
 * @param b Engine.
 * @param on True to accept CQ announcements.
 */
void opennmsmodem_hf_broadcast_set_cq_rx(opennmsmodem_hf_broadcast *b, bool on);
/**
 * @brief Queues a KISS frame (false when the queue is full).
 * @param b Engine.
 * @param cmd KISS command of the frame.
 * @param data Frame payload.
 * @param n Payload length in bytes.
 * @return True when the frame was queued, false when the queue is full.
 */
bool opennmsmodem_hf_broadcast_kiss(opennmsmodem_hf_broadcast *b, opennmsmodem_kiss_cmd cmd, const uint8_t *data, size_t n);
/**
 * @brief Queues a CQ frame (false when busy or the call is invalid).
 * @param b Engine.
 * @param call Call sign announced.
 * @param bw Bandwidth announced.
 * @return True when the CQ was queued.
 */
bool opennmsmodem_hf_broadcast_cq_frame(opennmsmodem_hf_broadcast *b, const char *call, opennmsmodem_bw bw);
/**
 * @brief Runs the engine.
 * @param b Engine.
 * @param now Current time in samples.
 * @param ctx State of the station that decides when an unproto transmission may start.
 */
void opennmsmodem_hf_broadcast_poll(opennmsmodem_hf_broadcast *b, opennmsmodem_time now, const opennmsmodem_bc_ctx *ctx);
/**
 * @brief Reports the end of a transmission.
 * @param b Engine.
 */
void opennmsmodem_hf_broadcast_tx_done(opennmsmodem_hf_broadcast *b);
/**
 * @brief Feeds an announcement (true when accepted).
 * @param b Engine.
 * @param code Control code detected.
 * @param t_end End time of the control frame, in samples.
 * @return True when the code announces unproto frames the engine now expects; false when it is not an announcement, its reception is disabled or the engine is
 *         busy.
 */
bool opennmsmodem_hf_broadcast_on_ctrl(opennmsmodem_hf_broadcast *b, uint32_t code, opennmsmodem_time t_end);
/**
 * @brief Feeds a received frame.
 * @param b Engine.
 * @param level HF level the frame was received on.
 * @param bytes Frame bytes.
 * @param n Frame length in bytes.
 * @param snr_db SNR of the frame in dB.
 * @param t_end End time of the frame, in samples.
 */
void opennmsmodem_hf_broadcast_on_frame(opennmsmodem_hf_broadcast *b, int level, const uint8_t *bytes, size_t n, double snr_db, opennmsmodem_time t_end);
/**
 * @brief Receive window after an announcement.
 * @param level HF level of the announced frames.
 * @return Time, in samples, during which the announced frames are expected after the announcement.
 */
opennmsmodem_time opennmsmodem_hf_broadcast_window(int level);

#endif // LIBMODEMHF_HF_ARQ_H
