/// @file audio_alsa.c
/// @brief ALSA capture and playback at 48 kHz mono, with the playback queue held near its target while the transmitter
///        is off.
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

#include <alsa/asoundlib.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio_linux.h"
#include "opennmsmodem_common.h"

#define PERIOD OPENNMSMODEM_AUDIO_BLOCK
#define CAPTURE_BUFFER OPENNMSMODEM_AUDIO_RATE
#define PLAYBACK_START (2 * PERIOD)
#define POLL_MS 50
#define MEAN_BLOCKS 100.0
#define LOST_MAX (10 * OPENNMSMODEM_AUDIO_RATE) // Largest capture gap replaced by silence after an overrun, samples.

typedef enum { FMT_S16, FMT_S32, FMT_FLOAT } fmt;

typedef struct {
    snd_pcm_t *pcm;
    bool capture;
    char *name;
    fmt format;
    unsigned width, channels;
    snd_pcm_uframes_t buffer, period;
    uint8_t *buf;
    uint64_t xruns;
    struct timespec reported;
    size_t lost; // Capture frames dropped by an overrun and not yet replaced by silence.
} pcm;

typedef struct {
    opennmsmodem_source base;
    pcm p;
    long seen;
    bool paced;           // The ALSA null PCM: it returns frames at once, so reads follow the monotonic clock instead.
    bool started;         // paced: next holds the schedule.
    struct timespec next; // paced: end of the block being read.
} alsa_source;

typedef struct {
    opennmsmodem_sink base;
    pcm p;
    long target;
    double mean;
    bool primed, was_keyed;
} alsa_sink;

static const char *what(const pcm *p) {
    return p->capture ? "capture" : "playback";
}

static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double) t.tv_sec + (double) t.tv_nsec * 1e-9;
}

// Names that can reach whatever the default device is, or a card nobody named.
static const char *name_problem(const char *name) {
    static const char *const servers[] = {"default", "pulse", "pipewire", "jack"};
    static const char *const need_card[] = {"hw", "plughw", "dmix", "dshare"};
    const char *colon = strchr(name, ':');
    size_t base = colon ? (size_t) (colon - name) : strlen(name);
    if (!base || memchr(name, '.', base))
        return "not a PCM name";
    for (size_t i = 0; i < 4; i++)
        if (strlen(servers[i]) == base && !strncmp(name, servers[i], base))
            return "it can route to whatever the default device is";
    if (base >= 10 && !strncmp(name, "sysdefault", 10))
        return "it can route to whatever the default device is";
    if (!colon || !colon[1])
        for (size_t i = 0; i < 4; i++)
            if (strlen(need_card[i]) == base && !strncmp(name, need_card[i], base))
                return "it takes the default card; name it (for example plughw:CARD=Device,DEV=0)";
    return NULL;
}

