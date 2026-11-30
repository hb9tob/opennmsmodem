/// @file port_ptt_example.c
/// @brief Example PTT port: the whole contract of opennmsmodem_port_ptt.h on the C11 library alone, with one driver that
/// keys a transmitter through a simulated output register. It is the template to copy for a new architecture.
///
/// How to read this file. Read it from the top: the helpers first, then the three functions of the driver (open, set,
/// close), then the table, then the one function the contract asks for. Comments that start with "PORT:" mark the places
/// where a real port talks to its hardware; everything else is the same in every port.
///
/// What a PTT port does, in one paragraph. The program decides, once per audio block (10 ms), whether the transmitter must
/// be keyed. A small platform independent module (mainmodem/ptt.c) turns that into calls: set(true) when the transmitter
/// must start, set(false) when it must stop, and nothing in between. The port only has to know how to make a pin, a serial
/// line or a command do that. It never decides when.
///
/// The driver of this file is "register": the transmitter is one bit of an 8-bit output register, the way a
/// microcontroller keys it with a GPIO port. The register is a plain variable here, so the example runs anywhere and its
/// effect can be inspected by a test; on a microcontroller it is the address of the GPIO output register.
///
///   --ptt register:BIT[:inv]
///       BIT  the bit of the register that keys the transmitter, 0 to 7.
///       inv  the line is active low: the bit is 0 while the transmitter is keyed.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "opennmsmodem_port_ptt.h"

// PORT: the output register. On a microcontroller this is a pointer to the GPIO output register, for example
// `(volatile uint8_t *) 0x40020014`, and it is written with a single store. Here it is a variable that other code of the
// program (a test, a debugger) can read through opennmsmodem_port_ptt_example_register().
static volatile uint8_t output_register;

// The register value of the program is exposed so that a test can check what the driver wrote. A real port has no such
// function: the hardware is the observer.
uint8_t opennmsmodem_port_ptt_example_register(void);

uint8_t opennmsmodem_port_ptt_example_register(void) {
    return output_register;
}

// The state of one opened driver. open() fills it, set() and close() read it. It holds everything the driver needs, so the
// driver has no global state of its own (the register is the hardware, not the state of the driver).
typedef struct {
    uint8_t mask;  // The register bit of the line, as a mask (1 << BIT).
    bool inverted; // True when the line is active low.
} register_state;

// The program may open the driver once per --ptt option, which is once. A real port that needs memory allocates it here
// with opennmsmodem_calloc() (and frees it in close() with opennmsmodem_free()); a port for a target without a heap uses a
// static slot like this one. One slot is enough: the module opens one line at a time.
static register_state slot;
static bool slot_used;

// Writes the line. `level` is the level of the pin, not the state of the transmitter: the polarity is applied by the caller.
// PORT: this is the only function that touches the hardware. On a microcontroller it is one read-modify-write of the GPIO
// output register (or, better, a write to its set/reset registers, which cannot disturb the other pins). On an operating
// system it is the system call that drives the device. It must be short: it runs in the audio loop.
static void write_pin(const register_state *s, bool level) {
    if (level)
        output_register = (uint8_t) (output_register | s->mask);
    else
        output_register = (uint8_t) (output_register & (uint8_t) ~s->mask);
}

// The level of the pin for a state of the transmitter: the same as the state, or the opposite when the line is active low.
static bool level_of(const register_state *s, bool keyed) {
    return s->inverted ? !keyed : keyed;
}

// open(): parses the argument, claims the hardware and leaves the transmitter released.
//
// `arg` is the text after the first ':' of the --ptt value: "3" for "--ptt register:3", "3:inv" for "--ptt register:3:inv",
// and "" for "--ptt register". The driver defines the grammar. The rules every driver follows:
//   - an argument that is wrong is refused with a message that says what was wrong and what is allowed, because the user
//     sees the message and nothing else;
//   - nothing is left open or allocated when open() fails;
//   - when open() succeeds the transmitter is released, whatever state the hardware was in.
static bool register_open(const char *arg, void **state, char *err) {
    // Parse "BIT[:inv]". sscanf() with %n tells how much of the text was used, so trailing text is detected.
    unsigned bit = 0;
    int used = 0;
    if (sscanf(arg, "%u%n", &bit, &used) != 1 || bit > 7) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt register:%s: expected register:BIT[:inv] with BIT 0 to 7", arg);
        return false;
    }
    bool inverted = false;
    if (arg[used] == ':' && !strcmp(arg + used + 1, "inv"))
        inverted = true;
    else if (arg[used] != 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt register:%s: after the bit only \":inv\" is allowed", arg);
        return false;
    }
    if (slot_used) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt register: the line is already open");
        return false;
    }
    slot.mask = (uint8_t) (1u << bit);
    slot.inverted = inverted;
    slot_used = true;
    // PORT: claim the hardware here. Configure the pin as an output, enable the clock of the GPIO port, open the device:
    // whatever the platform needs before the first write. Do it before releasing the transmitter, so that the pin never
    // glitches to the keyed level while it is being configured.
    // Leave the transmitter released. The pin level of "released" depends on the polarity.
    write_pin(&slot, level_of(&slot, false));
    *state = &slot;
    return true;
}

// set(): keys or releases the transmitter. The module calls it only when the wanted state changes, so there is nothing to
// compare here. Returning false means the hardware refused; the module reports the message once and tries again at the next
// change. A write that cannot fail (a register) simply returns true.
static bool register_set(void *state, bool keyed, char *err) {
    (void) err;
    const register_state *s = state;
    write_pin(s, level_of(s, keyed));
    return true;
}

// close(): releases the line and frees what open() claimed. The module has already called set(false), but that call may have
// failed, so close() releases the line again on its own. After close() the state pointer is invalid.
static void register_close(void *state) {
    register_state *s = state;
    write_pin(s, level_of(s, false));
    // PORT: give the hardware back here: turn the pin into an input again, close the descriptor, release the clock. A pin
    // left as an output at the released level is acceptable on a dedicated board; an input is safer on a shared one.
    slot_used = false;
}

// The table of the drivers of the port. Each entry is {name, usage, line, open, set, close}:
//   name   the word before the ':' of --ptt; letters and digits only; not "vox" and not "mock", which the program owns.
//   usage  what the help shows for this driver, written as the user types it: [] is optional, UPPER CASE is a value.
//   summary  one line for --help that says what the driver does.
//   line   true: the driver drives a line (every port driver does; only VOX is false).
// A port that offers several ways to key a transmitter lists them all here, one entry each.
static const opennmsmodem_ptt_driver drivers[] = {
    {"register", "register:BIT[:inv]", "a bit of a memory-mapped output register (example port)", true, register_open, register_set, register_close},
};

// The only function the contract asks for: it hands the table to the program, which merges it with its own drivers (vox and
// mock) and uses it to validate and open the --ptt value. A port with no hardware driver returns NULL and a count of 0.
const opennmsmodem_ptt_driver *opennmsmodem_port_ptt_drivers(size_t *count) {
    *count = sizeof drivers / sizeof drivers[0];
    return drivers;
}
