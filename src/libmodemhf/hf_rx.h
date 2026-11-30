/**
 * @file hf_rx.h
 * @brief VARA HF receiver: 48 kHz audio to 3 kHz complex baseband, control-frame detector, FSK/PSK/OFDM frame
 *        detectors and decoders, AFC and transmission assembly.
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

#ifndef LIBMODEMHF_HF_RX_H
#define LIBMODEMHF_HF_RX_H

#include "dsp.h"
#include "frontend.h"
#include "hf_ctrl.h"
#include "hf_level.h"
#include "opennmsmodem_common.h"
#include "rx_common.h"

/** @brief Control codeword to watch for. */
typedef struct {
    uint32_t code;                   ///< Code.
    opennmsmodem_fmt fmt;            ///< Format.
    size_t tag;                      ///< Caller-defined tag.
    const opennmsmodem_codeword *cw; ///< Codeword (must outlive the detector's use of the list).
} opennmsmodem_ctrl_entry;

/** @brief Growable list of control entries. */
typedef OPENNMSMODEM_VEC(opennmsmodem_ctrl_entry) opennmsmodem_ctrl_entries;

/**
 * @brief Receive entries of every code and format of a codebook.
 * @param cb Codebook.
 * @param tag Tag of the entries.
 * @param out Receives the entries (appended).
 */
void opennmsmodem_rx_entries(const opennmsmodem_codebook *cb, size_t tag, opennmsmodem_ctrl_entries *out);

/** @brief HF receiver. */
typedef struct opennmsmodem_hfrx opennmsmodem_hfrx;

/** @brief Receiver statistics. */
typedef struct {
    opennmsmodem_decode_stats decode; ///< Decode counters.
    size_t tx;                        ///< Transmissions assembled.
    size_t unexpected_frame2;         ///< Second frames found by the energy test.
} opennmsmodem_hfrx_stats;

/**
 * @brief Creates a receiver.
 * @param bw Bandwidth.
 * @param records Records to detect.
 * @param nrec Number of records.
 * @param nframes Frames per transmission.
 * @param ctrl Control entries (NULL for no control detection).
 * @param nctrl Number of control entries.
 * @return New receiver, released with opennmsmodem_hfrx_free().
 */
opennmsmodem_hfrx *opennmsmodem_hfrx_new(opennmsmodem_bw bw, const int *records, size_t nrec, size_t nframes, const opennmsmodem_ctrl_entry *ctrl,
                                         size_t nctrl);
/**
 * @brief Creates an idle receiver (no records, no control detection, one frame).
 * @param bw Bandwidth of the receiver.
 * @return New receiver, released with opennmsmodem_hfrx_free().
 */
opennmsmodem_hfrx *opennmsmodem_hfrx_idle(opennmsmodem_bw bw);
/**
 * @brief Releases a receiver.
 * @param rx Receiver to release.
 */
void opennmsmodem_hfrx_free(opennmsmodem_hfrx *rx);
/**
 * @brief Bandwidth of a receiver.
 * @param rx Receiver.
 * @return Bandwidth the receiver was created for.
 */
opennmsmodem_bw opennmsmodem_hfrx_bw(const opennmsmodem_hfrx *rx);
/**
 * @brief Current AFC correction in Hz.
 * @param rx Receiver.
 * @return Frequency correction currently applied, in Hz.
 */
double opennmsmodem_hfrx_afc(const opennmsmodem_hfrx *rx);
/**
 * @brief Sets whether a link is up (narrower searches, half-step AFC).
 * @param rx Receiver.
 * @param linked True while a link is up.
 */
void opennmsmodem_hfrx_set_linked(opennmsmodem_hfrx *rx, bool linked);
/**
 * @brief Enables the end-of-transmission confirmation.
 * @param rx Receiver.
 * @param on True to confirm the end of a transmission before reporting it.
 */
void opennmsmodem_hfrx_set_confirm_end(opennmsmodem_hfrx *rx, bool on);
/**
 * @brief Sets the records to detect (engines are kept for records already watched).
 * @param rx Receiver.
 * @param records Records.
 * @param nrec Number of records.
 * @param nframes Frames per transmission (0 keeps the current value).
 */
void opennmsmodem_hfrx_expect(opennmsmodem_hfrx *rx, const int *records, size_t nrec, size_t nframes);
/**
 * @brief Sets the control entries (NULL disables control detection).
 * @param rx Receiver.
 * @param e Entries.
 * @param n Number of entries.
 */
void opennmsmodem_hfrx_set_ctrl_entries(opennmsmodem_hfrx *rx, const opennmsmodem_ctrl_entry *e, size_t n);
/**
 * @brief Marks [a48, b48) (48 kHz sample indices) as our own transmission.
 * @param rx Receiver.
 * @param a48 First muted sample (48 kHz index).
 * @param b48 First sample after the muted range (48 kHz index).
 */
void opennmsmodem_hfrx_mute(opennmsmodem_hfrx *rx, int64_t a48, int64_t b48);
/**
 * @brief Records the end of our last transmission (48 kHz sample index).
 * @param rx Receiver.
 * @param n48 48 kHz sample index at which the transmission ended.
 */
void opennmsmodem_hfrx_mark_tx_end(opennmsmodem_hfrx *rx, int64_t n48);
/**
 * @brief Feeds 48 kHz audio that other receivers sharing the front end receive too, and collects the resulting events.
 *
 * The receivers that share a front end (opennmsmodem_hfrx_share_frontend()) must be fed the same audio with the same
 * serial; the first of them decimates the block and the others reuse the result.
 *
 * @param rx Receiver.
 * @param serial Block serial, non-zero and different for each block.
 * @param x Audio samples.
 * @param n Number of samples.
 * @param ev Receives the events (appended).
 */
void opennmsmodem_hfrx_feed_block(opennmsmodem_hfrx *rx, uint64_t serial, const double *x, size_t n, opennmsmodem_rxevents *ev);
/**
 * @brief Makes a receiver use the front end of another one, so that both decimate the audio once.
 *
 * Both receivers must not have been fed yet, so that both front ends are in the same state.
 *
 * @param rx Receiver that gives up its own front end.
 * @param peer Receiver whose front end is used.
 * @return True when the receivers share a front end afterwards.
 */
bool opennmsmodem_hfrx_share_frontend(opennmsmodem_hfrx *rx, opennmsmodem_hfrx *peer);
/**
 * @brief Noise floor of the baseband (5th percentile of quiet block powers).
 * @param rx Receiver.
 * @return Noise floor power of the baseband.
 */
double opennmsmodem_hfrx_noise_floor(const opennmsmodem_hfrx *rx);
/**
 * @brief Base-10 logarithm returning -inf for non-positive values.
 * @param x Value.
 * @return log10(x), or -INFINITY when x <= 0.
 */
static inline double opennmsmodem_lg(double x) {
    return x > 0.0 ? log10(x) : -INFINITY;
}

#endif // LIBMODEMHF_HF_RX_H