static bool pcm_open(pcm *p, const char *name, bool capture, char *err) {
    memset(p, 0, sizeof *p);
    p->capture = capture;
    p->name = strdup(name);
    if (!p->name)
        abort();
    int r = snd_pcm_open(&p->pcm, name, capture ? SND_PCM_STREAM_CAPTURE : SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
    if (r < 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: %s", what(p), name, snd_strerror(r));
        free(p->name);
        p->name = NULL;
        return false;
    }
    return true;
}

static void pcm_close(pcm *p) {
    if (p->pcm) {
        snd_pcm_drop(p->pcm);
        snd_pcm_close(p->pcm);
    }
    free(p->name);
    free(p->buf);
    memset(p, 0, sizeof *p);
}

static int pcm_card(pcm *p) {
    snd_pcm_info_t *info;
    snd_pcm_info_alloca(&info);
    if (snd_pcm_info(p->pcm, info) < 0)
        return -1;
    return snd_pcm_info_get_card(info);
}

#define TRY(call)                                                                                                                                              \
    do {                                                                                                                                                       \
        int r_ = (call);                                                                                                                                       \
        if (r_ < 0) {                                                                                                                                          \
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: %s: %s", what(p), p->name, #call, snd_strerror(r_));                                            \
            return false;                                                                                                                                      \
        }                                                                                                                                                      \
    } while (0)

static bool pcm_setup(pcm *p, snd_pcm_uframes_t want, char *err) {
    snd_pcm_hw_params_t *hw;
    snd_pcm_sw_params_t *sw;
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_sw_params_alloca(&sw);
    TRY(snd_pcm_hw_params_any(p->pcm, hw));
    TRY(snd_pcm_hw_params_set_access(p->pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED));
    static const snd_pcm_format_t codes[] = {SND_PCM_FORMAT_S16_LE, SND_PCM_FORMAT_S32_LE, SND_PCM_FORMAT_FLOAT_LE};
    int found = -1;
    for (int i = 0; i < 3 && found < 0; i++)
        if (snd_pcm_hw_params_test_format(p->pcm, hw, codes[i]) >= 0)
            found = i;
    if (found < 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: no S16_LE, S32_LE or FLOAT_LE sample format", what(p), p->name);
        return false;
    }
    TRY(snd_pcm_hw_params_set_format(p->pcm, hw, codes[found]));
    unsigned channels = 1;
    TRY(snd_pcm_hw_params_set_channels_near(p->pcm, hw, &channels));
    if (snd_pcm_hw_params_set_rate(p->pcm, hw, OPENNMSMODEM_AUDIO_RATE, 0) < 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: the device cannot run at %d Hz (a plughw: PCM lets ALSA convert the rate)", what(p), p->name,
                 OPENNMSMODEM_AUDIO_RATE);
        return false;
    }
    snd_pcm_uframes_t period = PERIOD, buffer = want;
    int dir = 0;
    TRY(snd_pcm_hw_params_set_period_size_near(p->pcm, hw, &period, &dir));
    if (snd_pcm_hw_params_set_buffer_size_min(p->pcm, hw, &buffer) < 0)
        buffer = want;
    TRY(snd_pcm_hw_params_set_buffer_size_near(p->pcm, hw, &buffer));
    TRY(snd_pcm_hw_params(p->pcm, hw));
    unsigned rate = 0;
    TRY(snd_pcm_hw_params_get_rate(hw, &rate, &dir));
    TRY(snd_pcm_hw_params_get_channels(hw, &channels));
    TRY(snd_pcm_hw_params_get_period_size(hw, &period, &dir));
    TRY(snd_pcm_hw_params_get_buffer_size(hw, &buffer));
    if (rate != OPENNMSMODEM_AUDIO_RATE) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: ALSA did not set %d Hz", what(p), p->name, OPENNMSMODEM_AUDIO_RATE);
        return false;
    }
    TRY(snd_pcm_sw_params_current(p->pcm, sw));
    TRY(snd_pcm_sw_params_set_avail_min(p->pcm, sw, period));
    if (!p->capture) {
        snd_pcm_uframes_t start = PLAYBACK_START > period ? PLAYBACK_START : period;
        if (start > buffer)
            start = buffer;
        TRY(snd_pcm_sw_params_set_start_threshold(p->pcm, sw, start));
    }
    TRY(snd_pcm_sw_params(p->pcm, sw));
    if (p->capture)
        TRY(snd_pcm_start(p->pcm));
    p->format = (fmt) found;
    p->width = found == FMT_S16 ? 2 : 4;
    p->channels = channels;
    p->buffer = buffer;
    p->period = period;
    p->buf = malloc((size_t) OPENNMSMODEM_AUDIO_BLOCK * 4 * p->width * p->channels);
    if (!p->buf)
        abort();
    opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_INFO, "alsa %s \"%s\": %s, %u channel(s), %d Hz, period %lu, buffer %lu frames", what(p), p->name,
                                snd_pcm_format_name(codes[found]), channels, OPENNMSMODEM_AUDIO_RATE, (unsigned long) period, (unsigned long) buffer);
    return true;
}

