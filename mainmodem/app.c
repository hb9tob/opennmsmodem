/// @file app.c
/// @brief opennmsmodem: VARA-compatible HF/FM modem. Command line and config file, radio interface selection, process
///        supervision and the real-time loop.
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

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "call.h"
#include "dsp.h"
#include "mainmodem_config.h"
#if OPENNMSMODEM_HAVE_HF
#include "hf_dat.h"
#include "hf_tx.h"
#endif
#if OPENNMSMODEM_HAVE_FM
#include "fm_code.h"
#include "fm_dat.h"
#endif
#include "iface.h"
#include "log.h"
#include "mem.h"
#include "opennmsmodem_port_system.h"
#include "ptt.h"
#include "runtime.h"
#include "tnc.h"

#ifndef OPENNMSMODEM_VERSION
#define OPENNMSMODEM_VERSION "0.1.5"
#endif

#define ERR OPENNMSMODEM_IFACE_ERR
#define MOVED (OPENNMSMODEM_AUDIO_RATE / 500)
#define MEAN_BLOCKS 100.0
#define LATENCY_CHECK_BLOCKS 100
#define TX_BUFFER_MIN 30
#define TX_BUFFER_MAX 500
#define TX_BUFFER_DEFAULT 40
#define SLOW_BLOCK_NS 20000000LL // Audio loop iterations longer than this (two blocks) are reported.

#define STALL_CHECK_NS 1000000000LL // How often the audio input is compared with the system clock.
#define STALL_REPORT_S 0.5          // Audio missing from the input (seconds) that is reported.

// Interfaces registered by opennmsmodem_app_main(); the first one is the default.
static const opennmsmodem_iface *const *ifs;
static size_t nifs;

// Mode options of the modems this program contains.
#if OPENNMSMODEM_HAVE_HF && OPENNMSMODEM_HAVE_FM
#define HELP_MODES                                                                                                                                             \
    "    --hf 500|2300|2750      HF mode, bandwidth setting (default 2300)\n"                                                                                  \
    "    --fm narrow|wide        FM mode, narrow vs wide\n"
#elif OPENNMSMODEM_HAVE_HF
#define HELP_MODES "    --hf 500|2300|2750      HF mode, bandwidth setting (default 2300); this program has no FM modem\n"
#else
#define HELP_MODES "    --fm narrow|wide        FM mode, narrow vs wide (default narrow); this program has no HF modem\n"
#endif

static const char help_head[] =
    "a VARA-compatible HF/FM modem\n"
    "\n"
    "    --config FILE           read key = value options from FILE (default ~/.config/opennmsmodem/opennmsmodem.conf, not read as root)\n"
    "    --call CALL             your callsign (required)\n";

static const char help_audio[] = "\n"
                                 "    --audio BACKEND         an audio driver of the platform port (Linux: alsa, pulse) or null (silent capture\n"
                                 "                            paced by the clock, playback discarded)\n"
                                 "    --list-devices          list capture and playback devices for --audio\n"
                                 "    --capture SOURCE        audio source, named as the driver does (Linux: ALSA PCM name or PulseAudio source)\n"
                                 "    --playback SINK         audio sink, named as the driver does (Linux: ALSA PCM name, or PulseAudio sink name;\n"
                                 "                            without --radio only null, which discards the transmit audio)\n"
                                 "    --tx-buffer-ms N        TX audio queue ahead of the device (30-500, default 40)\n"
                                 "\n" HELP_MODES "\n"
                                 "    --radio                 enable radio mode (transmit into a real radio)\n"
                                 "    --drive-db D            TX drive (-30 to 0 dB, default -5)\n"
                                 "    --ptt NAME[:ARGUMENT]   how the radio is keyed; the drivers are listed after the options\n"
                                 "    --ptt-lead-ms N         transmitter keyed N ms before the audio (0-1000, default 0)\n"
                                 "    --ptt-tail-ms N         transmitter held N ms after the audio; VOX ignores it (0-1000, default 0)\n"
                                 "    --ptt-max-s N           release the transmitter after N s keyed (1-120, default 90 on HF, 30 on FM)\n";

static const char help_tail[] = "\n"
                                "    --addr A                KISS/command address (default: 127.0.0.1)\n"
                                "    --port N                command port (< 65535, default: 8300)\n"
                                "    --kiss-port N|off       KISS TCP port (default: 8100)\n"
                                "    --persistence P         KISS p-persistence\n"
                                "\n"
                                "    --emulate-version V     version in the VERSION answer, A.B.C: 4.9.3 by default, 4.9.0 or later with --hf;\n"
                                "                            4.4.3 by default, 4.4.0 or later with --fm\n"
#ifdef OPENNMSMODEM_HAVE_REGISTERED
                                "    --registered            enable registered speeds\n"
                                "    --offer-level N         offer HF level N instead of the adaptive choice (1-17)\n"
#endif
                                "\n"
                                "    --retries N             connect attempts (1-255, default: 15 HF, 10 FM)\n"
                                "    --digi CALL             FM digipeat for CALL (default: off)\n"
                                "    --record PATH           record rx, tx and PTT to a WAV file (replaces an existing file; a symbolic link is refused)\n"
                                "    --log FILE              append UTC-timestamped output to FILE (FILE.1 keeps the previous 64 MiB); a symbolic link\n"
                                "                            is refused, and so is rotation while FILE or FILE.1 is a symbolic link\n"
                                "    --quiet                 only output warnings and errors\n"
                                "\n"
                                "    --rt-priority N         SCHED_FIFO priority of the audio loop, 0 = normal scheduling (0-99, default 0)\n"
                                "    --cpu N                 pin the audio loop to CPU N\n"
                                "\n"
                                "    --host-uid UID|any      local account served by the command, data and KISS ports besides root and\n"
                                "                            opennmsmodem's own account (default: the user who ran sudo, else opennmsmodem's user;\n"
                                "                            any = every local account)\n"
                                "    --allow-remote-unauthenticated\n"
                                "                            accept a non-loopback --addr; any host that reaches it can transmit\n"
                                "    --pidfile FILE          write the process ID to FILE while running; the file is locked, so a second instance\n"
                                "                            with the same FILE refuses to start\n"
                                "    --exit-with-parent      stop and release the transmitter when the process that started opennmsmodem ends\n"
                                "\n"
                                "    --features              print the modems this program was built with, and exit\n"
                                "    --version               print the version and exit\n"
                                "    --help                  print this help and exit\n"
                                "\n"
                                "Copyright (c) 2026 opennms_group\n"
                                "based on the code of xara by x0rro (2026); its repository and author no longer exist\n"
                                "released under the MIT License, see LICENSE.md\n";

static const char usage_list[] = "opennmsmodem [--config FILE] --list-devices [--audio BACKEND]\n";

// PTT watchdog defaults: above the longest transmission each mode schedules itself, an unproto (KISS) buffer of the
// most fragments: on HF OPENNMSMODEM_KISS_MAX_FRAGMENTS level-4 fragments of about 4.3 s after a 1.4 s announcement (about
// 79 s), on FM OPENNMSMODEM_KISS_FM_MAX_FRAGMENTS broadcast frames of about 1.9 s (about 19 s).
#define PTT_LONGEST_HF_S 80
#define PTT_LONGEST_FM_S 20
#define PTT_MAX_HF_S 90
#define PTT_MAX_FM_S 30

