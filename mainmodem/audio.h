/**
 * @file audio.h
 * @brief Audio of the program: driver selection, the null driver and the link to the audio port.
 *
 * The main loop reads one block of OPENNMSMODEM_AUDIO_BLOCK samples from a source, runs the TNC and hands the rendered block to
 * a sink together with the keying state. The source paces the loop: a sound card delivers blocks at its sample clock,
 * the null source sleeps to the monotonic clock of the port.
 *
 * Everything that touches the platform lives in the audio port (port/audio/<name>/, contract in
 * port/audio/opennmsmodem_port_audio.h). This file is the platform independent side of it: it asks the port for its drivers,
 * selects one by name for --audio, lists devices through it and adds the "null" driver, a silent source paced by the
 * clock and a sink that discards everything (testing the host side). The port of Linux offers "alsa" and "pulse"
 * (PulseAudio, also PipeWire through pipewire-pulse); the example port offers "loop".
 *
 * A radio interface (iface.h) may provide sources and sinks of its own, for example an I/Q transceiver whose sink
 * modulates the audio and whose source demodulates a receiver. Such a sink keyed by its own sample stream fills the
 * optional operations opennmsmodem_sink_ops::set_drive and opennmsmodem_sink_ops::timing.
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

#ifndef MAINMODEM_AUDIO_H
#define MAINMODEM_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "opennmsmodem_port_audio.h"

/**
 * @brief Opens a silent source paced by the monotonic clock of the port.
 * @return New source delivering silence, one block per block duration.
 */
opennmsmodem_source *opennmsmodem_null_source_new(void);

/**
 * @brief Opens a sink that discards everything.
 * @return New sink that accepts and drops every block.
 */
opennmsmodem_sink *opennmsmodem_null_sink_new(void);

/**
 * @brief Whether an audio driver of this name is built in.
 * @param backend Driver name ("null" or a driver of the port).
 * @return True when --audio can select it.
 */
bool opennmsmodem_audio_have(const char *backend);

/**
 * @brief The driver --audio uses when none is given.
 * @return The first driver of the port, or "null" when the port has none.
 */
const char *opennmsmodem_audio_default(void);

/**
 * @brief Writes the built-in driver names as a list for a message ("alsa, pulse or null").
 * @param out Receives the text.
 * @param size Size of @p out.
 */
void opennmsmodem_audio_names(char *out, size_t size);

/**
 * @brief Prints the capture and playback devices of a driver to stdout, one name per line.
 * @param backend Driver name.
 * @return False when the driver is unknown or cannot list its devices (a message is written to stderr).
 */
bool opennmsmodem_audio_list(const char *backend);

/**
 * @brief Opens the receive source and the transmit sink of a driver.
 *
 * @param backend Driver name: "null" or a driver of the port.
 * @param capture Capture device.
 * @param playback Playback device, or ignored when @p sink is NULL.
 * @param radio Whether transmitting into a real radio is allowed.
 * @param tx_buffer_ms Playback queue kept ahead of the device.
 * @param src Receives the source.
 * @param sink Receives the sink, or NULL for a receive-only open.
 * @param err Receives a message (OPENNMSMODEM_AUDIO_ERR bytes) on failure.
 * @return False on error; nothing is left open then.
 */
bool opennmsmodem_audio_open(const char *backend, const char *capture, const char *playback, bool radio, unsigned tx_buffer_ms, opennmsmodem_source **src,
                             opennmsmodem_sink **sink, char *err);

#endif // MAINMODEM_AUDIO_H
