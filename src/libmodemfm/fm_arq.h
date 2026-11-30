/**
 * @file fm_arq.h
 * @brief VARA FM ARQ: rate adaptation, timing, the session state machine and unproto (broadcast) frames.
 *
 * FM records are numbered as in the modem: 0 connect, 1..13 data levels, 14 short, 15 start and 16 broadcast.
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

#ifndef LIBMODEMFM_FM_ARQ_H
#define LIBMODEMFM_FM_ARQ_H

#include "arq_link.h"
#include "ax25.h"
#include "fm_kiss.h"
#include "fm_ctrl.h"
#include "fm_tx.h"
#include "fm_frame.h"

#define OPENNMSMODEM_FM_SNR_OFFSET_DB (-3.5)                          ///< Offset applied to measured FM SNRs.
#define OPENNMSMODEM_FM_HINT_MAX 7                                    ///< Largest FM queue hint.
#define OPENNMSMODEM_FM_TICK ((opennmsmodem_time) 128)                ///< FM protocol tick in samples.
#define OPENNMSMODEM_FM_NO_LEAD_HEARD (OPENNMSMODEM_FC_LEAD_ROWS + 1) ///< Lead report when no lead-in was heard.

/**
 * @brief Payload room of a record.
 * @param bw FM bandwidth.
 * @param record FM record number (0 to 16).
 * @param vias True for a digipeated link, whose frames carry the extra chain SNR byte.
 * @return Payload bytes available to user data in one frame of the record.
 */
size_t opennmsmodem_fm_payload(opennmsmodem_fmbw bw, int record, bool vias);

/**
 * @brief Data level of a record (1 for the short and start records and for records without level).
 * @param record FM record number.
 * @return Data level 1..13 of the record, or 1 when the record has no data level.
 */
static inline int opennmsmodem_fm_as_level(int record) {
    int l = opennmsmodem_fmr_level(record);
    return l ? l : 1;
}

/**
 * @brief Queue hint for raw data.
 * @param bw FM bandwidth.
 * @param record Record being sent.
 * @param q Bytes queued for transmission.
 * @param vias True for a digipeated link.
 * @return Queue hint 0..OPENNMSMODEM_FM_HINT_MAX telling the peer how much data is still waiting.
 */
uint8_t opennmsmodem_fm_queue_hint(opennmsmodem_fmbw bw, int record, size_t q, bool vias);

/**
 * @brief Queue hint for text-compressed data.
 * @param bw FM bandwidth.
 * @param record Record being sent.
 * @param q Queued bytes, before text compression.
 * @param n Number of queued bytes.
 * @param state Text compression state at the head of the queue.
 * @param vias True for a digipeated link.
 * @return Queue hint 0..OPENNMSMODEM_FM_HINT_MAX computed on the compressed size of the queue.
 */
uint8_t opennmsmodem_fm_queue_hint_text(opennmsmodem_fmbw bw, int record, const uint8_t *q, size_t n, size_t state, bool vias);

/** @brief FM rate adaptation state. */
typedef struct {
    double hist[4];   ///< Last four SNRs.
    size_t n_good;    ///< Good frames (up to 4).
    bool climb_fail;  ///< A frame was lost.
    size_t max_level; ///< Highest level received well.
    size_t prev_max;  ///< Level below the highest.
    uint32_t good;    ///< Good frames.
    uint32_t lost;    ///< Lost frames.
} opennmsmodem_fm_adapt;

/**
 * @brief Initialises an adaptation.
 * @param a Adaptation.
 */
void opennmsmodem_fm_adapt_init(opennmsmodem_fm_adapt *a);

/**
 * @brief Records a good frame.
 * @param a Adaptation state.
 * @param snr SNR of the frame in dB.
 * @param l Data level of the frame.
 * @param n Number of data levels of the bandwidth.
 * @return Held SNR in dB (minimum of the recent SNRs).
 */
double opennmsmodem_fm_adapt_frame_ok(opennmsmodem_fm_adapt *a, double snr, int l, size_t n);

/**
 * @brief Minimum of the recent SNRs.
 * @param a Adaptation state.
 * @return Minimum of the last SNRs recorded, in dB.
 */