typedef struct {
    char *audio, *capture, *playback, *addr, *record, *log, *pidfile, *emulate_version;
    char *ptt; // --ptt value ("vox", "mock[:FILE]", "rts:DEVICE", ...), NULL when none was given.
    unsigned tx_buffer_ms;
    char call[OPENNMSMODEM_CALL_MAX], digi[OPENNMSMODEM_CALL_MAX];
    opennmsmodem_bw bw;
    bool fm, hf_given;
    opennmsmodem_fmbw fmbw;
    unsigned port;
    int kiss_port;
    double persistence, drive_db;
    unsigned retries;
    bool quiet, registered, radio, list_devices;
    int offer_level;
    unsigned lead_ms, tail_ms, max_s; // max_s 0 until set: the mode's default then (PTT_MAX_HF_S, PTT_MAX_FM_S).
    int rt_priority, cpu;
    long host_uid; // -1: every local account.
    bool host_uid_given, exit_with_parent;
    bool allow_remote;                 // --allow-remote-unauthenticated: accept a non-loopback --addr.
    size_t iface;                      // Selected interface (index into ifs).
    void *ist[OPENNMSMODEM_IFACE_MAX]; // State block of every interface.
    OPENNMSMODEM_VEC(char *) owned;    // Heap strings taken from the command line / config, released by args_free().
} args;

static const opennmsmodem_iface_option options[] = {
    {"--iface", true},
    {"--audio", true},
    {"--capture", true},
    {"--playback", true},
    {"--tx-buffer-ms", true},
    {"--call", true},
    {"--digi", true},
    {"--hf", true},
    {"--fm", true},
    {"--port", true},
    {"--kiss-port", true},
    {"--persistence", true},
    {"--retries", true},
    {"--addr", true},
    {"--drive-db", true},
    {"--quiet", false},
    {"--radio", false},
    {"--ptt", true},
    {"--ptt-lead-ms", true},
    {"--ptt-tail-ms", true},
    {"--ptt-max-s", true},
    {"--record", true},
    {"--log", true},
    {"--list-devices", false},
    {"--registered", false},
    {"--offer-level", true},
    {"--rt-priority", true},
    {"--cpu", true},
    {"--host-uid", true},
    {"--allow-remote-unauthenticated", false},
    {"--pidfile", true},
    {"--exit-with-parent", false},
    {"--emulate-version", true},
};

// Option named k: of the program (*owner = -1) or of interface *owner.
static const opennmsmodem_iface_option *find(const char *k, int *owner) {
    for (size_t i = 0; i < sizeof options / sizeof options[0]; i++)
        if (!strcmp(options[i].name, k)) {
            *owner = -1;
            return &options[i];
        }
    for (size_t f = 0; f < nifs; f++)
        for (size_t i = 0; i < ifs[f]->noptions; i++)
            if (!strcmp(ifs[f]->options[i].name, k)) {
                *owner = (int) f;
                return &ifs[f]->options[i];
            }
    return NULL;
}

// The interface names joined by sep ("audio|name", "audio or name").
static void iface_names(char *out, size_t cap, const char *sep, const char *last_sep) {
    size_t len = 0;
    out[0] = 0;
    for (size_t i = 0; i < nifs && len < cap; i++) {
        const char *s = i == 0 ? "" : i + 1 == nifs ? last_sep : sep;
        int w = snprintf(out + len, cap - len, "%s%s", s, ifs[i]->name);
        if (w < 0)
            break;
        len += (size_t) w;
    }
}

static void args_free(args *a) {
    for (size_t i = 0; i < a->owned.n; i++)
        opennmsmodem_free(a->owned.v[i]);
    opennmsmodem_vec_free(&a->owned);
    for (size_t i = 0; i < OPENNMSMODEM_IFACE_MAX; i++) {
        opennmsmodem_free(a->ist[i]);
        a->ist[i] = NULL;
    }
}

static void defaults(args *a) {
    memset(a, 0, sizeof *a);
    a->audio = (char *) opennmsmodem_audio_default(); // Static text, never freed: only strings set with set_str() are owned.
    a->capture = a->playback = "";
    a->addr = "127.0.0.1";
    a->tx_buffer_ms = TX_BUFFER_DEFAULT;
    a->bw = OPENNMSMODEM_BW2300;
    a->fmbw = OPENNMSMODEM_FM_NARROW;
    a->fm = !OPENNMSMODEM_HAVE_HF; // The only mode of a program without the HF modem.
    a->port = 8300;
    a->kiss_port = OPENNMSMODEM_KISS_DEFAULT_PORT;
    a->persistence = OPENNMSMODEM_BC_DEFAULT_PERSISTENCE;
    a->drive_db = OPENNMSMODEM_DEFAULT_DRIVE_DB;
    a->offer_level = -1;
    a->max_s = 0;
    for (size_t i = 0; i < nifs; i++) {
        a->ist[i] = opennmsmodem_calloc(1, ifs[i]->state_size ? ifs[i]->state_size : 1);
        if (!a->ist[i])
            abort();
        ifs[i]->defaults(a->ist[i]);
    }
}

// Unsigned decimal number covering the whole string, at most max.
static bool unum(const char *k, const char *v, unsigned long max, unsigned long *out, char *err) {
    char *end;
    errno = 0;
    if (!*v || !isdigit((unsigned char) *v)) {
        snprintf(err, ERR, "%s: invalid digit found in string", k);
        return false;
    }
    unsigned long n = strtoul(v, &end, 10);
    if (*end) {
        snprintf(err, ERR, "%s: invalid digit found in string", k);
        return false;
    }
    if (errno == ERANGE || n > max) {
        snprintf(err, ERR, "%s: number too large to fit in target type", k);
        return false;
    }
    *out = n;
    return true;
}

static bool parse_finite(const char *k, const char *v, double *out, char *err) {
    char *end;
    double x = strtod(v, &end);
    if (!*v || *end || isspace((unsigned char) *v)) {
        snprintf(err, ERR, "%s: invalid float literal", k);
        return false;
    }
    if (!isfinite(x)) {
        snprintf(err, ERR, "%s: %s is not a finite number", k, v);
        return false;
    }
    *out = x;
    return true;
}

static char *xstrdup(const char *s) {
    return opennmsmodem_strdup(s);
}

// Stores a copy of v in *dst. The previous value is released when it was a copy made here (the defaults are literals).
static void set_str(args *a, char **dst, const char *v) {
    char *n = xstrdup(v);
    for (size_t i = 0; i < a->owned.n; i++)
        if (a->owned.v[i] == *dst) {
            opennmsmodem_free(a->owned.v[i]);
            a->owned.v[i] = n;
            *dst = n;
            return;
        }
    opennmsmodem_vec_push(&a->owned, n);
    *dst = n;
}

