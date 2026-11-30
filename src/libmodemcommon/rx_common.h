/**
 * @file rx_common.h
 * @brief Receiver plumbing shared by the HF and FM modes: decoded frames, events, transmission assembly (pairing
 *        the two frames of a transmission, lost-frame inference, end confirmation), mute windows and the energy
 *        continuation test.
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

#ifndef LIBMODEMCOMMON_RX_COMMON_H
#define LIBMODEMCOMMON_RX_COMMON_H

#include "demap.h"
#include "dsp.h"
#include "opennmsmodem_common.h"

/** @brief One decoded (or missing) frame. */
typedef struct {
    int record;        ///< Record.
    size_t index;      ///< Position in the transmission (0 or 1).
    int64_t t;         ///< Start in baseband samples.
    int64_t t_end;     ///< End in baseband samples.
    bool ok;           ///< CRC matched.
    bool missing;      ///< Inferred from a later frame, never decoded.
    uint8_t *bytes;    ///< Decoded bytes (owned).
    size_t nbytes;     ///< Number of bytes.
    double raw_snr_db; ///< HF raw SNR estimate.
    double snr_db;     ///< SNR estimate normalised to the record.
    bool has_avg;      ///< snr_avg_db is set.
    double snr_avg_db; ///< HF FSK averaged SNR.
    double afc_res;    ///< HF residual frequency error in Hz.
    size_t iterations; ///< Turbo iterations.
    double metric;     ///< Detection metric.
    double esn0_db;    ///< FM Es/N0 estimate.
    double coherence;  ///< FM marker coherence.
    double afc_hz;     ///< HF AFC correction when the frame was decoded.
#if OPENNMSMODEM_HAVE_GUI
    opennmsmodem_cst cst; ///< Received symbols for the GUI constellation (n = 0 when the mode has none); present when USE_GUI is 1.
#endif
} opennmsmodem_rxframe;

/** @brief Kind of a receiver event. */
typedef enum {
    OPENNMSMODEM_RXE_CTRL,  ///< Control frame detected.
    OPENNMSMODEM_RXE_FRAME, ///< Data frame decoded.
    OPENNMSMODEM_RXE_TX,    ///< Transmission complete (one or two frames).
} opennmsmodem_rxe_kind;

/** @brief Detection of a control frame. */
typedef struct {
    uint32_t code;    ///< Code.
    int fmt;          ///< HF format.
    size_t hits;      ///< Tones hit.
    size_t tag;       ///< HF codebook tag.
    int64_t t_end;    ///< End in baseband samples.
    double df_hz;     ///< HF frequency offset.
    double snr;       ///< HF SNR.
    double snr_norm;  ///< HF normalised SNR.
    uint8_t lead_row; ///< FM first lead-in row heard.
    int side;         ///< FM side.
    double afc_hz;    ///< HF AFC after the detection.
} opennmsmodem_ctrl_det;

/** @brief Growable list of control detections. */
typedef OPENNMSMODEM_VEC(opennmsmodem_ctrl_det) opennmsmodem_ctrl_dets;

/** @brief Completed transmission. */
typedef struct {
    int record;                ///< Record.
    size_t expected;           ///< Frames expected.
    bool complete;             ///< All expected frames decoded.
    int64_t t_end;             ///< End of the last frame.
    opennmsmodem_rxframe f[2]; ///< Frames (owned).
    size_t nf;                 ///< Number of frames.
} opennmsmodem_rxtx;

/** @brief Receiver event. */
typedef struct {
    opennmsmodem_rxe_kind kind; ///< Kind.
    opennmsmodem_ctrl_det ctrl; ///< Control detection (OPENNMSMODEM_RXE_CTRL).
    opennmsmodem_rxframe frame; ///< Frame (OPENNMSMODEM_RXE_FRAME, owned).
    opennmsmodem_rxtx tx;       ///< Transmission (OPENNMSMODEM_RXE_TX, owned).
} opennmsmodem_rxevent;

