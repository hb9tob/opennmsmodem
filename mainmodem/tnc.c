/// @file tnc.c
/// @brief TNC: translates host commands into station calls and station reports into host responses.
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

#include "tnc.h"

#include <math.h>
#include <stdarg.h>
#include <time.h>

#include "fft.h"
#include "log.h"
#include "opennmsmodem_port_system.h"

#define REGISTERED_AFTER (5 * OPENNMSMODEM_SECOND)
#define ALIVE_EVERY (60 * OPENNMSMODEM_SECOND)
#define HOST_INPUTS_PER_CALL 32
#define KISS_FRAMES_PER_CALL 16
#if OPENNMSMODEM_HAVE_GUI
#define METER_EVERY_S 0.1      // Period of the METER and SPECTRUM lines for the GUI.
#define CPU_WINDOW_S 1.0       // Window over which the CPU load is measured.
#define SPEC_N 2048            // FFT size of the spectrum display: 23.4 Hz per bin at 48 kHz.
#define SPEC_HOP 1024          // A new spectrum frame every this many capture samples.
#define SPEC_BINS 128          // Bins from 0 Hz upwards, covering about 0 to 3000 Hz.
#define SPEC_WEIGHT 0.3        // Weight of the newest frame in the averaged spectrum.
#define SPEC_FLOOR_DB (-120.0) // Lowest level reported in the spectrum line.
#endif
#define LOG_WINDOW_S 1.0        // Length of the window of a log limiter, in seconds.
#define LOG_LINES_PER_WINDOW 10 // Lines a log limiter lets through in each window.

// Limits one kind of log line to LOG_LINES_PER_WINDOW lines per LOG_WINDOW_S; the lines over the limit are counted and
// reported by one summary line when the window ends.
typedef struct {
    const char *name; // Kind of line, named in the summary.
    double start;     // Monotonic start of the current window, 0 before the first line.
    unsigned used;    // Lines let through in the current window.
    unsigned dropped; // Lines suppressed in the current window.
} log_limit;

#if OPENNMSMODEM_HAVE_GUI
// Averaged spectrum of an audio stream (the capture audio or the audio sent).
typedef struct {
    double ring[SPEC_N];   // Last SPEC_N samples; the oldest one is at pos.
    size_t pos;            // Next write position of ring.
    size_t since;          // Samples since the last spectrum frame.
    double avg[SPEC_BINS]; // Averaged power of each bin.
    bool ready;            // avg holds at least one frame.
} spectrum;
#endif // OPENNMSMODEM_HAVE_GUI

struct opennmsmodem_tnc {
    opennmsmodem_station *station;
    opennmsmodem_host *host;
    opennmsmodem_kiss_server *kiss;
    bool echo;
    bool keyed;
    bool forced_off;
    opennmsmodem_time alive_at;
    opennmsmodem_time registered_at;
    bool has_deferred;
    bool deferred_invalid;
    char deferred[5][OPENNMSMODEM_CALL_MAX];
    size_t ndeferred;
    uint32_t saved_retries;
#if OPENNMSMODEM_HAVE_GUI
    bool gui; // The command client asked for the GUI lines (NMSGUI ON); VARA sends none of them.
#endif
    bool linked;           // CONNECTED was reported and the link has not ended since.
    bool quiet_drop;       // The next end of link is not reported: LISTEN changed during an HF link.
    bool owe_disconnected; // A link ended without DISCONNECTED; DISCONNECT or ABORT reports it.
    bool owe_cq_ok;        // VARA FM answers an accepted CQFRAME with OK once the frame is keyed (after PTT ON).
    bool has_idle_calls;   // A MYCALL taken while a broadcast was on the air, applied once the station is idle.
    char idle_calls[5][OPENNMSMODEM_CALL_MAX];
    size_t nidle_calls;
    bool busy;
    bool tune_by_host;
    opennmsmodem_time tune_until;
#if OPENNMSMODEM_HAVE_GUI
    double meter_next; // Monotonic time of the next METER line.
    double cpu_wall0;  // Start of the CPU measurement window (monotonic seconds).
    double cpu_time0;  // Process CPU time at cpu_wall0 (seconds).
    double cpu_pct;    // CPU load of the process over the last window, in percent of one core.
    bool has_sn;       // An S/N report is current.
    double sn;         // Last S/N report in dB.
    spectrum rx_spec;  // Spectrum of the capture audio.
    spectrum tx_spec;  // Spectrum of the audio the modem sends.
#endif
    log_limit lim_trace; // Limiter of the engine trace lines.
    log_limit lim_kiss;  // Limiter of the KISS overflow lines.
    log_limit lim_wrong; // Limiter of the echo of rejected host commands and of their WRONG answers.
};

