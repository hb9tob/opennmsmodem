/// @file audio_pulse.c
/// @brief PulseAudio capture and playback (also PipeWire through pipewire-pulse), through the asynchronous libpulse
///        API.
///
/// Every stream is connected to the device named by the user with PA_STREAM_DONT_MOVE: the server can neither place it
/// on another device nor move it later. When the device disappears the stream ends and the next read or write fails, so
/// the transmit audio never reaches a device nobody named. The default-device aliases (`@DEFAULT_SINK@` and the like) and
/// an empty name are refused, and playback needs --radio, like ALSA playback to a sound card.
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

#include <pulse/pulseaudio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "audio_linux.h"

#define FRAME_BYTES 2       // S16LE mono.
#define TICK_US 100000      // Wake-up period of a wait, so a timeout is noticed without stream activity.
#define CONNECT_TIMEOUT_S 5 // Longest wait for the server and for a stream to become ready.
#define MEAN_BLOCKS 100.0   // Averaging length of the playback delay reported as latency.
#define CAPTURE_FRAGMENT_MS 10

typedef struct {
    pa_threaded_mainloop *ml;
    pa_context *ctx;
    pa_stream *st;
    pa_time_event *tick;
    bool capture;
    char *name;
} pstream;

typedef struct {
    opennmsmodem_source base;
    pstream p;
    uint8_t *fifo; // Bytes peeked from the stream and not read yet.
    size_t nfifo, cap;
    bool started; // A block has been read: later reads wait OPENNMSMODEM_AUDIO_TIMEOUT_MS at most.
} pulse_source;

typedef struct {
    opennmsmodem_sink base;
    pstream p;
    long target; // Frames kept queued ahead of the device.
    double mean;
    bool primed, was_keyed;
} pulse_sink;

static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double) t.tv_sec + (double) t.tv_nsec * 1e-9;
}

static const char *what(const pstream *p) {
    return p->capture ? "capture" : "playback";
}

static const char *what_dir(const pstream *p) {
    return p->capture ? "capture from" : "playback to";
}

static void wake(pstream *p) {
    pa_threaded_mainloop_signal(p->ml, 0);
}

static void context_state_cb(pa_context *c, void *u) {
    (void) c;
    wake(u);
}

static void stream_state_cb(pa_stream *s, void *u) {
    (void) s;
    wake(u);
}

static void stream_io_cb(pa_stream *s, size_t n, void *u) {
    (void) s;
    (void) n;
    wake(u);
}

static void tick_cb(pa_mainloop_api *api, pa_time_event *e, const struct timeval *tv, void *u) {
    (void) tv;
    pstream *p = u;
    struct timeval next;
    gettimeofday(&next, NULL);
    pa_timeval_add(&next, TICK_US);
    api->time_restart(e, &next);
    wake(p);
}

// Names that reach whatever the default device of the server is.
static const char *name_problem(const char *name) {
    if (!name || !*name)
        return "no device named";
    if (name[0] == '@')
        return "it routes to whatever the default device is; name the sink or source (pactl list short sinks / sources)";
    return NULL;
}

static bool stream_dead(pstream *p, char *err) {
    pa_stream_state_t s = pa_stream_get_state(p->st);
    if (s == PA_STREAM_READY)
        return false;
    snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio %s \"%s\": stream %s (%s)", what(p), p->name, s == PA_STREAM_FAILED ? "failed" : "ended",
             pa_strerror(pa_context_errno(p->ctx)));
    return true;
}

// Waits for the next callback or tick. Called with the main loop locked; false once the deadline has passed.
static bool wait_some(pstream *p, double until, const char *why, char *err) {
    if (now_s() > until) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio %s \"%s\": %s", what(p), p->name, why);
        return false;
    }
    pa_threaded_mainloop_wait(p->ml);
    return true;
}