static double ts_s(const snd_htimestamp_t *t) {
    return (double) t->tv_sec + (double) t->tv_nsec * 1e-9;
}

// Capture frames an overrun drops: the full buffer, discarded by the recovery, plus everything since the overrun.
static size_t overrun_frames(pcm *p) {
    snd_pcm_status_t *st;
    snd_pcm_status_alloca(&st);
    double gap = 0.0;
    if (snd_pcm_status(p->pcm, st) == 0) {
        snd_htimestamp_t at, now;
        snd_pcm_status_get_trigger_htstamp(st, &at);
        snd_pcm_status_get_htstamp(st, &now);
        double d = ts_s(&now) - ts_s(&at);
        if (ts_s(&at) > 0.0 && d > 0.0 && d < 60.0)
            gap = d;
    }
    double f = (double) p->buffer + gap * OPENNMSMODEM_AUDIO_RATE;
    return f > (double) LOST_MAX ? LOST_MAX : (size_t) f;
}

static bool pcm_recover(pcm *p, int e, char *err) {
    if (e == -EINTR)
        return true;
    size_t lost = p->capture && (e == -EPIPE || e == -ESTRPIPE) ? overrun_frames(p) : 0;
    int r = snd_pcm_recover(p->pcm, e, 1);
    if (r < 0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: %s; recovery failed: %s", what(p), p->name, snd_strerror(e), snd_strerror(r));
        return false;
    }
    if (p->capture) {
        // A capture PCM left prepared delivers nothing; a device that already started on its own is fine as it is.
        r = snd_pcm_start(p->pcm);
        if (r < 0 && snd_pcm_state(p->pcm) != SND_PCM_STATE_RUNNING) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: %s; restart failed: %s", what(p), p->name, snd_strerror(e), snd_strerror(r));
            return false;
        }
    }
    p->lost = OPENNMSMODEM_MIN(p->lost + lost, (size_t) LOST_MAX);
    p->xruns++;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (p->xruns == 1 || t.tv_sec - p->reported.tv_sec >= 1) {
        p->reported = t;
        const char *kind = e == -ESTRPIPE ? "suspended" : p->capture ? "overrun" : "underrun";
        opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_SAY, "alsa %s \"%s\": %s, recovered (%llu so far)", what(p), p->name, kind,
                                    (unsigned long long) p->xruns);
    }
    return true;
}

static bool pcm_wait(pcm *p, double until, const char *doing, char *err) {
    double left = until - now_s();
    if (left <= 0.0) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: %s: timed out", what(p), p->name, doing);
        return false;
    }
    int ms = (int) (left * 1000.0);
    if (ms > POLL_MS)
        ms = POLL_MS;
    if (ms < 1)
        ms = 1;
    int r = snd_pcm_wait(p->pcm, ms);
    if (r < 0)
        return pcm_recover(p, r, err);
    switch (snd_pcm_state(p->pcm)) {
        case SND_PCM_STATE_XRUN:
            return pcm_recover(p, -EPIPE, err);
        case SND_PCM_STATE_SUSPENDED:
            return pcm_recover(p, -ESTRPIPE, err);
        case SND_PCM_STATE_DISCONNECTED:
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA %s %s: device disconnected", what(p), p->name);
            return false;
        default:
            return true;
    }
}

// Capture sample at full scale ±1.0, with the full resolution of the device format.
static double get(const uint8_t *f, fmt format) {
    switch (format) {
        case FMT_S16:
            return (double) (int16_t) (f[0] | f[1] << 8) / 32768.0;
        case FMT_S32: {
            int32_t v = (int32_t) ((uint32_t) f[0] | (uint32_t) f[1] << 8 | (uint32_t) f[2] << 16 | (uint32_t) f[3] << 24);
            return (double) v / 2147483648.0;
        }
        default: {
            float v;
            memcpy(&v, f, 4);
            return v == v ? opennmsmodem_audio_clamp((double) v, -1.0, 1.0) : 0.0;
        }
    }
}

