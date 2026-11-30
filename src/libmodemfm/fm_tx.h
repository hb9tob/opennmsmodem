/**
 * @file fm_tx.h
 * @brief VARA FM data transmitter: frame cells, lead-in, pre-signal, tuning tone and the OFDM modulator.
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

#ifndef LIBMODEMFM_FM_TX_H
#define LIBMODEMFM_FM_TX_H

#include "demap.h"
#include "fm_code.h"
#include "fm_level.h"
#include "opennmsmodem_common.h"
#include "rnd.h"

#define OPENNMSMODEM_FM_PRE_SIGNAL_SYMBOLS 42 ///< Symbols of the optional pre-signal.
#define OPENNMSMODEM_FM_PRE_SIGNAL_BIN 32     ///< Bin of the pre-signal.
#define OPENNMSMODEM_FM_TUNE_BIN 32           ///< Bin of the tuning tone.
#define OPENNMSMODEM_FM_TUNE_BACKOFF_DB 5.007 ///< Back-off of the tuning tone.
#define OPENNMSMODEM_FM_IDLE_BEACON_LEAD_IN 9 ///< Lead-in symbols of an unproto frame.

/** @brief Lead-in symbols of a connect request: opennmsmodem_fm_data_lead_in(23), the data lead-in that matches 23 control rows. */
#define OPENNMSMODEM_FM_CONNECT_LEAD_IN 21

/** @brief Transmit options of an FM transmission. */
typedef struct {
    double drive_db; ///< Drive level in dB.
    bool pre_signal; ///< Prepend the pre-signal tone.
} opennmsmodem_fm_txopt;

/** @brief FM modulator of one bandwidth. */
typedef struct {
    opennmsmodem_fmbw bw; ///< Bandwidth.
} opennmsmodem_fm_modulator;

/**
 * @brief Modulates one FM transmission: optional pre-signal, random lead-in, then the frames.
 * @param m Modulator.
 * @param record Record index.
 * @param key Link key of keyed records.
 * @param frames Frame byte arrays.
 * @param lens Frame lengths.
 * @param nframes Number of frames.
 * @param lead Lead-in symbols.
 * @param opt Transmit options.
 * @param rnd Random draw callback for the lead-in.
 * @param ctx Context of the callback.
 * @param out Receives the audio samples clamped to [-1, 1] (appended).
 */
void opennmsmodem_fm_transmission(const opennmsmodem_fm_modulator *m, int record, uint32_t key, const uint8_t *const *frames, const size_t *lens,
                                  size_t nframes, size_t lead, opennmsmodem_fm_txopt opt, opennmsmodem_rand_fn rnd, void *ctx, opennmsmodem_f64v *out);

#if OPENNMSMODEM_HAVE_GUI
/**
 * @brief Symbols a frame puts on the air, for the transmit constellation display of the GUI (built when USE_GUI is 1).
 *
 * The frame is encoded as opennmsmodem_fm_encode() does and its coded bits are mapped through the constellation of the
 * record, so the points are the symbols the data cells of the frame carry.
 *
 * @param m Modulator.
 * @param record Record index.
 * @param frame Frame bytes.
 * @param n Frame length.
 * @param out Receives up to OPENNMSMODEM_CST_MAX points scaled to unit mean power; n = 0 when the record has no constellation.
 */
void opennmsmodem_fm_tx_symbols(const opennmsmodem_fm_modulator *m, int record, const uint8_t *frame, size_t n, opennmsmodem_cst *out);
#endif // OPENNMSMODEM_HAVE_GUI

/**
 * @brief One block of the FM tuning tone.
 * @param drive_db Drive level in dB.
 * @param out Receives 1024 samples (appended).
 */
void opennmsmodem_fm_tune_block(double drive_db, opennmsmodem_f64v *out);

#endif // LIBMODEMFM_FM_TX_H