// Applies one option. The value is NULL for a switch.
static bool take(args *a, const char *k, const char *v, char *err) {
    unsigned long n;
    int owner;
    if (find(k, &owner) && owner >= 0)
        return ifs[owner]->take(a->ist[owner], k, v, err);
    if (!strcmp(k, "--iface")) {
        for (size_t i = 0; i < nifs; i++)
            if (!strcmp(v, ifs[i]->name)) {
                a->iface = i;
                return true;
            }
        char names[256];
        iface_names(names, sizeof names, ", ", " or ");
        snprintf(err, ERR, "--iface \"%s\": expected %s (the interfaces this opennmsmodem was built with)", v, names);
        return false;
    } else if (!strcmp(k, "--audio")) {
        if (!opennmsmodem_audio_have(v)) {
            char built[96];
            opennmsmodem_audio_names(built, sizeof built);
            snprintf(err, ERR, "--audio \"%s\": expected %s (the backends this opennmsmodem was built with)", v, built);
            return false;
        }
        set_str(a, &a->audio, v);
    } else if (!strcmp(k, "--capture"))
        set_str(a, &a->capture, v);
    else if (!strcmp(k, "--playback"))
        set_str(a, &a->playback, v);
    else if (!strcmp(k, "--tx-buffer-ms")) {
        if (!unum(k, v, 0xFFFFFFFFul, &n, err))
            return false;
        a->tx_buffer_ms = (unsigned) n;
    } else if (!strcmp(k, "--call")) {
        if (strlen(v) >= OPENNMSMODEM_CALL_MAX || !opennmsmodem_valid_call(v, a->call)) {
            snprintf(err, ERR, "bad call %s", v);
            return false;
        }
    } else if (!strcmp(k, "--digi")) {
        char up[OPENNMSMODEM_CALL_MAX];
        size_t len = strlen(v), base;
        uint8_t ssid;
        if (len >= OPENNMSMODEM_CALL_MAX) {
            snprintf(err, ERR, "bad digipeater call %s", v);
            return false;
        }
        for (size_t i = 0; i <= len; i++)
            up[i] = (char) toupper((unsigned char) v[i]);
        if (!opennmsmodem_call_parse(up, &base, &ssid)) {
            snprintf(err, ERR, "bad digipeater call %s", up);
            return false;
        }
        opennmsmodem_call_canonical(up, a->digi);
    } else if (!strcmp(k, "--hf")) {
        if (!strcmp(v, "500"))
            a->bw = OPENNMSMODEM_BW500;
        else if (!strcmp(v, "2300"))
            a->bw = OPENNMSMODEM_BW2300;
        else if (!strcmp(v, "2750"))
            a->bw = OPENNMSMODEM_BW2750;
        else {
            snprintf(err, ERR, "bad bandwidth %s", v);
            return false;
        }
        a->hf_given = true;
    } else if (!strcmp(k, "--fm")) {
        if (!strcasecmp(v, "narrow"))
            a->fmbw = OPENNMSMODEM_FM_NARROW;
        else if (!strcasecmp(v, "wide"))
            a->fmbw = OPENNMSMODEM_FM_WIDE;
        else {
            snprintf(err, ERR, "bad FM mode %s", v);
            return false;
        }
        a->fm = true;
    } else if (!strcmp(k, "--port")) {
        if (!unum(k, v, 65535, &n, err))
            return false;
        a->port = (unsigned) n;
    } else if (!strcmp(k, "--kiss-port")) {
        if (!strcmp(v, "off") || !strcmp(v, "OFF"))
            a->kiss_port = -1;
        else {
            if (!unum(k, v, 65535, &n, err))
                return false;
            a->kiss_port = (int) n;
        }
    } else if (!strcmp(k, "--persistence")) {
        double p;
        if (!parse_finite(k, v, &p, err))
            return false;
        a->persistence = p < 0.0 ? 0.0 : p > 1.0 ? 1.0 : p;
    } else if (!strcmp(k, "--retries")) {
        if (!unum(k, v, 255, &n, err))
            return false;
        if (n == 0) {
            snprintf(err, ERR, "--retries must be 1-255");
            return false;
        }
        a->retries = (unsigned) n;
    } else if (!strcmp(k, "--addr")) {
        if (!*v) {
            snprintf(err, ERR, "--addr needs an address (127.0.0.1 serves this host only)");
            return false;
        }
        set_str(a, &a->addr, v);
    } else if (!strcmp(k, "--allow-remote-unauthenticated"))
        a->allow_remote = true;
    else if (!strcmp(k, "--drive-db")) {
        if (!parse_finite(k, v, &a->drive_db, err))
            return false;
    } else if (!strcmp(k, "--quiet"))
        a->quiet = true;
    else if (!strcmp(k, "--radio"))
        a->radio = true;
    else if (!strcmp(k, "--ptt")) {
        if (!opennmsmodem_ptt_known(v, err))
            return false;
        set_str(a, &a->ptt, v);
    } else if (!strcmp(k, "--ptt-lead-ms") || !strcmp(k, "--ptt-tail-ms") || !strcmp(k, "--ptt-max-s")) {
        if (!unum(k, v, 0xFFFFFFFFul, &n, err))
            return false;
        if (k[6] == 'l')
            a->lead_ms = (unsigned) n;
        else if (k[6] == 't')
            a->tail_ms = (unsigned) n;
        else if (n == 0) {
            snprintf(err, ERR, "--ptt-max-s must be 1..120");
            return false;
        } else
            a->max_s = (unsigned) n;
    } else if (!strcmp(k, "--record"))
        set_str(a, &a->record, v);
    else if (!strcmp(k, "--log"))
        set_str(a, &a->log, v);
    else if (!strcmp(k, "--list-devices"))
        a->list_devices = true;
    else if (!strcmp(k, "--registered")) {
#ifdef OPENNMSMODEM_HAVE_REGISTERED
        a->registered = true;
#else
        snprintf(err, ERR, "not built with registered features");
        return false;
#endif
    } else if (!strcmp(k, "--offer-level")) {
#ifdef OPENNMSMODEM_HAVE_REGISTERED
        if (!unum(k, v, 0xFFFFFFFFul, &n, err))
            return false;
        a->offer_level = n < 1 ? 1 : n > OPENNMSMODEM_HF_RECORDS ? OPENNMSMODEM_HF_RECORDS : (int) n;
#else
        snprintf(err, ERR, "unknown option %s", k);
        return false;
#endif
    } else if (!strcmp(k, "--rt-priority")) {
        if (!unum(k, v, 99, &n, err))
            return false;
        a->rt_priority = (int) n;
    } else if (!strcmp(k, "--cpu")) {
        if (!unum(k, v, 1023, &n, err))
            return false;
        a->cpu = (int) n + 1;
    } else if (!strcmp(k, "--host-uid")) {
        if (!strcmp(v, "any"))
            a->host_uid = -1;
        else {
            if (!unum(k, v, 0x7FFFFFFFul, &n, err))
                return false;
            a->host_uid = (long) n;
        }
        a->host_uid_given = true;
    } else if (!strcmp(k, "--pidfile")) {
        if (!*v) {
            snprintf(err, ERR, "--pidfile needs a file name");
            return false;
        }
        set_str(a, &a->pidfile, v);
    } else if (!strcmp(k, "--exit-with-parent"))
        a->exit_with_parent = true;
    else if (!strcmp(k, "--emulate-version")) {
        if (!*v) {
            snprintf(err, ERR, "--emulate-version needs a version");
            return false;
        }
        set_str(a, &a->emulate_version, v);
    } else {
        snprintf(err, ERR, "unknown option %s", k);
        return false;
    }
    return true;
}

static void env_of(const args *a, opennmsmodem_iface_env *e) {
    memset(e, 0, sizeof *e);
    e->audio = a->audio;
    e->capture = a->capture;
    e->playback = a->playback;
    e->tx_buffer_ms = a->tx_buffer_ms;
    e->radio = a->radio;
    e->ptt_vox = a->ptt && !strcmp(a->ptt, "vox");
    e->ptt_line = a->ptt && opennmsmodem_ptt_spec_line(a->ptt);
    e->fm = a->fm;
    e->fm_wide = a->fmbw == OPENNMSMODEM_FM_WIDE;
    e->drive_db = a->drive_db;
    e->rt_priority = a->rt_priority;
}

