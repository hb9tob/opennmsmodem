/// @file ptt.c
/// @brief PTT drivers: the line that keys the transmitter, behind one
/// interface.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"
#include "opennmsmodem_common.h"
#include "opennmsmodem_port_system.h"
#include "ptt.h"

struct opennmsmodem_ptt {
    const opennmsmodem_ptt_driver *drv;
    void *state;
    bool keyed;
};

// VOX: no line. The radio keys itself on the audio.
static bool vox_open(const char *arg, void **state, char *err) {
    (void) state;
    if (arg[0]) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt vox takes no argument");
        return false;
    }
    return true;
}

static bool vox_set(void *state, bool keyed, char *err) {
    (void) state;
    (void) keyed;
    (void) err;
    return true;
}

static void vox_close(void *state) {
    (void) state;
}

// Mock: a line that is only recorded. Every change is a line "SECONDS KEY" or
// "SECONDS UNKEY" (seconds since the line was opened, in milliseconds) appended
// to the file given as the argument, or reported in the log when there is none.
// A real driver replaces the body of mock_set() with the call that drives its
// hardware.
typedef struct {
    FILE *file; // NULL without a file.
    int64_t t0; // Monotonic time (ns) when the line was opened.
} mock_state;

static bool mock_open(const char *arg, void **state, char *err) {
    mock_state *m = opennmsmodem_calloc(1, sizeof *m);
    m->t0 = opennmsmodem_system_mono_ns();
    if (arg[0]) {
        // A symbolic link is refused: the file is created by the program, possibly
        // with raised rights.
        m->file = opennmsmodem_system_fopen_private(arg, OPENNMSMODEM_SYSTEM_FILE_TRUNCATE, NULL);
        if (!m->file) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt mock:%.80s: %.80s%s", arg, strerror(errno), errno == ELOOP ? " (symbolic links are refused)" : "");
            opennmsmodem_free(m);
            return false;
        }
    }
    *state = m;
    return true;
}

static bool mock_set(void *state, bool keyed, char *err) {
    mock_state *m = state;
    long ms = (long) ((opennmsmodem_system_mono_ns() - m->t0) / 1000000);
    if (!m->file) {
        opennmsmodem_note("PTT mock: %s at %ld ms", keyed ? "KEY" : "UNKEY", ms);
        return true;
    }
    if (fprintf(m->file, "%ld %s\n", ms, keyed ? "KEY" : "UNKEY") < 0 || fflush(m->file) != 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT mock: writing the record: %.80s", strerror(errno));
        return false;
    }
    return true;
}

static void mock_close(void *state) {
    mock_state *m = state;
    if (m->file)
        fclose(m->file);
    opennmsmodem_free(m);
}

// The drivers of the module. The drivers that key hardware come from the PTT port (opennmsmodem_port_ptt_drivers()).
static const opennmsmodem_ptt_driver builtin[] = {
    {"vox", "vox", "the radio keys itself on the audio (sound card radios)", false, vox_open, vox_set, vox_close},
    {"mock", "mock[:FILE]", "a recording stand-in for a PTT line: every keying is logged, or written to FILE", true, mock_open, mock_set, mock_close},
};

#define N_BUILTIN (sizeof builtin / sizeof builtin[0])

// Splits "NAME:ARG" and finds the driver among the built-in ones and those of the port; returns NULL when there is none.
static const opennmsmodem_ptt_driver *find(const char *spec, const char **arg) {
    size_t n = strcspn(spec, ":");
    size_t np = 0;
    const opennmsmodem_ptt_driver *port = opennmsmodem_port_ptt_drivers(&np);
    for (size_t i = 0; i < N_BUILTIN + np; i++) {
        const opennmsmodem_ptt_driver *d = i < N_BUILTIN ? &builtin[i] : &port[i - N_BUILTIN];
        if (strlen(d->name) == n && !strncmp(d->name, spec, n)) {
            *arg = spec[n] ? spec + n + 1 : "";
            return d;
        }
    }
    return NULL;
}

size_t opennmsmodem_ptt_driver_count(void) {
    size_t np = 0;
    opennmsmodem_port_ptt_drivers(&np);
    return N_BUILTIN + np;
}

const opennmsmodem_ptt_driver *opennmsmodem_ptt_driver_at(size_t i) {
    size_t np = 0;
    const opennmsmodem_ptt_driver *port = opennmsmodem_port_ptt_drivers(&np);
    return i < N_BUILTIN ? &builtin[i] : i - N_BUILTIN < np ? &port[i - N_BUILTIN] : NULL;
}

const char *opennmsmodem_ptt_usage(void) {
    static char text[640];
    if (!text[0]) {
        size_t np = 0, o = 0;
        const opennmsmodem_ptt_driver *port = opennmsmodem_port_ptt_drivers(&np);
        for (size_t i = 0; i < N_BUILTIN + np && o < sizeof text; i++) {
            const char *u = i < N_BUILTIN ? builtin[i].usage : port[i - N_BUILTIN].usage;
            o += (size_t) snprintf(text + o, sizeof text - o, "%s%s", i ? " or " : "", u);
        }
    }
    return text;
}

bool opennmsmodem_ptt_known(const char *spec, char *err) {
    const char *arg;
    if (!find(spec, &arg)) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.60s: expected %.150s", spec, opennmsmodem_ptt_usage());
        return false;
    }
    return true;
}

bool opennmsmodem_ptt_spec_line(const char *spec) {
    const char *arg;
    const opennmsmodem_ptt_driver *d = find(spec, &arg);
    return d && d->line;
}

opennmsmodem_ptt *opennmsmodem_ptt_open(const char *spec, char *err) {
    const char *arg;
    const opennmsmodem_ptt_driver *d = find(spec, &arg);
    if (!d) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt %.60s: expected %.150s", spec, opennmsmodem_ptt_usage());
        return NULL;
    }
    void *st = NULL;
    if (!d->open(arg, &st, err))
        return NULL;
    opennmsmodem_ptt *p = opennmsmodem_calloc(1, sizeof *p);
    p->drv = d;
    p->state = st;
    return p;
}

bool opennmsmodem_ptt_set(opennmsmodem_ptt *p, bool keyed, char *err) {
    if (keyed == p->keyed)
        return true;
    if (!p->drv->set(p->state, keyed, err))
        return false;
    p->keyed = keyed;
    return true;
}

void opennmsmodem_ptt_free(opennmsmodem_ptt *p) {
    if (!p)
        return;
    char err[OPENNMSMODEM_PTT_ERR];
    opennmsmodem_ptt_set(p, false, err);
    p->drv->close(p->state);
    opennmsmodem_free(p);
}