double opennmsmodem_fm_adapt_held(const opennmsmodem_fm_adapt *a);

/**
 * @brief Records a lost frame.
 * @param a Adaptation state; the lost frame blocks the next level climb.
 */
void opennmsmodem_fm_adapt_frame_lost(opennmsmodem_fm_adapt *a);

/** @brief FM acknowledgement decision. */
typedef struct {
    uint32_t code;   ///< Control code.
    int record;      ///< New record.
    bool stay_reset; ///< Reset the stay counter.
    double held;     ///< SNR used.
    double m[5];     ///< Margins.
} opennmsmodem_fm_decision;

/**
 * @brief Chooses the acknowledgement of a received turn.
 * @param bw FM bandwidth.
 * @param a Adaptation state of the receiver.
 * @param record Record of the turn heard.
 * @param hint Queue hint sent by the peer.
 * @param complete True when all the frames of the turn were received.
 * @param s SNR of the turn in dB.
 * @param registered True for a registered station (all data levels allowed).
 * @return Acknowledgement code, record for the next turn and the margins used.
 */
opennmsmodem_fm_decision opennmsmodem_fm_decide(opennmsmodem_fmbw bw, const opennmsmodem_fm_adapt *a, int record, uint8_t hint, bool complete, double s,
                                                bool registered);

/**
 * @brief Record a sender uses after an acknowledgement.
 * @param record Record of the turn just sent.
 * @param code Acknowledgement code received.
 * @return Record of the next data turn.
 */
int opennmsmodem_fm_sender_level_after(int record, uint32_t code);

/**
 * @brief Level to recommend to the peer.
 * @param bw FM bandwidth.
 * @param a Adaptation state.
 * @param registered True for a registered station.
 * @return Data level to recommend to the peer, 0 when no recommendation is made.
 */
int opennmsmodem_fm_recommend_level(opennmsmodem_fmbw bw, const opennmsmodem_fm_adapt *a, bool registered);

/**
 * @brief Highest data level allowed.
 * @param bw FM bandwidth.
 * @param registered True for a registered station.
 * @return Highest data level usable on the bandwidth.
 */
int opennmsmodem_fm_max_level(opennmsmodem_fmbw bw, bool registered);

/** @brief Running mean of the last eight delays. */
typedef struct {
    int64_t v[8]; ///< Values.
    size_t n;     ///< Number of values.
    size_t head;  ///< Oldest value.
} opennmsmodem_fm_recent;

/** @brief FM turnaround timing. */
typedef struct {
    opennmsmodem_fmbw bw;                                   ///< Bandwidth.
    size_t vias;                                            ///< Digipeaters (0..2).
    int64_t count[OPENNMSMODEM_FM_RECORDS];                 ///< Acknowledgements per record.
    opennmsmodem_fm_recent recent[OPENNMSMODEM_FM_RECORDS]; ///< Recent delays per record.
    int64_t mean[OPENNMSMODEM_FM_RECORDS];                  ///< Mean delay per record.
    int64_t window[OPENNMSMODEM_FM_RECORDS];                ///< Window per record.
    int64_t ctrl_n;                                         ///< Control replies measured.
    opennmsmodem_fm_recent ctrl_recent;                     ///< Recent control delays.
    int64_t ctrl_mean;                                      ///< Mean control delay.
    int64_t ctrl_win;                                       ///< Control window.
    int64_t misses;                                         ///< Consecutive missed replies.
} opennmsmodem_fm_timing;

/**
 * @brief Initialises timing.
 * @param t Timing.
 * @param bw Bandwidth.
 * @param vias Digipeaters.
 */
void opennmsmodem_fm_timing_init(opennmsmodem_fm_timing *t, opennmsmodem_fmbw bw, size_t vias);

/**
 * @brief Records an acknowledgement delay.
 * @param t Timing.
 * @param ticks Delay in ticks.
 * @param record Record acknowledged.
 */
void opennmsmodem_fm_timing_ack(opennmsmodem_fm_timing *t, int64_t ticks, int record);

/**
 * @brief Records a control reply delay.
 * @param t Timing.
 * @param ticks Delay in ticks.
 */
void opennmsmodem_fm_timing_ctrl(opennmsmodem_fm_timing *t, int64_t ticks);