static bool check(const args *a, char *err) {
    if (!a->call[0]) {
        snprintf(err, ERR, "--call is required");
        return false;
    }
    if (!strncasecmp(a->call, "TEST0", 6) && (a->call[6] == 0 || a->call[6] == '-')) {
        snprintf(err, ERR, "--call: TEST0 is not a callsign");
        return false;
    }
    if (a->port == 65535) {
        snprintf(err, ERR, "--port must be below 65535: the data port is --port + 1");
        return false;
    }
#if !OPENNMSMODEM_HAVE_HF
    if (a->hf_given) {
        snprintf(err, ERR, "--hf: the VARA HF modem is not built in this program (built: %s)", opennmsmodem_features_text());
        return false;
    }
#endif
#if !OPENNMSMODEM_HAVE_FM
    if (a->fm) {
        snprintf(err, ERR, "--fm: the VARA FM modem is not built in this program (built: %s)", opennmsmodem_features_text());
        return false;
    }
#endif
    if (a->hf_given && a->fm) {
        snprintf(err, ERR, "--hf and --fm cannot both be given");
        return false;
    }
    if (a->digi[0] && !a->fm) {
        snprintf(err, ERR, "--digi needs --fm");
        return false;
    }
    if (a->drive_db > 0.0 || a->drive_db < OPENNMSMODEM_DRIVE_MIN_DB) {
        snprintf(err, ERR, "--drive-db must be %.0f..0", OPENNMSMODEM_DRIVE_MIN_DB);
        return false;
    }
    if (a->tx_buffer_ms < TX_BUFFER_MIN || a->tx_buffer_ms > TX_BUFFER_MAX) {
        snprintf(err, ERR, "--tx-buffer-ms must be %d..%d", TX_BUFFER_MIN, TX_BUFFER_MAX);
        return false;
    }
    if (a->ptt && !a->radio) {
        snprintf(err, ERR, "--ptt needs --radio");
        return false;
    }
    if (a->lead_ms > 1000 || a->tail_ms > 1000) {
        snprintf(err, ERR, "--ptt-lead-ms and --ptt-tail-ms must be <= 1000");
        return false;
    }
    if (a->emulate_version && !opennmsmodem_station_version_known(a->fm, a->emulate_version)) {
        snprintf(err, ERR, "--emulate-version %s: expected a version A.B.C from %s on", a->emulate_version,
                 a->fm ? OPENNMSMODEM_VARA_FM_VERSION_OLD : OPENNMSMODEM_VARA_HF_VERSION_OLD);
        return false;
    }
    if (a->max_s > 120) {
        snprintf(err, ERR, "--ptt-max-s must be 1..120");
        return false;
    }
    if (a->record) {
        size_t l = strlen(a->record);
        if (l < 4 || strcasecmp(a->record + l - 4, ".wav")) {
            snprintf(err, ERR, "--record %s: this build records WAV only (name the file .wav)", a->record);
            return false;
        }
    }
    const opennmsmodem_iface *sel = ifs[a->iface];
    for (size_t i = 0; i < nifs; i++)
        if (i != a->iface && !ifs[i]->check_idle(a->ist[i], sel->name, err))
            return false;
    opennmsmodem_iface_env e;
    env_of(a, &e);
    return sel->check(a->ist[a->iface], &e, err);
}

// Config file: "key = value" lines; a bare key or key = yes|true|on enables a switch, no|false|off leaves it off.

typedef struct {
    char **v;
    size_t n, cap;
} strvec;

static void sv_push(strvec *s, const char *x) {
    if (s->n == s->cap) {
        s->cap = s->cap ? 2 * s->cap : 16;
        s->v = opennmsmodem_realloc(s->v, s->cap * sizeof *s->v);
    }
    s->v[s->n++] = xstrdup(x);
}

static void sv_free(strvec *s) {
    for (size_t i = 0; i < s->n; i++)
        opennmsmodem_free(s->v[i]);
    opennmsmodem_free(s->v);
    s->v = NULL;
    s->n = s->cap = 0;
}

static char *trim(char *s) {
    while (isspace((unsigned char) *s))
        s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char) e[-1]))
        *--e = 0;
    return s;
}

static bool config_args(const char *path, strvec *out, char *err) {
    FILE *f = fopen(path, "r");
    if (!f) {
        snprintf(err, ERR, "%.200s: %s", path, strerror(errno));
        return false;
    }
    char line[1024];
    int no = 0;
    bool ok = true;
    while (ok && fgets(line, sizeof line, f)) {
        no++;
        size_t len = strlen(line); // Before trim() strips the newline.
        bool cut = len == sizeof line - 1 && line[len - 1] != '\n';
        char *l = trim(line), *value = NULL;
        if (cut) {
            // fgets stopped before the end of the line: the tail would be parsed as a line of its own, so a value would
            // be cut silently. Read the rest to see whether the line really is longer than the buffer.
            size_t extra = 0;
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n')
                extra++;
            if (extra && *l != '#') {
                snprintf(err, ERR, "%.200s: line %d: longer than %zu bytes", path, no, sizeof line - 1);
                ok = false;
                break;
            }
        }
        if (!*l || *l == '#')
            continue;
        char *eq = strchr(l, '=');
        if (eq) {
            *eq = 0;
            value = trim(eq + 1);
            l = trim(l);
        }
        bool key_ok = *l != 0;
        for (char *c = l; *c; c++)
            key_ok &= islower((unsigned char) *c) || isdigit((unsigned char) *c) || *c == '-' || *c == '_';
        char flag[128], e2[ERR];
        if (!key_ok) {
            snprintf(err, ERR, "%.200s: line %d: expected key = value", path, no);
            ok = false;
            break;
        }
        if (!strcmp(l, "config") || !strcmp(l, "list-devices")) {
            snprintf(err, ERR, "%.200s: line %d: %.60s cannot be set from a config file", path, no, l);
            ok = false;
            break;
        }
        snprintf(flag, sizeof flag, "--%s", l);
        int owner;
        const opennmsmodem_iface_option *o = find(flag, &owner);
        if (!o) {
            snprintf(err, ERR, "%.200s: line %d: unknown option %.100s", path, no, flag);
            ok = false;
        } else if (o->value) {
            if (!value) {
                snprintf(err, ERR, "%.200s: line %d: %.100s needs a value", path, no, l);
                ok = false;
            } else {
                // The value is checked in a scratch set of options, so the error names this file and line.
                args probe;
                defaults(&probe);
                bool taken = take(&probe, flag, value, e2);
                args_free(&probe);
                if (!taken) {
                    snprintf(err, ERR, "%.200s: line %d: %.280s", path, no, e2);
                    ok = false;
                } else {
                    sv_push(out, flag);
                    sv_push(out, value);
                }
            }
        } else if (!value || !strcmp(value, "yes") || !strcmp(value, "true") || !strcmp(value, "on")) {
            sv_push(out, flag);
        } else if (strcmp(value, "no") && strcmp(value, "false") && strcmp(value, "off")) {
            snprintf(err, ERR, "%.200s: line %d: %.60s is a switch: write %.60s, or %.60s = yes|no", path, no, l, l, l);
            ok = false;
        }
    }
    fclose(f);
    return ok;
}

// The configuration file of the invoking user, when it exists. Never used by a privileged process: the places searched are
// controlled by the invoking person. A privileged process reads a configuration only from --config FILE.
static char *default_config(void) {
    static char path[1024];
    return opennmsmodem_system_config_path(path, sizeof path) ? path : NULL;
}

static bool is_meta(const char *k) {
    return !strcmp(k, "--help") || !strcmp(k, "-h") || !strcmp(k, "--version") || !strcmp(k, "-V") || !strcmp(k, "--features");
}

// Builds the option list: config file entries first, then the command line, which overrides them.
static int with_config(int argc, char **argv, strvec *all, const char **config, char *err) {
    const char *path = NULL;
    strvec rest = {0};
    for (int i = 1; i < argc; i++)
        if (is_meta(argv[i])) {
            sv_push(all, argv[i]);
            return 1;
        }
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--config")) {
            sv_push(&rest, argv[i]);
            continue;
        }
        if (i + 1 >= argc) {
            snprintf(err, ERR, "--config needs a value");
            sv_free(&rest);
            return -1;
        }
        if (path) {
            snprintf(err, ERR, "--config given twice");
            sv_free(&rest);
            return -1;
        }
        path = argv[++i];
    }
    if (!path)
        path = default_config();
    if (path && !config_args(path, all, err)) {
        sv_free(&rest);
        return -1;
    }
    for (size_t i = 0; i < rest.n; i++)
        sv_push(all, rest.v[i]);
    sv_free(&rest);
    *config = path;
    return 0;
}

