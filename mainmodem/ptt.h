/**
 * @file ptt.h
 * @brief PTT drivers: the line that keys the transmitter, behind one interface.
 *
 * The audio loop tells the PTT module whether the transmitter must be keyed
 * (the station's keying, the lead and the tail included, and never while the
 * watchdog has released it). The module calls the selected driver only when
 * that state changes. A driver is a table of three functions (open, set,
 * close), described in port/ptt/opennmsmodem_port_ptt.h.
 *
 * Two drivers belong to the module: "vox", which drives no line (the radio keys
 * itself on the audio), and "mock", which drives no hardware but records every
 * keying, for tests. The drivers that key real hardware (serial lines, GPIO
 * pins, USB sound chips, rig control) come from the PTT port selected at build
 * time (port/ptt/<name>); a new kind of hardware is one more entry in the table
 * of the port and needs no change in this module or in the audio loop.
 *
 * The audio loop is real time: set() of a driver must not block for long.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 */

#ifndef MAINMODEM_PTT_H
#define MAINMODEM_PTT_H

#include <stdbool.h>
#include <stddef.h>

#include "opennmsmodem_port_ptt.h"

/** @brief A PTT line bound to a driver. */
typedef struct opennmsmodem_ptt opennmsmodem_ptt;

/**
 * @brief Checks a --ptt value without opening anything.
 * @param spec "NAME" or "NAME:ARGUMENT".
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes when the value is
 * not valid.
 * @return True when the driver exists.
 */
bool opennmsmodem_ptt_known(const char *spec, char *err);

/**
 * @brief Opens the PTT line of a --ptt value.
 * @param spec "NAME" or "NAME:ARGUMENT".
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes on failure.
 * @return The line, or NULL on failure.
 */
opennmsmodem_ptt *opennmsmodem_ptt_open(const char *spec, char *err);

/**
 * @brief Whether the driver of a --ptt value drives a line.
 * @param spec "NAME" or "NAME:ARGUMENT".
 * @return True for every driver but VOX.
 */
bool opennmsmodem_ptt_spec_line(const char *spec);

/**
 * @brief Keys or releases the transmitter; the driver is called only when the
 * state changes.
 * @param p PTT line.
 * @param keyed Wanted state.
 * @param err Receives a message of OPENNMSMODEM_PTT_ERR bytes when the driver
 * failed (it is not set otherwise).
 * @return False when the driver failed.
 */
bool opennmsmodem_ptt_set(opennmsmodem_ptt *p, bool keyed, char *err);

/**
 * @brief Releases the line and frees it.
 * @param p PTT line, may be NULL.
 */
void opennmsmodem_ptt_free(opennmsmodem_ptt *p);

/**
 * @brief Number of drivers available: the built-in ones and those of the PTT port.
 * @return Count of drivers.
 */
size_t opennmsmodem_ptt_driver_count(void);

/**
 * @brief A driver by position, for the help.
 * @param i Position, 0 to opennmsmodem_ptt_driver_count() - 1; the built-in drivers come first.
 * @return The driver, or NULL when i is out of range.
 */
const opennmsmodem_ptt_driver *opennmsmodem_ptt_driver_at(size_t i);

/**
 * @brief Text of the --ptt values for the help and for error messages.
 * @return The driver usages separated by " or ", for example "vox or
 * mock[:FILE]".
 */
const char *opennmsmodem_ptt_usage(void);

#endif