/**
 * @brief Watchdog of a link.
 * @param vias Number of digipeaters of the link.
 * @return Time without activity, in samples, after which the link is dropped.
 */
opennmsmodem_time opennmsmodem_fm_watchdog(size_t vias);

/**
 * @brief Window a caller waits for the connect reply.
 * @param bw FM bandwidth.
 * @param vias Number of digipeaters.
 * @param active_scan True to use the shorter slack of active scanning.
 * @return Window, in protocol ticks, during which the caller waits for the connect reply.
 */
int64_t opennmsmodem_fm_caller_connect_window(opennmsmodem_fmbw bw, size_t vias, bool active_scan);

/**
 * @brief Window in which the receiver expects the peer's frames.
 * @param bw Bandwidth.
 * @param record Record.
 * @param vias Digipeaters.
 * @param two Two frames per turn.
 * @param lo Receives the start in ticks.
 * @param hi Receives the end in ticks.
 */
void opennmsmodem_fm_receiver_sync_window(opennmsmodem_fmbw bw, int record, size_t vias, bool two, double *lo, double *hi);

/** @brief FM session configuration. */
typedef struct {
    opennmsmodem_fmbw bw;            ///< Bandwidth.
    opennmsmodem_host_settings host; ///< Host settings.
    uint64_t seed;                   ///< PRNG seed.
} opennmsmodem_fm_config;

/**
 * @brief Initialises a configuration.
 * @param c Configuration.
 * @param bw Bandwidth.
 * @param mycall Own call.
 */
void opennmsmodem_fm_config_init(opennmsmodem_fm_config *c, opennmsmodem_fmbw bw, const char *mycall);

/** @brief FM session state. */
typedef enum {
    OPENNMSMODEM_FMS_LISTEN,    ///< Waiting for a call.
    OPENNMSMODEM_FMS_RECEIVING, ///< Receiving the peer's turn.
    OPENNMSMODEM_FMS_AWAIT_GO,  ///< Waiting for the turn.
    OPENNMSMODEM_FMS_CALLING,   ///< Calling.
    OPENNMSMODEM_FMS_SENDING,   ///< Sending data.
    OPENNMSMODEM_FMS_QRT,       ///< Disconnecting.
    OPENNMSMODEM_FMS_IDLE_SENT, ///< Idle poll sent.
    OPENNMSMODEM_FMS_IDLE,      ///< Link idle.
    OPENNMSMODEM_FMS_FQ_WAIT,   ///< Waiting after the B2F quit.
} opennmsmodem_fms_state;

/** @brief FM transmission request. */
typedef struct {
    bool data;                  ///< Data frames (otherwise a control frame).
    uint32_t code;              ///< Control code.
    int record;                 ///< Data record.
    opennmsmodem_blocks frames; ///< Data frames (owned).
    size_t lead;                ///< Lead-in rows (control) or symbols (data).
} opennmsmodem_fm_tx;

/** @brief Receiver configuration requested by the FM session. */
typedef struct {
    opennmsmodem_fmbw bw; ///< Bandwidth.
    uint32_t key;         ///< Link key of the keyed records.
    bool has_ctrl;        ///< Control detection is enabled.
    uint32_t key_d;       ///< Downstream key.
    uint32_t key_u;       ///< Upstream key.
    uint32_t codes[16];   ///< Codes accepted.
    size_t ncodes;        ///< Number of codes.
    int records[8];       ///< Records expected.
    size_t nrecords;      ///< Number of records.
    size_t nframes;       ///< Frames per transmission.
    bool linked;          ///< Link is up.
} opennmsmodem_fm_listen;

/** @brief FM session output. */
typedef struct {
    opennmsmodem_out_kind kind;    ///< Kind.
    opennmsmodem_fm_tx tx;         ///< OPENNMSMODEM_OUT_TX.
    opennmsmodem_fm_listen listen; ///< OPENNMSMODEM_OUT_LISTEN.
    opennmsmodem_host_event host;  ///< OPENNMSMODEM_OUT_HOST.
} opennmsmodem_fm_output;

/**
 * @brief Releases the payload of an output.
 * @param o Output.
 */
void opennmsmodem_fm_output_free(opennmsmodem_fm_output *o);