static void pstream_close(pstream *p) {
    if (p->ml) {
        pa_threaded_mainloop_lock(p->ml);
        if (p->tick)
            pa_threaded_mainloop_get_api(p->ml)->time_free(p->tick);
        if (p->st) {
            pa_stream_set_state_callback(p->st, NULL, NULL);
            pa_stream_set_read_callback(p->st, NULL, NULL);
            pa_stream_set_write_callback(p->st, NULL, NULL);
            pa_stream_disconnect(p->st);
            pa_stream_unref(p->st);
        }
        if (p->ctx) {
            pa_context_set_state_callback(p->ctx, NULL, NULL);
            pa_context_disconnect(p->ctx);
            pa_context_unref(p->ctx);
        }
        pa_threaded_mainloop_unlock(p->ml);
        pa_threaded_mainloop_stop(p->ml);
        pa_threaded_mainloop_free(p->ml);
    }
    free(p->name);
    memset(p, 0, sizeof *p);
}

// Connects to the server and opens one stream on the named device; the main loop is left unlocked.
static bool pstream_open(pstream *p, const char *name, bool capture, const pa_buffer_attr *attr, char *err) {
    memset(p, 0, sizeof *p);
    p->capture = capture;
    p->name = strdup(name ? name : "");
    if (!p->name)
        abort();
    const char *why = name_problem(name);
    if (why) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "refusing PulseAudio %s \"%s\": %s", what_dir(p), p->name, why);
        return false;
    }
    p->ml = pa_threaded_mainloop_new();
    if (!p->ml)
        abort();
    pa_mainloop_api *api = pa_threaded_mainloop_get_api(p->ml);
    p->ctx = pa_context_new(api, "opennmsmodem");
    if (!p->ctx)
        abort();
    pa_context_set_state_callback(p->ctx, context_state_cb, p);
    pa_threaded_mainloop_lock(p->ml);
    if (pa_context_connect(p->ctx, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL) < 0 || pa_threaded_mainloop_start(p->ml) < 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio: cannot connect to the server: %s", pa_strerror(pa_context_errno(p->ctx)));
        pa_threaded_mainloop_unlock(p->ml);
        return false;
    }
    struct timeval tv;
    gettimeofday(&tv, NULL);
    pa_timeval_add(&tv, TICK_US);
    p->tick = api->time_new(api, &tv, tick_cb, p);
    double until = now_s() + CONNECT_TIMEOUT_S;
    for (;;) {
        pa_context_state_t s = pa_context_get_state(p->ctx);
        if (s == PA_CONTEXT_READY)
            break;
        if (!PA_CONTEXT_IS_GOOD(s) || now_s() > until) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio: cannot connect to the server: %s (is PulseAudio or pipewire-pulse running?)",
                     pa_strerror(pa_context_errno(p->ctx)));
            pa_threaded_mainloop_unlock(p->ml);
            return false;
        }
        pa_threaded_mainloop_wait(p->ml);
    }
    pa_sample_spec ss = {PA_SAMPLE_S16LE, OPENNMSMODEM_AUDIO_RATE, 1};
    p->st = pa_stream_new(p->ctx, capture ? "opennmsmodem receive" : "opennmsmodem transmit", &ss, NULL);
    if (!p->st)
        abort();
    pa_stream_set_state_callback(p->st, stream_state_cb, p);
    if (capture)
        pa_stream_set_read_callback(p->st, stream_io_cb, p);
    else
        pa_stream_set_write_callback(p->st, stream_io_cb, p);
    pa_stream_flags_t fl = PA_STREAM_DONT_MOVE | PA_STREAM_ADJUST_LATENCY | PA_STREAM_AUTO_TIMING_UPDATE | PA_STREAM_INTERPOLATE_TIMING;
    int r = capture ? pa_stream_connect_record(p->st, name, attr, fl) : pa_stream_connect_playback(p->st, name, attr, fl, NULL, NULL);
    if (r < 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio %s \"%s\": %s", what(p), name, pa_strerror(pa_context_errno(p->ctx)));
        pa_threaded_mainloop_unlock(p->ml);
        return false;
    }
    until = now_s() + CONNECT_TIMEOUT_S;
    for (;;) {
        pa_stream_state_t s = pa_stream_get_state(p->st);
        if (s == PA_STREAM_READY)
            break;
        if (!PA_STREAM_IS_GOOD(s) || now_s() > until) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio %s \"%s\": %s (pactl list short %s lists the names)", what(p), name,
                     pa_strerror(pa_context_errno(p->ctx)), capture ? "sources" : "sinks");
            pa_threaded_mainloop_unlock(p->ml);
            return false;
        }
        pa_threaded_mainloop_wait(p->ml);
    }
    // The stream must sit on the device that was named, not on an alias resolving to another one.
    const char *dev = pa_stream_get_device_name(p->st);
    if (!dev || strcmp(dev, name)) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "refusing PulseAudio %s \"%s\": the server placed the stream on \"%s\"", what_dir(p), name, dev ? dev : "?");
        pa_threaded_mainloop_unlock(p->ml);
        return false;
    }
    const pa_buffer_attr *a = pa_stream_get_buffer_attr(p->st);
    if (a)
        opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_INFO, "pulse %s \"%s\": s16le, 1 channel, %d Hz, %s %u bytes", what(p), name,
                                    OPENNMSMODEM_AUDIO_RATE, capture ? "fragment" : "target", capture ? a->fragsize : a->tlength);
    pa_threaded_mainloop_unlock(p->ml);
    return true;
}

