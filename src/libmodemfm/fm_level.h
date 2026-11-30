/**
 * @file fm_level.h
 * @brief VARA FM records (connect, data levels 1..13, short, start, broadcast) of the narrow and wide modes.
 *
 * Records are identified by their index: 0 connect, 1..13 data levels, 14 short, 15 start, 16 broadcast.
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

#ifndef LIBMODEMFM_FM_LEVEL_H
#define LIBMODEMFM_FM_LEVEL_H

#include "bandwidth.h"
#include "opennmsmodem_common.h"

#define OPENNMSMODEM_FM_RECORDS 17     ///< Number of FM records.
#define OPENNMSMODEM_FMR_CONNECT 0     ///< Record 0: connect request (record0 layout).
#define OPENNMSMODEM_FMR_SHORT 14      ///< Short frame record.
#define OPENNMSMODEM_FMR_START 15      ///< Start-of-turn record.
#define OPENNMSMODEM_FMR_BROADCAST 16  ///< Broadcast (unproto) record.
#define OPENNMSMODEM_FM_DATA_MAX 13    ///< Highest data level.
#define OPENNMSMODEM_FM_PILOT_PERIOD 9 ///< Pilot period of the QAM records.
#define OPENNMSMODEM_FM_MAX_SPF 201    ///< Largest symbols-per-frame of any record.

/** @brief Carrier layout and coding of one FM record. */
typedef struct {
    uint32_t nc;      ///< Carrier count.
    uint32_t first;   ///< First carrier bin.
    uint32_t step;    ///< Bin step between carriers.
    uint32_t bps;     ///< Bits per data cell.
    uint32_t spf;     ///< Symbols per frame (including the reference symbol).
    uint32_t markers; ///< Marker symbols per carrier.
    uint32_t k;       ///< Information bits per frame.
} opennmsmodem_fm_layout;

/** @brief Full parameters of one FM record. */
typedef struct {
    opennmsmodem_fmbw bw;          ///< Bandwidth.
    int record;                    ///< Record index.
    opennmsmodem_fm_layout layout; ///< Carrier layout.
    uint32_t rate;                 ///< Code rate index.
    float papr_db;                 ///< Peak-to-average power ratio.
    float amp_norm;                ///< Amplitude normalisation.
    float snr_thr_db;              ///< SNR threshold.
    uint32_t decode_allow;         ///< Decode allowance in 128-sample ticks.
    float wide_penalty_db;         ///< SNR penalty of the 116-carrier wide records.
} opennmsmodem_fm_level;

/**
 * @brief Layout of a record.
 * @param bw Bandwidth.
 * @param record Record index 0..16 (a value outside is taken as the nearest record).
 * @return Static layout of the record.
 */
const opennmsmodem_fm_layout *opennmsmodem_fm_layout_get(opennmsmodem_fmbw bw, int record);

/**
 * @brief Parameters of a record.
 * @param bw Bandwidth.
 * @param record Record index 0..16 (a value outside is taken as the nearest record).
 * @return Level parameters.
 */
opennmsmodem_fm_level opennmsmodem_fm_level_get(opennmsmodem_fmbw bw, int record);

/**
 * @brief Number of data levels of a bandwidth (11 narrow, 13 wide).
 * @param bw Bandwidth.
 * @return Level count.
 */
int opennmsmodem_fmbw_num_levels(opennmsmodem_fmbw bw);

/**
 * @brief Coded bits of a layout.
 * @param l Frame layout.
 * @return Number of coded bits carried by one frame of the layout.
 */
uint32_t opennmsmodem_fm_layout_n(const opennmsmodem_fm_layout *l);
/**
 * @brief Data level of a data record, 0 otherwise.
 * @param record FM record number.
 * @return The record itself for a data record (1 to OPENNMSMODEM_FM_DATA_MAX), 0 for any other record.
 */
static inline int opennmsmodem_fmr_data_level(int record) {
    return record >= 1 && record <= OPENNMSMODEM_FM_DATA_MAX ? record : 0;
}
/**
 * @brief Level of a record for adaptation: data level, 1 for short/start, 0 for connect/broadcast.
 * @param record FM record number.
 * @return Adaptation level of the record.
 */