/** @brief One received FM frame. */
typedef struct {
    bool ok;              ///< CRC matched.
    const uint8_t *bytes; ///< Bytes.
    size_t n;             ///< Length.
    double snr_db;        ///< SNR.
} opennmsmodem_fm_frame_in;

/** @brief Received FM transmission. */
typedef struct {
    int record;                         ///< Record.
    opennmsmodem_fm_frame_in frames[2]; ///< Frames.
    size_t nframes;                     ///< Number of frames.
    opennmsmodem_time t_end;            ///< End time.
} opennmsmodem_fm_data_in;

/** @brief Opaque FM session. */
typedef struct opennmsmodem_fm_session opennmsmodem_fm_session;

/**
 * @brief Creates a session.
 * @param cfg Session configuration (copied).
 * @return New session in the listen state, released with opennmsmodem_fm_session_free().
 */
opennmsmodem_fm_session *opennmsmodem_fm_session_new(const opennmsmodem_fm_config *cfg);
/**
 * @brief Releases a session.
 * @param s Session to release, with its queued outputs and data.
 */
void opennmsmodem_fm_session_free(opennmsmodem_fm_session *s);
/**
 * @brief Pops the next output (false when none).
 * @param s Session.
 * @param out Receives the output; its payload is released with opennmsmodem_fm_output_free().
 * @return True when an output was popped, false when none is pending.
 */
bool opennmsmodem_fm_session_pop(opennmsmodem_fm_session *s, opennmsmodem_fm_output *out);
/**
 * @brief Current state.
 * @param s Session.
 * @return Current state of the session state machine.
 */
opennmsmodem_fms_state opennmsmodem_fm_session_state(const opennmsmodem_fm_session *s);
/**
 * @brief Bandwidth.
 * @param s Session.
 * @return Bandwidth of the session.
 */
opennmsmodem_fmbw opennmsmodem_fm_session_bandwidth(const opennmsmodem_fm_session *s);
/**
 * @brief Mutable configuration.
 * @param s Session.
 * @return Configuration of the session, which the caller may change in place.
 */
opennmsmodem_fm_config *opennmsmodem_fm_session_config(opennmsmodem_fm_session *s);
/**
 * @brief Link key.
 * @param s Session.
 * @return Downstream link key of the keyed records.
 */
uint32_t opennmsmodem_fm_session_key(const opennmsmodem_fm_session *s);
/**
 * @brief Digipeaters of the link.
 * @param s Session.
 * @return Number of digipeaters of the link (0 to 2).
 */
size_t opennmsmodem_fm_session_vias(const opennmsmodem_fm_session *s);
/**
 * @brief Bytes waiting to be sent.
 * @param s Session.
 * @return Bytes queued in the session that have not been sent yet.
 */
size_t opennmsmodem_fm_session_buffered(const opennmsmodem_fm_session *s);

/**
 * @brief CLEANTXBUFFER on VARA FM: refused with or without a link.
 *
 * VARA FM answers CLEANTXBUFFER FAILED while data is queued, during a link too, and keeps sending the queue; the
 * session therefore drops nothing.
 *
 * @param s Session.
 * @return Always false.
 */
bool opennmsmodem_fm_session_clear_tx(opennmsmodem_fm_session *s);

/**
 * @brief Gives the session the level of the received audio, reported as the VU level of a ping reply.
 * @param s Session.
 * @param dbfs Level in dB relative to full scale.
 */
void opennmsmodem_fm_session_set_rx_level(opennmsmodem_fm_session *s, double dbfs);
/**
 * @brief Earliest timer (OPENNMSMODEM_NO_TIME when none or transmitting).
 * @param s Session.
 * @return Time of the earliest timer, OPENNMSMODEM_NO_TIME when no timer runs or while transmitting.
 */
opennmsmodem_time opennmsmodem_fm_session_next_deadline(const opennmsmodem_fm_session *s);

/**
 * @brief Starts a call.
 * @param s Session.
 * @param now Current time.
 * @param mycall Own call (NULL for the primary).
 * @param remote Called station.
 * @param vias Digipeaters.
 * @param nvias Number of digipeaters (at most 2).
 * @return False when busy or with too many digipeaters.
 */
