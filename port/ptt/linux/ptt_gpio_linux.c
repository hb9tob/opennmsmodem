/// @file ptt_gpio_linux.c
/// @brief Linux PTT driver "gpio": a line of a GPIO chip, through the GPIO character device, keys the transmitter.
///
/// Grammar: gpio:CHIP:LINE[:inv], where CHIP is "gpiochip0", "/dev/gpiochip0" or just the number 0, and LINE is the offset
/// of the line inside the chip (on a Raspberry Pi, the BCM number of the pin on the chip that the kernel calls gpiochip0, or
/// gpiochip4 on the Raspberry Pi 5). The line is high while the transmitter is keyed; with ":inv" it is low.
///
/// The line is requested as an output for the life of the driver. The kernel gives it back when the descriptor closes, also
/// when the program ends abnormally, and the pin then returns to its default state (an input): an external pull resistor
/// that holds the transmitter released is part of a safe installation.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include "ptt_linux.h"

#ifdef PTT_LINUX_HAVE_GPIO

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/gpio.h>
#include <linux/limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#include <unistd.h>

#include "opennmsmodem_common.h"

typedef struct {
    int fd; // The line handle returned by the kernel.
    bool inverted;
} gpio_state;

static bool put_line(int fd, bool high) {
    struct gpiohandle_data data;
    memset(&data, 0, sizeof data);
    data.values[0] = high ? 1 : 0;
    return ioctl(fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &data) == 0;
}

bool ptt_linux_gpio_open(const char *arg, void **state, char *err) {
    char buf[256], dev[PATH_MAX];
    if (strlen(arg) >= sizeof buf) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt gpio: the argument is too long");
        return false;
    }
    memcpy(buf, arg, strlen(arg) + 1);
    bool inverted = false;
    size_t n = strlen(buf);
    if (n >= 4 && !strcmp(buf + n - 4, ":inv")) {
        inverted = true;
        buf[n - 4] = 0;
    }
    // The last ':' separates the line from the chip.
    char *colon = strrchr(buf, ':');
    char *end = NULL;
    unsigned long line = 0;
    if (colon && colon[1])
        line = strtoul(colon + 1, &end, 10);
    if (!colon || colon == buf || !end || *end || line > 1023) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt gpio:%.80s: expected gpio:CHIP:LINE[:inv], for example gpio:gpiochip0:17", arg);
        return false;
    }
    *colon = 0;
    if (buf[0] == '/')
        snprintf(dev, sizeof dev, "%s", buf);
    else if (!strncmp(buf, "gpiochip", 8))
        snprintf(dev, sizeof dev, "/dev/%s", buf);
    else
        snprintf(dev, sizeof dev, "/dev/gpiochip%s", buf);
    int chip = open(dev, O_RDWR | O_CLOEXEC);
    if (chip < 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt gpio:%.100s: %.80s%s", dev, strerror(errno),
                 errno == EACCES ? " (the user must be in the gpio group of the device)" : "");
        return false;
    }
    struct gpiohandle_request req;
    memset(&req, 0, sizeof req);
    req.lineoffsets[0] = (uint32_t) line;
    req.flags = GPIOHANDLE_REQUEST_OUTPUT;
    // The line is requested at the released level, so it never glitches to the keyed level.
    req.default_values[0] = inverted ? 1 : 0;
    req.lines = 1;
    snprintf(req.consumer_label, sizeof req.consumer_label, "opennmsmodem-ptt");
    int rc = ioctl(chip, GPIO_GET_LINEHANDLE_IOCTL, &req);
    int e = errno;
    close(chip);
    if (rc != 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt gpio:%.100s line %lu: %.80s%s", dev, line, strerror(e),
                 e == EBUSY ? " (another program holds the line)" : "");
        return false;
    }
    gpio_state *s = opennmsmodem_calloc(1, sizeof *s);
    s->fd = req.fd;
    s->inverted = inverted;
    *state = s;
    return true;
}

bool ptt_linux_gpio_set(void *state, bool keyed, char *err) {
    const gpio_state *s = state;
    if (!put_line(s->fd, s->inverted ? !keyed : keyed)) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT gpio: cannot set the line: %.80s", strerror(errno));
        return false;
    }
    return true;
}

void ptt_linux_gpio_close(void *state) {
    gpio_state *s = state;
    put_line(s->fd, s->inverted);
    close(s->fd);
    opennmsmodem_free(s);
}

#endif