static double mono_s(void) {
    return 1e-9 * (double) opennmsmodem_system_mono_ns();
}

static void echo(const opennmsmodem_tnc *t, const char *s) {
    if (t->echo || opennmsmodem_log_to_file())
        opennmsmodem_log_line(t->echo, "%10.3f %s", (double) opennmsmodem_station_now(t->station) / (double) OPENNMSMODEM_SECOND, s);
}

// Starts a new window once the current one has ended and reports the lines the ended window suppressed.
static void limit_roll(const opennmsmodem_tnc *t, log_limit *l, double now) {
    if (l->start != 0.0 && now - l->start < LOG_WINDOW_S)
        return;
    unsigned dropped = l->dropped;
    l->start = now;
    l->used = 0;
    l->dropped = 0;
    if (dropped) {
        char b[96];
        snprintf(b, sizeof b, "  %u %s lines suppressed", dropped, l->name);
        echo(t, b);
    }
}

// Whether the next line of this kind may be logged; a line over the limit is counted and not logged.
static bool limit_allow(const opennmsmodem_tnc *t, log_limit *l) {
    limit_roll(t, l, mono_s());
    if (l->used >= LOG_LINES_PER_WINDOW) {
        l->dropped++;
        return false;
    }
    l->used++;
    return true;
}

// Ends the window of every limiter that has run out, so a summary is logged even when no further line of that kind
// arrives.
static void limit_tick(opennmsmodem_tnc *t) {
    double now = mono_s();
    limit_roll(t, &t->lim_trace, now);
    limit_roll(t, &t->lim_kiss, now);
    limit_roll(t, &t->lim_wrong, now);
}

static void trace(const opennmsmodem_tnc *t, log_limit *l, const char *s) {
    if (!limit_allow(t, l))
        return;
    char b[600];
    snprintf(b, sizeof b, "  %s", s);
    echo(t, b);
}

static void say(const opennmsmodem_tnc *t, const char *line) {
    char b[600];
    snprintf(b, sizeof b, "< %.596s", line);
    echo(t, b);
    opennmsmodem_host_line(t->host, line);
}

// Answers WRONG to the host; the echo of the answer is rate limited, the answer itself never is.
static void say_wrong(opennmsmodem_tnc *t) {
    if (limit_allow(t, &t->lim_wrong))
        say(t, "WRONG");
    else
        opennmsmodem_host_line(t->host, "WRONG");
}

#if OPENNMSMODEM_HAVE_GUI
// Averaged spectrum of the capture audio: a Hann-windowed FFT of the last SPEC_N samples, computed every SPEC_HOP
// samples and averaged with an exponential weight.
static void spectrum_frame(spectrum *sp) {
    cpx x[SPEC_N];
    for (size_t i = 0; i < SPEC_N; i++) {
        size_t k = (sp->pos + i) % SPEC_N;
        double w = 0.5 - 0.5 * cos(2.0 * M_PI * (double) i / (double) SPEC_N);
        x[i] = CMPLX(w * sp->ring[k], 0.0);
    }
    opennmsmodem_fft_run(opennmsmodem_fft_get(SPEC_N, false), x);
    for (size_t b = 0; b < SPEC_BINS; b++) {
        double p = creal(x[b]) * creal(x[b]) + cimag(x[b]) * cimag(x[b]);
        sp->avg[b] = sp->ready ? sp->avg[b] + SPEC_WEIGHT * (p - sp->avg[b]) : p;
    }
    sp->ready = true;
}

static void spectrum_push(spectrum *sp, const double *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        sp->ring[sp->pos] = in[i];
        sp->pos = (sp->pos + 1) % SPEC_N;
        if (++sp->since == SPEC_HOP) {
            sp->since = 0;
            spectrum_frame(sp);
        }
    }
}

// SPECTRUM <n> <dB 0> ... <dB n-1> (received audio) or TXSPECTRUM <n> ... (audio the modem sends): the averaged
// spectrum in whole dB relative to full scale (a full-scale sine reads 0 dB in its bin). Sent on the command port for
// the GUI only, like METER.
static void spectrum_line(const opennmsmodem_tnc *t, const char *name, const spectrum *sp) {
    char b[1024];
    size_t k = (size_t) snprintf(b, sizeof b, "%s %d", name, SPEC_BINS);
    double ref = 20.0 * log10((double) SPEC_N / 4.0);
    for (size_t i = 0; i < SPEC_BINS; i++) {
        double db = sp->ready ? 10.0 * log10(sp->avg[i] + 1e-30) - ref : SPEC_FLOOR_DB;
        db = OPENNMSMODEM_MIN(0.0, OPENNMSMODEM_MAX(SPEC_FLOOR_DB, db));
        k += (size_t) snprintf(b + k, sizeof b - k, " %ld", lround(db));
    }
    opennmsmodem_host_line(t->host, b);
}

