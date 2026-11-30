/**
 * @file station.h
 * @brief Station: the HF or FM modem glued to its ARQ session, transmit scheduler, busy detector and reports.
 *
 * The station consumes blocks of 48 kHz capture audio and produces the same number of playback samples. Receive
 * events drive the ARQ session; session outputs are rendered to audio and queued in the transmit scheduler, which
 * keys the PTT, inserts the configured latency and reports when each burst ends so the receiver can mute it.
 * Everything the host must hear about is queued as a report and popped by the TNC.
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

#ifndef MAINMODEM_STATION_H
#define MAINMODEM_STATION_H

#include "mainmodem_config.h"

#if OPENNMSMODEM_HAVE_FM
#include "fm_arq.h"
#endif
#if OPENNMSMODEM_HAVE_HF
#include "hf_arq.h"
#endif
#include "demap.h"

#define OPENNMSMODEM_DEFAULT_DRIVE_DB (-5.0)            ///< Default drive level.
#define OPENNMSMODEM_TX_RING_BYTES 600000               ///< Host data accepted before the data port is held.
#define OPENNMSMODEM_MIN_GAP ((opennmsmodem_time) 4000) ///< Gap kept after anything heard before transmitting.

/** @brief Station options. */
typedef struct {
    double drive_db;              ///< Drive level in dB.
    opennmsmodem_time tx_latency; ///< Samples from rendering a sample to it being on the air.
    opennmsmodem_time rx_lag;     ///< Part of the latency on the capture side.
    opennmsmodem_time ptt_tail;   ///< PTT tail in samples.
    bool ptt_in_stream;           ///< The transmitter is keyed by the samples themselves (an I/Q transmitter stream), see opennmsmodem_station_air().
    opennmsmodem_time rx_guard;   ///< Samples after a burst (and its tail) has left the antenna during which nothing can be received.
    opennmsmodem_time rekey_gap;  ///< With ptt_in_stream: samples from the end of a burst until the transmitter can start the next one.
} opennmsmodem_station_opts;

/** @brief Kind of a station report. */
typedef enum {
    OPENNMSMODEM_REP_HOST,        ///< Host event.
    OPENNMSMODEM_REP_PTT,         ///< PTT changed.
    OPENNMSMODEM_REP_BITRATE,     ///< Bitrate of a frame sent or received.
    OPENNMSMODEM_REP_BUSY,        ///< Busy detector changed.
    OPENNMSMODEM_REP_UNENCRYPTED, ///< Link is not encrypted.
    OPENNMSMODEM_REP_TRACE,       ///< Diagnostic line.
    OPENNMSMODEM_REP_LINE,        ///< Raw response line.
    OPENNMSMODEM_REP_KISS,        ///< KISS frame received.
#if OPENNMSMODEM_HAVE_GUI
    OPENNMSMODEM_REP_IND,   ///< Activity indicator (opennmsmodem_ind_kind); built when USE_GUI is 1.
    OPENNMSMODEM_REP_CONST, ///< Symbols of one frame, received or (tx set) transmitted (constellation display); built when USE_GUI is 1.
#endif
} opennmsmodem_rep_kind;

#if OPENNMSMODEM_HAVE_GUI
/** @brief Activity indicator shown by the GUI (DATA, ACK, IDLE, NACK, BREAK, REQ, QRT). */
typedef enum {
    OPENNMSMODEM_IND_NONE,  ///< No indicator.
    OPENNMSMODEM_IND_DATA,  ///< Data frame sent or received.
    OPENNMSMODEM_IND_ACK,   ///< Acknowledge or connect reply.
    OPENNMSMODEM_IND_IDLE,  ///< Idle poll or no traffic.
    OPENNMSMODEM_IND_NACK,  ///< Negative acknowledge.
    OPENNMSMODEM_IND_BREAK, ///< Break (request the turn).
    OPENNMSMODEM_IND_REQ,   ///< Acknowledge request or connect request.
    OPENNMSMODEM_IND_QRT,   ///< Disconnect.
} opennmsmodem_ind_kind;
#endif // OPENNMSMODEM_HAVE_GUI