bool opennmsmodem_fm_session_connect(opennmsmodem_fm_session *s, opennmsmodem_time now, const char *mycall, const char *remote, const char *const *vias,
                                     size_t nvias);

/**
 * @brief Queues host data.
 * @param s Session.
 * @param now Current time in samples.
 * @param data Host data.
 * @param n Number of bytes.
 */
void opennmsmodem_fm_session_send(opennmsmodem_fm_session *s, opennmsmodem_time now, const uint8_t *data, size_t n);
/**
 * @brief Requests a disconnect once the queue is empty.
 * @param s Session.
 * @param now Current time in samples.
 */
void opennmsmodem_fm_session_disconnect(opennmsmodem_fm_session *s, opennmsmodem_time now);
/**
 * @brief Requests an immediate disconnect.
 * @param s Session.
 * @param now Current time in samples.
 */
void opennmsmodem_fm_session_abort(opennmsmodem_fm_session *s, opennmsmodem_time now);
/**
 * @brief Drops the link.
 * @param s Session; nothing happens while listening or already disconnecting.
 */
void opennmsmodem_fm_session_drop_link(opennmsmodem_fm_session *s);
/**
 * @brief Reports the end of a transmission.
 * @param s Session.
 * @param now Time the transmission ended, in samples.
 */
void opennmsmodem_fm_session_on_tx_done(opennmsmodem_fm_session *s, opennmsmodem_time now);
/**
 * @brief Runs the timers.
 * @param s Session.
 * @param now Current time in samples.
 */
void opennmsmodem_fm_session_poll(opennmsmodem_fm_session *s, opennmsmodem_time now);

/**
 * @brief Feeds a control detection.
 * @param s Session.
 * @param now Current time.
 * @param code Code.
 * @param lead_row First lead-in row heard.
 * @param t_end End time.
 */
void opennmsmodem_fm_session_on_ctrl(opennmsmodem_fm_session *s, opennmsmodem_time now, uint32_t code, uint8_t lead_row, opennmsmodem_time t_end);

/**
 * @brief Feeds a received transmission.
 * @param s Session.
 * @param now Current time.
 * @param d Transmission.
 */
void opennmsmodem_fm_session_on_data(opennmsmodem_fm_session *s, opennmsmodem_time now, const opennmsmodem_fm_data_in *d);

#define OPENNMSMODEM_FM_CQ_DEST "VCHAT" ///< AX.25 destination of FM CQ frames.

/**
 * @brief Builds the AX.25 CQ frame.
 * @param call Call.
 * @param word Optional third address (NULL for none).
 * @param out Receives the frame (appended).
 * @return False for an invalid call.
 */
bool opennmsmodem_fm_cq_ax25(const char *call, const char *word, opennmsmodem_bytes *out);

/**
 * @brief Builds the broadcast frames of a KISS buffer.
 * @param bw Bandwidth.
 * @param buffer Buffer.
 * @param n Length.
 * @param out Receives the frames.
 * @return False when the buffer is empty or too long.
 */
bool opennmsmodem_fm_bc_frames(opennmsmodem_fmbw bw, const uint8_t *buffer, size_t n, opennmsmodem_blocks *out);

/**
 * @brief Encodes a CQ into a KISS buffer.
 * @param call Call.
 * @param word Optional third address.
 * @param out Receives the buffer.
 * @return False for an invalid call.
 */
bool opennmsmodem_fm_cq_buffer(const char *call, const char *word, opennmsmodem_bytes *out);

/** @brief Unproto reception result. */
typedef struct {
    bool cq;                   ///< A CQ (otherwise a KISS frame).
    opennmsmodem_cq c;         ///< CQ.
    opennmsmodem_kiss_cmd cmd; ///< KISS command.
    opennmsmodem_bytes data;   ///< KISS frame (owned).
} opennmsmodem_fm_received;

/** @brief FM broadcast reassembler. */
typedef struct {
    opennmsmodem_reassembler r; ///< Fragment reassembly.
} opennmsmodem_fm_bc_reasm;

/**
 * @brief Initialises a reassembler.
 * @param r Reassembler to initialise empty.
 */