// Stream latency in frames, -1 while the server has not reported timing yet. Called with the main loop locked.
static long latency_frames(pstream *p) {
    pa_usec_t us;
    int neg = 0;
    if (pa_stream_get_latency(p->st, &us, &neg) < 0)
        return -1;
    if (neg)
        return 0;
    return (long) (us * OPENNMSMODEM_AUDIO_RATE / 1000000);
}

// Source.

// Appends n bytes peeked from the stream to the fifo. A hole (data NULL) is a gap in the capture: it is stored as silence.
// The buffer grows through a temporary pointer, so a failed growth never drops the bytes already held.
static void fifo_append(pulse_source *s, const void *data, size_t n) {
    if (s->nfifo + n > s->cap) {
        size_t cap = (s->nfifo + n) * 2;
        uint8_t *grown = realloc(s->fifo, cap);
        if (!grown)
            abort();
        s->fifo = grown;
        s->cap = cap;
    }
    if (data)
        memcpy(s->fifo + s->nfifo, data, n);
    else
        memset(s->fifo + s->nfifo, 0, n);
    s->nfifo += n;
}

static bool fifo_fill(pulse_source *s, size_t need, char *err) {
    pstream *p = &s->p;
    // The first samples of a source can take longer: an idle sink renders its monitor in large chunks until the
    // server has adapted its latency to the new stream.
    double until = now_s() + (s->started ? OPENNMSMODEM_AUDIO_TIMEOUT_MS / 1000.0 : (double) CONNECT_TIMEOUT_S);
    while (s->nfifo < need) {
        if (stream_dead(p, err))
            return false;
        const void *data;
        size_t n;
        if (pa_stream_peek(p->st, &data, &n) < 0) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio capture \"%s\": %s", p->name, pa_strerror(pa_context_errno(p->ctx)));
            return false;
        }
        if (n == 0) {
            if (!wait_some(p, until, s->started ? "no audio for 1 s" : "no audio from the source", err))
                return false;
            continue;
        }
        fifo_append(s, data, n);
        pa_stream_drop(p->st);
    }
    return true;
}

// Drops what was captured before the first block is read (while the program was still starting), keeping the newest
// keep bytes: otherwise the backlog would stay for the whole run, the loop being paced by the playback clock.
static bool skip_stale(pulse_source *s, size_t keep, char *err) {
    if (!fifo_fill(s, keep, err))
        return false;
    for (;;) {
        const void *data;
        size_t n;
        if (pa_stream_peek(s->p.st, &data, &n) < 0 || n == 0)
            break;
        fifo_append(s, data, n);
        pa_stream_drop(s->p.st);
    }
    if (s->nfifo > keep) {
        memmove(s->fifo, s->fifo + (s->nfifo - keep), keep);
        s->nfifo = keep;
    }
    return true;
}