// METER and SPECTRUM lines go to the host for the GUI only, after NMSGUI ON: VARA sends no such lines, so a host
// that did not ask for them never sees them. They are not echoed to the engine log, because they come several times a
// second.
static void meter_tick(opennmsmodem_tnc *t) {
    double wall = mono_s();
    if (wall < t->meter_next)
        return;
    t->meter_next = wall + METER_EVERY_S;
    double cpu = opennmsmodem_system_cpu_seconds();
    if (t->cpu_wall0 == 0.0) {
        t->cpu_wall0 = wall;
        t->cpu_time0 = cpu;
    } else if (wall - t->cpu_wall0 >= CPU_WINDOW_S) {
        t->cpu_pct = 100.0 * (cpu - t->cpu_time0) / (wall - t->cpu_wall0);
        t->cpu_wall0 = wall;
        t->cpu_time0 = cpu;
    }
    char sn[16] = "--";
    if (t->has_sn)
        snprintf(sn, sizeof sn, "%.1f", t->sn);
    if (!t->gui)
        return;
    char b[160];
    snprintf(b, sizeof b, "METER VU %.1f CPU %.1f AFC %.1f SN %s STATE %s", opennmsmodem_station_vu_take_db(t->station), t->cpu_pct,
             opennmsmodem_station_afc_hz(t->station), sn, opennmsmodem_station_state_name(t->station));
    opennmsmodem_host_line(t->host, b);
    // The spectrum shown is the one of the audio on the air: the sent audio while the transmitter is keyed.
    if (t->keyed)
        spectrum_line(t, "TXSPECTRUM", &t->tx_spec);
    else
        spectrum_line(t, "SPECTRUM", &t->rx_spec);
}

#endif // OPENNMSMODEM_HAVE_GUI

static void say_on_off(const opennmsmodem_tnc *t, const char *what, bool on) {
    char b[32];
    snprintf(b, sizeof b, "%s %s", what, on ? "ON" : "OFF");
    say(t, b);
}

opennmsmodem_tnc *opennmsmodem_tnc_new(opennmsmodem_station *station, opennmsmodem_host *host) {
    opennmsmodem_tnc *t = opennmsmodem_calloc(1, sizeof *t);
    t->station = station;
    t->host = host;
    t->alive_at = opennmsmodem_station_now(station) + ALIVE_EVERY;
    t->registered_at = OPENNMSMODEM_NO_TIME;
    t->lim_trace.name = "trace";
    t->lim_kiss.name = "KISS overflow";
    t->lim_wrong.name = "rejected command";
    return t;
}

void opennmsmodem_tnc_free(opennmsmodem_tnc *t) {
    if (!t)
        return;
    opennmsmodem_station_free(t->station);
    opennmsmodem_host_free(t->host);
    opennmsmodem_kiss_server_free(t->kiss);
    opennmsmodem_free(t);
}

void opennmsmodem_tnc_set_kiss(opennmsmodem_tnc *t, opennmsmodem_kiss_server *k) {
    t->kiss = k;
    if (!opennmsmodem_station_kiss_rx_follows_clients(t->station))
        opennmsmodem_station_set_kiss_rx(t->station, true);
}

void opennmsmodem_tnc_set_echo(opennmsmodem_tnc *t, bool on) {
    t->echo = on;
}

bool opennmsmodem_tnc_keyed(const opennmsmodem_tnc *t) {
    return t->keyed;
}

opennmsmodem_station *opennmsmodem_tnc_station(opennmsmodem_tnc *t) {
    return t->station;
}

void opennmsmodem_tnc_force_ptt_off(opennmsmodem_tnc *t, bool off) {
    if (off != t->forced_off) {
        t->forced_off = off;
        if (t->keyed)
            say_on_off(t, "PTT", !off);
    }
}

static void report_busy(opennmsmodem_tnc *t, bool on) {
    t->busy = on;
    say_on_off(t, "BUSY", on);
}

static void toggle_busy(opennmsmodem_tnc *t) {
    report_busy(t, !t->busy);
}

