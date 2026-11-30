/**
 * @file hf_level.h
 * @brief VARA HF speed levels ("records") of the 500, 2300 and 2750 Hz modes: waveform, coding and timing parameters.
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

#ifndef LIBMODEMHF_HF_LEVEL_H
#define LIBMODEMHF_HF_LEVEL_H

#include "bandwidth.h"
#include "opennmsmodem_common.h"

/** @brief Number of HF records per bandwidth table. */
#define OPENNMSMODEM_HF_RECORDS 17
/** @brief Pilot symbols of an FSK record. */
#define OPENNMSMODEM_FSK_PILOTS 24
/** @brief Pilot period of the QAM OFDM records. */
#define OPENNMSMODEM_HF_PILOT_PERIOD 8
/** @brief Samples per symbol of the PSK waveforms at 3 kHz. */
#define OPENNMSMODEM_PSK_SPS 32

/** @brief Waveform family of a record. */
typedef enum {
    OPENNMSMODEM_WF_FSK,  ///< Frequency-hopped M-FSK.
    OPENNMSMODEM_WF_PSK,  ///< Multi-carrier differential PSK with shaped pulses.
    OPENNMSMODEM_WF_OFDM, ///< Differential PSK or coherent QAM OFDM.
} opennmsmodem_waveform;

/** @brief Pulse shape of a PSK record. */
typedef enum {
    OPENNMSMODEM_PULSE_RC,  ///< Raised cosine.
    OPENNMSMODEM_PULSE_RRC, ///< Root raised cosine.
} opennmsmodem_pulse;

/** @brief Parameters of one HF record. */
typedef struct {
    opennmsmodem_waveform wf; ///< Waveform family.
    uint32_t spf;             ///< Symbols per frame (FSK: symbols including the reference).
    uint32_t sps_fsk;         ///< FSK samples per symbol at 3 kHz.
    uint32_t first;           ///< FSK first tone bin / OFDM first carrier bin.
    uint32_t last;            ///< FSK last tone bin.
    uint32_t step;            ///< FSK tone step.
    uint32_t markers;         ///< PSK/OFDM marker symbols per carrier.
    uint32_t nc_ofdm;         ///< OFDM carrier count.
    const uint32_t *carriers; ///< PSK carrier frequencies in Hz.
    uint32_t ncar;            ///< Number of PSK carriers.
    opennmsmodem_pulse pulse; ///< PSK pulse shape.
    float span;               ///< PSK pulse span in symbols (raised cosine: 0.5).
    uint32_t bps;             ///< Bits per data symbol.
    uint32_t rate;            ///< Code rate index (2..7).
    float snr_thr_db;         ///< SNR threshold of the level.
    float papr_db;            ///< Peak-to-average power ratio used for the drive back-off.
    bool skip_on_step_down;   ///< Skipped when stepping down.
    bool extra;               ///< Extra record (not an adaptive level).
    float snr_corr_db;        ///< SNR correction applied by the receiver.
    uint32_t k;               ///< Information bits per frame.
} opennmsmodem_hf_level;

/**
 * @brief Number of adaptive levels of a bandwidth (13, 16 or 17).
 * @param bw Bandwidth.
 * @return Level count.
 */
int opennmsmodem_bw_num_levels(opennmsmodem_bw bw);

/**
 * @brief Record table entry.
 * @param bw Bandwidth.
 * @param record Record number 1..17 (a value outside is taken as the nearest record).
 * @return Level parameters.
 */
const opennmsmodem_hf_level *opennmsmodem_hf_level_get(opennmsmodem_bw bw, int record);

/**
 * @brief Amplitude normalisation of a record's modulator output.
 * @param bw Bandwidth.
 * @param record Record number 1..17 (a value outside is taken as the nearest record).
 * @return Divisor applied to the modulated samples.
 */
double opennmsmodem_hf_amp_norm(opennmsmodem_bw bw, int record);

/**
 * @brief True for an FSK record.
 * @param l Record parameters.
 * @return True for an FSK record.
 */
static inline bool opennmsmodem_hfl_is_fsk(const opennmsmodem_hf_level *l) {
    return l->wf == OPENNMSMODEM_WF_FSK;
}

