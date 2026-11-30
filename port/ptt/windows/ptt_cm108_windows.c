/// @file ptt_cm108_windows.c
/// @brief Windows PTT driver "cm108": a GPIO pin of a CM108, CM109 or CM119 USB sound chip keys the transmitter.
///
/// Grammar:
///   cm108:VID:PID[:GPIO]   VID and PID are the USB ids in hexadecimal, for example 0d8c:013c
///   cm108:\\?\hid#...[:GPIO]  the device path of a HID interface, as the device manager shows it
/// GPIO is 1 to 4 (default 3). The pin is high while the transmitter is keyed.
///
/// The HID devices that are present are listed with SetupAPI; the one whose device path holds "vid_VVVV&pid_PPPP" is opened
/// for writing. The output report has five bytes: the report number (0), the output level of the GPIO pins, the direction of
/// the pins (1 is output) and the SPDIF byte, which is not used.
///
/// The GPIO pin keeps its level after the program ends: Windows closes the handle, but the chip is not told to release the pin.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <ctype.h>
#include <setupapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "opennmsmodem_common.h"
#include "ptt_windows.h"

#define CM108_DEFAULT_GPIO 3

typedef struct {
    HANDLE h;
    unsigned gpio; // 1 to 4.
} cm108_state;

// The device interface class of the HID devices {4D1E55B2-F16F-11CF-88CB-001111000030}.
static const GUID hid_class = {0x4D1E55B2, 0xF16F, 0x11CF, {0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};

static long hex_field(const char *f) {
    size_t n = strlen(f);
    if (n < 1 || n > 4)
        return -1;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char) f[i]))
            return -1;
    return strtol(f, NULL, 16);
}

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

// Writes the output report: pin `gpio` (1 to 4) is an output at the given level.
static bool put_pin(HANDLE h, unsigned gpio, bool high) {
    uint8_t bit = (uint8_t) (1u << (gpio - 1));
    const uint8_t report[5] = {0x00, 0x00, high ? bit : 0, bit, 0x00};
    DWORD done = 0;
    return WriteFile(h, report, sizeof report, &done, NULL) && done == sizeof report;
}

// Opens a HID device path for writing and leaves the pin released; INVALID_HANDLE_VALUE when it fails.
static HANDLE open_path(const char *path, unsigned gpio) {
    HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return h;
    if (!put_pin(h, gpio, false)) {
        CloseHandle(h);
        return INVALID_HANDLE_VALUE;
    }
    return h;
}

// Searches the present HID interfaces for one whose device path holds the USB id and opens the first that accepts the report.
static HANDLE find_device(unsigned vid, unsigned pid, unsigned gpio, int *matches) {
    char want[32];
    snprintf(want, sizeof want, "vid_%04x&pid_%04x", vid, pid);
    HANDLE found = INVALID_HANDLE_VALUE;
    *matches = 0;
    HDEVINFO set = SetupDiGetClassDevsA(&hid_class, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE)
        return found;
    for (DWORD i = 0; found == INVALID_HANDLE_VALUE; i++) {
        SP_DEVICE_INTERFACE_DATA ifd;
        ifd.cbSize = sizeof ifd;
        if (!SetupDiEnumDeviceInterfaces(set, NULL, &hid_class, i, &ifd))
            break;
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailA(set, &ifd, NULL, 0, &need, NULL);
        if (need == 0)
            continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_A *d = opennmsmodem_calloc(1, need);
        d->cbSize = sizeof *d;
        if (SetupDiGetDeviceInterfaceDetailA(set, &ifd, d, need, NULL, NULL)) {
            // The device path is lower case on current systems; compare without case to be independent of it.
            char lower[512];
            size_t k = 0;
            for (; d->DevicePath[k] && k < sizeof lower - 1; k++)
                lower[k] = (char) tolower((unsigned char) d->DevicePath[k]);
            lower[k] = 0;
            if (strstr(lower, want)) {
                (*matches)++;
                found = open_path(d->DevicePath, gpio);
            }
        }
        opennmsmodem_free(d);
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

bool ptt_windows_cm108_open(const char *arg, void **state, char *err) {
    char buf[320];
    char *f[4] = {NULL, NULL, NULL, NULL};
    size_t nf = 0;
    if (strlen(arg) >= sizeof buf) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108: the argument is too long");
        return false;
    }
    strcpy(buf, arg);
    // Split on ':' into at most four fields. A device path has no ':' in it.
    for (char *c = buf; nf < 4;) {
        f[nf++] = c;
        char *colon = strchr(c, ':');
        if (!colon)
            break;
        *colon = 0;
        c = colon + 1;
    }
    unsigned gpio = CM108_DEFAULT_GPIO;
    HANDLE h = INVALID_HANDLE_VALUE;
    bool ok;
    if (nf >= 1 && f[0][0] == '\\') {
        ok = nf <= 2 && gpio_field(f[1], &gpio);
        if (ok) {
            h = open_path(f[0], gpio);
            if (h == INVALID_HANDLE_VALUE) {
                snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.100s: cannot open the HID device for writing (error %lu)", f[0],
                         (unsigned long) GetLastError());
                return false;
            }
        }
    } else if (nf >= 2 && hex_field(f[0]) >= 0 && hex_field(f[1]) >= 0) {
        ok = nf <= 3 && gpio_field(f[2], &gpio);
        if (ok) {
            int matches = 0;
            h = find_device((unsigned) hex_field(f[0]), (unsigned) hex_field(f[1]), gpio, &matches);
            if (h == INVALID_HANDLE_VALUE) {
                if (matches == 0)
                    snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.60s: no HID device with the USB id %.4s:%.4s is connected", arg, f[0], f[1]);
                else
                    snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.60s: the HID device %.4s:%.4s does not accept the output report", arg, f[0], f[1]);
                return false;
            }
        }
    } else
        ok = false;
    if (!ok) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt cm108:%.100s: expected cm108:VID:PID[:GPIO] or cm108:DEVICEPATH[:GPIO] with GPIO 1 to 4", arg);
        return false;
    }
    cm108_state *s = opennmsmodem_calloc(1, sizeof *s);
    s->h = h;
    s->gpio = gpio;
    *state = s;
    return true;
}

bool ptt_windows_cm108_set(void *state, bool keyed, char *err) {
    const cm108_state *s = state;
    if (!put_pin(s->h, s->gpio, keyed)) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT cm108: cannot write the output report (error %lu)", (unsigned long) GetLastError());
        return false;
    }
    return true;
}

void ptt_windows_cm108_close(void *state) {
    cm108_state *s = state;
    put_pin(s->h, s->gpio, false);
    CloseHandle(s->h);
    opennmsmodem_free(s);
}
