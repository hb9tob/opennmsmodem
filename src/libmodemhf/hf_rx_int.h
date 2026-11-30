/**
 * @file hf_rx_int.h
 * @brief Internal interfaces of the HF receiver: control detector, frame engines and the decode context.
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

#ifndef LIBMODEMHF_HF_RX_INT_H
#define LIBMODEMHF_HF_RX_INT_H

#include "hf_dat.h"
#include "hf_rx.h"
#include "turbo.h"

#define OPENNMSMODEM_HINT_FSK 0  ///< Detection hint: FSK bin offset in hd.
#define OPENNMSMODEM_HINT_PSK 1  ///< Detection hint: none.
#define OPENNMSMODEM_HINT_OFDM 2 ///< Detection hint: OFDM frequency hypothesis in hf.

/** @brief Frame decoder of one bandwidth. */
typedef struct {
    opennmsmodem_bw bw;              ///< Bandwidth.
    const opennmsmodem_rtab *tables; ///< Record tables.
    const uint8_t *white;            ///< Whitening sequence.
    opennmsmodem_turbo_kind kind;    ///< Turbo kernel.
    bool early;                      ///< Early stop on CRC.
} opennmsmodem_hf_framedec;

/**
 * @brief Decodes the LLRs of one HF frame.
 * @param d Decoder.
 * @param record Record.
 * @param llr LLRs.
 * @param n Number of LLRs.
 * @return Decoded frame.
 */
opennmsmodem_frame_out opennmsmodem_hf_framedec_decode(const opennmsmodem_hf_framedec *d, int record, const double *llr, size_t n);

/** @brief Frame detection of an engine. */
typedef struct {
    int record; ///< Record.
    int64_t t;  ///< Start.
    int hk;     ///< Hint kind.
    int64_t hd; ///< Integer hint.
    double hf;  ///< Floating hint.
} opennmsmodem_hfdet;

/** @brief Growable list of detections. */
typedef OPENNMSMODEM_VEC(opennmsmodem_hfdet) opennmsmodem_hfdets;

/** @brief OFDM spectra of one frequency hypothesis, shared by the OFDM engines. */
typedef struct opennmsmodem_ofdm_stft opennmsmodem_ofdm_stft;

/** @brief Step context of the engines. */
typedef struct {
    const opennmsmodem_track *buf;       ///< Baseband.
    bool linked;                         ///< A link is up.
    double search_hz;                    ///< Frequency search range.
    opennmsmodem_ofdm_stft *const *ofdm; ///< OFDM spectra of the three hypotheses.
} opennmsmodem_hfctx;

/** @brief Control frame detector. */
typedef struct opennmsmodem_hf_ctrldet opennmsmodem_hf_ctrldet;

/**
 * @brief Creates a control detector for a list of entries.
 * @param bw Bandwidth of the receiver.
 * @param e Control codes to detect, with their formats.
 * @param n Number of entries.
 * @return New detector, released with opennmsmodem_hf_ctrldet_free().
 */
opennmsmodem_hf_ctrldet *opennmsmodem_hf_ctrldet_new(opennmsmodem_bw bw, const opennmsmodem_ctrl_entry *e, size_t n);
/**
 * @brief Releases a control detector.
 * @param d Detector to release.
 */
void opennmsmodem_hf_ctrldet_free(opennmsmodem_hf_ctrldet *d);
/**
 * @brief Replaces the entries, keeping held detections of entries that remain.
 * @param d Detector.
 * @param e New control codes to detect.
 * @param n Number of entries.
 */
void opennmsmodem_hf_ctrldet_set_entries(opennmsmodem_hf_ctrldet *d, const opennmsmodem_ctrl_entry *e, size_t n);
/**
 * @brief Restarts the analysis at a baseband index.
 * @param d Detector.
 * @param start Baseband sample index from which the analysis restarts.
 */
void opennmsmodem_hf_ctrldet_start_at(opennmsmodem_hf_ctrldet *d, int64_t start);
/**
 * @brief Analyses new baseband samples and reports the control frames found.
 * @param d Detector.
 * @param buf Baseband.
 * @param linked A link is up (narrower offset search).
 * @param out Receives the detections (appended).
 */