// The data port stops reading while the transmit buffer is full, with or without a link, so the host is slowed down
// by TCP instead of losing data.
static void hold_data(opennmsmodem_tnc *t) {
    opennmsmodem_host_hold_data(t->host, opennmsmodem_station_buffered(t->station) >= OPENNMSMODEM_TX_RING_BYTES);
}

static bool stop_tune(opennmsmodem_tnc *t) {
    t->tune_by_host = false;
    return opennmsmodem_station_tune(t->station, false);
}

static double set_drive(opennmsmodem_tnc *t, double db) {
    db = opennmsmodem_round_even(opennmsmodem_clamp(db, OPENNMSMODEM_DRIVE_MIN_DB, 0.0));
    opennmsmodem_station_set_drive(t->station, db);
    return db;
}

static void set_mycalls(opennmsmodem_tnc *t, char calls[][OPENNMSMODEM_CALL_MAX], size_t n) {
    opennmsmodem_host_settings h = *opennmsmodem_station_host(t->station);
    h.nmycalls = n;
    for (size_t i = 0; i < n; i++)
        snprintf(h.mycalls[i], OPENNMSMODEM_CALL_MAX, "%s", calls[i]);
    if (opennmsmodem_station_reconfigure(t->station, &h))
        t->registered_at = opennmsmodem_station_now(t->station) + REGISTERED_AFTER;
}

static void set_chat(opennmsmodem_tnc *t, bool on) {
    opennmsmodem_host_settings h = *opennmsmodem_station_host(t->station);
    h.chat = on;
    if (!opennmsmodem_station_reconfigure(t->station, &h))
        opennmsmodem_station_update(t->station, &h);
}

static void host_dropped(opennmsmodem_tnc *t) {
#if OPENNMSMODEM_HAVE_GUI
    t->gui = false;
#endif
    t->owe_cq_ok = false;
    if (t->tune_by_host)
        stop_tune(t);
    opennmsmodem_station_set_listen(t->station, false);
    opennmsmodem_station_drop_link(t->station);
    set_chat(t, false);
}

// DISCONNECTED, with the MYCALL that was deferred during the link applied (or refused) around it.
static void report_disconnected(opennmsmodem_tnc *t) {
    bool had = t->has_deferred;
    t->has_deferred = false;
    t->owe_disconnected = false;
    if (had && t->deferred_invalid)
        say_wrong(t);
#if OPENNMSMODEM_HAVE_GUI
    t->has_sn = false;
#endif
    say(t, "DISCONNECTED");
    if (had && !t->deferred_invalid)
        set_mycalls(t, t->deferred, t->ndeferred);
}

static void registered(opennmsmodem_tnc *t) {
    const opennmsmodem_host_settings *h = opennmsmodem_station_host(t->station);
    char b[256] = "REGISTERED";
    if (h->registered)
        for (size_t i = 0; i < h->nmycalls; i++) {
            char p[64];
            opennmsmodem_printable(h->mycalls[i], p, sizeof p);
            size_t k = strlen(b);
            snprintf(b + k, sizeof b - k, " %s", p);
        }
    say(t, b);
}

static void pay_cq_ok(opennmsmodem_tnc *t) {
    if (t->owe_cq_ok) {
        t->owe_cq_ok = false;
        say(t, "OK");
    }
}

