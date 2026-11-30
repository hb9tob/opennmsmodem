/**
 * @file ptt_windows.h
 * @brief Internal declarations of the Windows PTT port: the entries of its drivers.
 *
 * The drivers are written in separate files and listed in the table of port_ptt_windows.c. Nothing outside the port includes
 * this header.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 */

#ifndef PORT_PTT_WINDOWS_H
#define PORT_PTT_WINDOWS_H

#include <stdbool.h>

#include "opennmsmodem_port_ptt.h"

/**
 * @brief Opens the "rts" driver: keys the RTS line of a serial port and holds DTR low.
 *
 * The port is opened 8N1 without flow control. With ":inv" the keyed line is low and the released line is high.
 *
 * @param arg The text after the driver name in the --ptt value: "COMn[:inv]", COMn being the serial port (for example COM3
 * or \\.\COM12).
 * @param state Receives the driver state that the other entries of the driver take; unchanged on failure.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do.
 * @return True when the driver is open and the transmitter is released, false on failure.
 */
bool ptt_windows_rts_open(const char *arg, void **state, char *err);

/**
 * @brief Opens the "dtr" driver: keys the DTR line of a serial port and holds RTS low.
 *
 * The port is opened 8N1 without flow control. With ":inv" the keyed line is low and the released line is high.
 *
 * @param arg The text after the driver name in the --ptt value: "COMn[:inv]", COMn being the serial port (for example COM3
 * or \\.\COM12).
 * @param state Receives the driver state that the other entries of the driver take; unchanged on failure.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do.
 * @return True when the driver is open and the transmitter is released, false on failure.
 */
bool ptt_windows_dtr_open(const char *arg, void **state, char *err);

/**
 * @brief Keys or releases the line of a serial driver (shared by "rts" and "dtr").
 *
 * @param state Driver state received from ptt_windows_rts_open() or ptt_windows_dtr_open().
 * @param keyed True to key the transmitter, false to release it.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
 * @return True on success, false on failure (the caller keeps the previous state and tries again).
 */
bool ptt_windows_serial_set(void *state, bool keyed, char *err);

/**
 * @brief Releases the line of a serial driver, closes the port and frees the state.
 *
 * @param state Driver state received from ptt_windows_rts_open() or ptt_windows_dtr_open(); it is invalid after the call.
 */
void ptt_windows_serial_close(void *state);

/**
 * @brief Opens the "cm108" driver: a GPIO pin of a CM108, CM109, CM119 or compatible USB sound chip, by USB id or device
 * path.
 *
 * The pin is high while the transmitter is keyed.
 *
 * @param arg The text after the driver name in the --ptt value: "VID:PID[:GPIO]" (USB ids in hexadecimal) or
 * "\\?\hid#...[:GPIO]" (device path of a HID interface); GPIO is 1 to 4 and defaults to 3.
 * @param state Receives the driver state that the other entries of the driver take; unchanged on failure.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do.
 * @return True when the driver is open and the transmitter is released, false on failure.
 */
bool ptt_windows_cm108_open(const char *arg, void **state, char *err);

/**
 * @brief Keys or releases the GPIO pin of a CM108 driver.
 *
 * @param state Driver state received from ptt_windows_cm108_open().
 * @param keyed True to key the transmitter, false to release it.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
 * @return True on success, false on failure (the caller keeps the previous state and tries again).
 */
bool ptt_windows_cm108_set(void *state, bool keyed, char *err);

/**
 * @brief Releases the pin, closes the device and frees the state.
 *
 * @param state Driver state received from ptt_windows_cm108_open(); it is invalid after the call.
 */
void ptt_windows_cm108_close(void *state);

/**
 * @brief Opens the "rigctld" driver: PTT through the TCP command port of Hamlib's rigctld.
 *
 * The connection is made with a short timeout so that the audio loop never stalls; when it fails it is tried again after
 * one second.
 *
 * @param arg The text after the driver name in the --ptt value: "HOST:PORT" or empty; HOST is a name or an address (an
 * IPv6 address goes in brackets) and the default is 127.0.0.1:4532.
 * @param state Receives the driver state that the other entries of the driver take; unchanged on failure.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do.
 * @return True when the driver is open and the transmitter is released, false on failure.
 */
bool ptt_windows_rigctld_open(const char *arg, void **state, char *err);

/**
 * @brief Keys or releases the transmitter with the rigctld "T" command.
 *
 * Sends "T 1" or "T 0" and waits for the answer "RPRT 0".
 *
 * @param state Driver state received from ptt_windows_rigctld_open().
 * @param keyed True to key the transmitter, false to release it.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
 * @return True on success, false on failure (the caller keeps the previous state and tries again).
 */
bool ptt_windows_rigctld_set(void *state, bool keyed, char *err);

/**
 * @brief Releases the transmitter, closes the connection and frees the state.
 *
 * @param state Driver state received from ptt_windows_rigctld_open(); it is invalid after the call.
 */
void ptt_windows_rigctld_close(void *state);

#endif