/** @brief Growable list of events. */
typedef OPENNMSMODEM_VEC(opennmsmodem_rxevent) opennmsmodem_rxevents;

/**
 * @brief Deep copy of a frame.
 * @param f Frame to copy.
 * @return Copy of the frame owning its own bytes.
 */
opennmsmodem_rxframe opennmsmodem_rxframe_clone(const opennmsmodem_rxframe *f);
/**
 * @brief Releases the bytes of a frame.
 * @param f Frame whose bytes are released.
 */
void opennmsmodem_rxframe_free(opennmsmodem_rxframe *f);
/**
 * @brief Releases every event of a list and empties it.
 * @param e List emptied; its storage is kept.
 */
void opennmsmodem_rxevents_clear(opennmsmodem_rxevents *e);
/**
 * @brief Releases a list of events.
 * @param e List whose events and storage are released.
 */
void opennmsmodem_rxevents_free(opennmsmodem_rxevents *e);
/** @brief Assembly state of the transmission being received. */
typedef struct {
    int record;                ///< Record.
    int64_t t;                 ///< Start of the first frame.
    opennmsmodem_rxframe f[2]; ///< Frames so far (owned).
    size_t nf;                 ///< Number of frames so far.
    bool two;                  ///< Two frames are expected.
    int64_t w_t1_end;          ///< HF: end of frame 1.
    int w_hint_kind;           ///< HF: detection hint of frame 1.
    int64_t w_hint_d;          ///< HF: FSK bin offset hint.
    double w_hint_fh;          ///< HF: OFDM frequency hypothesis.
    int64_t w_deadline;        ///< HF: assembly deadline.
    bool w_confirm;            ///< HF: confirmation window active.
    int64_t w_ca, w_cb;        ///< HF: start (w_ca) and end (w_cb) of the confirmation window, in baseband samples.
} opennmsmodem_pending;

/** @brief Transmission assembly. */
typedef struct {
    size_t nframes;           ///< Frames per transmission expected.
    bool has_cur;             ///< A transmission is being assembled.
    opennmsmodem_pending cur; ///< Current transmission.
    int64_t done_until;       ///< End of the last finished transmission (start of the last frame if the transmission was incomplete).
    bool has_tx_end48;        ///< tx_end48 is set.
    int64_t tx_end48;         ///< End of our last transmission at 48 kHz.
} opennmsmodem_assembly;

