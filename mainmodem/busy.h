/**
 * @file busy.h
 * @brief Busy-channel detector: VARA tone peaks and PSK carrier signatures on the HF 3 kHz baseband.
 *
 * The detector reports when the channel is occupied by another VARA station, either by a strong single tone
 * (control frames, tuning) or by the spectral signature of a multi-carrier PSK record, holding the busy state for
 * a hang time after the last hit. A busy state forced by our own transmission or link ends as soon as the cause ends,
 * as VARA reports BUSY OFF together with its own PTT OFF or DISCONNECTED.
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

#ifndef MAINMODEM_BUSY_H
#define MAINMODEM_BUSY_H

#include "bandwidth.h"
#include "frontend.h"
#include "modem_features.h"
#include "opennmsmodem_common.h"

#define OPENNMSMODEM_BUSY_MAX_SIGS 17           ///< Largest number of carrier signatures a detector keeps (one per HF record).
#define OPENNMSMODEM_BUSY_HANG 34               ///< Blocks of 128 baseband samples the busy state is held after a hit.
#define OPENNMSMODEM_BUSY_SENSE_HOLD 6          ///< Blocks of 128 baseband samples a sensed signal is held after a hit.
#define OPENNMSMODEM_BUSY_TONE_PEAK_RATIO 270.0 ///< Peak to ranked-bin ratio of a tone hit.
#define OPENNMSMODEM_BUSY_VU_GATE_DBFS (-46.0)  ///< Level below which tone hits are ignored.
#define OPENNMSMODEM_BUSY_SIG_POWER_GATE 1e6    ///< Mean band power below which signature hits are ignored.

/** @brief Carrier signature of one PSK record. */
typedef struct {
    int record;         ///< Record.
    size_t carriers[4]; ///< Carrier bins (0 = unused).
    size_t gaps[3];     ///< Gap bins between carriers (0 = unused).
} opennmsmodem_busy_sig;

/** @brief Busy detector state. */
typedef struct {
    opennmsmodem_bw bw;                                     ///< Bandwidth.
    opennmsmodem_busy_sig sigs[OPENNMSMODEM_BUSY_MAX_SIGS]; ///< Signatures of the PSK records.
    size_t nsigs;                                           ///< Number of signatures.
    opennmsmodem_frontend *fe;                              ///< Front end to the 3 kHz baseband.
    cpx block[128];                                         ///< Tone analysis block.
    size_t nblock;                                          ///< Samples in the block.
    cpx last64[64];                                         ///< Ring of the last 64 samples.
    size_t nlast, last_head;                                ///< Ring fill and head.
    size_t since_signature;                                 ///< Samples since the last signature analysis.
    double rows[20][64];                                    ///< Ring of the last signature spectra.
    size_t nrows, rows_head;                                ///< Ring fill and head.
    double peak;                                            ///< Peak audio level of the current block.
    double vu;                                              ///< Decaying peak level in dBFS.
    uint32_t hang;                                          ///< Remaining hang blocks.
    uint32_t sense;                                         ///< Remaining blocks a signal is sensed, counted also while forced.
    bool on;                                                ///< Busy state.
    bool forced;                                            ///< The previous block was forced (our own transmission or link).
    uint32_t hits[2];                                       ///< Tone and signature hit counters.
    opennmsmodem_cpxv bb;                                   ///< Front end output.
} opennmsmodem_busy;

/**
 * @brief Initialises a detector for an HF bandwidth.
 * @param b Detector.
 * @param bw Bandwidth.
 */
void opennmsmodem_busy_init(opennmsmodem_busy *b, opennmsmodem_bw bw);

/**
 * @brief Initialises a detector for FM (2750 Hz analysis).
 * @param b Detector.
 */
void opennmsmodem_busy_init_fm(opennmsmodem_busy *b);

/**
 * @brief Releases a detector.
 * @param b Detector.
 */
void opennmsmodem_busy_free(opennmsmodem_busy *b);

/**
 * @brief Changes the bandwidth.
 * @param b Detector.
 * @param bw Bandwidth.
 */
void opennmsmodem_busy_set_bw(opennmsmodem_busy *b, opennmsmodem_bw bw);

/**
 * @brief Feeds 48 kHz audio.
 * @param b Detector.
 * @param x Samples.
 * @param n Number of samples.
 * @param forced Force the busy state (our own transmission or a decoded frame).
 * @param edges Receives the state changes in order (true = busy), at most 2 * n + 1 entries.
 * @return Number of state changes.
 */
size_t opennmsmodem_busy_feed(opennmsmodem_busy *b, const double *x, size_t n, bool forced, bool *edges);

/**
 * @brief Tells whether a signal is on the channel right now.
 *
 * Unlike the busy state, this follows the detector also while the state is forced (during our own call or link) and
 * holds for only OPENNMSMODEM_BUSY_SENSE_HOLD blocks after the last hit. A calling station uses it to keep its next attempt
 * back while a reply is still coming in.
 * @param b Detector.
 * @return True while a signal is sensed.
 */
bool opennmsmodem_busy_sensing(const opennmsmodem_busy *b);

/**
 * @brief Carrier and gap bins of a set of PSK carriers.
 * @param fc Carrier frequencies in Hz.
 * @param nc Number of carriers.
 * @param car Receives the carrier bins.
 * @param gap Receives the gap bins.
 */
void opennmsmodem_busy_signature(const uint32_t *fc, size_t nc, size_t car[4], size_t gap[3]);

/**
 * @brief Tests a 128-bin power spectrum for a tone.
 * @param power Power spectrum.
 * @param bw Bandwidth.
 * @return True on a tone hit.
 */
bool opennmsmodem_busy_detect_tone(const double *power, opennmsmodem_bw bw);

/**
 * @brief Tests a 64-bin power spectrum for a PSK signature.
 * @param power Accumulated power spectrum.
 * @param sig Signature.
 * @param threshold Minimum carrier to gap ratio.
 * @return True on a signature hit.
 */
bool opennmsmodem_busy_detect_signature(const double *power, const opennmsmodem_busy_sig *sig, double threshold);

#endif // MAINMODEM_BUSY_H