void opennmsmodem_fm_bc_reasm_init(opennmsmodem_fm_bc_reasm *r);
/**
 * @brief Releases a reassembler.
 * @param r Reassembler whose buffers are released.
 */
void opennmsmodem_fm_bc_reasm_free(opennmsmodem_fm_bc_reasm *r);
/**
 * @brief Clears a reassembler.
 * @param r Reassembler; the fragments collected so far are discarded.
 */
void opennmsmodem_fm_bc_reasm_reset(opennmsmodem_fm_bc_reasm *r);

/**
 * @brief Adds a broadcast frame.
 * @param r Reassembler.
 * @param frame Frame.
 * @param n Length.
 * @param out Receives the result when a buffer completes.
 * @return True when out was filled.
 */
bool opennmsmodem_fm_bc_reasm_push(opennmsmodem_fm_bc_reasm *r, const uint8_t *frame, size_t n, opennmsmodem_fm_received *out);

/** @brief Control detector configuration of one digipeater side. */
typedef struct {
    uint32_t key_d;     ///< Downstream key.
    uint32_t key_u;     ///< Upstream key.
    uint32_t codes[17]; ///< Codes accepted.
    size_t ncodes;      ///< Number of codes.
} opennmsmodem_digi_ctrl_listen;

/** @brief Receiver configuration requested by the digipeater. */
typedef struct {
    opennmsmodem_fmbw bw;                  ///< Bandwidth.
    uint32_t data_key;                     ///< Key of the data records.
    int records[16];                       ///< Records expected.
    size_t nrecords;                       ///< Number of records.
    opennmsmodem_digi_ctrl_listen ctrl[2]; ///< Control detectors per side.
} opennmsmodem_digi_listen;

/** @brief Kind of a digipeater output. */
typedef enum {
    OPENNMSMODEM_DIGI_TX_CTRL, ///< Relay a control frame.
    OPENNMSMODEM_DIGI_TX_DATA, ///< Relay a data frame.
    OPENNMSMODEM_DIGI_LISTEN,  ///< Receiver configuration.
    OPENNMSMODEM_DIGI_HOST,    ///< Host event.
    OPENNMSMODEM_DIGI_DONE,    ///< Relay finished.
} opennmsmodem_digi_kind;

/** @brief Digipeater output. */
typedef struct {
    opennmsmodem_digi_kind kind;     ///< Kind.
    uint32_t code;                   ///< OPENNMSMODEM_DIGI_TX_CTRL: code.
    int record;                      ///< OPENNMSMODEM_DIGI_TX_DATA: record.
    opennmsmodem_bytes frame;        ///< OPENNMSMODEM_DIGI_TX_DATA: frame (owned).
    size_t lead;                     ///< Lead-in.
    opennmsmodem_side side;          ///< Side transmitted to.
    opennmsmodem_digi_listen listen; ///< OPENNMSMODEM_DIGI_LISTEN.
    opennmsmodem_host_event host;    ///< OPENNMSMODEM_DIGI_HOST.
} opennmsmodem_digi_output;

/**
 * @brief Releases the payload of an output.
 * @param o Output.
 */
void opennmsmodem_digi_output_free(opennmsmodem_digi_output *o);

/** @brief Opaque FM digipeater. */
typedef struct opennmsmodem_digi opennmsmodem_digi;

/**
 * @brief Creates a digipeater for a call (empty disables it).
 * @param call Digipeater call sign (copied upper-cased); an empty call disables relaying.
 * @param bw Own FM bandwidth.
 * @return New idle digipeater, released with opennmsmodem_digi_free().
 */
opennmsmodem_digi *opennmsmodem_digi_new(const char *call, opennmsmodem_fmbw bw);
/**
 * @brief Releases a digipeater.
 * @param d Digipeater to release.
 */
void opennmsmodem_digi_free(opennmsmodem_digi *d);
/**
 * @brief Digipeater call.
 * @param d Digipeater.
 * @return Call sign of the digipeater (empty when disabled).
 */
const char *opennmsmodem_digi_call(const opennmsmodem_digi *d);
/**
 * @brief Changes the call.
 * @param d Digipeater.
 * @param call New call sign; an empty call disables relaying.
 */