/** @brief Station report. */
typedef struct {
    opennmsmodem_rep_kind kind;   ///< Kind.
    opennmsmodem_host_event host; ///< OPENNMSMODEM_REP_HOST.
    bool on;                      ///< OPENNMSMODEM_REP_PTT, OPENNMSMODEM_REP_BUSY.
    size_t level;                 ///< OPENNMSMODEM_REP_BITRATE: level.
    uint32_t bps;                 ///< OPENNMSMODEM_REP_BITRATE: net bitrate.
    bool tx;                      ///< OPENNMSMODEM_REP_BITRATE and OPENNMSMODEM_REP_CONST: transmitted.
#if OPENNMSMODEM_HAVE_GUI
    opennmsmodem_ind_kind ind; ///< OPENNMSMODEM_REP_IND: indicator.
#endif
    char *text;                ///< OPENNMSMODEM_REP_TRACE, OPENNMSMODEM_REP_LINE (owned).
    opennmsmodem_kiss_cmd cmd; ///< OPENNMSMODEM_REP_KISS: command.
    opennmsmodem_bytes data;   ///< OPENNMSMODEM_REP_KISS: frame (owned).
#if OPENNMSMODEM_HAVE_GUI
    opennmsmodem_cst cst; ///< OPENNMSMODEM_REP_CONST: the symbols.
    double snr_db;        ///< OPENNMSMODEM_REP_CONST: SNR estimate of a received frame in dB (not used when tx is set).
#endif
} opennmsmodem_report;

/**
 * @brief Releases the payload of a report.
 * @param r Report.
 */
void opennmsmodem_report_free(opennmsmodem_report *r);

/** @brief Opaque station. */
typedef struct opennmsmodem_station opennmsmodem_station;

#if OPENNMSMODEM_HAVE_HF
/**
 * @brief Creates an HF station.
 * @param cfg Session configuration.
 * @param opts Options.
 * @return New HF station, released with opennmsmodem_station_free().
 */
opennmsmodem_station *opennmsmodem_station_new_hf(const opennmsmodem_hf_config *cfg, const opennmsmodem_station_opts *opts);
#endif // OPENNMSMODEM_HAVE_HF

#if OPENNMSMODEM_HAVE_FM
/**
 * @brief Creates an FM station.
 * @param cfg Session configuration.
 * @param opts Options.
 * @param digi Digipeater call ("" disables it).
 * @return New FM station, released with opennmsmodem_station_free().
 */
opennmsmodem_station *opennmsmodem_station_new_fm(const opennmsmodem_fm_config *cfg, const opennmsmodem_station_opts *opts, const char *digi);
#endif // OPENNMSMODEM_HAVE_FM

/**
 * @brief Releases a station.
 * @param s Station to release, with its session, receiver, transmit scheduler and pending reports.
 */
void opennmsmodem_station_free(opennmsmodem_station *s);

/**
 * @brief True for an FM station.
 * @param s Station.
 * @return True for an FM station, false for an HF station.
 */
bool opennmsmodem_station_is_fm(const opennmsmodem_station *s);
#define OPENNMSMODEM_VARA_HF_VERSION_OLD "4.9.0" ///< Earlier VARA HF version that can be answered instead (--emulate-version).
#define OPENNMSMODEM_VARA_FM_VERSION_OLD "4.4.0" ///< Earlier VARA FM version that can be answered instead (--emulate-version).

/**
 * @brief Whether a version can be answered to VERSION in a mode.
 *
 * Host applications may require a minimum VARA version, and later VARA releases answer with later versions, so any
 * version of the form A.B.C (one to three digits per number) from the earliest reproduced one on is accepted.
 *
 * @param fm True for FM.
 * @param version Version text, e.g. "4.9.3".
 * @return True for an A.B.C version not older than OPENNMSMODEM_VARA_HF_VERSION_OLD on HF or OPENNMSMODEM_VARA_FM_VERSION_OLD on FM.
 */
bool opennmsmodem_station_version_known(bool fm, const char *version);

/**
 * @brief Sets the version answered to VERSION.
 * @param s Station.
 * @param version A version accepted by opennmsmodem_station_version_known() for the station's mode.
 * @return False (and no change) for any other version.
 */
