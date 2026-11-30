/// @file ptt_cm108_linux.c
/// @brief Linux PTT driver "cm108": a GPIO pin of a CM108, CM109 or CM119 USB sound chip keys the transmitter.
///
/// Many USB radio interfaces (DigiRig-like boards, SignaLink-style cables, the AIOC and others) use a C-Media chip whose
/// GPIO pins are driven with a HID output report. Grammar:
///   cm108:DEVICE[:GPIO]       DEVICE is the hidraw node, for example /dev/hidraw2
///   cm108:VID:PID[:GPIO]      VID and PID are the USB ids in hexadecimal, for example 0d8c:013c; the hidraw node is found in
///                             sysfs, so the setting survives a change of the node number between boots
/// GPIO is 1 to 4 (default 3). The pin is high while the transmitter is keyed.
///
/// The output report has five bytes: the report number (0), the output level of the GPIO pins, the direction of the pins
/// (1 is output) and the SPDIF byte, which is not used. The pins that are not named stay low inputs.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "opennmsmodem_common.h"
#include "ptt_linux.h"

#define CM108_DEFAULT_GPIO 3

typedef struct {
    int fd;
    unsigned gpio; // 1 to 4.
} cm108_state;

// Parses a field that must be 1 to 4 hexadecimal digits and returns the value, or -1.
static long hex_field(const char *f) {
    size_t n = strlen(f);
    if (n < 1 || n > 4)
        return -1;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char) f[i]))
            return -1;
    return strtol(f, NULL, 16);
}

// Parses the GPIO field (1 to 4); an empty field is the default.
static bool gpio_field(const char *f, unsigned *gpio) {
    if (!f) {
        *gpio = CM108_DEFAULT_GPIO;
        return true;
    }
    if (strlen(f) != 1 || f[0] < '1' || f[0] > '4')
        return false;
    *gpio = (unsigned) (f[0] - '0');
    return true;
}

// Finds the hidraw node of the USB device vid:pid. The kernel describes every hidraw node in sysfs: the file "uevent" of its
// device holds the line "HID_ID=BBBB:VVVVVVVV:PPPPPPPP" (bus, vendor and product in hexadecimal).
// Returns 1 when one node matches, 0 when none does, -1 when several do (the user must name the node).
static int find_hidraw(unsigned vid, unsigned pid, char *path, size_t cap) {
    DIR *d = opendir("/sys/class/hidraw");
    if (!d)
        return 0;
    int found = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, "hidraw", 6))
            continue;
        char file[PATH_MAX];
        snprintf(file, sizeof file, "/sys/class/hidraw/%s/device/uevent", e->d_name);
        FILE *f = fopen(file, "re");
        if (!f)
            continue;
        char line[256];
        while (fgets(line, sizeof line, f)) {
            unsigned bus, v, p;
            if (sscanf(line, "HID_ID=%x:%x:%x", &bus, &v, &p) == 3 && v == vid && p == pid) {
                if (!found)
                    snprintf(path, cap, "/dev/%s", e->d_name);
                found++;
                break;
            }
        }
        fclose(f);
    }
    closedir(d);
    return found > 1 ? -1 : found;
}

// Writes the output report: pin `gpio` (1 to 4) is an output at the given level.
static bool put_pin(const cm108_state *s, bool high) {
    uint8_t bit = (uint8_t) (1u << (s->gpio - 1));
    const uint8_t report[5] = {0x00, 0x00, high ? bit : 0, bit, 0x00};
    ssize_t n;
    do
        n = write(s->fd, report, sizeof report);
    while (n < 0 && errno == EINTR);
    return n == (ssize_t) sizeof report;
}

bool ptt_linux_cm108_open(const char *arg, void **state, char *err) {
    char buf[256], dev[PATH_MAX];
    char *f[4] = {NULL, NULL, NULL, NULL};
    size_t nf = 0;
    if (strlen(arg) >= sizeof buf) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108: the argument is too long");
        return false;
    }
    memcpy(buf, arg, strlen(arg) + 1);
    // Split on ':' into at most four fields.
    for (char *c = buf; nf < 4;) {
        f[nf++] = c;
        char *colon = strchr(c, ':');
        if (!colon)
            break;
        *colon = 0;
        c = colon + 1;
    }
    unsigned gpio = CM108_DEFAULT_GPIO;
    bool ok;
    if (nf >= 1 && f[0][0] == '/') {
        // DEVICE[:GPIO]
        ok = nf <= 2 && gpio_field(f[1], &gpio);
        snprintf(dev, sizeof dev, "%s", f[0]);
    } else if (nf >= 2 && hex_field(f[0]) >= 0 && hex_field(f[1]) >= 0) {
        // VID:PID[:GPIO]
        ok = nf <= 3 && gpio_field(f[2], &gpio);
        if (ok) {
            int r = find_hidraw((unsigned) hex_field(f[0]), (unsigned) hex_field(f[1]), dev, sizeof dev);
            if (r == 0) {
                snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.80s: no HID device with the USB id %.10s:%.10s is connected", arg, f[0], f[1]);
                return false;
            }
            if (r < 0) {
                snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.80s: several HID devices have the USB id %.10s:%.10s, name the hidraw device instead", arg,
                         f[0], f[1]);
                return false;
            }
        }
    } else
        ok = false;
    if (!ok) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.80s: expected cm108:/dev/hidrawN[:GPIO] or cm108:VID:PID[:GPIO] with GPIO 1 to 4", arg);
        return false;
    }
    int fd = open(dev, O_WRONLY | O_NOCTTY | O_CLOEXEC);
    if (fd < 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.80s: %.60s%s", dev, strerror(errno),
                 errno == EACCES ? " (a udev rule must give this user access to the hidraw device)" : "");
        return false;
    }
    // A regular file or a directory is never a HID device: refusing them keeps a mistyped path from receiving the report.
    struct stat st;
    if (fstat(fd, &st) != 0 || S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.80s: not a HID device node", dev);
        close(fd);
        return false;
    }
    cm108_state *s = opennmsmodem_calloc(1, sizeof *s);
    s->fd = fd;
    s->gpio = gpio;
    if (!put_pin(s, false)) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.80s: cannot write the output report: %.80s", dev, strerror(errno));
        close(fd);
        opennmsmodem_free(s);
        return false;
    }
    *state = s;
    return true;
}

bool ptt_linux_cm108_set(void *state, bool keyed, char *err) {
    if (!put_pin(state, keyed)) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT cm108: cannot write the output report: %.80s", strerror(errno));
        return false;
    }
    return true;
}

void ptt_linux_cm108_close(void *state) {
    cm108_state *s = state;
    put_pin(s, false);
    close(s->fd);
    opennmsmodem_free(s);
}
