/// @file audio.c
/// @brief Platform independent audio: driver selection, device listing, the null driver. The platform side is the audio port.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.
///
/// @par Origin
/// Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
/// credited here out of respect for the original author.

#include "audio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "log.h"

// The port gets the services of the program once, before its first use.
static void host_log(opennmsmodem_audio_log_level level, const char *msg) {
    if (level == OPENNMSMODEM_AUDIO_LOG_SAY)
        opennmsmodem_say("%s", msg);
    else
        opennmsmodem_info("%s", msg);
}

static const opennmsmodem_audio_host host = {host_log};

static const opennmsmodem_audio_driver *const *drivers(size_t *n) {
    static bool ready;
    static const opennmsmodem_audio_driver *const *list;
    static size_t count;
    if (!ready) {
        opennmsmodem_port_audio_init(&host);
        count = opennmsmodem_port_audio_drivers(&list);
        ready = true;
    }
    *n = count;
    return list;
}

static const opennmsmodem_audio_driver *find(const char *name) {
    size_t n;
    const opennmsmodem_audio_driver *const *d = drivers(&n);
    for (size_t i = 0; i < n; i++)
        if (!strcmp(d[i]->name, name))
            return d[i];
    return NULL;
}

// Null source: silence, one block per block duration of the monotonic clock of the port.

typedef struct {
    opennmsmodem_source base;
    uint64_t next;
    bool started;
} null_source;

static bool null_read(opennmsmodem_source *s, double *x, size_t n, char *err) {
    (void) err;
    null_source *z = (null_source *) s;
    uint64_t now = opennmsmodem_port_audio_clock_ns();
    if (!z->started) {
        z->next = now;
        z->started = true;
    }
    z->next += (uint64_t) n * 1000000000ULL / OPENNMSMODEM_AUDIO_RATE;
    // After a long stall (suspend, debugger) restart the schedule rather than running blocks back to back.
    if (now > z->next + 1000000000ULL)
        z->next = now;
    opennmsmodem_port_audio_sleep_until_ns(z->next);
    memset(x, 0, n * sizeof *x);
    return true;
}

static long null_backlog(opennmsmodem_source *s) {
    (void) s;
    return 0;
}

static void null_source_free(opennmsmodem_source *s) {
    free(s);
}

static const opennmsmodem_source_ops null_source_ops = {null_read, null_backlog, null_backlog, null_source_free};

opennmsmodem_source *opennmsmodem_null_source_new(void) {
    null_source *z = calloc(1, sizeof *z);
    if (!z)
        abort();
    z->base.ops = &null_source_ops;
    // The object is released through the ops table (null_source_free). `base` is the first member, so the cast yields the same pointer as
    // &z->base; returning it that way also keeps `gcc -fanalyzer` from reporting a false "leak of 'z'" (it cannot follow the ops table).
    _Static_assert(offsetof(null_source, base) == 0, "null_source: base must be the first member");
    return (opennmsmodem_source *) z;
}

static bool null_write(opennmsmodem_sink *s, const double *x, size_t n, bool keyed, char *err) {
    (void) s;
    (void) x;
    (void) n;
    (void) keyed;
    (void) err;
    return true;
}

static long null_latency(opennmsmodem_sink *s) {
    (void) s;
    return 0;
}

static void null_sink_free(opennmsmodem_sink *s) {
    free(s);
}

static const opennmsmodem_sink_ops null_sink_ops = {null_write, null_latency, null_sink_free, NULL, NULL};

opennmsmodem_sink *opennmsmodem_null_sink_new(void) {
    opennmsmodem_sink *s = calloc(1, sizeof *s);
    if (!s)
        abort();
    s->ops = &null_sink_ops;
    return s;
}

// Driver selection shared by every radio interface.

bool opennmsmodem_audio_have(const char *backend) {
    return !strcmp(backend, "null") || find(backend);
}

const char *opennmsmodem_audio_default(void) {
    size_t n;
    const opennmsmodem_audio_driver *const *d = drivers(&n);
    return n ? d[0]->name : "null";
}

void opennmsmodem_audio_names(char *out, size_t size) {
    size_t n;
    const opennmsmodem_audio_driver *const *d = drivers(&n);
    size_t len = 0;
    out[0] = '\0';
    for (size_t i = 0; i <= n && len < size; i++) {
        const char *name = i < n ? d[i]->name : "null";
        const char *sep = i == 0 ? "" : i == n ? " or " : ", ";
        len += (size_t) snprintf(out + len, size - len, "%s%s", sep, name);
    }
}

static void print_device(void *ctx, const char *name, const char *desc) {
    (void) ctx;
    if (desc && strcmp(desc, name))
        printf("  %s  (%s)\n", name, desc);
    else
        printf("  %s\n", name);
}

bool opennmsmodem_audio_list(const char *backend) {
    if (!strcmp(backend, "null")) {
        printf("null capture:\n  null\nnull playback:\n  null\n");
        return true;
    }
    const opennmsmodem_audio_driver *d = find(backend);
    if (!d || !d->list)
        return false;
    for (int pass = 0; pass < 2; pass++) {
        char err[OPENNMSMODEM_AUDIO_ERR] = "";
        printf("%s %s:\n", d->name, pass ? "playback" : "capture");
        fflush(stdout);
        if (!d->list(pass == 0, print_device, NULL, err)) {
            fprintf(stderr, "%s\n", err[0] ? err : "cannot list the devices");
            return false;
        }
    }
    return true;
}

bool opennmsmodem_audio_open(const char *backend, const char *capture, const char *playback, bool radio, unsigned tx_buffer_ms, opennmsmodem_source **src,
                             opennmsmodem_sink **sink, char *err) {
    *src = NULL;
    if (sink)
        *sink = NULL;
    if (!strcmp(backend, "null")) {
        *src = opennmsmodem_null_source_new();
        if (sink)
            *sink = opennmsmodem_null_sink_new();
        return true;
    }
    const opennmsmodem_audio_driver *d = find(backend);
    if (!d) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "audio backend \"%s\" is not built in", backend);
        return false;
    }
    // Receiving only: the playback name "null" discards the transmit audio. ALSA has a null PCM of its own and gets the name; the
    // other drivers (WASAPI has no null endpoint) open no playback stream and the transmit audio goes to the null sink.
    bool discard = sink && !radio && playback && !strcasecmp(playback, "null") && strcmp(d->name, "alsa") != 0;
    opennmsmodem_audio_params p = {capture, sink && !discard ? playback : NULL, radio, tx_buffer_ms};
    opennmsmodem_sink *k = NULL;
    if (!d->open(&p, src, &k, err))
        return false;
    if (sink)
        *sink = k ? k : discard ? opennmsmodem_null_sink_new() : NULL;
    return true;
}