bool opennmsmodem_station_set_version(opennmsmodem_station *s, const char *version);

/**
 * @brief Version line of the modem.
 *
 * VERSION_RESPONSE_HF or VERSION_RESPONSE_FM of mainmodem_config.h ("VERSION VARA HF v4.9.3" and "VERSION VARA FM v4.4.3" by
 * default), unless opennmsmodem_station_set_version() chose another version.
 *
 * @param s Station.
 * @return "VERSION VARA ..." line reported to the host for the station's mode, valid while the station exists.
 */
const char *opennmsmodem_station_version(const opennmsmodem_station *s);
/**
 * @brief Whether CONNECT ... VIA is supported.
 * @param s Station.
 * @return True when the CONNECT command accepts VIA digipeaters (FM only).
 */
bool opennmsmodem_station_vias(const opennmsmodem_station *s);
/**
 * @brief Whether KISS reception follows the KISS clients.
 * @param s Station.
 * @return True when KISS reception is enabled and disabled by the KISS clients connecting and leaving (HF only).
 */
bool opennmsmodem_station_kiss_rx_follows_clients(const opennmsmodem_station *s);
/**
 * @brief Whether GATEWAY and CWID are accepted.
 * @param s Station.
 * @return True when the GATEWAY and CWID host commands are accepted (HF only).
 */
bool opennmsmodem_station_cwid_gateway(const opennmsmodem_station *s);
/**
 * @brief Sets the unproto persistence (HF).
 * @param s Station (ignored for an FM station).
 * @param p Probability, from 0 to 1, of transmitting an unproto frame at each free slot.
 */
void opennmsmodem_station_set_persistence(opennmsmodem_station *s, double p);

/**
 * @brief Processes one block of audio.
 * @param s Station.
 * @param input Capture samples.
 * @param output Receives the playback samples.
 * @param n Block length.
 */
void opennmsmodem_station_process(opennmsmodem_station *s, const double *input, double *output, size_t n);

/**
 * @brief Pops the next report (false when none).
 * @param s Station.
 * @param out Receives the report; its payload is owned by the caller and released with opennmsmodem_report_free().
 * @return True when a report was popped, false when the queue is empty.
 */
bool opennmsmodem_station_pop(opennmsmodem_station *s, opennmsmodem_report *out);
/**
 * @brief Current time in samples.
 * @param s Station.
 * @return Number of 48 kHz samples processed since the station was created.
 */
opennmsmodem_time opennmsmodem_station_now(const opennmsmodem_station *s);
/**
 * @brief Whether no link is up or being set up (a broadcast or a KISS frame may still be on the air).
 * @param s Station.
 * @return True when the HF or FM session listens and, on FM, the digipeater relays no link.
 */
bool opennmsmodem_station_link_idle(const opennmsmodem_station *s);
/**
 * @brief Whether the station is idle (no link, nothing to send).
 * @param s Station.
 * @return True when no link is up or being set up and nothing is queued for transmission.
 */
bool opennmsmodem_station_idle(const opennmsmodem_station *s);
/**
 * @brief Whether the PTT is keyed.
 * @param s Station.
 * @return True while the PTT is keyed, including the PTT tail and the transmit latency.
 */
bool opennmsmodem_station_ptt(const opennmsmodem_station *s);
/**
 * @brief Whether the last processed block carried transmit samples.
 *
 * The PTT reports (opennmsmodem_station_ptt()) stay keyed until the last sample has gone through the transmit latency, as an
 * external PTT line keyed at render time must. A transmitter keyed by its own sample stream ends its burst with the
 * last rendered sample instead: this is true for every block holding at least one sample of a burst or of the tuning
 * tone, and for the idle gaps between bursts that follow each other within the PTT hold.
 *
 * @param s Station.
 * @return True when the block must be transmitted.
 */
bool opennmsmodem_station_air(const opennmsmodem_station *s);
/**
 * @brief Whether the channel is busy.
 * @param s Station.
 * @return True while the busy detector reports activity on the channel.
 */