static bool src_read(opennmsmodem_source *src, double *x, size_t n, char *err) {
    pulse_source *s = (pulse_source *) src;
    size_t need = n * FRAME_BYTES;
    pa_threaded_mainloop_lock(s->p.ml);
    bool ok = s->started ? fifo_fill(s, need, err) : skip_stale(s, need, err);
    pa_threaded_mainloop_unlock(s->p.ml);
    if (!ok)
        return false;
    s->started = true;
    for (size_t i = 0; i < n; i++)
        x[i] = (double) (int16_t) (s->fifo[2 * i] | s->fifo[2 * i + 1] << 8) / 32768.0;
    memmove(s->fifo, s->fifo + need, s->nfifo - need);
    s->nfifo -= need;
    return true;
}

static long src_backlog(opennmsmodem_source *src) {
    pulse_source *s = (pulse_source *) src;
    pa_threaded_mainloop_lock(s->p.ml);
    size_t r = pa_stream_readable_size(s->p.st);
    pa_threaded_mainloop_unlock(s->p.ml);
    if (r == (size_t) -1)
        return -1;
    return (long) ((r + s->nfifo) / FRAME_BYTES);
}

static long src_lag(opennmsmodem_source *src) {
    pulse_source *s = (pulse_source *) src;
    pa_threaded_mainloop_lock(s->p.ml);
    long v = latency_frames(&s->p);
    size_t r = pa_stream_readable_size(s->p.st);
    pa_threaded_mainloop_unlock(s->p.ml);
    if (v < 0)
        return -1;
    // The stream latency counts what is waiting to be read; the lag is the device side only.
    long waiting = r == (size_t) -1 ? 0 : (long) (r / FRAME_BYTES);
    return v > waiting ? v - waiting : 0;
}

static void src_free(opennmsmodem_source *src) {
    pulse_source *s = (pulse_source *) src;
    pstream_close(&s->p);
    free(s->fifo);
    free(s);
}

static const opennmsmodem_source_ops source_ops = {src_read, src_backlog, src_lag, src_free};

// Sink.

static bool sink_put(pulse_sink *k, const int16_t *v, size_t n, char *err) {
    pstream *p = &k->p;
    size_t bytes = n * FRAME_BYTES;
    uint8_t buf[OPENNMSMODEM_AUDIO_BLOCK * FRAME_BYTES];
    for (size_t i = 0; i < n; i++) {
        buf[2 * i] = (uint8_t) v[i];
        buf[2 * i + 1] = (uint8_t) ((uint16_t) v[i] >> 8);
    }
    double until = now_s() + OPENNMSMODEM_AUDIO_TIMEOUT_MS / 1000.0;
    pa_threaded_mainloop_lock(p->ml);
    bool ok = true;
    for (;;) {
        if (stream_dead(p, err)) {
            ok = false;
            break;
        }
        size_t w = pa_stream_writable_size(p->st);
        if (w != (size_t) -1 && w >= bytes)
            break;
        if (!wait_some(p, until, "device not draining for 1 s", err)) {
            ok = false;
            break;
        }
    }
    if (ok && pa_stream_write(p->st, buf, bytes, NULL, 0, PA_SEEK_RELATIVE) < 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio playback \"%s\": %s", p->name, pa_strerror(pa_context_errno(p->ctx)));
        ok = false;
    }
    pa_threaded_mainloop_unlock(p->ml);
    return ok;
}