static void command(opennmsmodem_tnc *t, const opennmsmodem_command *c) {
    pay_cq_ok(t);
    bool idle = opennmsmodem_station_idle(t->station);
    bool ok = true;
    switch (c->kind) {
        case OPENNMSMODEM_CMD_CONNECT:
            ok = !opennmsmodem_station_ptt(t->station) && opennmsmodem_station_connect(t->station, c->mycall, c->remote, NULL, 0);
            break;
        case OPENNMSMODEM_CMD_CONNECT_VIA: {
            bool mine = false;
            for (size_t i = 0; i < c->nvias; i++)
                mine = mine || opennmsmodem_call_same(c->vias[i], c->mycall);
            if (opennmsmodem_station_vias(t->station) && idle && mine) {
                // VARA FM accepts a route through its own call and ends the attempt at once.
                say(t, "OK");
                say(t, "DISCONNECTED");
                return;
            }
            const char *v[2] = {c->vias[0], c->vias[1]};
            ok = opennmsmodem_station_vias(t->station) && !opennmsmodem_station_ptt(t->station) &&
                 opennmsmodem_station_connect(t->station, c->mycall, c->remote, v, c->nvias);
            break;
        }
        case OPENNMSMODEM_CMD_MYCALL:
            // Only a link defers MYCALL; a CQ or KISS frame on the air does not (VARA answers OK at once).
            if (!opennmsmodem_station_link_idle(t->station)) {
                t->has_deferred = true;
                t->deferred_invalid = c->invalid;
                t->ndeferred = c->ncalls;
                memcpy(t->deferred, c->calls, sizeof t->deferred);
                ok = false;
            } else if (!c->invalid && !idle) {
                t->has_deferred = false;
                t->has_idle_calls = true;
                t->nidle_calls = c->ncalls;
                memcpy(t->idle_calls, c->calls, sizeof t->idle_calls);
            } else if (!c->invalid) {
                t->has_deferred = false;
                t->has_idle_calls = false;
                char calls[5][OPENNMSMODEM_CALL_MAX];
                memcpy(calls, c->calls, sizeof calls);
                set_mycalls(t, calls, c->ncalls);
            } else {
                // VARA HF answers WRONG and then OK; VARA FM answers WRONG only.
                say_wrong(t);
                if (opennmsmodem_station_is_fm(t->station))
                    return;
            }
            break;
        case OPENNMSMODEM_CMD_CQFRAME:
            ok = idle && !(c->extra_args && !opennmsmodem_station_is_fm(t->station)) &&
                 opennmsmodem_station_cq_frame(t->station, c->remote, c->has_bw ? c->bw_word : NULL);
            if (ok && opennmsmodem_station_is_fm(t->station)) {
                t->owe_cq_ok = true;
                return;
            }
            break;
        case OPENNMSMODEM_CMD_DISCONNECT:
        case OPENNMSMODEM_CMD_ABORT:
            if (t->owe_disconnected) {
                say(t, "OK");
                report_disconnected(t);
                return;
            }
            // A link that LISTEN is still taking down ends with the DISCONNECTED the host now asks for.
            t->quiet_drop = false;
            if (c->kind == OPENNMSMODEM_CMD_DISCONNECT)
                opennmsmodem_station_disconnect(t->station);
            else
                opennmsmodem_station_abort(t->station);
            break;
        case OPENNMSMODEM_CMD_CHAT:
            if (!idle) {
                ok = false;
                break;
            }
            if (c->on)
                toggle_busy(t);
            set_chat(t, c->on && opennmsmodem_host_has_cmd_client(t->host) && opennmsmodem_host_has_data_client(t->host));
            if (c->on)
                opennmsmodem_station_set_listen(t->station, true);
            break;
        case OPENNMSMODEM_CMD_WINLINK:
        case OPENNMSMODEM_CMD_P2P:
            opennmsmodem_station_set_p2p(t->station, c->kind == OPENNMSMODEM_CMD_P2P);
            break;
        case OPENNMSMODEM_CMD_RETRIES: {
            opennmsmodem_host_settings h = *opennmsmodem_station_host(t->station);
            uint32_t cur = h.retries;
            bool set = false;
            uint32_t n = 0;
            if (!c->invalid && c->retries == 0 && t->saved_retries > 0) {
                set = true;
                n = t->saved_retries;
            } else if (!c->invalid && c->retries > 0) {
                t->saved_retries = cur;
                set = true;
                n = c->retries;
            }
            if (set) {
                h.retries = n;
                opennmsmodem_station_update(t->station, &h);
            }
            break;
        }
        case OPENNMSMODEM_CMD_LISTEN: {
            // VARA HF leaves the link without a word to the peer and reports DISCONNECTED only when the host next sends
            // DISCONNECT or ABORT; VARA FM keeps the link.
            opennmsmodem_station_set_listen(t->station, c->on);
            say(t, "OK");
            if (!opennmsmodem_station_is_fm(t->station) && !idle) {
                t->quiet_drop = t->linked;
                opennmsmodem_station_drop_link(t->station);
            }
            return;
        }
        case OPENNMSMODEM_CMD_COMPRESSION: {
            opennmsmodem_host_settings h = *opennmsmodem_station_host(t->station);
            h.compression = c->comp;
            opennmsmodem_station_update(t->station, &h);
            break;
        }
        case OPENNMSMODEM_CMD_BW:
            ok = idle && opennmsmodem_station_set_bw(t->station, c->bw);
            break;
        case OPENNMSMODEM_CMD_GATEWAY:
        case OPENNMSMODEM_CMD_CWID:
            ok = opennmsmodem_station_cwid_gateway(t->station);
            break;
        case OPENNMSMODEM_CMD_PUBLIC:
            break;
        case OPENNMSMODEM_CMD_TUNE_OFF:
            stop_tune(t);
            break;
        case OPENNMSMODEM_CMD_TUNE:
            say(t, "OK");
            if (c->drive == OPENNMSMODEM_DRIVE_OUT_OF_RANGE)
                return;
            if (c->drive == OPENNMSMODEM_DRIVE_DB)
                set_drive(t, (double) c->drive_db);
            if (!opennmsmodem_station_tuning(t->station) && opennmsmodem_station_tune(t->station, true)) {
                t->tune_by_host = true;
                t->tune_until = opennmsmodem_station_now(t->station) + OPENNMSMODEM_HOST_TUNE_LIMIT;
            }
            return;
        case OPENNMSMODEM_CMD_DRIVE_LEVEL:
            if (c->drive == OPENNMSMODEM_DRIVE_DB)
                set_drive(t, (double) c->drive_db);
            break;
        case OPENNMSMODEM_CMD_IGNORE_KISS_DCD:
            opennmsmodem_station_set_ignore_dcd(t->station, c->on);
            break;
        case OPENNMSMODEM_CMD_TUNE_QUERY: {
            char v[32], b[48];
            opennmsmodem_fmt_f64(round(opennmsmodem_station_drive(t->station)), v, sizeof v);
            snprintf(b, sizeof b, "TUNE %s", v);
            say(t, b);
            return;
        }
        case OPENNMSMODEM_CMD_CLEAN_TX_BUFFER:
            // VARA: BUFFEREMPTY when nothing waits. During an HF link the queue is cleared and OK is answered; VARA FM
            // keeps the queue and answers FAILED, as both do without a link.
            if (opennmsmodem_station_buffered(t->station) == 0)
                say(t, "CLEANTXBUFFER BUFFEREMPTY");
            else
                say(t, opennmsmodem_station_clear_tx(t->station) ? "CLEANTXBUFFER OK" : "CLEANTXBUFFER FAILED ");
            return;
        case OPENNMSMODEM_CMD_VERSION:
            say(t, opennmsmodem_station_version(t->station));
            return;
#if OPENNMSMODEM_HAVE_GUI
        case OPENNMSMODEM_CMD_GUI:
            t->gui = c->on;
            break;
#endif
    }
    if (ok)
        say(t, "OK");
    else
        say_wrong(t);
}