void opennmsmodem_hf_ctrldet_step(opennmsmodem_hf_ctrldet *d, const opennmsmodem_track *buf, bool linked, opennmsmodem_ctrl_dets *out);

/** @brief Frame engine of one record. */
typedef struct opennmsmodem_hf_engine opennmsmodem_hf_engine;

/**
 * @brief Creates the engine of a record.
 * @param bw Bandwidth of the receiver.
 * @param record HF record decoded by the engine.
 * @param t Record tables of the bandwidth,.
 * @return New engine, released with opennmsmodem_hf_engine_free().
 */
opennmsmodem_hf_engine *opennmsmodem_hf_engine_new(opennmsmodem_bw bw, int record, const opennmsmodem_rtab *t);
/**
 * @brief Releases an engine.
 * @param e Engine to release.
 */
void opennmsmodem_hf_engine_free(opennmsmodem_hf_engine *e);
/**
 * @brief Waveform of an engine.
 * @param e Engine.
 * @return Waveform (FSK, PSK or OFDM) of the engine's record.
 */
opennmsmodem_waveform opennmsmodem_hf_engine_wf(const opennmsmodem_hf_engine *e);
/**
 * @brief Frame span in baseband samples.
 * @param e Engine.
 * @return Length of one frame in baseband samples.
 */
int64_t opennmsmodem_hf_engine_span(const opennmsmodem_hf_engine *e);
/**
 * @brief Extra samples after the span (PSK filter tail and stagger).
 * @param e Engine.
 * @return Baseband samples needed after the frame span before the frame can be decoded.
 */
int64_t opennmsmodem_hf_engine_tail(const opennmsmodem_hf_engine *e);
/**
 * @brief Restarts detection at a baseband index.
 * @param e Engine.
 * @param start Baseband sample index from which detection restarts.
 */
void opennmsmodem_hf_engine_start_at(opennmsmodem_hf_engine *e, int64_t start);
/**
 * @brief Runs detection on new samples.
 * @param e Engine.
 * @param ctx Baseband, link state and shared OFDM spectra.
 * @param out Receives the frame starts detected (appended).
 */
void opennmsmodem_hf_engine_step(opennmsmodem_hf_engine *e, const opennmsmodem_hfctx *ctx, opennmsmodem_hfdets *out);
/**
 * @brief Decodes a frame at a detected start.
 * @param e Engine.
 * @param buf Baseband.
 * @param dec Frame decoder.
 * @param t Detected start.
 * @param index Frame index in the transmission.
 * @param hk Hint kind.
 * @param hd Integer hint.
 * @param hf Floating hint.
 * @param out Receives the frame.
 * @return False when the samples needed are not available.
 */
bool opennmsmodem_hf_engine_decode(opennmsmodem_hf_engine *e, const opennmsmodem_track *buf, const opennmsmodem_hf_framedec *dec, int64_t t, size_t index,
                                   int hk, int64_t hd, double hf, opennmsmodem_rxframe *out);
/**
 * @brief OFDM spectra rows hypothesis i needs, false when none.
 * @param e Engine.
 * @param i Frequency hypothesis index (0 to 2).
 * @param buf Baseband track.
 * @param lo Receives the first row needed.
 * @param hi Receives the last row needed.
 * @return True when rows are needed, false for a non-OFDM engine or when no rows are needed.
 */
bool opennmsmodem_hf_engine_rows_needed(const opennmsmodem_hf_engine *e, size_t i, const opennmsmodem_track *buf, int64_t *lo, int64_t *hi);
/**
 * @brief First OFDM spectra row hypothesis i still needs.
 * @param e Engine.
 * @param i Frequency hypothesis index (0 to 2).
 * @return First row of the OFDM spectra the engine still needs; earlier rows may be dropped.
 */
int64_t opennmsmodem_hf_engine_rows_kept(const opennmsmodem_hf_engine *e, size_t i);

/**
 * @brief Creates the OFDM spectra of hypothesis i.
 * @param i Frequency hypothesis index (0 to 2).
 * @return New empty spectra, released with opennmsmodem_ofdm_stft_free().
 */
opennmsmodem_ofdm_stft *opennmsmodem_ofdm_stft_new(size_t i);
/**
 * @brief Releases OFDM spectra.
 * @param s Spectra to release (NULL is accepted).
 */
