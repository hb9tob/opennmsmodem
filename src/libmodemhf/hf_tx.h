/**
 * @file hf_tx.h
 * @brief VARA HF data transmitter: frame encoding and the FSK, PSK and OFDM modulators.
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

#ifndef LIBMODEMHF_HF_TX_H
#define LIBMODEMHF_HF_TX_H

#include "hf_dat.h"
#include "demap.h"
#include "hf_level.h"
#include "opennmsmodem_common.h"
#include "rnd.h"

/** @brief Gray code of the FSK tones. */
extern const uint32_t OPENNMSMODEM_FSK_GRAY[16];

/** @brief HF modulator of one bandwidth. */
typedef struct {
    opennmsmodem_bw bw;              ///< Bandwidth.
    const opennmsmodem_rtab *tables; ///< Record tables.
} opennmsmodem_hf_modulator;

/**
 * @brief Cached PSK pilot phasors: OPENNMSMODEM_PSK_CARRIERS rows of OPENNMSMODEM_PSK_SYMBOLS unit phasors.
 * @return Row-major phasors.
 */
const cpx *opennmsmodem_hf_psk_phasors(void);

/**
 * @brief Cached OFDM pilot phasors: OPENNMSMODEM_OFDM_BINS rows of OPENNMSMODEM_OFDM_SYMBOLS unit phasors.
 * @return Row-major phasors.
 */
const cpx *opennmsmodem_hf_ofdm_phasors(void);

/**
 * @brief Releases the pilot phasor tables.
 *
 * They are built again on the next use. Pointers returned earlier by the phasor getters become invalid, and no thread may be
 * using them while this runs.
 */
void opennmsmodem_hf_phasors_cache_free(void);

/**
 * @brief Builds every table of a bandwidth ahead of the first transmission.
 * @param bw Bandwidth.
 */
void opennmsmodem_hf_warm(opennmsmodem_bw bw);

/**
 * @brief Initialises a modulator.
 * @param m Modulator.
 * @param bw Bandwidth.
 */
void opennmsmodem_hf_modulator_init(opennmsmodem_hf_modulator *m, opennmsmodem_bw bw);

/**
 * @brief Encodes one frame: bits, whitening, turbo code and channel interleaver.
 * @param m Modulator.
 * @param record Record 1..17.
 * @param frame Frame bytes.
 * @param n Frame length.
 * @return Coded bits (opennmsmodem_hfl_n() of the record), released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_hf_encode(const opennmsmodem_hf_modulator *m, int record, const uint8_t *frame, size_t n);

#if OPENNMSMODEM_HAVE_GUI
/**
 * @brief Symbols a frame puts on the air, for the transmit constellation display of the GUI (built when USE_GUI is 1).
 *
 * The frame is encoded as opennmsmodem_hf_encode() does and its coded bits are mapped through the constellation of the record,
 * so the points are the symbols the data cells of the frame carry (before the differential product of the PSK and DPSK
 * records).
 *
 * @param m Modulator.
 * @param record Record 1..17.
 * @param frame Frame bytes.
 * @param n Frame length.
 * @param out Receives up to OPENNMSMODEM_CST_MAX points scaled to unit mean power; n = 0 for the FSK records, which have none.
 */
void opennmsmodem_hf_tx_symbols(const opennmsmodem_hf_modulator *m, int record, const uint8_t *frame, size_t n, opennmsmodem_cst *out);
#endif // OPENNMSMODEM_HAVE_GUI

/**
 * @brief Output gain of a record at a drive level.
 * @param m Modulator.
 * @param record Record.
 * @param drive_db Drive level in dB.
 * @return Amplitude gain.
 */
double opennmsmodem_hf_modulator_gain(const opennmsmodem_hf_modulator *m, int record, double drive_db);

/**
 * @brief Modulates one transmission of one or two frames with its lead-in, normalised by the record amplitude.
 * @param m Modulator.
 * @param record Record.
 * @param frames Frame byte arrays.
 * @param lens Frame lengths.
 * @param nframes Number of frames (1 or 2).
 * @param rnd Random draw callback for the lead-in.
 * @param ctx Context of the callback.
 * @param out Receives the audio samples (appended).
 */
void opennmsmodem_hf_transmission(const opennmsmodem_hf_modulator *m, int record, const uint8_t *const *frames, const size_t *lens, size_t nframes,
                                  opennmsmodem_rand_fn rnd, void *ctx, opennmsmodem_f64v *out);

/**
 * @brief PSK pulse taps (raised cosine or root raised cosine) rounded to single precision.
 * @param l PSK level.
 * @param n Receives the number of taps.
 * @return Taps, released with opennmsmodem_free().
 */
double *opennmsmodem_psk_pulse_taps(const opennmsmodem_hf_level *l, size_t *n);

/**
 * @brief Carrier start offset of a PSK carrier, in samples at 3 kHz.
 * @param c Carrier index.
 * @param nc Carrier count.
 * @return Start offset of the carrier, in 3 kHz samples.
 */
size_t opennmsmodem_psk_stagger(size_t c, size_t nc);

/**
 * @brief Tone bin of an FSK symbol.
 * @param l FSK level.
 * @param base Hop base of the symbol.
 * @param t Tone index.
 * @return Tone bin of the symbol.
 */
uint32_t opennmsmodem_fsk_bin(const opennmsmodem_hf_level *l, uint16_t base, uint32_t t);

#endif // LIBMODEMHF_HF_TX_H