// Appends formatted text at *k, keeping *k within the buffer when the text is cut.
static void append(char *b, size_t cap, size_t *k, const char *fmt, ...) OPENNMSMODEM_PRINTF(4, 5);

static void append(char *b, size_t cap, size_t *k, const char *fmt, ...) {
    if (*k >= cap)
        return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b + *k, cap - *k, fmt, ap);
    va_end(ap);
    if (n > 0)
        *k = OPENNMSMODEM_MIN(*k + (size_t) n, cap - 1);
}

static void connected_line(const opennmsmodem_host_event *h, char *b, size_t cap) {
    char c1[64], c2[64];
    opennmsmodem_shown_call(h->caller, c1, sizeof c1);
    opennmsmodem_shown_call(h->answerer, c2, sizeof c2);
    size_t k = 0;
    b[0] = 0;
    append(b, cap, &k, "CONNECTED %s %s", c1, c2);
    if (h->nvias > 0) {
        append(b, cap, &k, " VIA");
        for (size_t i = 0; i < h->nvias; i++) {
            char v[64];
            opennmsmodem_shown_call(h->vias[i], v, sizeof v);
            append(b, cap, &k, " %s", v);
        }
    }
    if (!h->bw.fm) {
        static const unsigned hz[3] = {500, 2300, 2750};
        append(b, cap, &k, " %u", hz[h->bw.hf]);
    } else
        append(b, cap, &k, "%s", h->bw.fmbw == OPENNMSMODEM_FM_WIDE ? " WIDE" : " NARROW");
}

#if OPENNMSMODEM_HAVE_GUI
// Symbols of one frame for the GUI constellation display. An extension like METER and IND: it is sent on the command
// port, after NMSGUI ON only, without being echoed to the engine log.
// CONST <level> <bps> <snr dB> <n> for a received frame, TXCONST <level> <bps> nan <n> for a sent one, then n pairs
// <re> <im>, each scaled by 100 and rounded.
static void const_line(opennmsmodem_tnc *t, const opennmsmodem_report *r) {
    const opennmsmodem_cst *c = &r->cst;
    size_t cap = 96 + c->n * 16;
    char *b = opennmsmodem_malloc(cap);
    size_t k = r->tx ? (size_t) snprintf(b, cap, "TXCONST %zu %u nan %zu", r->level, c->bps, c->n)
                     : (size_t) snprintf(b, cap, "CONST %zu %u %.1f %zu", r->level, c->bps, r->snr_db, c->n);
    for (size_t i = 0; i < c->n && k + 16 < cap; i++)
        k += (size_t) snprintf(b + k, cap - k, " %ld %ld", lround(c->re[i] * 100.0), lround(c->im[i] * 100.0));
    opennmsmodem_host_line(t->host, b);
    opennmsmodem_free(b);
}