/** @brief Mode-specific behaviour of the assembly. */
typedef struct {
    int64_t pair_tol;   ///< Tolerance to pair a detection as frame 2.
    bool emit_bad;      ///< Emit frame events for failed decodes.
    bool close_on_miss; ///< Close the transmission when frame 2 cannot be decoded.
    bool lost_needs_ok; ///< A lost first frame needs a good second frame.
    /**
     * @brief Returns the baseband track of the receiver, used to check that a frame start lies inside it.
     * @param rx Receiver passed to the assembly functions.
     * @return The baseband track of the receiver (owned by it).
     */
    const opennmsmodem_track *(*track)(void *rx);
    /**
     * @brief Tells whether the receiver decodes a record.
     * @param rx Receiver passed to the assembly functions.
     * @param record Record number.
     * @return True when the receiver decodes the record.
     */
    bool (*has)(void *rx, int record);
    /**
     * @brief Gives the duration of one frame of a record.
     * @param rx Receiver passed to the assembly functions.
     * @param record Record number.
     * @return Span of one frame of the record, in baseband samples.
     */
    int64_t (*span)(void *rx, int record);
    /**
     * @brief Decodes the frame of a record that starts at a baseband sample.
     * @param rx Receiver passed to the assembly functions.
     * @param record Record number.
     * @param t Start of the frame, in baseband samples.
     * @param index Position of the frame in the transmission (0 or 1).
     * @param hk Kind of the detection hint.
     * @param hd Integer detection hint.
     * @param hf Floating-point detection hint.
     * @param out Receives the decoded frame, which the caller owns.
     * @return True when a frame (good or bad) was produced into out.
     */
    bool (*decode)(void *rx, int record, int64_t t, size_t index, int hk, int64_t hd, double hf, opennmsmodem_rxframe *out);
    /**
     * @brief Tells whether a detection can be the second frame of the pending transmission.
     * @param rx Receiver passed to the assembly functions.
     * @param cur Pending transmission.
     * @param record Record of the detection.
     * @return True when a detection of the record can be the second frame of the pending transmission.
     */
    bool (*pairs)(void *rx, const opennmsmodem_pending *cur, int record);
    /**
     * @brief Gives the end of the first frame of the pending transmission.
     * @param rx Receiver passed to the assembly functions.
     * @param cur Pending transmission.
     * @return Baseband sample at which the first frame of the pending transmission ends.
     */
    int64_t (*frame1_end)(void *rx, const opennmsmodem_pending *cur);
    /**
     * @brief Infers a first frame lost before the second frame that was detected.
     * @param rx Receiver passed to the assembly functions.
     * @param record Record number.
     * @param back Start the lost frame would have had (t minus span), in baseband samples.
     * @param t Start of the detected second frame, in baseband samples.
     * @param span Duration of one frame of the record, in baseband samples.
     * @param out Receives the missing frame, which the caller owns.
     * @return True when the loss is plausible and out holds the inferred frame.
     */
    bool (*lost)(void *rx, int record, int64_t back, int64_t t, int64_t span, opennmsmodem_rxframe *out);
    /**
     * @brief Sets the mode-specific waiting state of a new pending transmission.
     * @param rx Receiver passed to the assembly functions.
     * @param record Record number.
     * @param r First frame of the transmission.
     * @param hk Kind of the detection hint.
     * @param hd Integer detection hint.
     * @param hf Floating-point detection hint.
     * @param cur Pending transmission whose waiting state is set.
     */
    void (*wait)(void *rx, int record, const opennmsmodem_rxframe *r, int hk, int64_t hd, double hf, opennmsmodem_pending *cur);
    /**
     * @brief Gives the number of frames the pending transmission is expected to carry.
     * @param rx Receiver passed to the assembly functions.
     * @param cur Pending transmission.
     * @return Number of frames expected.
     */
    size_t (*expected_frames)(void *rx, const opennmsmodem_pending *cur);
    /**
     * @brief Notifies the receiver that a transmission has been completed.
     * @param rx Receiver passed to the assembly functions.
     * @param f Frames of the transmission.
     * @param nf Number of frames.
     */
    void (*finished)(void *rx, const opennmsmodem_rxframe *f, size_t nf);
    /**
     * @brief Optional (may be NULL): decides to keep the pending transmission open when a new detection arrives.
     * @param rx Receiver passed to the assembly functions.
     * @param cur Pending transmission.
     * @param t Start of the new detection, in baseband samples.
     * @return True to keep the pending transmission open.
     */
    bool (*holds)(void *rx, const opennmsmodem_pending *cur, int64_t t);
    /**
     * @brief Optional (may be NULL): decides whether a decoded first frame starts a transmission.
     * @param rx Receiver passed to the assembly functions.
     * @param r Decoded first frame.
     * @return False to discard the frame instead of starting a transmission with it.
     */
    bool (*keep)(void *rx, const opennmsmodem_rxframe *r);
    /**
     * @brief Optional (may be NULL): tells whether a first frame ends its transmission at once.
     * @param rx Receiver passed to the assembly functions.
     * @param r First frame.
     * @return True when the first frame ends its transmission immediately.
     */
    bool (*settled)(void *rx, const opennmsmodem_rxframe *r);
} opennmsmodem_asm_ops;

/**
 * @brief Initialises an assembly.
 * @param a Assembly to initialise empty.
 * @param nframes Frames per transmission (1 or 2).
 */
void opennmsmodem_assembly_init(opennmsmodem_assembly *a, size_t nframes);
/**
 * @brief Releases the frames held by an assembly.
 * @param a Assembly.
 */
void opennmsmodem_assembly_free(opennmsmodem_assembly *a);

