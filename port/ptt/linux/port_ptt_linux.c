/// @file port_ptt_linux.c
/// @brief Linux PTT port: the table of its drivers (serial RTS and DTR, CM108 GPIO, GPIO character device, rigctld).
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include "opennmsmodem_port_ptt.h"
#include "ptt_linux.h"

static const opennmsmodem_ptt_driver drivers[] = {
    {"rts", "rts:DEVICE[:inv]", "RTS line of a serial port keys, DTR held low (inv: active low)", true, ptt_linux_rts_open, ptt_linux_serial_set,
     ptt_linux_serial_close},
    {"dtr", "dtr:DEVICE[:inv]", "DTR line of a serial port keys, RTS held low (inv: active low)", true, ptt_linux_dtr_open, ptt_linux_serial_set,
     ptt_linux_serial_close},
    {"cm108", "cm108:DEVICE[:GPIO] or cm108:VID:PID[:GPIO]", "GPIO 1-4 (default 3) of a CM108/CM119 USB sound chip, by hidraw node or USB id", true,
     ptt_linux_cm108_open, ptt_linux_cm108_set, ptt_linux_cm108_close},
#ifdef PTT_LINUX_HAVE_GPIO
    {"gpio", "gpio:CHIP:LINE[:inv]", "line of a GPIO chip (character device, for example gpiochip0)", true, ptt_linux_gpio_open, ptt_linux_gpio_set,
     ptt_linux_gpio_close},
#endif
    {"rigctld", "rigctld[:HOST:PORT]", "Hamlib rigctld over TCP (default 127.0.0.1:4532)", true, ptt_linux_rigctld_open, ptt_linux_rigctld_set,
     ptt_linux_rigctld_close},
};

const opennmsmodem_ptt_driver *opennmsmodem_port_ptt_drivers(size_t *count) {
    *count = sizeof drivers / sizeof drivers[0];
    return drivers;
}
