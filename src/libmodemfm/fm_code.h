/**
 * @file fm_code.h
 * @brief VARA FM frame coding: record tables, whitening, keyed pilot phasors and the frame codec.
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

#ifndef LIBMODEMFM_FM_CODE_H
#define LIBMODEMFM_FM_CODE_H

#include "fm_dat.h"
#include "fm_level.h"
#include "opennmsmodem_common.h"

#define OPENNMSMODEM_FM_PHASOR_ROWS 201 ///< Symbols of the FM phasor table.
#define OPENNMSMODEM_FM_BINS 128        ///< Bins of the FM phasor table.

/** @brief Keyed pilot phasors: OPENNMSMODEM_FM_BINS rows of OPENNMSMODEM_FM_PHASOR_ROWS unit phasors. */
typedef struct {
    bool keyed;   ///< True when built from a link key.
    uint32_t key; ///< Link key.
    cpx *p;       ///< Row-major phasors (bin-major).
    int refs;     ///< Reference count (guarded by the cache lock).
} opennmsmodem_fm_phasors;

/**
 * @brief Phase indices of a key (none = the unkeyed sequence of record 0 and 16).
 * @param keyed True to seed from key.
 * @param key Link key.
 * @return OPENNMSMODEM_FM_BINS x OPENNMSMODEM_FM_PHASOR_ROWS indices 0..32, released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_fm_phase_indices(bool keyed, uint32_t key);

/**
 * @brief Phasors of a key from a cache of the 8 most recent keys; the caller owns one reference.
 * @param keyed True to seed from key.
 * @param key Link key.
 * @return Phasors, released with opennmsmodem_fm_phasors_release().
 */
const opennmsmodem_fm_phasors *opennmsmodem_fm_phasors_get(bool keyed, uint32_t key);

/**
 * @brief Phasors used by a record (keyed for keyed records, unkeyed otherwise); the caller owns one reference.
 * @param record Record index.
 * @param key Link key.
 * @return Phasors, released with opennmsmodem_fm_phasors_release().
 */
const opennmsmodem_fm_phasors *opennmsmodem_fm_record_phasors(int record, uint32_t key);

/**
 * @brief Drops a reference obtained from opennmsmodem_fm_phasors_get() or opennmsmodem_fm_record_phasors().
 * @param p Phasors (NULL is ignored).
 */
void opennmsmodem_fm_phasors_release(const opennmsmodem_fm_phasors *p);

/**
 * @brief Drops the reference the cache holds on every phasor table.
 *
 * A table that a caller still holds is freed by the last opennmsmodem_fm_phasors_release(). The tables are built again on the next
 * opennmsmodem_fm_phasors_get().
 */
void opennmsmodem_fm_phasors_cache_free(void);

/**
 * @brief Builds the FM tables of one bandwidth ahead of the first transmission.
 *
 * A station uses a single bandwidth; the tables of the other one are built on first use, if it is ever needed.
 *
 * @param bw Bandwidth.
 */
void opennmsmodem_fm_warm_bw(opennmsmodem_fmbw bw);

/**
 * @brief Encodes one FM frame: bits, whitening, turbo code and channel interleaver.
 * @param bw Bandwidth.
 * @param record Record index.
 * @param frame Frame bytes.
 * @param n Frame length.
 * @return Coded bits, released with opennmsmodem_free().
 */
uint8_t *opennmsmodem_fm_encode(opennmsmodem_fmbw bw, int record, const uint8_t *frame, size_t n);

#endif // LIBMODEMFM_FM_CODE_H