static void put(uint8_t *f, fmt format, int16_t v) {
    switch (format) {
        case FMT_S16:
            f[0] = (uint8_t) v;
            f[1] = (uint8_t) ((uint16_t) v >> 8);
            break;
        case FMT_S32: {
            uint32_t w = (uint32_t) (int32_t) v << 16;
            for (int i = 0; i < 4; i++)
                f[i] = (uint8_t) (w >> (8 * i));
            break;
        }
        default: {
            float x = (float) ((double) v / 32768.0);
            memcpy(f, &x, 4);
            break;
        }
    }
}

// Source.

// Holds a paced source to one block per block duration of the monotonic clock.
static void src_pace(alsa_source *a, size_t n) {
    if (!a->started) {
        clock_gettime(CLOCK_MONOTONIC, &a->next);
        a->started = true;
    }
    a->next.tv_nsec += (long) (n * 1000000000ULL / OPENNMSMODEM_AUDIO_RATE);
    while (a->next.tv_nsec >= 1000000000L) {
        a->next.tv_nsec -= 1000000000L;
        a->next.tv_sec++;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    // After a long stall (suspend, debugger) restart the schedule rather than running blocks back to back.
    if (now.tv_sec > a->next.tv_sec + 1)
        a->next = now;
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &a->next, NULL) == EINTR) {
    }
}

static bool src_read(opennmsmodem_source *s, double *x, size_t n, char *err) {
    alsa_source *a = (alsa_source *) s;
    pcm *p = &a->p;
    // Frames lost in an overrun come first as silence, so the sample count keeps pace with the device clock.
    size_t z = OPENNMSMODEM_MIN(p->lost, n);
    p->lost -= z;
    for (size_t i = 0; i < z; i++)
        x[i] = 0.0;
    x += z;
    n -= z;
    size_t frame = p->width * p->channels, got = 0;
    double until = now_s() + OPENNMSMODEM_AUDIO_TIMEOUT_MS / 1000.0;
    while (got < n) {
        snd_pcm_sframes_t r = snd_pcm_readi(p->pcm, p->buf + got * frame, n - got);
        if (r > 0)
            got += (size_t) r;
        else if (r == 0 || r == -EAGAIN) {
            if (!pcm_wait(p, until, "capture (no audio)", err))
                return false;
        } else if (!pcm_recover(p, (int) r, err))
            return false;
    }
    for (size_t i = 0; i < n; i++)
        x[i] = get(p->buf + i * frame, p->format);
    if (a->paced)
        src_pace(a, n + z);
    return true;
}

static long src_backlog(opennmsmodem_source *s) {
    alsa_source *a = (alsa_source *) s;
    if (a->paced)
        return 0;
    snd_pcm_sframes_t v = snd_pcm_avail(a->p.pcm);
    a->seen = v >= 0 ? (long) v : -1;
    return a->seen;
}

static long src_lag(opennmsmodem_source *s) {
    alsa_source *a = (alsa_source *) s;
    if (a->paced)
        return 0;
    snd_pcm_sframes_t avail, delay;
    if (snd_pcm_avail_delay(a->p.pcm, &avail, &delay) < 0)
        return -1;
    long seen = a->seen >= 0 ? a->seen : (long) avail;
    long lag = (long) delay - seen;
    return lag > 0 ? lag : 0;
}

static void src_free(opennmsmodem_source *s) {
    alsa_source *a = (alsa_source *) s;
    pcm_close(&a->p);
    free(a);
}

static const opennmsmodem_source_ops source_ops = {src_read, src_backlog, src_lag, src_free};

// Sink.