bool opennmsmodem_station_busy(const opennmsmodem_station *s);
/**
 * @brief Bytes waiting to be sent.
 * @param s Station.
 * @return Host data bytes still to be delivered: those waiting for a link plus those queued in the ARQ session.
 */
size_t opennmsmodem_station_buffered(const opennmsmodem_station *s);

/**
 * @brief Drops the host data that is not on the air yet, as VARA HF does for CLEANTXBUFFER during a link.
 *
 * On HF, data still waiting for the session and the session queue past what is in flight are dropped (see
 * opennmsmodem_hf_session_clear_tx()). VARA FM refuses the command during a link too, so on FM nothing is dropped (see
 * opennmsmodem_fm_session_clear_tx()).
 *
 * @param s Station.
 * @return True when data was dropped (the answer is then CLEANTXBUFFER OK); false, with nothing dropped, otherwise.
 */
bool opennmsmodem_station_clear_tx(opennmsmodem_station *s);

#if OPENNMSMODEM_HAVE_GUI
/**
 * @brief Returns the RX level in dBFS of the audio received since the previous call, and starts a new measurement.
 * @param s Station.
 * @return Level in dBFS (-120 when nothing was received).
 */
double opennmsmodem_station_vu_take_db(opennmsmodem_station *s);
#endif // OPENNMSMODEM_HAVE_GUI

#if OPENNMSMODEM_HAVE_GUI
/**
 * @brief Returns the HF AFC correction in Hz (0 in FM mode).  Built when USE_GUI is 1.
 * @param s Station.
 * @return Correction in Hz.
 */
double opennmsmodem_station_afc_hz(const opennmsmodem_station *s);

/**
 * @brief Returns the name of the current link state (for example "Sending" or "Listen").
 * @param s Station.
 * @return Static name.
 */
const char *opennmsmodem_station_state_name(const opennmsmodem_station *s);
#endif // OPENNMSMODEM_HAVE_GUI

/**
 * @brief Whether the tuning tone is on.
 * @param s Station.
 * @return True while the tuning tone is being transmitted.
 */
bool opennmsmodem_station_tuning(const opennmsmodem_station *s);
/**
 * @brief Starts or stops the tuning tone (false when refused).
 * @param s Station.
 * @param on True to start the tone at the current drive level, false to stop it.
 * @return True when the request was applied; starting is refused while the station is not idle or the PTT is keyed.
 */
bool opennmsmodem_station_tune(opennmsmodem_station *s, bool on);
/**
 * @brief Changes the drive level.
 * @param s Station.
 * @param db Drive level in dB relative to full scale; the tuning tone in progress follows the new level.
 */
void opennmsmodem_station_set_drive(opennmsmodem_station *s, double db);
/**
 * @brief Current drive level.
 * @param s Station.
 * @return Drive level in dB relative to full scale.
 */
double opennmsmodem_station_drive(const opennmsmodem_station *s);
/**
 * @brief Changes the latency model.
 * @param s Station.
 * @param t Samples from rendering a sample to it being on the air.
 * @param lag Part of the latency on the capture side, in samples.
 */
void opennmsmodem_station_set_tx_latency(opennmsmodem_station *s, opennmsmodem_time t, opennmsmodem_time lag);
/**
 * @brief Changes the receive guard and the re-keying gap of a stream-keyed transmitter.
 * @param s Station.
 * @param rx_guard Samples after a burst has left the antenna during which nothing can be received.
 * @param rekey_gap Samples from the end of a burst until the next one can start (with ptt_in_stream).
 */
void opennmsmodem_station_set_stream_timing(opennmsmodem_station *s, opennmsmodem_time rx_guard, opennmsmodem_time rekey_gap);
/**
 * @brief Host settings in use.
 * @param s Station.
 * @return Host settings currently applied (owned by the station).
 */
const opennmsmodem_host_settings *opennmsmodem_station_host(const opennmsmodem_station *s);

/**
 * @brief Applies new host settings, rebuilding the session when idle.
 * @param s Station.
 * @param h Settings.
 * @return False when not idle (nothing changed).
 */