/**
 * @brief Handles a detection of a frame start.
 * @param a Assembly.
 * @param ops Mode behaviour.
 * @param rx Receiver passed to the callbacks.
 * @param record Record detected.
 * @param t Start of the detected frame.
 * @param hk Hint kind.
 * @param hd Integer hint.
 * @param hf Floating hint.
 * @param ev Receives the events.
 */
void opennmsmodem_asm_on_det(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, int record, int64_t t, int hk, int64_t hd, double hf,
                             opennmsmodem_rxevents *ev);
/**
 * @brief Closes the current transmission with a second frame.
 * @param a Assembly.
 * @param ops Mode behaviour.
 * @param rx Receiver passed to the callbacks.
 * @param r Second frame; ownership passes to the assembly (it is released when no transmission is pending).
 * @param emit_bad True to emit a frame event even when the CRC failed.
 * @param ev Receives the events (appended).
 */
void opennmsmodem_asm_close(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, opennmsmodem_rxframe *r, bool emit_bad,
                            opennmsmodem_rxevents *ev);
/**
 * @brief Finishes the current transmission, if any.
 * @param a Assembly.
 * @param ops Mode behaviour.
 * @param rx Receiver passed to the callbacks.
 * @param ev Receives the transmission event (appended).
 */
void opennmsmodem_asm_finalize(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, opennmsmodem_rxevents *ev);
/**
 * @brief Finishes a given pending transmission (taken out of the assembly).
 * @param a Assembly.
 * @param ops Mode behaviour.
 * @param rx Receiver passed to the callbacks.
 * @param cur Pending transmission; its frames move into the event.
 * @param ev Receives the transmission event (appended).
 */
void opennmsmodem_asm_finish(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, opennmsmodem_pending *cur, opennmsmodem_rxevents *ev);

/** @brief Mute windows: our own transmissions, excluded from the noise floor. */
typedef struct {
    OPENNMSMODEM_VEC(int64_t) a; ///< Window starts.
    OPENNMSMODEM_VEC(int64_t) b; ///< Window ends.
} opennmsmodem_muted;

/**
 * @brief Adds a mute window widened by 64 baseband samples on each side, dropping windows older than 8 seconds.
 * @param m Windows.
 * @param buf Baseband track.
 * @param fs Baseband rate.
 * @param a Window start.
 * @param b Window end.
 */
void opennmsmodem_muted_mute(opennmsmodem_muted *m, const opennmsmodem_track *buf, double fs, int64_t a, int64_t b);

/**
 * @brief Sorted mean powers of the unmuted blocks of the last 6 seconds.
 * @param m Windows.
 * @param buf Baseband track.
 * @param fs Baseband rate.
 * @param block Block length.
 * @param out Receives the powers.
 * @return False when fewer than 4 blocks are available.
 */
bool opennmsmodem_muted_quiet_blocks(const opennmsmodem_muted *m, const opennmsmodem_track *buf, double fs, size_t block, opennmsmodem_f64v *out);

/**
 * @brief Releases mute windows.
 * @param m Windows whose storage is released.
 */
void opennmsmodem_muted_free(opennmsmodem_muted *m);

/**
 * @brief Tells whether a signal continues after a frame: the power after it keeps 30 % of the frame's power above
 *        the noise and the frame is 6 dB above the noise.
 * @param buf Baseband track.
 * @param a0 Start of the window after the frame.
 * @param b0 End of the window after the frame.
 * @param a1 Start of the reference window in the frame.
 * @param b1 End of the reference window in the frame.
 * @param noise Noise floor.
 * @return True when the signal continues.
 */
bool opennmsmodem_continues(const opennmsmodem_track *buf, int64_t a0, int64_t b0, int64_t a1, int64_t b1, double noise);

/** @brief Decode counters. */
typedef struct {
    size_t decodes; ///< Frames decoded.
    size_t crc_ok;  ///< Frames with a good CRC.
} opennmsmodem_decode_stats;

#endif // LIBMODEMCOMMON_RX_COMMON_H