static bool sink_put(alsa_sink *a, const int16_t *v, size_t n, char *err) {
    pcm *p = &a->p;
    size_t frame = p->width * p->channels;
    for (size_t i = 0; i < n; i++)
        for (unsigned c = 0; c < p->channels; c++)
            put(p->buf + i * frame + c * p->width, p->format, v[i]);
    size_t off = 0;
    double until = now_s() + OPENNMSMODEM_AUDIO_TIMEOUT_MS / 1000.0;
    while (off < n) {
        snd_pcm_sframes_t r = snd_pcm_writei(p->pcm, p->buf + off * frame, n - off);
        if (r > 0)
            off += (size_t) r;
        else if (r == 0 || r == -EAGAIN) {
            if (!pcm_wait(p, until, "playback (device not draining)", err))
                return false;
        } else if (!pcm_recover(p, (int) r, err))
            return false;
    }
    return true;
}

static bool sink_silence(alsa_sink *a, size_t n, char *err) {
    static const int16_t zero[OPENNMSMODEM_AUDIO_BLOCK];
    while (n) {
        size_t k = n < OPENNMSMODEM_AUDIO_BLOCK ? n : OPENNMSMODEM_AUDIO_BLOCK;
        if (!sink_put(a, zero, k, err))
            return false;
        n -= k;
    }
    return true;
}

static long sink_delay(alsa_sink *a) {
    snd_pcm_sframes_t d;
    if (snd_pcm_delay(a->p.pcm, &d) < 0)
        return -1;
    return (long) d;
}

static bool sink_write(opennmsmodem_sink *s, const double *x, size_t n, bool keyed, char *err) {
    alsa_sink *a = (alsa_sink *) s;
    if (!a->primed) {
        a->primed = true;
        if (!sink_silence(a, (size_t) a->target, err))
            return false;
    }
    // Without rate matching the playback clock drifts against the capture clock; the queue is pulled back towards its
    // target only while the transmitter is off, by dropping or adding a block of silence.
    long d = sink_delay(a);
    bool silent = !keyed && !a->was_keyed;
    a->was_keyed = keyed;
    if (silent && d > a->target + 2 * (long) n)
        return true;
    int16_t v[OPENNMSMODEM_AUDIO_BLOCK];
    for (size_t off = 0; off < n;) {
        size_t k = n - off < OPENNMSMODEM_AUDIO_BLOCK ? n - off : OPENNMSMODEM_AUDIO_BLOCK;
        for (size_t i = 0; i < k; i++)
            v[i] = opennmsmodem_audio_quantize(x[off + i]);
        if (!sink_put(a, v, k, err))
            return false;
        off += k;
    }
    if (silent && d >= 0 && d < a->target - (long) n && !sink_silence(a, n, err))
        return false;
    d = sink_delay(a);
    if (d >= 0)
        a->mean = a->mean < 0.0 ? (double) d : a->mean + ((double) d - a->mean) / MEAN_BLOCKS;
    return true;
}

static long sink_latency(opennmsmodem_sink *s) {
    alsa_sink *a = (alsa_sink *) s;
    return a->mean < 0.0 ? a->target : lround(a->mean);
}

static void sink_free(opennmsmodem_sink *s) {
    alsa_sink *a = (alsa_sink *) s;
    pcm_close(&a->p);
    free(a);
}

static const opennmsmodem_sink_ops sink_ops = {sink_write, sink_latency, sink_free, NULL, NULL};

static bool check_playback(alsa_sink *a, const char *name, bool radio, char *err) {
    int card = pcm_card(&a->p);
    snd_pcm_type_t type = snd_pcm_type(a->p.pcm);
    if (!radio) {
        if (strcmp(name, "null") || type != SND_PCM_TYPE_NULL) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR,
                     "refusing ALSA playback to \"%s\": without --radio only the ALSA null PCM is allowed (a real radio interface "
                     "needs --radio)",
                     name);
            return false;
        }
        return true;
    }
    const char *why = name_problem(name);
    if (why) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "refusing ALSA playback to \"%s\": %s", name, why);
        return false;
    }
    if (card < 0 && type != SND_PCM_TYPE_NULL) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR,
                 "refusing ALSA playback to \"%s\": it does not end at a sound card (sound servers and external plugins can route "
                 "anywhere)",
                 name);
        return false;
    }
    return true;
}

