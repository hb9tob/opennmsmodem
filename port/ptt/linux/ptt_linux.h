/**
 * @file ptt_linux.h
 * @brief Internal declarations of the Linux PTT port: the entries of its drivers.
 *
 * The drivers are written in separate files and listed in the table of port_ptt_linux.c. Nothing outside the port includes
 * this header.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 */

#ifndef PORT_PTT_LINUX_H
#define PORT_PTT_LINUX_H

#include <stdbool.h>

#include "opennmsmodem_port_ptt.h"

/**
 * @brief Opens the "rts" driver: keys the RTS line of a serial port and holds DTR low.
 *
 * The port is opened 8N1 without flow control. With ":inv" the keyed line is low and the released line is high.
 *
 * @param arg The text after the driver name in the --ptt value: "DEVICE[:inv]", DEVICE being the path of the serial port
 * (for example /dev/ttyUSB0).
 * @param state Receives the driver state that the other entries of the driver take; unchanged on failure.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do.
 * @return True when the driver is open and the transmitter is released, false on failure.
 */
bool ptt_linux_rts_open(const char *arg, void **state, char *err);

/**
 * @brief Opens the "dtr" driver: keys the DTR line of a serial port and holds RTS low.
 *
 * The port is opened 8N1 without flow control. With ":inv" the keyed line is low and the released line is high.
 *
 * @param arg The text after the driver name in the --ptt value: "DEVICE[:inv]", DEVICE being the path of the serial port
 * (for example /dev/ttyUSB0).
 * @param state Receives the driver state that the other entries of the driver take; unchanged on failure.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do.
 * @return True when the driver is open and the transmitter is released, false on failure.
 */
bool ptt_linux_dtr_open(const char *arg, void **state, char *err);

/**
 * @brief Keys or releases the line of a serial driver (shared by "rts" and "dtr").
 *
 * @param state Driver state received from ptt_linux_rts_open() or ptt_linux_dtr_open().
 * @param keyed True to key the transmitter, false to release it.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
 * @return True on success, false on failure (the caller keeps the previous state and tries again).
 */
bool ptt_linux_serial_set(void *state, bool keyed, char *err);

/**
 * @brief Releases the line of a serial driver, closes the port and frees the state.
 *
 * @param state Driver state received from ptt_linux_rts_open() or ptt_linux_dtr_open(); it is invalid after the call.
 */
void ptt_linux_serial_close(void *state);

/**
 * @brief Opens the "cm108" driver: a GPIO pin of a CM108, CM109, CM119 or CM-compatible USB sound chip, by hidraw device
 * or USB id.
 *
 * The pin is high while the transmitter is keyed.
 *
 * @param arg The text after the driver name in the --ptt value: "DEVICE[:GPIO]" (hidraw node) or "VID:PID[:GPIO]" (USB ids
 * in hexadecimal); GPIO is 1 to 4 and defaults to 3.
 * @param state Receives the driver state that the other entries of the driver take; unchanged on failure.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do.
 * @return True when the driver is open and the transmitter is released, false on failure.
 */
bool ptt_linux_cm108_open(const char *arg, void **state, char *err);

/**
 * @brief Keys or releases the GPIO pin of a CM108 driver.
 *
 * @param state Driver state received from ptt_linux_cm108_open().
 * @param keyed True to key the transmitter, false to release it.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
 * @return True on success, false on failure (the caller keeps the previous state and tries again).
 */
bool ptt_linux_cm108_set(void *state, bool keyed, char *err);

/**
 * @brief Releases the pin, closes the device and frees the state.
 *
 * @param state Driver state received from ptt_linux_cm108_open(); it is invalid after the call.
 */
void ptt_linux_cm108_close(void *state);

#if defined(__has_include)
#if __has_include(<linux/gpio.h>)
/** @brief Defined as 1 when the kernel headers describe the GPIO character device (<linux/gpio.h>); the "gpio" driver is built only then. */
#define PTT_LINUX_HAVE_GPIO 1
#endif
#endif

#ifdef PTT_LINUX_HAVE_GPIO
/**
 * @brief Opens the "gpio" driver: a line of a GPIO chip, through the GPIO character device.
 *
 * The line is requested as an output for the life of the driver. With ":inv" the keyed line is low.
 *
 * @param arg The text after the driver name in the --ptt value: "CHIP:LINE[:inv]": CHIP is "gpiochip0", "/dev/gpiochip0"
 * or the chip number, LINE is the offset of the line inside the chip.
 * @param state Receives the driver state that the other entries of the driver take; unchanged on failure.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure: what failed and, when it helps, what to do.
 * @return True when the driver is open and the transmitter is released, false on failure.
 */
bool ptt_linux_gpio_open(const char *arg, void **state, char *err);

/**
 * @brief Keys or releases the line of a GPIO driver.
 *
 * @param state Driver state received from ptt_linux_gpio_open().
 * @param keyed True to key the transmitter, false to release it.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
 * @return True on success, false on failure (the caller keeps the previous state and tries again).
 */
bool ptt_linux_gpio_set(void *state, bool keyed, char *err);

/**
 * @brief Releases the line, gives it back to the kernel and frees the state.
 *
 * @param state Driver state received from ptt_linux_gpio_open(); it is invalid after the call.
 */
void ptt_linux_gpio_close(void *state);
#endif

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
bool ptt_linux_rigctld_open(const char *arg, void **state, char *err);

/**
 * @brief Keys or releases the transmitter with the rigctld "T" command.
 *
 * Sends "T 1" or "T 0" and waits for the answer "RPRT 0".
 *
 * @param state Driver state received from ptt_linux_rigctld_open().
 * @param keyed True to key the transmitter, false to release it.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
 * @return True on success, false on failure (the caller keeps the previous state and tries again).
 */
bool ptt_linux_rigctld_set(void *state, bool keyed, char *err);

/**
 * @brief Releases the transmitter, closes the connection and frees the state.
 *
 * @param state Driver state received from ptt_linux_rigctld_open(); it is invalid after the call.
 */
void ptt_linux_rigctld_close(void *state);

#endif