static bool parse(const strvec *v, args *a, char *err) {
    defaults(a);
    for (size_t i = 0; i < v->n; i++) {
        const char *k = v->v[i];
        int owner;
        const opennmsmodem_iface_option *o = find(k, &owner);
        if (!o) {
            snprintf(err, ERR, "unknown option %s", k);
            return false;
        }
        const char *val = NULL;
        if (o->value) {
            if (i + 1 >= v->n) {
                snprintf(err, ERR, "%s needs a value", k);
                return false;
            }
            val = v->v[++i];
        }
        if (!take(a, k, val, err))
            return false;
    }
    if (a->max_s == 0)
        a->max_s = a->fm ? PTT_MAX_FM_S : PTT_MAX_HF_S;
    return a->list_devices || check(a, err);
}

// Prints a block of lines, the first one after first and the others after rest.
static void print_lines(FILE *f, const char *text, const char *first, const char *rest, bool *started) {
    while (text && *text) {
        const char *nl = strchr(text, '\n');
        size_t len = nl ? (size_t) (nl - text) : strlen(text);
        fprintf(f, "%s%.*s\n", *started ? rest : first, (int) len, text);
        *started = true;
        text += len + (nl ? 1 : 0);
    }
}

static void print_usage(FILE *f) {
    bool started = false;
    for (size_t i = 0; i < nifs; i++)
        print_lines(f, ifs[i]->usage, "usage: ", "       ", &started);
    print_lines(f, usage_list, "usage: ", "       ", &started);
}

static void print_help(void) {
    print_usage(stdout);
    char names[256];
    iface_names(names, sizeof names, "|", "|");
    fputs(help_head, stdout);
    printf("    --iface %-15s radio interface (default %s):\n", names, ifs[0]->name);
    for (size_t i = 0; i < nifs; i++)
        printf("                              %-6s %s\n", ifs[i]->name, ifs[i]->summary);
    fputs(help_audio, stdout);
    for (size_t i = 0; i < nifs; i++)
        if (ifs[i]->help) {
            fputs("\n", stdout);
            fputs(ifs[i]->help, stdout);
        }
    fputs(help_tail, stdout);
    fputs("\n--ptt drivers:\n", stdout);
    for (size_t i = 0; i < opennmsmodem_ptt_driver_count(); i++) {
        const opennmsmodem_ptt_driver *d = opennmsmodem_ptt_driver_at(i);
        printf("    %s\n        %s\n", d->usage, d->summary);
    }
}

// Signals: the first one stops the loop and the transmitter is released on the way out. A second one is not allowed to
// kill the process: _exit() would skip the end-of-burst code and the driver release, and the transmitter could stay
// keyed. Every blocking call of the loop times out within a few seconds, so the loop does finish; a watchdog (SIGALRM)
// only ends a process that is truly hung. When the interface named a release tool, the watchdog asks the release helper
// to run it once this process is gone, so the transmitter is released even though the driver never returned.

#define SHUTDOWN_WATCHDOG_S 15
#define PATH_CAP 4096
#define MSG_CAP (PATH_CAP + 256)

// What the signal handlers print and request. Two slots: opennmsmodem_app_set_release() fills the one not in use and then
// publishes it, so a handler never reads a slot that is being written.
typedef struct {
    char tool[PATH_CAP]; // Release tool, empty for none.
    char watchdog[MSG_CAP], fatal[MSG_CAP];
    size_t watchdog_len, fatal_len;
} release_slot;

static release_slot release_slots[2];
static volatile sig_atomic_t release_active;
static volatile sig_atomic_t stop_flag, signaled;

static void raw_say(const char *m, size_t n) {
    opennmsmodem_system_write_stderr(m, n);
}

void opennmsmodem_app_set_release(const char *tool, const char *hint) {
    release_slot *s = &release_slots[!release_active];
    s->tool[0] = 0;
    // a relative name would be run from the working directory, so it is refused.
    if (tool && *tool && !opennmsmodem_system_path_absolute(tool)) {
        opennmsmodem_say("release tool %s: the path must be absolute, the release tool is not used", tool);
        tool = NULL;
    }
    if (tool && strlen(tool) < sizeof s->tool)
        memcpy(s->tool, tool, strlen(tool) + 1);
    // The helper runs the tool once the program is gone. Without a tool, or when the helper cannot start, none runs.
    if (s->tool[0] && opennmsmodem_system_helper_start(s->tool) != 0) {
        opennmsmodem_say("release tool %s: the helper could not be started (%s), the tool is not used", s->tool, strerror(errno));
        s->tool[0] = 0;
    }
    if (!s->tool[0])
        opennmsmodem_system_helper_stop();
    const char *base = s->tool;
    for (const char *c = s->tool; *c; c++)
        if (*c == '/' || *c == '\\')
            base = c + 1;
    int w, f;
    if (s->tool[0]) {
        w = snprintf(s->watchdog, sizeof s->watchdog, "opennmsmodem: did not stop within the watchdog time; exiting, %s releases the transmitter\n", base);
        f = snprintf(s->fatal, sizeof s->fatal, "opennmsmodem: fatal error; %s releases the transmitter\n", base);
    } else if (hint && *hint) {
        w = snprintf(s->watchdog, sizeof s->watchdog,
                     "opennmsmodem: did not stop within the watchdog time, exiting without releasing the transmitter (%.200s)\n", hint);
        f = snprintf(s->fatal, sizeof s->fatal, "opennmsmodem: fatal error; the transmitter may still be keyed (%.200s)\n", hint);
    } else {
        w = snprintf(s->watchdog, sizeof s->watchdog, "opennmsmodem: did not stop within the watchdog time, exiting\n");
        f = snprintf(s->fatal, sizeof s->fatal, "opennmsmodem: fatal error\n");
    }
    s->watchdog_len = w < 0 ? 0 : (size_t) w < sizeof s->watchdog ? (size_t) w : sizeof s->watchdog - 1;
    s->fatal_len = f < 0 ? 0 : (size_t) f < sizeof s->fatal ? (size_t) f : sizeof s->fatal - 1;
    release_active = !release_active;
}

static void on_stop(void) {
    if (stop_flag) {
        static const char again[] = "opennmsmodem: already stopping, waiting for the transmitter to be released\n";
        raw_say(again, sizeof again - 1);
        return;
    }
    stop_flag = 1;
    signaled = 1;
    opennmsmodem_system_watchdog(SHUTDOWN_WATCHDOG_S);
}

static void on_watchdog(void) {
    const release_slot *s = &release_slots[release_active];
    raw_say(s->watchdog, s->watchdog_len);
    if (s->tool[0])
        opennmsmodem_system_helper_request();
    opennmsmodem_system_instance_release();
}

// Fatal errors (abort(), invalid memory access, arithmetic or instruction faults) cannot run the normal shutdown: the
// driver may still hold the transmitter keyed, so the release helper is asked to run the release tool once this process
// is gone, and the system then ends the process in its own way (the port reports the cause and the call chain).
static void on_fatal(const char *cause) {
    (void) cause;
    const release_slot *s = &release_slots[release_active];
    raw_say(s->fatal, s->fatal_len);
    if (s->tool[0])
        opennmsmodem_system_helper_request();
    opennmsmodem_system_instance_release();
}

static void trap_signals(void) {
    const opennmsmodem_system_handlers h = {.stop = on_stop, .watchdog = on_watchdog, .fatal = on_fatal};
    opennmsmodem_system_trap(&h);
}

// Parent watch (--exit-with-parent): the port notifies a stop request when the starting process ends where the system can,
// and the loops also ask whether the parent is still there.
static bool watch_parent;

static bool watch_parent_start(void) {
    char warn[256];
    watch_parent = true;
    bool alive = opennmsmodem_system_parent_watch(warn, sizeof warn);
    if (warn[0])
        opennmsmodem_say("warning: --exit-with-parent: %s", warn);
    return alive;
}

static void check_parent(void) {
    if (watch_parent && !stop_flag && !opennmsmodem_system_parent_alive()) {
        opennmsmodem_say("the process that started opennmsmodem ended: stopping");
        opennmsmodem_system_request_stop();
    }
}