void opennmsmodem_ofdm_stft_free(opennmsmodem_ofdm_stft *s);
/**
 * @brief Computes the rows [lo, hi].
 * @param s Spectra.
 * @param buf Baseband track the rows are computed from.
 * @param lo First row to compute.
 * @param hi Last row to compute.
 */
void opennmsmodem_ofdm_stft_update(opennmsmodem_ofdm_stft *s, const opennmsmodem_track *buf, int64_t lo, int64_t hi);
/**
 * @brief Drops the rows before j (has_j false drops everything).
 * @param s Spectra.
 * @param has_j False to drop every row.
 * @param j First row kept when has_j is true.
 */
void opennmsmodem_ofdm_stft_keep_from(opennmsmodem_ofdm_stft *s, bool has_j, int64_t j);

/**
 * @brief Rotation that shifts baseband sample n down by f_hz: exp(-i 2 pi f_hz n / 3000).
 * @param n Baseband sample index at 3 kHz.
 * @param f_hz Frequency shift in Hz.
 * @return Unit phasor of the rotation.
 */
static inline cpx opennmsmodem_hf_rot(int64_t n, double f_hz) {
    return opennmsmodem_polar(1.0, -2.0 * M_PI * f_hz * (double) n / OPENNMSMODEM_FS3);
}

/** @brief Samples between two exact evaluations of the rotation in opennmsmodem_hf_rot_mul(). */
#define OPENNMSMODEM_HF_ROT_RESYNC 32

/**
 * @brief Multiplies samples by the rotation of opennmsmodem_hf_rot(): dst[i] = opennmsmodem_hf_rot(n0 + i, f_hz) * src[i].
 *
 * The rotation is evaluated exactly once every OPENNMSMODEM_HF_ROT_RESYNC samples and advanced with one complex product
 * in between, so the phase error stays near 1e-15 rad while sine and cosine are computed 32 times less often.
 *
 * @param dst Output samples (may be the same array as src).
 * @param src Input samples.
 * @param cnt Number of samples.
 * @param n0 Baseband sample index of src[0].
 * @param f_hz Frequency shift in Hz.
 */
static inline void opennmsmodem_hf_rot_mul(cpx *dst, const cpx *src, size_t cnt, int64_t n0, double f_hz) {
    const cpx step = opennmsmodem_hf_rot(1, f_hz);
    for (size_t b = 0; b < cnt; b += OPENNMSMODEM_HF_ROT_RESYNC) {
        size_t e = OPENNMSMODEM_MIN(b + OPENNMSMODEM_HF_ROT_RESYNC, cnt);
        cpx p = opennmsmodem_hf_rot(n0 + (int64_t) b, f_hz);
        for (size_t i = b; i < e; i++) {
            dst[i] = p * src[i];
            p *= step;
        }
    }
}

/**
 * @brief SNR normalised to the reference PAPR.
 * @param raw Raw SNR estimate in dB.
 * @param l Record parameters, whose PAPR is used.
 * @return raw + PAPR - OPENNMSMODEM_SNR_REF_DB, in dB.
 */
double opennmsmodem_hf_snr_normalise(double raw, const opennmsmodem_hf_level *l);
/**
 * @brief SNR from the phase error of marker products.
 * @param prods Marker products.
 * @param n Number of products.
 * @param l Record parameters.
 * @param k_db Waveform correction in dB (OPENNMSMODEM_FSK_K_DB, OPENNMSMODEM_PSK_K_DB or OPENNMSMODEM_OFDM_K_DB).
 * @return Raw SNR estimate in dB derived from the median phase error of the unit-normalised products, corrected by k_db and by the record's SNR correction.
 */
double opennmsmodem_hf_phase_error_snr(const cpx *prods, size_t n, const opennmsmodem_hf_level *l, double k_db);

#define OPENNMSMODEM_SNR_REF_DB 9.4  ///< Reference PAPR of the SNR normalisation.
#define OPENNMSMODEM_FSK_K_DB 17.2   ///< FSK SNR correction.
#define OPENNMSMODEM_PSK_K_DB 20.91  ///< PSK SNR correction.
#define OPENNMSMODEM_OFDM_K_DB 20.81 ///< OFDM SNR correction.

#endif // LIBMODEMHF_HF_RX_INT_H