static bool sink_silence(pulse_sink *k, size_t n, char *err) {
    static const int16_t zero[OPENNMSMODEM_AUDIO_BLOCK];
    while (n) {
        size_t c = n < OPENNMSMODEM_AUDIO_BLOCK ? n : OPENNMSMODEM_AUDIO_BLOCK;
        if (!sink_put(k, zero, c, err))
            return false;
        n -= c;
    }
    return true;
}

static long sink_delay(pulse_sink *k) {
    pa_threaded_mainloop_lock(k->p.ml);
    long d = latency_frames(&k->p);
    pa_threaded_mainloop_unlock(k->p.ml);
    return d;
}

static bool sink_write(opennmsmodem_sink *s, const double *x, size_t n, bool keyed, char *err) {
    pulse_sink *k = (pulse_sink *) s;
    if (!k->primed) {
        k->primed = true;
        if (!sink_silence(k, (size_t) k->target, err))
            return false;
    }
    // The playback clock drifts against the capture clock; the queue is pulled back towards its target only while the
    // transmitter is off, by dropping or adding a block of silence (as the ALSA sink does).
    long d = sink_delay(k);
    bool silent = !keyed && !k->was_keyed;
    k->was_keyed = keyed;
    if (silent && d > k->target + 2 * (long) n)
        return true;
    int16_t v[OPENNMSMODEM_AUDIO_BLOCK];
    for (size_t off = 0; off < n;) {
        size_t c = n - off < OPENNMSMODEM_AUDIO_BLOCK ? n - off : OPENNMSMODEM_AUDIO_BLOCK;
        for (size_t i = 0; i < c; i++)
            v[i] = opennmsmodem_audio_quantize(x[off + i]);
        if (!sink_put(k, v, c, err))
            return false;
        off += c;
    }
    if (silent && d >= 0 && d < k->target - (long) n && !sink_silence(k, n, err))
        return false;
    d = sink_delay(k);
    if (d >= 0)
        k->mean = k->mean < 0.0 ? (double) d : k->mean + ((double) d - k->mean) / MEAN_BLOCKS;
    return true;
}

static long sink_latency(opennmsmodem_sink *s) {
    pulse_sink *k = (pulse_sink *) s;
    return k->mean < 0.0 ? k->target : lround(k->mean);
}

static void sink_free(opennmsmodem_sink *s) {
    pulse_sink *k = (pulse_sink *) s;
    pstream_close(&k->p);
    free(k);
}

static const opennmsmodem_sink_ops sink_ops = {sink_write, sink_latency, sink_free, NULL, NULL};

static bool pulse_open(const opennmsmodem_audio_params *params, opennmsmodem_source **src, opennmsmodem_sink **sink, char *err) {
    const char *capture = params->capture, *playback = params->playback;
    bool radio = params->radio;
    unsigned tx_buffer_ms = params->tx_buffer_ms;
    *src = NULL;
    *sink = NULL;
    pulse_sink *k = NULL;
    if (playback) {
        if (!radio) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR,
                     "refusing PulseAudio playback to \"%s\": without --radio only the ALSA null PCM is allowed (a real radio interface "
                     "needs --radio)",
                     playback);
            return false;
        }
        k = calloc(1, sizeof *k);
        if (!k)
            abort();
        k->base.ops = &sink_ops;
        k->target = (long) tx_buffer_ms * OPENNMSMODEM_AUDIO_RATE / 1000;
        k->mean = -1.0;
        uint32_t target = (uint32_t) (k->target * FRAME_BYTES);
        pa_buffer_attr attr = {target * 8, target * 2, OPENNMSMODEM_AUDIO_BLOCK * FRAME_BYTES, OPENNMSMODEM_AUDIO_BLOCK * FRAME_BYTES, (uint32_t) -1};
        if (!pstream_open(&k->p, playback, false, &attr, err)) {
            pstream_close(&k->p);
            free(k);
            return false;
        }
    }
    pulse_source *s = calloc(1, sizeof *s);
    if (!s)
        abort();
    s->base.ops = &source_ops;
    uint32_t frag = OPENNMSMODEM_AUDIO_RATE * CAPTURE_FRAGMENT_MS / 1000 * FRAME_BYTES;
    pa_buffer_attr cattr = {frag * 50, (uint32_t) -1, (uint32_t) -1, (uint32_t) -1, frag};
    if (!pstream_open(&s->p, capture, true, &cattr, err)) {
        pstream_close(&s->p);
        free(s);
        if (k) {
            pstream_close(&k->p);
            free(k);
        }
        return false;
    }
    *src = &s->base;
    *sink = k ? &k->base : NULL;
    return true;
}

