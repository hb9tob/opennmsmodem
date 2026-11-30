/**
 * @file fm_rx.h
 * @brief VARA FM receiver: 6 kHz complex front end, control-tone detectors, OFDM frame engines and transmission assembly.
 *
 * The receiver takes 48 kHz audio, reduces it to a 6 kHz complex baseband and reports, as events, the control frames
 * heard on each link side, every decoded data frame and every completed transmission (one or two frames).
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

#ifndef LIBMODEMFM_FM_RX_H
#define LIBMODEMFM_FM_RX_H

#include "dsp.h"
#include "fm_ctrl.h"
#include "fm_level.h"
#include "opennmsmodem_common.h"
#include "rx_common.h"

#define OPENNMSMODEM_FM_FS6 6000.0 ///< Baseband rate of the FM receiver.
#define OPENNMSMODEM_FM_DEC 8      ///< Decimation from 48 kHz to the baseband.

/** @brief Opaque FM receiver. */
typedef struct opennmsmodem_fmrx opennmsmodem_fmrx;

/** @brief FM receiver counters. */
typedef struct {
    opennmsmodem_decode_stats decode; ///< Decode counters.
    size_t discarded;                 ///< First frames dropped for low coherence and a bad CRC.
    size_t tx;                        ///< Transmissions assembled.
    size_t unexpected_frame2;         ///< Second frames found by the energy test.
} opennmsmodem_fmrx_stats;

/**
 * @brief Creates an FM receiver.
 * @param bw Bandwidth.
 * @param key Link key of the keyed records.
 * @param records Records to listen for.
 * @param nrec Number of records.
 * @param nframes Frames per transmission expected (0 lets the receiver guess).
 * @return Receiver, released with opennmsmodem_fmrx_free().
 */
opennmsmodem_fmrx *opennmsmodem_fmrx_new(opennmsmodem_fmbw bw, uint32_t key, const int *records, size_t nrec, size_t nframes);

/**
 * @brief Releases a receiver.
 * @param rx Receiver (may be NULL).
 */
void opennmsmodem_fmrx_free(opennmsmodem_fmrx *rx);

/**
 * @brief Sets the records listened for and the frames per transmission.
 * @param rx Receiver.
 * @param records Records.
 * @param nrec Number of records.
 * @param set_nframes Update the frames per transmission.
 * @param nframes Frames per transmission (with set_nframes).
 */
void opennmsmodem_fmrx_expect(opennmsmodem_fmrx *rx, const int *records, size_t nrec, bool set_nframes, size_t nframes);

/**
 * @brief Records listened for.
 * @param rx Receiver.
 * @param out Receives up to max records in ascending order.
 * @param max Capacity of out.
 * @return Number of records listened for.
 */
size_t opennmsmodem_fmrx_expected(const opennmsmodem_fmrx *rx, int *out, size_t max);

/**
 * @brief Changes the link key, rebuilding the engines of the keyed records.
 * @param rx Receiver.
 * @param key New key.
 */
void opennmsmodem_fmrx_set_key(opennmsmodem_fmrx *rx, uint32_t key);

/**
 * @brief Changes the bandwidth, rebuilding every engine.
 * @param rx Receiver.
 * @param bw New bandwidth.
 */
void opennmsmodem_fmrx_set_bandwidth(opennmsmodem_fmrx *rx, opennmsmodem_fmbw bw);

/**
 * @brief Configures the control detector of one link side.
 * @param rx Receiver.
 * @param side Side.
 * @param cb Codebook, or NULL to disable the side.
 * @param codes Codes to detect.
 * @param ncodes Number of codes.
 */
void opennmsmodem_fmrx_set_ctrl(opennmsmodem_fmrx *rx, opennmsmodem_side side, const opennmsmodem_fc_codebook *cb, const uint32_t *codes, size_t ncodes);

/**
 * @brief Excludes an interval (our own transmission) from the noise estimate.
 * @param rx Receiver.
 * @param a48 Start at 48 kHz.
 * @param b48 End at 48 kHz.
 */
void opennmsmodem_fmrx_mute(opennmsmodem_fmrx *rx, int64_t a48, int64_t b48);

/**
 * @brief Records the end of our last transmission, used to infer a lost first frame.
 * @param rx Receiver.
 * @param n48 End at 48 kHz.
 */
void opennmsmodem_fmrx_mark_tx_end(opennmsmodem_fmrx *rx, int64_t n48);

/**
 * @brief Feeds 48 kHz audio.
 * @param rx Receiver.
 * @param x Samples.
 * @param n Number of samples.
 * @param ev Receives the events (appended).
 */
void opennmsmodem_fmrx_feed(opennmsmodem_fmrx *rx, const double *x, size_t n, opennmsmodem_rxevents *ev);

/**
 * @brief Noise floor of the recent quiet baseband.
 * @param rx Receiver.
 * @return Mean power per sample, 0 when not enough quiet audio is available.
 */
double opennmsmodem_fmrx_noise_floor(const opennmsmodem_fmrx *rx);

#endif // LIBMODEMFM_FM_RX_H
