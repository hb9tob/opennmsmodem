/**
 * @file opennmsmodem_port_ptt.h
 * @brief PTT porting layer: the contract between the modem program and the hardware that keys a transmitter.
 *
 * A radio is keyed by some piece of hardware: the RTS or DTR line of a serial port, a GPIO of a USB sound card, a pin of
 * the computer, or a command sent to a rig control program. Which of them exist, and how they are reached, depends on the
 * platform. This header is the whole contract between the platform independent PTT module (mainmodem/ptt.c) and the
 * platform. It names no operating system, no device API and no library: only C11 and the standard library headers
 * <stdbool.h> and <stddef.h> are used.
 *
 * @par Concepts
 * - **Driver.** A driver (opennmsmodem_ptt_driver) is a named way to key a transmitter ("rts", "cm108", "gpio",
 *   "rigctld", ...). It is a table of three functions: open, set and close. The user chooses one with `--ptt NAME[:ARGUMENT]`;
 *   the text after the first ':' is handed to open() unchanged, and the driver defines its own grammar.
 * - **State.** open() may create a state object (a descriptor, a handle, a socket) and returns it through a pointer; the
 *   module hands it back to set() and close(). A driver keeps no global state, so one driver can be opened twice.
 * - **Keyed.** The module tells a driver the wanted state of the transmitter: keyed (transmit) or released (receive). The
 *   module calls set() only when that state changes, so a driver never has to remember the last state to avoid repeating a
 *   command. The module already includes the lead, the tail and the watchdog of the station in that state.
 * - **Built-in drivers.** "vox" (the radio keys itself on the audio) and "mock" (records every keying in a file) are part of
 *   the platform independent module and are not offered by a port. A port driver must not use these names.
 *
 * @par What a port has to provide
 * A port is a directory `port/ptt/<name>/` with a CMakeLists.txt that defines the library target
 * `opennmsmodem_port_ptt` and implements one function:
 * - opennmsmodem_port_ptt_drivers()
 *
 * `port/ptt/linux` and `port/ptt/windows` are the complete implementations. `port/ptt/example` is a fully commented
 * skeleton to copy when starting a new port; it builds and runs as it is (a driver that keeps its state in memory and
 * drives no hardware). The platform independent part (the built-in drivers, the parsing of `--ptt`, the change detection)
 * is in mainmodem/ptt.c and is shared by every port.
 *
 * @par Threading
 * The program calls the open, set and close entries of one driver state from one thread (the audio loop). A port may start
 * threads of its own, but it does not need to.
 *
 * @par Real-time behaviour
 * set() runs in the audio loop, which delivers a block of audio every 10 ms. A call that blocks for long makes the audio
 * under-run. set() should therefore do a single short operation (one system call, one register write) and give up after a
 * bounded time: a driver that talks to something slow (a network peer, for example) has to use a timeout of its own. Memory
 * is allocated in open() only, with the allocator of the program (opennmsmodem_calloc() and opennmsmodem_free() of
 * opennmsmodem_common.h) or with static storage.
 *
 * @par Safety of the transmitter
 * A keyed transmitter that nobody releases keeps radiating. Every driver is asked to release the line in close(), and the
 * module calls set(false) before close(). A port should also choose hardware access that the operating system releases when
 * the process ends (closing a serial port normally drops its control lines); a driver whose line stays latched after the
 * process ended has to say so in its README, so that the user can add a release tool (see opennmsmodem_app_set_release()).
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 */

#ifndef OPENNMSMODEM_PORT_PTT_H
#define OPENNMSMODEM_PORT_PTT_H

#include <stdbool.h>
#include <stddef.h>

/** @brief Size of an error message written by a PTT driver, bytes (the terminating zero included). */
#define OPENNMSMODEM_PTT_ERR 256

/**
 * @brief A PTT driver: one way to key a transmitter.
 *
 * The structure and the strings it points to must stay valid for the whole life of the program (a `static const` table is
 * the usual way).
 */
typedef struct {
    /** @brief Driver name, the word before the optional ":ARGUMENT" of --ptt. Lower case letters and digits only. */
    const char *name;
    /** @brief The --ptt value as the help shows it, for example "rts:DEVICE[:inv]". It starts with the name. */
    const char *usage;
    /** @brief One line for --help that says what the driver does, for example "RTS line of a serial port". No final period. */
    const char *summary;
    /** @brief True when the driver drives a line; false when the radio keys itself (VOX). Every port driver is true. */
    bool line;
    /**
     * @brief Opens the driver and leaves the transmitter released.
     *
     * The transmitter must be released when open() returns, whatever the state of the hardware was before.
     *
     * @param arg The text after the first ':' of the --ptt value, "" when there is none.
     * @param state Receives the driver state (may be left NULL when the driver needs none).
     * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do
     * ("--ptt rts:/dev/ttyUSB0: permission denied (the user must be in the dialout group)").
     * @return True on success.
     */
    bool (*open)(const char *arg, void **state, char *err);
    /**
     * @brief Keys or releases the transmitter.
     * @param state Driver state from open().
     * @param keyed True to key, false to release.
     * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
     * @return True on success. On failure the module keeps the previous state, reports the message once and calls set() again
     * at every following audio block until it succeeds, so a driver whose failure is slow (a network peer that does not
     * answer) limits its own retries: it returns false at once while it waits to try again.
     */
    bool (*set)(void *state, bool keyed, char *err);
    /**
     * @brief Releases the line and frees the state. Called after set(false); close() releases the line again on its own,
     * because set(false) may have failed.
     * @param state Driver state from open().
     */
    void (*close)(void *state);
} opennmsmodem_ptt_driver;

/**
 * @brief The drivers of the port.
 * @param count Receives the number of entries of the table (0 when the port has no driver).
 * @return The table, valid for the whole life of the program, or NULL when the port has no driver.
 */
const opennmsmodem_ptt_driver *opennmsmodem_port_ptt_drivers(size_t *count);

#endif
