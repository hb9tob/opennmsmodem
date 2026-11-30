/**
 * @file audio_windows.h
 * @brief Internal declarations of the Windows audio port.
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

#ifndef OPENNMSMODEM_AUDIO_WINDOWS_H
#define OPENNMSMODEM_AUDIO_WINDOWS_H

#include "audio_port_common.h"
#include "opennmsmodem_port_audio.h"

/** @brief The WASAPI driver, "wasapi" (audio_wasapi.c): shared-mode, event-driven capture and playback. */
extern const opennmsmodem_audio_driver opennmsmodem_windows_driver_wasapi;

#endif // OPENNMSMODEM_AUDIO_WINDOWS_H