// Account allowed on the host ports besides the privileged account and the account of the process: --host-uid, else the
// account of the person who started the program.
static long host_uid_of(const args *a) {
    return a->host_uid_given ? a->host_uid : opennmsmodem_system_default_host_account();
}

static void realtime(const args *a) {
    char msg[256];
    if (a->cpu > 0 && opennmsmodem_system_set_cpu(a->cpu - 1, msg, sizeof msg))
        opennmsmodem_say("warning: --cpu %d: %s", a->cpu - 1, msg);
    if (a->rt_priority > 0) {
        if (opennmsmodem_system_set_rt_priority(a->rt_priority, msg, sizeof msg))
            opennmsmodem_say("warning: --rt-priority %d: %s", a->rt_priority, msg);
        else
            opennmsmodem_par_set_priority(a->rt_priority);
        if (opennmsmodem_system_lock_memory(msg, sizeof msg))
            opennmsmodem_say("warning: %s", msg);
    }
}

static int64_t now_ns(void) {
    return opennmsmodem_system_mono_ns();
}

// Latency of the transmit path: capture lag and backlog averaged, plus the PTT lead and the sink.
typedef struct {
    double capture, backlog;
    bool have_capture, have_backlog;
} latency;

static void mean_add(double *m, bool *have, long v) {
    if (v < 0)
        return;
    *m = *have ? *m + ((double) v - *m) / MEAN_BLOCKS : (double) v;
    *have = true;
}

static opennmsmodem_time lag_of(const latency *l) {
    return (opennmsmodem_time) lround(l->capture) + (opennmsmodem_time) lround(l->backlog);
}

// Transmit path of the latency model: the measured figure when the interface has one, otherwise capture lag + sink
// latency, plus the PTT lead in both cases.
static opennmsmodem_time path_of(const opennmsmodem_iface_link *k, const latency *l, opennmsmodem_time lead) {
    if (k->tx_latency >= 0)
        return lead + (opennmsmodem_time) k->tx_latency;
    return lag_of(l) + lead + k->sink->ops->latency(k->sink);
}

// Stream-keyed transmitter timing: the receive guard after each burst and the gap before the next one can start.
static void stream_timing(const opennmsmodem_iface_link *k, const latency *l, opennmsmodem_time lead, opennmsmodem_time tail, opennmsmodem_time *guard,
                          opennmsmodem_time *rekey) {
    long g = 0, r = 0;
    if (k->sink->ops->timing)
        k->sink->ops->timing(k->sink, (long) lag_of(l), &g, &r);
    *guard = g;
    *rekey = r + lead + tail;
}