#endif // OPENNMSMODEM_HAVE_GUI

static void flush(opennmsmodem_tnc *t) {
    opennmsmodem_report r;
    while (opennmsmodem_station_pop(t->station, &r)) {
        char b[600];
        switch (r.kind) {
            case OPENNMSMODEM_REP_TRACE:
                trace(t, &t->lim_trace, r.text ? r.text : "");
                break;
            case OPENNMSMODEM_REP_PTT:
                t->keyed = r.on;
                if (!t->forced_off)
                    say_on_off(t, "PTT", r.on);
                if (r.on)
                    pay_cq_ok(t);
                break;
            case OPENNMSMODEM_REP_BUSY:
                if (r.on != t->busy)
                    report_busy(t, r.on);
                break;
#if OPENNMSMODEM_HAVE_GUI
            case OPENNMSMODEM_REP_IND: {
                static const char *const IND_NAMES[] = {"", "DATA", "ACK", "IDLE", "NACK", "BREAK", "REQ", "QRT"};
                snprintf(b, sizeof b, "IND %s", IND_NAMES[r.ind]);
                if (t->gui)
                    opennmsmodem_host_line(t->host, b);
                break;
            }
#endif
            case OPENNMSMODEM_REP_UNENCRYPTED:
                say(t, "UNENCRYPTED LINK");
                break;
            case OPENNMSMODEM_REP_LINE:
                opennmsmodem_printable(r.text ? r.text : "", b, sizeof b);
                say(t, b);
                break;
            case OPENNMSMODEM_REP_KISS:
                if (t->kiss)
                    opennmsmodem_kiss_server_send(t->kiss, (uint8_t) r.cmd, r.data.v, r.data.n);
                break;
            case OPENNMSMODEM_REP_BITRATE:
                snprintf(b, sizeof b, "BITRATE (%zu)  %u bps %s", r.level, r.bps, r.tx ? "TX" : "RX");
                say(t, b);
                break;
#if OPENNMSMODEM_HAVE_GUI
            case OPENNMSMODEM_REP_CONST:
                if (t->gui)
                    const_line(t, &r);
                break;
#endif
            case OPENNMSMODEM_REP_HOST: {
                const opennmsmodem_host_event *h = &r.host;
                switch (h->kind) {
                    case OPENNMSMODEM_HE_DATA:
                        opennmsmodem_host_data(t->host, h->data.v, h->data.n);
                        break;
                    case OPENNMSMODEM_HE_DISCONNECTED:
                        t->linked = false;
                        if (t->quiet_drop) {
                            t->quiet_drop = false;
                            t->owe_disconnected = true;
                        } else {
                            report_disconnected(t);
                        }
                        break;
                    case OPENNMSMODEM_HE_PENDING:
                        say(t, "PENDING");
                        break;
                    case OPENNMSMODEM_HE_CANCEL_PENDING:
                        if (!t->owe_disconnected)
                            say(t, "CANCELPENDING");
                        break;
                    case OPENNMSMODEM_HE_CONNECTED:
                        t->owe_disconnected = false;
                        t->linked = true;
                        connected_line(h, b, sizeof b);
                        say(t, b);
                        break;
                    case OPENNMSMODEM_HE_REGISTERED:
                        say(t, h->flag ? "LINK REGISTERED" : "LINK UNREGISTERED");
                        break;
                    case OPENNMSMODEM_HE_BUFFER:
                        snprintf(b, sizeof b, "BUFFER %zu", h->count);
                        say(t, b);
                        break;
                    case OPENNMSMODEM_HE_SN:
#if OPENNMSMODEM_HAVE_GUI
                        t->has_sn = true;
                        t->sn = h->sn;
#endif
                        snprintf(b, sizeof b, "SN %.1f", h->sn);
                        say(t, b);
                        break;
                    default:
                        break;
                }
                break;
            }
        }
        opennmsmodem_report_free(&r);
    }
}

