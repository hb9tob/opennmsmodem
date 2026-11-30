/**
 * @file hf_dat.h
 * @brief Per-record tables, whitening sequence and pilot phase indices of the HF modem, generated from the VB6 random generator the way
 *        VARA generates the contents of its .dat files.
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

#ifndef LIBMODEMHF_HF_DAT_H
#define LIBMODEMHF_HF_DAT_H

#include "dat.h"
#include "hf_level.h"
#include "opennmsmodem_common.h"

#define OPENNMSMODEM_HF_SEED 292.0    ///< Randomize seed of the HF sequences.
#define OPENNMSMODEM_PSK_CARRIERS 13  ///< Rows of the PSK phase index table.
#define OPENNMSMODEM_PSK_SYMBOLS 471  ///< Columns of the PSK phase index table.
#define OPENNMSMODEM_OFDM_BINS 128    ///< Rows of the OFDM phase index table.
#define OPENNMSMODEM_OFDM_SYMBOLS 469 ///< Columns of the OFDM phase index table.

/**
 * @brief HF tables of a bandwidth.
 *
 * The generated tables, cached (built on first use, thread-safe).
 *
 * @param bw Bandwidth.
 * @return OPENNMSMODEM_HF_RECORDS tables indexed by record - 1.
 */
const opennmsmodem_rtab *opennmsmodem_hf_tables(opennmsmodem_bw bw);

/**
 * @brief Cached HF whitening sequence.
 * @return OPENNMSMODEM_WHITENING_LEN bits.
 */
const uint8_t *opennmsmodem_hf_whitening(void);

/**
 * @brief Builds the PSK phase index table (values 0..128 in steps of 2*pi/128).
 *
 * Drawn from the Randomize(OPENNMSMODEM_HF_SEED) stream. Symbols 0..410 of every carrier are filled first, then symbols 411..470.
 *
 * @return OPENNMSMODEM_PSK_CARRIERS x OPENNMSMODEM_PSK_SYMBOLS bytes, row-major, released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_psk_phasor_index(void);

/**
 * @brief Builds the OFDM phase index table (values 0..128 in steps of 2*pi/128).
 *
 * Drawn from the Randomize(OPENNMSMODEM_HF_SEED) stream (the first OPENNMSMODEM_OFDM_BINS x OPENNMSMODEM_OFDM_SYMBOLS values).
 * Symbols 0..408 of every bin are filled first, then symbols 409..468.
 *
 * @return OPENNMSMODEM_OFDM_BINS x OPENNMSMODEM_OFDM_SYMBOLS bytes, row-major, released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_ofdm_phasor_index(void);

/**
 * @brief Releases every table the HF modem built on demand: the record tables, the whitening sequence, the constellations and
 *        the pilot phasors.
 *
 * They are built again on the next use. Pointers returned earlier by the HF getters become invalid, and no thread may be using
 * them while this runs.
 */
void opennmsmodem_hf_cache_free(void);

#endif // LIBMODEMHF_HF_DAT_H