void opennmsmodem_digi_set_call(opennmsmodem_digi *d, const char *call);
/**
 * @brief Changes the own bandwidth.
 * @param d Digipeater.
 * @param bw New own bandwidth, applied immediately when no relay is in progress and at the end of the relay otherwise.
 */
void opennmsmodem_digi_set_bandwidth(opennmsmodem_digi *d, opennmsmodem_fmbw bw);
/**
 * @brief Whether a relay is in progress.
 * @param d Digipeater.
 * @return True while a link is being relayed.
 */
bool opennmsmodem_digi_active(const opennmsmodem_digi *d);
/**
 * @brief Bandwidth of the relay.
 * @param d Digipeater.
 * @return Bandwidth of the relay in progress, or the own bandwidth when idle.
 */
opennmsmodem_fmbw opennmsmodem_digi_bandwidth(const opennmsmodem_digi *d);
/**
 * @brief Key of the data records.
 * @param d Digipeater.
 * @return Link key of the relayed data records.
 */
uint32_t opennmsmodem_digi_data_key(const opennmsmodem_digi *d);
/**
 * @brief Downstream key of a side.
 * @param d Digipeater.
 * @param side Side of the relayed link.
 * @return Downstream control key of that side.
 */
uint32_t opennmsmodem_digi_key(const opennmsmodem_digi *d, opennmsmodem_side side);
/**
 * @brief Relay timeout (OPENNMSMODEM_NO_TIME when idle).
 * @param d Digipeater.
 * @return Time the relay times out, OPENNMSMODEM_NO_TIME when idle.
 */
opennmsmodem_time opennmsmodem_digi_next_deadline(const opennmsmodem_digi *d);
/**
 * @brief Pops the next output (false when none).
 * @param d Digipeater.
 * @param out Receives the output; its payload is released with opennmsmodem_digi_output_free().
 * @return True when an output was popped, false when none is pending.
 */
bool opennmsmodem_digi_pop(opennmsmodem_digi *d, opennmsmodem_digi_output *out);
/**
 * @brief Feeds a connect frame; true when it is relayed.
 * @param d Digipeater.
 * @param now Current time in samples.
 * @param bytes Record 0 frame.
 * @param n Frame length in bytes (OPENNMSMODEM_RECORD0_LEN for a valid frame).
 * @param snr_db SNR of the frame in dB.
 * @return True when the frame is a connect request from a registered caller, routed through this digipeater, and is relayed.
 *         Connect requests from unregistered callers are not relayed.
 */
bool opennmsmodem_digi_on_record0(opennmsmodem_digi *d, opennmsmodem_time now, const uint8_t *bytes, size_t n, double snr_db);
/**
 * @brief Restarts the timeout on activity.
 * @param d Digipeater.
 * @param now Current time in samples.
 */
void opennmsmodem_digi_on_sync(opennmsmodem_digi *d, opennmsmodem_time now);
/**
 * @brief Feeds a data frame.
 * @param d Digipeater.
 * @param now Current time in samples.
 * @param record FM record of the frame.
 * @param ok True when the CRC matched.
 * @param bytes Frame bytes.
 * @param n Frame length in bytes.
 * @param snr_db SNR of the frame in dB.
 */
void opennmsmodem_digi_on_data(opennmsmodem_digi *d, opennmsmodem_time now, int record, bool ok, const uint8_t *bytes, size_t n, double snr_db);
/**
 * @brief Feeds a control frame heard on a side.
 * @param d Digipeater.
 * @param now Current time in samples.
 * @param code Control code detected.
 * @param lead_row First lead-in row heard.
 * @param side Side of the link the code was heard on.
 */
void opennmsmodem_digi_on_ctrl(opennmsmodem_digi *d, opennmsmodem_time now, uint32_t code, uint8_t lead_row, opennmsmodem_side side);
/**
 * @brief Reports the end of a relay transmission.
 * @param d Digipeater.
 */
void opennmsmodem_digi_on_tx_done(opennmsmodem_digi *d);
/**
 * @brief Runs the timeout.
 * @param d Digipeater.
 * @param now Current time in samples.
 */
void opennmsmodem_digi_poll(opennmsmodem_digi *d, opennmsmodem_time now);
#endif // LIBMODEMFM_FM_ARQ_H
