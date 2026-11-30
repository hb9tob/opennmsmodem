/// @file port_audio_example.c
/// @brief Example audio port: a complete, hardware-free implementation of the contract in opennmsmodem_port_audio.h, to copy
///        when writing a port for another platform.
///
/// It offers one driver, "loop": the transmit samples are stored in a ring buffer and come back as the receive samples, so
/// the whole modem can run on any machine without a sound card (`--audio loop --capture loop --playback loop`). Only C11 is
/// used (<threads.h>, timespec_get); nothing is allocated, all state is static, which is how a port for a small target is
/// written. The places where a real port talks to its hardware are marked "PORT:".
///
/// How to turn this into a port:
///  1. Copy this directory to port/audio/<name>, rename the driver and the files.
///  2. Replace the clock and the sleep (a hardware timer, an RTOS tick, a sleep call of the system).
///  3. Replace the ring-buffer I/O of loop_read() and loop_write() with the capture and playback of the hardware: a DMA
///     half-buffer interrupt that fills a receive ring and drains a transmit ring is the usual design on a microcontroller;
///     a blocking read and write of the sound API is the usual design on an operating system.
///  4. Fill in latency and lag (the delay of the converters and of the queues, in samples at 48 kHz).
///  5. Add the checks that keep the transmit audio from reaching a device nobody named (see opennmsmodem_audio_params::radio).
///  6. Provide a recorder, or keep the stub when the platform has no file system.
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

#include <stdio.h>
#include <string.h>
#include <threads.h>
#include <time.h>

#include "opennmsmodem_port_audio.h"

#define RING_SAMPLES 16384u // Power of two; the playback target of --tx-buffer-ms is limited to half of it.
#define NS_PER_S 1000000000ULL

static const opennmsmodem_audio_host *host_services;

// The one stream pair. A port for a target with a single codec keeps its state in static storage like this.
typedef struct {
    int16_t pcm[RING_SAMPLES]; // 16-bit samples, as a codec would take them.
    uint32_t head, count;      // Oldest sample and number of samples stored.
} ring;

typedef struct {
    opennmsmodem_source base;
    uint64_t next; // End of the block being read, on the clock of the port.
    bool started;
} loop_source;

typedef struct {
    opennmsmodem_sink base;
    long target; // Samples of --tx-buffer-ms.
} loop_sink;

static ring loop_ring;
static loop_source the_source;
static loop_sink the_sink;
static bool source_open, sink_open;

static void say(opennmsmodem_audio_log_level level, const char *msg) {
    if (host_services && host_services->log)
        host_services->log(level, msg);
}

// Clock and sleep. PORT: a hardware timer, an RTOS tick count or the monotonic clock of the system.

void opennmsmodem_port_audio_init(const opennmsmodem_audio_host *host) {
    host_services = host;
}

uint64_t opennmsmodem_port_audio_clock_ns(void) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (uint64_t) t.tv_sec * NS_PER_S + (uint64_t) t.tv_nsec;
}

void opennmsmodem_port_audio_sleep_until_ns(uint64_t t) {
    uint64_t now = opennmsmodem_port_audio_clock_ns();
    if (t <= now)
        return;
    uint64_t d = t - now;
    struct timespec ts = {(time_t) (d / NS_PER_S), (long) (d % NS_PER_S)};
    thrd_sleep(&ts, NULL);
}

// Ring buffer. PORT: this is where a DMA or an interrupt handler would move samples between the hardware and the program.

static void ring_put(ring *r, int16_t v) {
    if (r->count == RING_SAMPLES) { // Full: drop the oldest sample, like an overrun.
        r->head = (r->head + 1) % RING_SAMPLES;
        r->count--;
    }
    r->pcm[(r->head + r->count) % RING_SAMPLES] = v;
    r->count++;
}

static bool ring_get(ring *r, int16_t *v) {
    if (!r->count)
        return false;
    *v = r->pcm[r->head];
    r->head = (r->head + 1) % RING_SAMPLES;
    r->count--;
    return true;
}

// Receive source. read() paces the audio loop: it returns when the next block is due.

static bool loop_read(opennmsmodem_source *s, double *x, size_t n, char *err) {
    (void) err;
    loop_source *z = (loop_source *) s;
    uint64_t now = opennmsmodem_port_audio_clock_ns();
    if (!z->started) {
        z->next = now;
        z->started = true;
    }
    z->next += (uint64_t) n * NS_PER_S / OPENNMSMODEM_AUDIO_RATE;
    if (now > z->next + NS_PER_S) // After a long stall restart the schedule instead of running blocks back to back.
        z->next = now;
    opennmsmodem_port_audio_sleep_until_ns(z->next); // PORT: a hardware port waits for the capture buffer to fill instead.
    for (size_t i = 0; i < n; i++) {
        int16_t v;
        x[i] = ring_get(&loop_ring, &v) ? v / 32768.0 : 0.0; // Nothing queued reads as silence.
    }
    return true;
}

