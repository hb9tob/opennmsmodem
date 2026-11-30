/// @file ptt_serial_windows.c
/// @brief Windows PTT drivers "rts" and "dtr": the RTS or DTR control line of a serial port keys the transmitter.
///
/// Grammar: rts:COMn[:inv] and dtr:COMn[:inv], for example rts:COM3. The port may also be given as a full device name
/// (rts:\\.\COM12, needed above COM9 by older programs but accepted here in either form). The line named by the driver is
/// high while the transmitter is keyed; the other line is held low for the whole time. With ":inv" the keyed line is low and
/// the released line is high. The port is opened 8N1 without flow control, so the lines are under the control of the program
/// only. A serial port is opened exclusively on Windows: another program cannot use it at the same time.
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

#include <stdio.h>
#include <string.h>

#include "opennmsmodem_common.h"
#include "ptt_windows.h"

typedef struct {
    HANDLE h;
    DWORD set_line; // SETRTS or SETDTR: raises the keying line.
    DWORD clr_line; // CLRRTS or CLRDTR: lowers it.
    bool inverted;  // True when the keyed level is low.
    bool is_rts;
} serial_state;

// Writes an error message with the Windows error code and its text.
static void win_error(char *err, const char *what, const char *dev) {
    DWORD code = GetLastError();
    char text[96] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, text, sizeof text, NULL);
    // The text ends with a line break.
    for (size_t n = strlen(text); n > 0 && (text[n - 1] == '\r' || text[n - 1] == '\n' || text[n - 1] == ' '); n--)
        text[n - 1] = 0;
    snprintf(err, OPENNMSMODEM_PTT_ERR, "%.60s %.80s: %.90s (error %lu)", what, dev, text, (unsigned long) code);
}

// Raises or lowers one control line with one call.
static bool put_line(const serial_state *s, bool high) {
    return EscapeCommFunction(s->h, high ? s->set_line : s->clr_line) != 0;
}

static bool level_of(const serial_state *s, bool keyed) {
    return s->inverted ? !keyed : keyed;
}

static bool serial_open(const char *arg, bool is_rts, const char *name, void **state, char *err) {
    char dev[128], path[160];
    bool inverted = false;
    size_t n = strlen(arg);
    if (n >= 4 && !strcmp(arg + n - 4, ":inv")) {
        inverted = true;
        n -= 4;
    }
    if (n == 0 || n >= sizeof dev) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.8s: expected %.8s:COMn[:inv], for example %.8s:COM3", name, name, name);
        return false;
    }
    memcpy(dev, arg, n);
    dev[n] = 0;
    // A name that does not already start with "\\" gets the device prefix, which every COM number needs above COM9.
    if (dev[0] == '\\')
        snprintf(path, sizeof path, "%s", dev);
    else
        snprintf(path, sizeof path, "\\\\.\\%s", dev);
    // A serial port is always opened exclusively (share mode 0) and without a template.
    HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        char what[32];
        snprintf(what, sizeof what, "--ptt %.8s:", name);
        win_error(err, what, dev);
        return false;
    }
    DCB dcb;
    memset(&dcb, 0, sizeof dcb);
    dcb.DCBlength = sizeof dcb;
    if (!GetCommState(h, &dcb)) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.8s:%.100s: not a serial port", name, dev);
        CloseHandle(h);
        return false;
    }
    // 8N1 with no flow control: with RTS_CONTROL_HANDSHAKE the driver would drive RTS itself. Both lines start low.
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fDtrControl = DTR_CONTROL_DISABLE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    if (!SetCommState(h, &dcb)) {
        char what[32];
        snprintf(what, sizeof what, "--ptt %.8s: cannot set", name);
        win_error(err, what, dev);
        CloseHandle(h);
        return false;
    }
    serial_state *s = opennmsmodem_calloc(1, sizeof *s);
    s->h = h;
    s->is_rts = is_rts;
    s->set_line = is_rts ? SETRTS : SETDTR;
    s->clr_line = is_rts ? CLRRTS : CLRDTR;
    s->inverted = inverted;
    // The other line is held low; the keying line takes its released level.
    if (!EscapeCommFunction(h, is_rts ? CLRDTR : CLRRTS) || !put_line(s, level_of(s, false))) {
        char what[32];
        snprintf(what, sizeof what, "--ptt %.8s: cannot drive", name);
        win_error(err, what, dev);
        CloseHandle(h);
        opennmsmodem_free(s);
        return false;
    }
    *state = s;
    return true;
}

bool ptt_windows_rts_open(const char *arg, void **state, char *err) {
    return serial_open(arg, true, "rts", state, err);
}

bool ptt_windows_dtr_open(const char *arg, void **state, char *err) {
    return serial_open(arg, false, "dtr", state, err);
}

bool ptt_windows_serial_set(void *state, bool keyed, char *err) {
    const serial_state *s = state;
    if (!put_line(s, level_of(s, keyed))) {
        win_error(err, s->is_rts ? "PTT rts: cannot drive the line" : "PTT dtr: cannot drive the line", "");
        return false;
    }
    return true;
}

void ptt_windows_serial_close(void *state) {
    serial_state *s = state;
    put_line(s, level_of(s, false));
    CloseHandle(s->h);
    opennmsmodem_free(s);
}