// Device listing.

typedef struct {
    pa_threaded_mainloop *ml;
    int pending;
    opennmsmodem_audio_list_fn emit;
    void *ctx;
} lister;

static void source_cb(pa_context *c, const pa_source_info *i, int eol, void *u) {
    (void) c;
    lister *l = u;
    if (eol) {
        l->pending--;
        pa_threaded_mainloop_signal(l->ml, 0);
        return;
    }
    l->emit(l->ctx, i->name, i->description);
}

static void sink_cb(pa_context *c, const pa_sink_info *i, int eol, void *u) {
    (void) c;
    lister *l = u;
    if (eol) {
        l->pending--;
        pa_threaded_mainloop_signal(l->ml, 0);
        return;
    }
    l->emit(l->ctx, i->name, i->description);
}

static bool pulse_list(bool capture, opennmsmodem_audio_list_fn emit, void *ctx, char *err) {
    pstream p;
    memset(&p, 0, sizeof p);
    p.ml = pa_threaded_mainloop_new();
    if (!p.ml)
        abort();
    p.ctx = pa_context_new(pa_threaded_mainloop_get_api(p.ml), "opennmsmodem");
    if (!p.ctx)
        abort();
    p.name = strdup("list");
    pa_context_set_state_callback(p.ctx, context_state_cb, &p);
    pa_threaded_mainloop_lock(p.ml);
    bool ok = pa_context_connect(p.ctx, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL) >= 0 && pa_threaded_mainloop_start(p.ml) >= 0;
    double until = now_s() + CONNECT_TIMEOUT_S;
    while (ok && pa_context_get_state(p.ctx) != PA_CONTEXT_READY) {
        if (!PA_CONTEXT_IS_GOOD(pa_context_get_state(p.ctx)) || now_s() > until)
            ok = false;
        else
            pa_threaded_mainloop_wait(p.ml);
    }
    if (!ok) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio: cannot connect to the server: %s", pa_strerror(pa_context_errno(p.ctx)));
        pa_threaded_mainloop_unlock(p.ml);
        pstream_close(&p);
        return false;
    }
    lister l = {p.ml, 1, emit, ctx};
    pa_operation *o = capture ? pa_context_get_source_info_list(p.ctx, source_cb, &l) : pa_context_get_sink_info_list(p.ctx, sink_cb, &l);
    if (!o) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio: cannot list the devices: %s", pa_strerror(pa_context_errno(p.ctx)));
        pa_threaded_mainloop_unlock(p.ml);
        pstream_close(&p);
        return false;
    }
    // The wait ends when the list is complete, when the operation is cancelled, or when the connection is lost.
    while (l.pending > 0 && pa_operation_get_state(o) == PA_OPERATION_RUNNING && PA_CONTEXT_IS_GOOD(pa_context_get_state(p.ctx)))
        pa_threaded_mainloop_wait(p.ml);
    bool complete = l.pending <= 0;
    pa_operation_unref(o);
    if (!complete)
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "PulseAudio: the device list was interrupted: %s", pa_strerror(pa_context_errno(p.ctx)));
    pa_threaded_mainloop_unlock(p.ml);
    pstream_close(&p);
    return complete;
}

const opennmsmodem_audio_driver opennmsmodem_linux_driver_pulse = {
    .name = "pulse",
    .summary = "PulseAudio or PipeWire (pipewire-pulse) sound server",
    .list = pulse_list,
    .open = pulse_open,
};
