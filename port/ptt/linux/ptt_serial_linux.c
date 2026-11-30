/// @file ptt_serial_linux.c
/// @brief Linux PTT drivers "rts" and "dtr": the RTS or DTR control line of a serial port keys the transmitter.
///
/// Grammar: rts:DEVICE[:inv] and dtr:DEVICE[:inv], for example rts:/dev/ttyUSB0 or dtr:/dev/serial/by-id/usb-FTDI_FT232R-if00-port0.
/// The line named by the driver is high while the transmitter is keyed; the other line is held low for the whole time. With
/// ":inv" the keyed line is low and the released line is high (interfaces with an inverting transistor). The port is opened
/// 8N1 without flow control, so the lines are under the control of the program only.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "opennmsmodem_common.h"
#include "ptt_linux.h"

typedef struct {
    int fd;
    int line;      // TIOCM_RTS or TIOCM_DTR: the line that keys the transmitter.
    int other;     // The other line, held low.
    bool inverted; // True when the keyed level is low.
} serial_state;

// Sets a control line to a level with one system call.
static bool put_line(int fd, int line, bool high) {
    return ioctl(fd, high ? TIOCMBIS : TIOCMBIC, &line) == 0;
}

// The level of the keying line for a state of the transmitter.
static bool level_of(const serial_state *s, bool keyed) {
    return s->inverted ? !keyed : keyed;
}

static bool serial_open(const char *arg, int line, int other, const char *name, void **state, char *err) {
    char dev[256];
    bool inverted = false;
    size_t n = strlen(arg);
    // The optional last field ":inv" is split off; the rest is the device path.
    if (n >= 4 && !strcmp(arg + n - 4, ":inv")) {
        inverted = true;
        n -= 4;
    }
    if (n == 0 || n >= sizeof dev) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.8s: expected %.8s:DEVICE[:inv], for example %.8s:/dev/ttyUSB0", name, name, name);
        return false;
    }
    memcpy(dev, arg, n);
    dev[n] = 0;
    // O_NOCTTY: the port never becomes the controlling terminal of the program. O_NONBLOCK: the open does not wait for a
    // carrier signal.
    int fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.8s:%.80s: %.60s%s", name, dev, strerror(errno),
                 errno == EACCES ? " (the user must be in the group of the device, usually dialout or uucp)" : "");
        return false;
    }
    int bits = 0;
    struct termios t;
    if (ioctl(fd, TIOCMGET, &bits) != 0 || tcgetattr(fd, &t) != 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.8s:%.80s: not a serial port with modem control lines (%.60s)", name, dev, strerror(errno));
        close(fd);
        return false;
    }
    // Raw 8N1 with no flow control: with CRTSCTS the driver would drive RTS itself. HUPCL makes the kernel drop DTR and RTS
    // when the last descriptor closes, which releases the transmitter even when the program ends abnormally.
    cfmakeraw(&t);
    t.c_cflag |= CLOCAL | CREAD | HUPCL;
    t.c_cflag &= ~(tcflag_t) CRTSCTS;
    if (tcsetattr(fd, TCSANOW, &t) != 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.8s:%.80s: cannot set the port: %.80s", name, dev, strerror(errno));
        close(fd);
        return false;
    }
    serial_state *s = opennmsmodem_calloc(1, sizeof *s);
    s->fd = fd;
    s->line = line;
    s->other = other;
    s->inverted = inverted;
    // The kernel raises both lines when it opens the port; they are put to the released levels at once.
    if (!put_line(fd, other, false) || !put_line(fd, line, level_of(s, false))) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.8s:%.80s: cannot drive the control lines: %.80s", name, dev, strerror(errno));
        close(fd);
        opennmsmodem_free(s);
        return false;
    }
    *state = s;
    return true;
}

bool ptt_linux_rts_open(const char *arg, void **state, char *err) {
    return serial_open(arg, TIOCM_RTS, TIOCM_DTR, "rts", state, err);
}

bool ptt_linux_dtr_open(const char *arg, void **state, char *err) {
    return serial_open(arg, TIOCM_DTR, TIOCM_RTS, "dtr", state, err);
}

bool ptt_linux_serial_set(void *state, bool keyed, char *err) {
    const serial_state *s = state;
    if (!put_line(s->fd, s->line, level_of(s, keyed))) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT %s: cannot drive the control line: %.80s", s->line == TIOCM_RTS ? "rts" : "dtr", strerror(errno));
        return false;
    }
    return true;
}

void ptt_linux_serial_close(void *state) {
    serial_state *s = state;
    put_line(s->fd, s->line, level_of(s, false));
    close(s->fd);
    opennmsmodem_free(s);
}