static inline int opennmsmodem_fmr_level(int record) {
    if (record >= 1 && record <= OPENNMSMODEM_FM_DATA_MAX)
        return record;
    if (record == OPENNMSMODEM_FMR_SHORT || record == OPENNMSMODEM_FMR_START)
        return 1;
    return 0;
}
/**
 * @brief True when the record's phasors are keyed by the link hash.
 * @param record FM record number.
 * @return True for every record except the connect and broadcast records.
 */
static inline bool opennmsmodem_fmr_keyed(int record) {
    return record != OPENNMSMODEM_FMR_CONNECT && record != OPENNMSMODEM_FMR_BROADCAST;
}

/**
 * @brief Frame length in bytes.
 * @param l Record parameters.
 * @return Frame length in bytes (information bits divided by 8).
 */
static inline size_t opennmsmodem_fml_frame_bytes(const opennmsmodem_fm_level *l) {
    return l->layout.k / 8;
}
/**
 * @brief Coded bits per frame.
 * @param l Record parameters.
 * @return Number of coded bits per frame.
 */
static inline size_t opennmsmodem_fml_n(const opennmsmodem_fm_level *l) {
    return opennmsmodem_fm_layout_n(&l->layout);
}
/**
 * @brief Carrier count.
 * @param l Record parameters.
 * @return Number of OFDM carriers.
 */
static inline size_t opennmsmodem_fml_nc(const opennmsmodem_fm_level *l) {
    return l->layout.nc;
}
/**
 * @brief Symbols per frame.
 * @param l Record parameters.
 * @return OFDM symbols per frame, reference symbol included.
 */
static inline size_t opennmsmodem_fml_spf(const opennmsmodem_fm_level *l) {
    return l->layout.spf;
}
/**
 * @brief OFDM symbols per frame after the reference.
 * @param l Record parameters.
 * @return OFDM symbols per frame that follow the reference symbol.
 */
static inline size_t opennmsmodem_fml_nsym(const opennmsmodem_fm_level *l) {
    return l->layout.spf - 1;
}
/**
 * @brief True for a coherent QAM record.
 * @param l Record parameters.
 * @return True when the record carries more than 2 bits per cell (coherent QAM).
 */
static inline bool opennmsmodem_fml_is_qam(const opennmsmodem_fm_level *l) {
    return l->layout.bps > 2;
}
/**
 * @brief FFT bin of carrier c.
 * @param l Record parameters.
 * @param c Carrier index, 0 to opennmsmodem_fml_nc() - 1.
 * @return FFT bin of the carrier.
 */
static inline size_t opennmsmodem_fml_bin(const opennmsmodem_fm_level *l, size_t c) {
    return l->layout.first + l->layout.step * (uint32_t) c;
}
/**
 * @brief Frame duration in 128-sample ticks.
 * @param l Record parameters.
 * @return Frame duration in 128-sample ticks (9 ticks per OFDM symbol after the reference).
 */
static inline uint32_t opennmsmodem_fml_frame_ticks(const opennmsmodem_fm_level *l) {
    return (l->layout.spf - 1) * 9;
}
/**
 * @brief Net bit rate of the record.
 * @param l Record parameters.
 * @return Net bit rate in bit/s; records without a data level report the rate of level 1.
 */
double opennmsmodem_fml_net_bps(const opennmsmodem_fm_level *l);
/**
 * @brief Output gain of the record for a drive level.
 * @param l Record parameters.
 * @param drive_db Drive level in dB (<= 0).
 * @return Amplitude gain that brings the record's peak to the drive level.
 */
double opennmsmodem_fml_gain(const opennmsmodem_fm_level *l, double drive_db);

/**
 * @brief Output gain for a peak-to-average ratio and drive level.
 * @param papr_db Peak-to-average ratio in dB.
 * @param drive_db Drive level in dB (<= 0).
 * @return Amplitude gain.
 */
double opennmsmodem_fm_gain(double papr_db, double drive_db);

/**
 * @brief Tells whether a cell is a QAM pilot.
 * @param bin Carrier bin.
 * @param s Symbol number (2-based).
 * @return True for a pilot cell.
 */
static inline bool opennmsmodem_fm_qam_pilot(size_t bin, size_t s) {
    return s % OPENNMSMODEM_FM_PILOT_PERIOD == 2 + bin % 2;
}

#endif // LIBMODEMFM_FM_LEVEL_H