static bool alsa_open(const opennmsmodem_audio_params *params, opennmsmodem_source **src, opennmsmodem_sink **sink, char *err) {
    const char *capture = params->capture, *playback = params->playback;
    bool radio = params->radio;
    unsigned tx_buffer_ms = params->tx_buffer_ms;
    *src = NULL;
    *sink = NULL;
    alsa_sink *k = NULL;
    if (playback) {
        if (radio) {
            const char *why = name_problem(playback);
            if (why) {
                snprintf(err, OPENNMSMODEM_AUDIO_ERR, "refusing ALSA playback to \"%s\": %s", playback, why);
                return false;
            }
        }
        k = calloc(1, sizeof *k);
        if (!k)
            abort();
        k->base.ops = &sink_ops;
        k->target = (long) tx_buffer_ms * OPENNMSMODEM_AUDIO_RATE / 1000;
        k->mean = -1.0;
        if (!pcm_open(&k->p, playback, false, err) || !check_playback(k, playback, radio, err) || !pcm_setup(&k->p, (snd_pcm_uframes_t) (4 * k->target), err)) {
            pcm_close(&k->p);
            free(k);
            return false;
        }
        if ((long) k->p.buffer < 2 * k->target) {
            snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA playback \"%s\": the device buffers at most %lu ms, --tx-buffer-ms %u needs %u ms", playback,
                     (unsigned long) (k->p.buffer * 1000 / OPENNMSMODEM_AUDIO_RATE), tx_buffer_ms, 2 * tx_buffer_ms);
            pcm_close(&k->p);
            free(k);
            return false;
        }
    }
    alsa_source *s = calloc(1, sizeof *s);
    if (!s)
        abort();
    s->base.ops = &source_ops;
    s->seen = -1;
    if (!pcm_open(&s->p, capture, true, err) || !pcm_setup(&s->p, CAPTURE_BUFFER, err)) {
        pcm_close(&s->p);
        free(s);
        if (k) {
            pcm_close(&k->p);
            free(k);
        }
        return false;
    }
    // Start from fresh capture: whatever accumulated while the devices were being opened is skipped.
    snd_pcm_sframes_t old = snd_pcm_avail(s->p.pcm);
    for (; old >= OPENNMSMODEM_AUDIO_BLOCK; old -= OPENNMSMODEM_AUDIO_BLOCK) {
        double tmp[OPENNMSMODEM_AUDIO_BLOCK];
        if (!src_read(&s->base, tmp, OPENNMSMODEM_AUDIO_BLOCK, err))
            break;
    }
    // The null PCM has no clock of its own: pace it like --audio null, or the loop runs as fast as the CPU allows.
    s->paced = snd_pcm_type(s->p.pcm) == SND_PCM_TYPE_NULL;
    *src = &s->base;
    *sink = k ? &k->base : NULL;
    return true;
}

// Names already reported by one listing, so a device found both as a PCM hint and as a sound card is reported once.
typedef struct {
    char **names;
    size_t count;
    size_t cap;
} seen_names;

// Records name; returns false when it was already recorded.
static bool seen_add(seen_names *sn, const char *name) {
    for (size_t i = 0; i < sn->count; i++)
        if (!strcmp(sn->names[i], name))
            return false;
    if (sn->count == sn->cap) {
        size_t cap = sn->cap ? 2 * sn->cap : 32;
        char **grown = realloc(sn->names, cap * sizeof *grown);
        if (!grown)
            abort();
        sn->names = grown;
        sn->cap = cap;
    }
    char *copy = strdup(name);
    if (!copy)
        abort();
    sn->names[sn->count++] = copy;
    return true;
}

static void seen_free(seen_names *sn) {
    for (size_t i = 0; i < sn->count; i++)
        free(sn->names[i]);
    free(sn->names);
}

