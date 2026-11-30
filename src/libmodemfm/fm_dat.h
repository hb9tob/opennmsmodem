/**
 * @file fm_dat.h
 * @brief Per-record tables and whitening sequence of the FM modem, generated from the VB6 random generator the way VARA generates the
 *        contents of its .dat files.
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

#ifndef LIBMODEMFM_FM_DAT_H
#define LIBMODEMFM_FM_DAT_H

#include "dat.h"
#include "fm_level.h"
#include "opennmsmodem_common.h"

#define OPENNMSMODEM_FM_SEED 43.0 ///< Randomize seed of the FM sequences.

/**
 * @brief FM tables of a bandwidth.
 *
 * The generated tables, cached (built on first use, thread-safe).
 *
 * @param bw Bandwidth.
 * @return OPENNMSMODEM_FM_RECORDS tables indexed by record.
 */
const opennmsmodem_rtab *opennmsmodem_fm_tables(opennmsmodem_fmbw bw);

/**
 * @brief Cached FM whitening sequence.
 * @return OPENNMSMODEM_WHITENING_LEN bits.
 */
const uint8_t *opennmsmodem_fm_whitening(void);

/**
 * @brief Releases every table the FM modem built on demand: the record tables, the whitening sequence, the constellations and
 *        the pilot phasors.
 *
 * They are built again on the next use. Pointers returned earlier by the FM getters become invalid, and no thread may be using
 * them while this runs.
 */
void opennmsmodem_fm_cache_free(void);

#endif // LIBMODEMFM_FM_DAT_H