static int run(const args *a, opennmsmodem_iface_link *k, opennmsmodem_recorder *rec) {
    char err[OPENNMSMODEM_AUDIO_ERR];
    opennmsmodem_source *src = k->src;
    opennmsmodem_sink *sink = k->sink;
    opennmsmodem_time lead = (opennmsmodem_time) a->lead_ms * (OPENNMSMODEM_AUDIO_RATE / 1000);
    opennmsmodem_time tail = k->stream_keyed ? (opennmsmodem_time) a->tail_ms * (OPENNMSMODEM_AUDIO_RATE / 1000) : 0;
    latency lat = {0};
    mean_add(&lat.capture, &lat.have_capture, src->ops->lag(src));
    opennmsmodem_time total = path_of(k, &lat, lead);
    opennmsmodem_time guard = 0, rekey = 0;
    if (k->stream_keyed)
        stream_timing(k, &lat, lead, tail, &guard, &rekey);
    opennmsmodem_station_opts opts = {a->drive_db, total, lag_of(&lat), tail, k->stream_keyed, guard, rekey};
    if (k->tx_latency >= 0)
        opennmsmodem_info("audio: TX path %lld ms = lead %lld + measured %ld", (long long) (total * 1000 / OPENNMSMODEM_AUDIO_RATE),
                          (long long) (lead * 1000 / OPENNMSMODEM_AUDIO_RATE), k->tx_latency * 1000 / OPENNMSMODEM_AUDIO_RATE);
    else
        opennmsmodem_info("audio: TX path %lld ms = capture %lld + lead %lld + %s %ld", (long long) (total * 1000 / OPENNMSMODEM_AUDIO_RATE),
                          (long long) (lag_of(&lat) * 1000 / OPENNMSMODEM_AUDIO_RATE), (long long) (lead * 1000 / OPENNMSMODEM_AUDIO_RATE),
                          k->stream_keyed ? "transmitter" : "queue", sink->ops->latency(sink) * 1000 / OPENNMSMODEM_AUDIO_RATE);
    if (k->stream_keyed)
        opennmsmodem_info("audio: receive guard %lld ms after each transmission, next transmission %lld ms after the end of one",
                          (long long) (guard * 1000 / OPENNMSMODEM_AUDIO_RATE), (long long) (rekey * 1000 / OPENNMSMODEM_AUDIO_RATE));
    long allowed = host_uid_of(a);
    opennmsmodem_host_set_allowed_uid(allowed);
    opennmsmodem_host *host = opennmsmodem_host_bind(a->addr, (uint16_t) a->port);
    if (!host) {
        opennmsmodem_say("binding %s:%u: %s", a->addr, a->port, strerror(errno));
        return 1;
    }
    if (!opennmsmodem_host_is_loopback(host)) {
        if (!a->allow_remote) {
            opennmsmodem_say("%s is not a loopback address: refusing to serve %s:%u, where every host that reaches it could use the modem and "
                             "transmit (bind 127.0.0.1 or ::1, or pass --allow-remote-unauthenticated)",
                             a->addr, a->addr, opennmsmodem_host_cmd_port(host));
            opennmsmodem_host_free(host);
            return 2;
        }
        opennmsmodem_say("warning: %s is not a loopback address: every host that reaches %s:%u can use the modem and transmit (the account check "
                         "applies to local clients only)",
                         a->addr, a->addr, opennmsmodem_host_cmd_port(host));
    }
    if (opennmsmodem_system_privileged()) {
        if (allowed < 0)
            opennmsmodem_say("warning: running as root with --host-uid any: every local account can connect to %s:%u and transmit", a->addr,
                             opennmsmodem_host_cmd_port(host));
        else
            opennmsmodem_say("running as root: the host ports serve local clients of root and uid %ld only (--host-uid)", allowed);
    }
    opennmsmodem_station *station = NULL;
    char mode[32] = "";
#if OPENNMSMODEM_HAVE_FM
    if (a->fm) {
        opennmsmodem_fm_config cfg;
        opennmsmodem_fm_config_init(&cfg, a->fmbw, a->call);
        cfg.seed = opennmsmodem_runtime_seed();
        cfg.host.registered = a->registered;
        if (a->retries)
            cfg.host.retries = a->retries;
        station = opennmsmodem_station_new_fm(&cfg, &opts, a->digi);
        if (a->digi[0])
            opennmsmodem_say("FM digipeater %s", a->digi);
        snprintf(mode, sizeof mode, "FM %s", a->fmbw == OPENNMSMODEM_FM_WIDE ? "Wide" : "Narrow");
    }
#endif
#if OPENNMSMODEM_HAVE_HF && OPENNMSMODEM_HAVE_FM
    else
#endif
#if OPENNMSMODEM_HAVE_HF
    {
        opennmsmodem_hf_config cfg;
        opennmsmodem_hf_config_init(&cfg, a->bw, a->call);
        cfg.seed = opennmsmodem_runtime_seed();
        cfg.host.registered = a->registered;
        if (a->retries)
            cfg.host.retries = a->retries;
        if (a->offer_level > 0)
            cfg.offer_level = a->offer_level;
        station = opennmsmodem_station_new_hf(&cfg, &opts);
        opennmsmodem_station_set_persistence(station, a->persistence);
        snprintf(mode, sizeof mode, "%s Hz", a->bw == OPENNMSMODEM_BW500 ? "500" : a->bw == OPENNMSMODEM_BW2750 ? "2750" : "2300");
    }
#endif
    opennmsmodem_log_line(true, "opennmsmodem %s: %s %s, cmd %s:%u data %s:%u, %s -> %s", OPENNMSMODEM_VERSION, a->call, mode, a->addr,
                          opennmsmodem_host_cmd_port(host), a->addr, opennmsmodem_host_data_port(host), k->rx_name[0] ? k->rx_name : "null",
                          k->tx_name[0] ? k->tx_name : "null");
    opennmsmodem_info("build: %s", opennmsmodem_features_text());
    if (a->emulate_version)
        opennmsmodem_station_set_version(station, a->emulate_version);
    opennmsmodem_tnc *tnc = opennmsmodem_tnc_new(station, host);
    if (a->kiss_port >= 0) {
        opennmsmodem_kiss_server *ks = opennmsmodem_kiss_server_bind(a->addr, (uint16_t) a->kiss_port);
        if (!ks) {
            opennmsmodem_say("binding KISS %s:%d: %s", a->addr, a->kiss_port, strerror(errno));
            opennmsmodem_tnc_free(tnc);
            return 1;
        }
        opennmsmodem_say("KISS %s:%u", a->addr, opennmsmodem_kiss_server_port(ks));
        opennmsmodem_tnc_set_kiss(tnc, ks);
    }
    opennmsmodem_tnc_set_echo(tnc, !a->quiet);
    if (a->radio)
        opennmsmodem_say("RADIO MODE: transmitting into %s, PTT %s, lead %u ms, tail %u ms, watchdog %u s", k->tx_desc[0] ? k->tx_desc : k->tx_name,
                         k->stream_keyed ? "stream"
                         : a->ptt        ? a->ptt
                                         : "none",
                         a->lead_ms, k->stream_keyed ? a->tail_ms : 0, a->max_s);
    if (a->max_s < (a->fm ? PTT_LONGEST_FM_S : PTT_LONGEST_HF_S))
        opennmsmodem_say("--ptt-max-s %u is shorter than the longest transmission of this mode (about %u s, a KISS frame of the "
                         "most fragments): such a frame is cut off",
                         a->max_s, a->fm ? PTT_LONGEST_FM_S : PTT_LONGEST_HF_S);
    // A stream-keyed transmitter stays keyed until the program releases it, so a hung shutdown or a fatal error is only
    // covered when the interface named a release tool.
    if (a->radio && k->stream_keyed && !release_slots[release_active].tool[0])
        opennmsmodem_say("warning: the transmitter is keyed by the sample stream and the interface named no release tool: if the shutdown "
                         "hangs or a fatal error stops opennmsmodem, the transmitter may stay keyed until the device is reset");
        // Every HF bandwidth can be selected by the host at run time: build their tables now, outside the real-time loop.
#if OPENNMSMODEM_HAVE_HF
    if (!a->fm)
        for (int b = OPENNMSMODEM_BW500; b <= OPENNMSMODEM_BW2750; b++)
            opennmsmodem_hf_warm((opennmsmodem_bw) b);
#endif
    // The DSP workers start before the audio loop is pinned, so they keep every CPU of the process.
    opennmsmodem_par_start();
    realtime(a);
    // The lead delays the audio; the transmitter is keyed at once and released lead samples after the station (plus
    // the tail when the stream keys the transmitter).
    size_t dlen = (size_t) lead;
    double *delay = dlen ? opennmsmodem_calloc(dlen, sizeof *delay) : NULL;
    size_t dpos = 0;
    double x[OPENNMSMODEM_AUDIO_BLOCK], out[OPENNMSMODEM_AUDIO_BLOCK];
    // The PTT line follows the keying of the sink; a driver that fails is reported once and tried again at the next change.
    opennmsmodem_ptt *ptt_line = NULL;
    if (a->ptt) {
        ptt_line = opennmsmodem_ptt_open(a->ptt, err);
        if (!ptt_line) {
            opennmsmodem_say("%s", err);
            opennmsmodem_free(delay);
            opennmsmodem_tnc_free(tnc);
            opennmsmodem_par_stop();
            return 1;
        }
    }
    bool ptt_failed = false;
    opennmsmodem_time hold = 0, on_for = 0, max_on = (opennmsmodem_time) a->max_s * OPENNMSMODEM_AUDIO_RATE, applied_total = total;
    bool tripped = false;
    int rc = 0;
    unsigned blocks = 0;
    double drive = opennmsmodem_station_drive(opennmsmodem_tnc_station(tnc));
    uint64_t slow = 0;
    // The audio input against the system clock: when the capture stream stalls or overflows, the samples read fall
    // behind the time that passed, and what was on the air meanwhile never reaches the receiver.
    int64_t wall0 = now_ns(), next_check = wall0 + STALL_CHECK_NS;
    uint64_t got = 0;
    double lag_base = 0.0, lag_said = 0.0;
    bool has_lag_base = false;
    while (!stop_flag) {
        check_parent();
        if (!src->ops->read(src, x, OPENNMSMODEM_AUDIO_BLOCK, err)) {
            opennmsmodem_say("%s", err);
            rc = 1;
            break;
        }
        long backlog = src->ops->backlog(src);
        mean_add(&lat.backlog, &lat.have_backlog, backlog);
        mean_add(&lat.capture, &lat.have_capture, src->ops->lag(src));
        int64_t t0 = now_ns();
        got += OPENNMSMODEM_AUDIO_BLOCK;
        if (t0 >= next_check) {
            next_check = t0 + STALL_CHECK_NS;
            double lag = (double) (t0 - wall0) / 1e9 - (double) (got + (uint64_t) (backlog > 0 ? backlog : 0)) / OPENNMSMODEM_AUDIO_RATE;
            if (!has_lag_base) {
                lag_base = lag;
                has_lag_base = true;
            } else if (lag < lag_base) {
                // The input ran ahead of the system clock (clock drift, a fast file): the reported loss stays as it was.
                lag_said += lag_base - lag;
                lag_base = lag;
            } else if (lag - lag_base - lag_said >= STALL_REPORT_S) {
                opennmsmodem_say("audio input: %.1f s of audio did not arrive (%.1f s in all): the capture stream stalled or overflowed; "
                                 "frames on the air meanwhile were not received",
                                 lag - lag_base - lag_said, lag - lag_base);
                lag_said = lag - lag_base;
            }
        }
        opennmsmodem_tnc_process(tnc, x, out, OPENNMSMODEM_AUDIO_BLOCK);
        int64_t spent = now_ns() - t0;
        if (spent > SLOW_BLOCK_NS) {
            uint64_t s = ++slow;
            if ((s & (s - 1)) == 0)
                opennmsmodem_say("audio loop: processing took %lld ms for a %d ms block (%llu times); raise --tx-buffer-ms on a slow CPU",
                                 (long long) (spent / 1000000), OPENNMSMODEM_AUDIO_BLOCK * 1000 / OPENNMSMODEM_AUDIO_RATE, (unsigned long long) s);
        }
        double now_drive = opennmsmodem_station_drive(opennmsmodem_tnc_station(tnc));
        if (now_drive != drive) {
            drive = now_drive;
            if (sink->ops->set_drive)
                sink->ops->set_drive(sink, drive);
        }
        // A stream-keyed transmitter sends the blocks that carry samples; a PTT line follows the PTT reports.
        bool want = k->stream_keyed ? opennmsmodem_station_air(opennmsmodem_tnc_station(tnc)) : opennmsmodem_tnc_keyed(tnc);
        if (!want)
            tripped = false;
        on_for = want ? on_for + OPENNMSMODEM_AUDIO_BLOCK : 0;
        if (want && !tripped && on_for > max_on) {
            tripped = true;
            opennmsmodem_say("PTT watchdog: keyed longer than %u s, released", a->max_s);
        }
        opennmsmodem_tnc_force_ptt_off(tnc, tripped);
        if (tripped)
            memset(out, 0, sizeof out);
        if (delay) {
            if (tripped)
                memset(delay, 0, dlen * sizeof *delay);
            for (size_t i = 0; i < OPENNMSMODEM_AUDIO_BLOCK; i++) {
                double v = delay[dpos];
                delay[dpos] = out[i];
                out[i] = v;
                dpos = dpos + 1 == dlen ? 0 : dpos + 1;
            }
        }
        bool on = want && !tripped;
        hold = on ? lead + tail : hold > OPENNMSMODEM_AUDIO_BLOCK ? hold - OPENNMSMODEM_AUDIO_BLOCK : 0;
        bool keyed = on || hold > 0;
        if (ptt_line) {
            // The watchdog releases the line at once, without waiting for the hold.
            if (!opennmsmodem_ptt_set(ptt_line, keyed && !tripped, err)) {
                if (!ptt_failed)
                    opennmsmodem_say("%s", err);
                ptt_failed = true;
            } else
                ptt_failed = false;
        }
        if (!sink->ops->write(sink, out, OPENNMSMODEM_AUDIO_BLOCK, keyed, err)) {
            opennmsmodem_say("%s", err);
            rc = 1;
            break;
        }
        if (rec)
            opennmsmodem_recorder_push(rec, x, out, OPENNMSMODEM_AUDIO_BLOCK,
                                       (uint8_t) ((want ? OPENNMSMODEM_REC_KEYED : 0) | (tripped ? OPENNMSMODEM_REC_FORCED_OFF : 0) |
                                                  (opennmsmodem_station_tuning(opennmsmodem_tnc_station(tnc)) ? OPENNMSMODEM_REC_TUNING : 0)));
        if (++blocks % LATENCY_CHECK_BLOCKS == 0) {
            opennmsmodem_time now_total = path_of(k, &lat, lead);
            opennmsmodem_time moved = now_total > applied_total ? now_total - applied_total : applied_total - now_total;
            if (moved > MOVED) {
                applied_total = now_total;
                opennmsmodem_station_set_tx_latency(opennmsmodem_tnc_station(tnc), now_total, lag_of(&lat));
                if (k->stream_keyed) {
                    stream_timing(k, &lat, lead, tail, &guard, &rekey);
                    opennmsmodem_station_set_stream_timing(opennmsmodem_tnc_station(tnc), guard, rekey);
                }
                opennmsmodem_note("audio: TX path %lld ms (capture and backlog %lld ms)", (long long) (now_total * 1000 / OPENNMSMODEM_AUDIO_RATE),
                                  (long long) (lag_of(&lat) * 1000 / OPENNMSMODEM_AUDIO_RATE));
            }
        }
    }
    opennmsmodem_ptt_free(ptt_line);
    opennmsmodem_free(delay);
    opennmsmodem_tnc_free(tnc);
    opennmsmodem_par_stop();
    return rc;
}