// Reports the PCM devices that the ALSA configuration names (default, sysdefault, front, plug and so on).
static void list_hints(bool capture, opennmsmodem_audio_list_fn emit, void *ctx, seen_names *sn, bool *ok) {
    void **hints;
    *ok = snd_device_name_hint(-1, "pcm", &hints) >= 0;
    if (!*ok)
        return;
    for (void **h = hints; *h; h++) {
        char *name = snd_device_name_get_hint(*h, "NAME");
        char *desc = snd_device_name_get_hint(*h, "DESC");
        char *io = snd_device_name_get_hint(*h, "IOID");
        bool fits = !io || !strcmp(io, capture ? "Input" : "Output");
        if (name && fits && seen_add(sn, name)) {
            if (desc) {
                for (char *c = desc; *c; c++)
                    if (*c == '\n')
                        *c = ' ';
            }
            emit(ctx, name, desc);
        }
        free(name);
        free(desc);
        free(io);
    }
    snd_device_name_free_hint(hints);
}

// Reports every device of every sound card the kernel has (hw: and plughw:), also those the configuration does not name.
static void list_cards(bool capture, opennmsmodem_audio_list_fn emit, void *ctx, seen_names *sn) {
    snd_pcm_stream_t stream = capture ? SND_PCM_STREAM_CAPTURE : SND_PCM_STREAM_PLAYBACK;
    for (int card = -1; snd_card_next(&card) >= 0 && card >= 0;) {
        char ctl_name[32];
        snprintf(ctl_name, sizeof ctl_name, "hw:%d", card);
        snd_ctl_t *ctl;
        if (snd_ctl_open(&ctl, ctl_name, 0) < 0)
            continue;
        char *id = NULL;
        char *card_name = NULL;
        snd_card_get_name(card, &card_name);
        snd_ctl_card_info_t *info;
        snd_ctl_card_info_alloca(&info);
        if (snd_ctl_card_info(ctl, info) == 0 && snd_ctl_card_info_get_id(info)) {
            id = strdup(snd_ctl_card_info_get_id(info));
            if (!id)
                abort();
        }
        for (int dev = -1; snd_ctl_pcm_next_device(ctl, &dev) >= 0 && dev >= 0;) {
            snd_pcm_info_t *pinfo;
            snd_pcm_info_alloca(&pinfo);
            snd_pcm_info_set_device(pinfo, (unsigned) dev);
            snd_pcm_info_set_subdevice(pinfo, 0);
            snd_pcm_info_set_stream(pinfo, stream);
            if (snd_ctl_pcm_info(ctl, pinfo) < 0)
                continue;
            static const char *const prefixes[] = {"plughw", "hw"};
            for (size_t k = 0; k < 2; k++) {
                char name[128];
                char desc[256];
                if (id)
                    snprintf(name, sizeof name, "%s:CARD=%s,DEV=%d", prefixes[k], id, dev);
                else
                    snprintf(name, sizeof name, "%s:%d,%d", prefixes[k], card, dev);
                if (!seen_add(sn, name))
                    continue;
                snprintf(desc, sizeof desc, "%s, %s%s", card_name ? card_name : "sound card", snd_pcm_info_get_name(pinfo),
                         k == 0 ? " (with format conversion)" : " (direct)");
                emit(ctx, name, desc);
            }
        }
        free(id);
        free(card_name);
        snd_ctl_close(ctl);
    }
}

static bool alsa_list(bool capture, opennmsmodem_audio_list_fn emit, void *ctx, char *err) {
    seen_names sn = {0};
    bool ok;
    list_hints(capture, emit, ctx, &sn, &ok);
    list_cards(capture, emit, ctx, &sn);
    bool any = sn.count > 0;
    seen_free(&sn);
    if (!ok && !any) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "ALSA: cannot enumerate the PCM devices");
        return false;
    }
    return true;
}

const opennmsmodem_audio_driver opennmsmodem_linux_driver_alsa = {
    .name = "alsa",
    .summary = "ALSA sound card (PCM names such as plughw:CARD=Device,DEV=0)",
    .list = alsa_list,
    .open = alsa_open,
};
