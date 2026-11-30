/**
 * @file frontend.h
 * @brief Two-stage decimating front end from 48 kHz audio to the 3 kHz complex baseband centred on 1500 Hz, shared by the
 *        HF receiver and the busy-channel detector (which the FM modem uses too).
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

#ifndef LIBMODEMCOMMON_FRONTEND_H
#define LIBMODEMCOMMON_FRONTEND_H

#include "opennmsmodem_common.h"

#define OPENNMSMODEM_FS3 3000.0 ///< Baseband rate of the front end.
#define OPENNMSMODEM_FE_DEC 16  ///< Decimation from 48 kHz to the baseband.

/** @brief Two-stage decimating front end: 48 kHz real audio to 3 kHz complex baseband centred on 1500 Hz. */
typedef struct opennmsmodem_frontend opennmsmodem_frontend;

/**
 * @brief Creates a front end.
 * @return New front end, released with opennmsmodem_frontend_free().
 */
opennmsmodem_frontend *opennmsmodem_frontend_new(void);
/**
 * @brief Releases one reference to a front end; the front end is destroyed with its last reference.
 * @param fe Front end to release.
 */
void opennmsmodem_frontend_free(opennmsmodem_frontend *fe);
/**
 * @brief Adds a reference, so that several receivers can decimate the same audio once.
 * @param fe Front end.
 * @return The same front end.
 */
opennmsmodem_frontend *opennmsmodem_frontend_retain(opennmsmodem_frontend *fe);
/**
 * @brief Tells whether no audio has been fed yet.
 * @param fe Front end.
 * @return True for a front end in its initial state.
 */
bool opennmsmodem_frontend_pristine(const opennmsmodem_frontend *fe);
/**
 * @brief Feeds audio and returns the baseband samples that became available.
 * @param fe Front end.
 * @param x Audio samples.
 * @param n Number of samples.
 * @param out Receives the baseband samples (the vector is cleared first).
 * @return Absolute index of the first returned sample.
 */
int64_t opennmsmodem_frontend_process(opennmsmodem_frontend *fe, const double *x, size_t n, opennmsmodem_cpxv *out);
/**
 * @brief Like opennmsmodem_frontend_process() for a front end that several holders share.
 *
 * All holders of the front end must be fed the same audio for a given block serial. The first call of a block decimates
 * and keeps the result; the later calls with the same serial return a copy of it.
 *
 * @param fe Front end.
 * @param serial Block serial, non-zero and different for each block; zero disables the sharing for this call.
 * @param x Audio samples.
 * @param n Number of samples.
 * @param out Receives the baseband samples (the vector is cleared first).
 * @return Absolute index of the first returned sample.
 */
int64_t opennmsmodem_frontend_process_shared(opennmsmodem_frontend *fe, uint64_t serial, const double *x, size_t n, opennmsmodem_cpxv *out);

#endif // LIBMODEMCOMMON_FRONTEND_H