/**
 * @brief True for a coherent QAM OFDM record.
 * @param l Record parameters.
 * @return True for an OFDM record with at least 4 bits per cell.
 */
static inline bool opennmsmodem_hfl_is_qam(const opennmsmodem_hf_level *l) {
    return l->wf == OPENNMSMODEM_WF_OFDM && l->bps >= 4;
}

/**
 * @brief Samples per symbol at 3 kHz.
 * @param l Record parameters.
 * @return Samples per symbol at the 3 kHz modem rate.
 */
uint32_t opennmsmodem_hfl_sps(const opennmsmodem_hf_level *l);
/**
 * @brief Number of carriers.
 * @param l Record parameters.
 * @return Number of carriers.
 */
uint32_t opennmsmodem_hfl_nc(const opennmsmodem_hf_level *l);
/**
 * @brief Data symbols (cells) of a frame.
 * @param l Record parameters.
 * @return Number of data cells of a frame.
 */
uint32_t opennmsmodem_hfl_data_cells(const opennmsmodem_hf_level *l);
/**
 * @brief Puncturing period of the turbo code.
 * @param l Record parameters.
 * @return Puncturing period of the turbo code.
 */
uint32_t opennmsmodem_hfl_puncture_period(const opennmsmodem_hf_level *l);
/**
 * @brief Coded bits per frame.
 * @param l Record parameters.
 * @return Number of coded bits per frame.
 */
uint32_t opennmsmodem_hfl_n(const opennmsmodem_hf_level *l);
/**
 * @brief Frame length in bytes.
 * @param l Record parameters.
 * @return Frame length in bytes (information bits divided by 8).
 */
static inline uint32_t opennmsmodem_hfl_frame_bytes(const opennmsmodem_hf_level *l) {
    return l->k / 8;
}
/**
 * @brief Payload bytes of a frame (frame length minus control byte and CRC).
 * @param l Record parameters.
 * @return Frame length in bytes minus 3 (the control byte and the 16-bit CRC).
 */
static inline uint32_t opennmsmodem_hfl_payload(const opennmsmodem_hf_level *l) {
    return l->k / 8 - 3;
}
/**
 * @brief Data symbols of a frame.
 * @param l Record parameters.
 * @return Symbols per frame minus the reference symbol.
 */
static inline uint32_t opennmsmodem_hfl_data_symbols(const opennmsmodem_hf_level *l) {
    return l->spf - 1;
}
/**
 * @brief Symbol period in seconds.
 * @param l Record parameters.
 * @return Duration of one symbol in seconds.
 */
double opennmsmodem_hfl_symbol_period(const opennmsmodem_hf_level *l);
/**
 * @brief Lead-in symbols sent before the first frame.
 * @param l Record parameters.
 * @return Number of lead-in symbols sent before the first frame.
 */
uint32_t opennmsmodem_hfl_lead_in(const opennmsmodem_hf_level *l);
/**
 * @brief Symbols that flush the PSK pulse filter.
 * @param l Record parameters.
 * @return Number of symbols appended to flush the PSK pulse filter.
 */
uint32_t opennmsmodem_hfl_flush_symbols(const opennmsmodem_hf_level *l);
/**
 * @brief Air time of one frame with its lead-in, in seconds.
 * @param l Record parameters.
 * @return Air time of one frame with its lead-in, in seconds.
 */
double opennmsmodem_hfl_airtime(const opennmsmodem_hf_level *l);
/**
 * @brief Net bit rate of the record in bit/s.
 * @param l Record parameters.
 * @return Net bit rate in bit/s.
 */
double opennmsmodem_hfl_net_bps(const opennmsmodem_hf_level *l);

/**
 * @brief Highest record that is not QAM.
 * @param bw Bandwidth.
 * @return Record number.
 */
int opennmsmodem_hf_qam_limit(opennmsmodem_bw bw);

/**
 * @brief Highest record a session may start a turn with.
 * @param bw Bandwidth.
 * @return Record number.
 */
int opennmsmodem_hf_start_level_max(opennmsmodem_bw bw);

#endif // LIBMODEMHF_HF_LEVEL_H
