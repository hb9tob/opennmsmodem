/**
 * @file audio_linux.h
 * @brief Internal header of the Linux audio port: what its source files share.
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

#ifndef OPENNMSMODEM_AUDIO_LINUX_H
#define OPENNMSMODEM_AUDIO_LINUX_H

#include "audio_port_common.h"
#include "opennmsmodem_port_audio.h"

/** @brief The ALSA driver, "alsa" (audio_alsa.c, built with OPENNMSMODEM_ALSA). */
extern const opennmsmodem_audio_driver opennmsmodem_linux_driver_alsa;

/** @brief The PulseAudio / PipeWire driver, "pulse" (audio_pulse.c, built when libpulse is found). */
extern const opennmsmodem_audio_driver opennmsmodem_linux_driver_pulse;

#endif // OPENNMSMODEM_AUDIO_LINUX_H
