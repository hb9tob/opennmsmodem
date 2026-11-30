/**
 * @file audio_port_common.h
 * @brief Declarations shared by the audio ports that use the common sources in port/audio/common.
 *
 * A port that compiles port/audio/common/recorder_wav.c provides opennmsmodem_audio_port_log() and the system port that
 * opens its files (port/system).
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

#ifndef OPENNMSMODEM_AUDIO_PORT_COMMON_H
#define OPENNMSMODEM_AUDIO_PORT_COMMON_H

#include <stdio.h>

#include "opennmsmodem_port_audio.h"

/**
 * @brief Marks a function as taking a printf-style format string at argument @p a, with its arguments from argument @p b.
 *
 * MinGW needs its own format kind, because its default printf format is the one of the old Microsoft runtime, which does
 * not know %zu or %lld. A compiler without format attributes gets an empty macro.
 *
 * @param a Position (1-based) of the format string among the arguments of the function.
 * @param b Position (1-based) of the first argument that the format consumes.
 */
#if defined(__MINGW32__) && defined(__MINGW_PRINTF_FORMAT)
#define OPENNMSMODEM_AUDIO_PRINTF(a, b) __attribute__((format(__MINGW_PRINTF_FORMAT, a, b)))
#elif defined(__GNUC__) || defined(__clang__)
#define OPENNMSMODEM_AUDIO_PRINTF(a, b) __attribute__((format(printf, a, b)))
#else
#define OPENNMSMODEM_AUDIO_PRINTF(a, b)
#endif

/**
 * @brief Writes a formatted message through the log service the program gave to opennmsmodem_port_audio_init().
 *
 * Does nothing before the port is initialised. Thread-safe.
 *
 * @param level Severity.
 * @param fmt printf format.
 */
void opennmsmodem_audio_port_log(opennmsmodem_audio_log_level level, const char *fmt, ...) OPENNMSMODEM_AUDIO_PRINTF(2, 3);

#endif // OPENNMSMODEM_AUDIO_PORT_COMMON_H