static long loop_backlog(opennmsmodem_source *s) {
    (void) s;
    return (long) loop_ring.count;
}

static long loop_lag(opennmsmodem_source *s) {
    (void) s;
    return 0; // PORT: the delay of the converter and of the capture queue.
}

static void loop_source_free(opennmsmodem_source *s) {
    (void) s;
    source_open = false; // PORT: stop the capture stream here.
}

static const opennmsmodem_source_ops source_ops = {loop_read, loop_backlog, loop_lag, loop_source_free};

// Transmit sink.

static bool loop_write(opennmsmodem_sink *s, const double *x, size_t n, bool keyed, char *err) {
    (void) s;
    (void) err;
    if (!keyed)
        return true; // Silence: nothing to play. A hardware port keeps its queue at the target length here.
    for (size_t i = 0; i < n; i++)
        ring_put(&loop_ring, opennmsmodem_audio_quantize(x[i])); // PORT: hand the samples to the DAC or its DMA buffer.
    return true;
}

static long loop_latency(opennmsmodem_sink *s) {
    return ((loop_sink *) s)->target; // The samples queued ahead of the output.
}

static void loop_sink_free(opennmsmodem_sink *s) {
    (void) s;
    sink_open = false; // PORT: stop the playback stream and release the PTT here.
}

// set_drive and timing are optional: a sink without a hardware level control and keyed by a PTT or VOX leaves them NULL.
static const opennmsmodem_sink_ops sink_ops = {loop_write, loop_latency, loop_sink_free, NULL, NULL};

// Driver.

static bool loop_list(bool capture, opennmsmodem_audio_list_fn emit, void *ctx, char *err) {
    (void) capture;
    (void) err;
    emit(ctx, "loop", "transmit samples return as receive samples");
    return true;
}

static bool loop_open(const opennmsmodem_audio_params *p, opennmsmodem_source **src, opennmsmodem_sink **sink, char *err) {
    *src = NULL;
    *sink = NULL;
    if (strcmp(p->capture, "loop") || (p->playback && strcmp(p->playback, "loop"))) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "the loop driver only has the device \"loop\"");
        return false;
    }
    if (source_open || sink_open) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "the loop driver is already open");
        return false;
    }
    // PORT: refuse here any name that could reach a device other than the one the user named when p->radio is set.
    memset(&loop_ring, 0, sizeof loop_ring);
    memset(&the_source, 0, sizeof the_source);
    the_source.base.ops = &source_ops;
    source_open = true;
    *src = &the_source.base;
    if (p->playback) {
        the_sink.base.ops = &sink_ops;
        the_sink.target = (long) p->tx_buffer_ms * OPENNMSMODEM_AUDIO_RATE / 1000;
        if (the_sink.target > (long) RING_SAMPLES / 2)
            the_sink.target = (long) RING_SAMPLES / 2;
        sink_open = true;
        *sink = &the_sink.base;
    }
    say(OPENNMSMODEM_AUDIO_LOG_INFO, "loop: transmit samples are returned as receive samples");
    return true;
}

static const opennmsmodem_audio_driver loop_driver = {
    .name = "loop",
    .summary = "loop-back without hardware: transmit samples return as receive samples",
    .list = loop_list,
    .open = loop_open,
};

static const opennmsmodem_audio_driver *const drivers[] = {&loop_driver};

size_t opennmsmodem_port_audio_drivers(const opennmsmodem_audio_driver *const **list) {
    *list = drivers;
    return sizeof drivers / sizeof drivers[0];
}

// Recorder. A platform without a file system (or without the need) answers like this. PORT: write the WAV file here when there is one.

opennmsmodem_recorder *opennmsmodem_recorder_open(const char *path, char *err) {
    (void) path;
    snprintf(err, OPENNMSMODEM_AUDIO_ERR, "this audio port cannot record to a file");
    return NULL;
}

void opennmsmodem_recorder_push(opennmsmodem_recorder *r, const double *rx, const double *tx, size_t n, uint8_t flags) {
    (void) r;
    (void) rx;
    (void) tx;
    (void) n;
    (void) flags;
}

void opennmsmodem_recorder_close(opennmsmodem_recorder *r) {
    (void) r;
}