void opennmsmodem_tnc_service(opennmsmodem_tnc *t) {
#if OPENNMSMODEM_HAVE_GUI
    meter_tick(t);
#endif
    limit_tick(t);
    if (t->kiss) {
        if (opennmsmodem_station_kiss_rx_follows_clients(t->station))
            opennmsmodem_station_set_kiss_rx(t->station, opennmsmodem_kiss_server_has_clients(t->kiss));
        opennmsmodem_kiss_frame_in f;
        for (int i = 0; i < KISS_FRAMES_PER_CALL && opennmsmodem_kiss_server_try_recv(t->kiss, &f); i++) {
            if (f.cmd <= OPENNMSMODEM_KISS_GENERIC && !opennmsmodem_station_kiss(t->station, (opennmsmodem_kiss_cmd) f.cmd, f.data.v, f.data.n))
                trace(t, &t->lim_kiss, "Exceeded KISS buffer");
            opennmsmodem_vec_free(&f.data);
        }
    }
    hold_data(t);
    for (int i = 0; i < HOST_INPUTS_PER_CALL; i++) {
        opennmsmodem_host_input in;
        if (!opennmsmodem_host_try_recv(t->host, &in))
            break;
        char b[OPENNMSMODEM_HOST_MAX_LINE + 8];
        switch (in.kind) {
            case OPENNMSMODEM_IN_COMMAND:
                b[0] = '>';
                b[1] = ' ';
                opennmsmodem_cmd_describe(&in.cmd, b + 2, sizeof b - 2);
                echo(t, b);
                command(t, &in.cmd);
                break;
            case OPENNMSMODEM_IN_WRONG: {
                // The OK owed for an earlier CQFRAME comes before the answer to this line. An empty line has no data
                // pointer. The echo of the line and of the answer is rate limited.
                pay_cq_ok(t);
                if (limit_allow(t, &t->lim_wrong)) {
                    char line[OPENNMSMODEM_HOST_MAX_LINE + 1];
                    size_t n = OPENNMSMODEM_MIN(in.data.n, (size_t) OPENNMSMODEM_HOST_MAX_LINE);
                    if (n)
                        memcpy(line, in.data.v, n);
                    line[n] = 0;
                    char p[OPENNMSMODEM_HOST_MAX_LINE + 1];
                    opennmsmodem_printable(line, p, sizeof p);
                    snprintf(b, sizeof b, "> \"%s\"", p);
                    echo(t, b);
                    say(t, "WRONG");
                } else {
                    opennmsmodem_host_line(t->host, "WRONG");
                }
                break;
            }
            case OPENNMSMODEM_IN_DATA:
                opennmsmodem_station_send(t->station, in.data.v, in.data.n);
                hold_data(t);
                break;
            case OPENNMSMODEM_IN_CONNECTED:
                // A new command client: VARA HF sends the BUSY state as an ON/OFF pair, VARA FM sends nothing.
                if (!opennmsmodem_station_is_fm(t->station))
                    toggle_busy(t);
                break;
            case OPENNMSMODEM_IN_CLOSED:
                host_dropped(t);
                break;
        }
        opennmsmodem_host_input_free(&in);
    }
    flush(t);
}

void opennmsmodem_tnc_process(opennmsmodem_tnc *t, const double *input, double *output, size_t n) {
    opennmsmodem_tnc_service(t);
#if OPENNMSMODEM_HAVE_GUI
    spectrum_push(&t->rx_spec, input, n);
#endif
    opennmsmodem_station_process(t->station, input, output, n);
#if OPENNMSMODEM_HAVE_GUI
    spectrum_push(&t->tx_spec, output, n);
#endif
    opennmsmodem_time now = opennmsmodem_station_now(t->station);
    if (t->has_idle_calls && opennmsmodem_station_idle(t->station)) {
        t->has_idle_calls = false;
        set_mycalls(t, t->idle_calls, t->nidle_calls);
    }
    if (now >= t->alive_at) {
        t->alive_at += ALIVE_EVERY;
        say(t, "IAMALIVE");
    }
    if (t->registered_at != OPENNMSMODEM_NO_TIME && now >= t->registered_at) {
        t->registered_at = OPENNMSMODEM_NO_TIME;
        registered(t);
        say(t, "ENCRYPTION DISABLED");
    }
    flush(t);
    if (opennmsmodem_station_busy(t->station) != t->busy)
        report_busy(t, opennmsmodem_station_busy(t->station));
    if (t->tune_by_host) {
        if (!opennmsmodem_station_tuning(t->station)) {
            t->tune_by_host = false;
        } else if (now >= t->tune_until) {
            stop_tune(t);
            char b[64];
            snprintf(b, sizeof b, "  tune off after %lld s", (long long) (OPENNMSMODEM_HOST_TUNE_LIMIT / OPENNMSMODEM_SECOND));
            echo(t, b);
        }
    }
}
