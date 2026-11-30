/**
 * @file tnc.h
 * @brief TNC: connects a station to the VARA host ports and the KISS port, translating commands and reports.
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

#ifndef MAINMODEM_TNC_H
#define MAINMODEM_TNC_H

#include "host.h"
#include "station.h"

#define OPENNMSMODEM_HOST_TUNE_LIMIT (60 * OPENNMSMODEM_SECOND) ///< Longest tuning tone started by the host.

/** @brief Opaque TNC. */
typedef struct opennmsmodem_tnc opennmsmodem_tnc;

/**
 * @brief Creates a TNC owning a station and a host server.
 * @param station Station (owned).
 * @param host Host server (owned).
 * @return New TNC, released with opennmsmodem_tnc_free().
 */
opennmsmodem_tnc *opennmsmodem_tnc_new(opennmsmodem_station *station, opennmsmodem_host *host);

/**
 * @brief Releases a TNC with its station, host and KISS servers.
 * @param t TNC (may be NULL).
 */
void opennmsmodem_tnc_free(opennmsmodem_tnc *t);

/**
 * @brief Attaches a KISS server (owned).
 * @param t TNC.
 * @param k Server.
 */
void opennmsmodem_tnc_set_kiss(opennmsmodem_tnc *t, opennmsmodem_kiss_server *k);

/**
 * @brief Prints commands, responses and traces to the console.
 * @param t TNC.
 * @param on True to echo.
 */
void opennmsmodem_tnc_set_echo(opennmsmodem_tnc *t, bool on);

/**
 * @brief Processes host input, one audio block and the reports it produced.
 * @param t TNC.
 * @param input Capture samples.
 * @param output Receives the playback samples.
 * @param n Block length.
 */
void opennmsmodem_tnc_process(opennmsmodem_tnc *t, const double *input, double *output, size_t n);

/**
 * @brief Handles pending host and KISS input without processing audio (also done by opennmsmodem_tnc_process).
 * @param t TNC.
 */
void opennmsmodem_tnc_service(opennmsmodem_tnc *t);

/**
 * @brief Whether the station keys the transmitter.
 * @param t TNC.
 * @return True while the station holds the PTT keyed.
 */
bool opennmsmodem_tnc_keyed(const opennmsmodem_tnc *t);

/**
 * @brief The station.
 * @param t TNC.
 * @return Station owned by the TNC (not to be released by the caller).
 */
opennmsmodem_station *opennmsmodem_tnc_station(opennmsmodem_tnc *t);

/**
 * @brief Reports whether the PTT controller is holding the transmitter off.
 * @param t TNC.
 * @param off True while forced off.
 */
void opennmsmodem_tnc_force_ptt_off(opennmsmodem_tnc *t, bool off);

#endif // MAINMODEM_TNC_H
