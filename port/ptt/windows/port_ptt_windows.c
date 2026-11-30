/// @file port_ptt_windows.c
/// @brief Windows PTT port: the table of its drivers (serial RTS and DTR, CM108 GPIO, rigctld).
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include "opennmsmodem_port_ptt.h"
#include "ptt_windows.h"

static const opennmsmodem_ptt_driver drivers[] = {
    {"rts", "rts:COMn[:inv]", "RTS line of a serial port keys, DTR held low (inv: active low)", true, ptt_windows_rts_open, ptt_windows_serial_set,
     ptt_windows_serial_close},
    {"dtr", "dtr:COMn[:inv]", "DTR line of a serial port keys, RTS held low (inv: active low)", true, ptt_windows_dtr_open, ptt_windows_serial_set,
     ptt_windows_serial_close},
    {"cm108", "cm108:VID:PID[:GPIO]", "GPIO 1-4 (default 3) of a CM108/CM119 USB sound chip, by USB id", true, ptt_windows_cm108_open, ptt_windows_cm108_set,
     ptt_windows_cm108_close},
    {"rigctld", "rigctld[:HOST:PORT]", "Hamlib rigctld over TCP (default 127.0.0.1:4532)", true, ptt_windows_rigctld_open, ptt_windows_rigctld_set,
     ptt_windows_rigctld_close},
};

const opennmsmodem_ptt_driver *opennmsmodem_port_ptt_drivers(size_t *count) {
    *count = sizeof drivers / sizeof drivers[0];
    return drivers;
}