bool opennmsmodem_station_reconfigure(opennmsmodem_station *s, const opennmsmodem_host_settings *h);

/**
 * @brief Updates host settings in place without rebuilding the session.
 * @param s Station.
 * @param h Settings.
 */
void opennmsmodem_station_update(opennmsmodem_station *s, const opennmsmodem_host_settings *h);

/**
 * @brief Queues host data.
 * @param s Station.
 * @param data Bytes from the host data port.
 * @param n Number of bytes. Every byte is kept; while OPENNMSMODEM_TX_RING_BYTES or more are buffered the TNC holds the data port.
 */
void opennmsmodem_station_send(opennmsmodem_station *s, const uint8_t *data, size_t n);
/**
 * @brief Disconnects once the queue is empty.
 * @param s Station.
 */
void opennmsmodem_station_disconnect(opennmsmodem_station *s);
/**
 * @brief Disconnects now.
 * @param s Station.
 */
void opennmsmodem_station_abort(opennmsmodem_station *s);
/**
 * @brief Drops the link.
 * @param s Station.
 */
void opennmsmodem_station_drop_link(opennmsmodem_station *s);
/**
 * @brief Answers or ignores connect requests.
 * @param s Station.
 * @param on True to answer connect requests addressed to the station, false to ignore them.
 */
void opennmsmodem_station_set_listen(opennmsmodem_station *s, bool on);
/**
 * @brief Starts a call (false when refused).
 * @param s Station.
 * @param mycall Own call sign.
 * @param remote Call sign of the station called.
 * @param vias Digipeater call signs (FM only).
 * @param nvias Number of digipeaters; an HF station refuses any.
 * @return True when the call was started, false when the session is not listening or the request is invalid.
 */
bool opennmsmodem_station_connect(opennmsmodem_station *s, const char *mycall, const char *remote, const char *const *vias, size_t nvias);
/**
 * @brief Queues a KISS frame for unproto transmission (false when the queue is full).
 * @param s Station.
 * @param cmd KISS command of the frame.
 * @param data Frame payload.
 * @param n Payload length in bytes.
 * @return True when the frame was accepted, false when the unproto queue is full.
 */
bool opennmsmodem_station_kiss(opennmsmodem_station *s, opennmsmodem_kiss_cmd cmd, const uint8_t *data, size_t n);
/**
 * @brief Sends a CQ frame (false when refused).
 *
 * The SSID field of a CQ frame holds the numbers 0 .. 15: a call with a letter suffix (-T, -R, -X, -L) is announced as
 * its base call. On FM the frame is keyed as soon as the station is idle, without waiting for a clear channel, as on
 * HF.
 *
 * @param s Station.
 * @param call Call sign announced (validated by the host parser: SSID of one character or 10 .. 15).
 * @param bw Bandwidth announced as text ("500", "2300" or "2750" on HF; required on HF).
 * @return True when the frame was queued, false when the station is busy or the arguments are refused.
 */
bool opennmsmodem_station_cq_frame(opennmsmodem_station *s, const char *call, const char *bw);
/**
 * @brief Ignores carrier sense for unproto frames.
 * @param s Station.
 * @param on True to transmit unproto frames without waiting for a free channel.
 */
void opennmsmodem_station_set_ignore_dcd(opennmsmodem_station *s, bool on);
/**
 * @brief Changes the HF bandwidth (false when refused or FM).
 * @param s Station.
 * @param bw New bandwidth.
 * @return True when the session was rebuilt with the new bandwidth, false for an FM station or when not idle.
 */
bool opennmsmodem_station_set_bw(opennmsmodem_station *s, opennmsmodem_bw bw);
/**
 * @brief Selects peer-to-peer timing (HF).
 * @param s Station (ignored for an FM station).
 * @param on True for peer-to-peer timing, false for the default timing.
 */
void opennmsmodem_station_set_p2p(opennmsmodem_station *s, bool on);
/**
 * @brief Enables unproto reception.
 * @param s Station.
 * @param on True to report received unproto frames to the KISS clients.
 */
void opennmsmodem_station_set_kiss_rx(opennmsmodem_station *s, bool on);

#endif // MAINMODEM_STATION_H