static void link_free(opennmsmodem_iface_link *k) {
    if (k->sink)
        k->sink->ops->free(k->sink);
    if (k->src)
        k->src->ops->free(k->src);
    k->sink = NULL;
    k->src = NULL;
}

static int opennmsmodem_main(int argc, char **argv, strvec *allp, args *ap) {
    char err[ERR];
    const char *config = NULL;
    opennmsmodem_app_set_release(NULL, NULL);
    int w = with_config(argc, argv, allp, &config, err);
    if (w < 0) {
        fprintf(stderr, "%s\n", err);
        return 2;
    }
    if (w > 0) {
        const char *m = allp->v[0];
        if (!strcmp(m, "--version") || !strcmp(m, "-V"))
            printf("opennmsmodem %s\n", OPENNMSMODEM_VERSION);
        else if (!strcmp(m, "--features")) {
            printf("features: %s\n", opennmsmodem_features_text());
            printf("gui: %s\n", OPENNMSMODEM_HAVE_GUI ? "yes" : "no");
        } else
            print_help();
        return 0;
    }
    if (!parse(allp, ap, err)) {
        fprintf(stderr, "%s\n", err);
        print_usage(stderr);
        fprintf(stderr, "see opennmsmodem --help\n");
        return 2;
    }
    if (ap->list_devices)
        return opennmsmodem_audio_list(ap->audio) ? 0 : 1;
    opennmsmodem_log_init("opennmsmodem", ap->quiet);
    if (ap->log && !opennmsmodem_log_open(ap->log)) {
        int e = errno;
        opennmsmodem_say("--log %s: %s%s", ap->log, strerror(e), e == ELOOP ? " (symbolic links are refused)" : "");
        return 1;
    }
    if (config)
        opennmsmodem_say("config %s", config);
    trap_signals();
    if (ap->exit_with_parent && !watch_parent_start()) {
        opennmsmodem_say("--exit-with-parent: the process that started opennmsmodem already ended");
        return 1;
    }
    if (ap->pidfile) {
        char perr[256];
        int pr = opennmsmodem_system_instance_lock(ap->pidfile, perr, sizeof perr);
        if (pr) {
            opennmsmodem_say("--pidfile %s: %s", ap->pidfile, pr > 0 ? "another opennmsmodem instance is already running" : perr);
            return 1;
        }
    }
    const opennmsmodem_iface *ifc = ifs[ap->iface];
    const void *st = ap->ist[ap->iface];
    opennmsmodem_iface_env env;
    env_of(ap, &env);
    char aerr[OPENNMSMODEM_AUDIO_ERR];
    opennmsmodem_iface_link link;
    memset(&link, 0, sizeof link);
    link.tx_latency = -1;
    if (!ifc->open(st, &env, &link, aerr)) {
        opennmsmodem_say("%s", aerr);
        return 1;
    }
    if (!link.src || !link.sink) {
        opennmsmodem_say("--iface %s: the interface opened no %s", ifc->name, link.src ? "transmit path" : "receive path");
        link_free(&link);
        return 1;
    }
    if (ifc->action) {
        int rc = ifc->action(st, &env, &link);
        if (rc >= 0) {
            link_free(&link);
            return rc;
        }
    }
    opennmsmodem_recorder *rec = NULL;
    if (ap->record) {
        rec = opennmsmodem_recorder_open(ap->record, aerr);
        if (!rec) {
            opennmsmodem_say("--record %s", aerr);
            link_free(&link);
            return 1;
        }
        opennmsmodem_say("recording rx, tx and PTT to %s", ap->record);
    }
    int rc = run(ap, &link, rec);
    link_free(&link);
    opennmsmodem_recorder_close(rec);
    if (rc)
        return rc;
    return signaled ? 130 : 0;
}

int opennmsmodem_app_main(int argc, char **argv, const opennmsmodem_iface *const *ifaces, size_t n) {
    opennmsmodem_system_init();
    mm_mem_install();
    if (!ifaces || n == 0 || n > OPENNMSMODEM_IFACE_MAX) {
        fprintf(stderr, "opennmsmodem: %zu radio interfaces registered (1 to %d allowed)\n", n, OPENNMSMODEM_IFACE_MAX);
        return 1;
    }
    ifs = ifaces;
    nifs = n;
    strvec all = {0};
    args a;
    memset(&a, 0, sizeof a);
    int rc = opennmsmodem_main(argc, argv, &all, &a);
    opennmsmodem_common_shutdown();
#if OPENNMSMODEM_HAVE_HF
    opennmsmodem_hf_cache_free();
#endif
#if OPENNMSMODEM_HAVE_FM
    opennmsmodem_fm_cache_free();
#endif
    opennmsmodem_log_close();
    args_free(&a);
    sv_free(&all);
    return rc;
}
