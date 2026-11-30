/// @file t_link.c
/// @brief t_link: two stations cross-wired in memory. For every HF bandwidth and both FM modes the calling station
///        connects, sends a block of data that must arrive byte for byte, and disconnects; both sides must see the link
///        go down; a 500 Hz caller links with a 2300 Hz station while a 2300 Hz caller gets no answer from a 500 Hz
///        station, a caller keeps its next request back while a signal is on the channel, an FM station takes KISS
///        frames again after sending its own, and data queued on both sides at once
///        after an idle poll reaches both. CLEANTXBUFFER
///        during an HF link must drop the queued data that is not on the air yet while the peer keeps receiving a
///        consistent byte stream; during an FM link it must drop nothing, as VARA FM refuses it. Links that VARA would encrypt must be refused,
///        and FM pings and autotune bursts must be answered with the reply record VARA FM 4.4.1 sends. Calls whose SSID has
///        several spellings ("-01" is "-1", "-16" is "-T" on the air) must link: the caller is shown in its on-air form,
///        the answerer with the spelling of its MYCALL, which the caller dials as it is spelled.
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
#include <stdlib.h>
#include <string.h>

#include "arq_link.h"
#include "audio.h"
#include "mainmodem_config.h"
#if OPENNMSMODEM_HAVE_FM
#include "fm_frame.h"
#endif
#if OPENNMSMODEM_HAVE_HF
#include "hf_frame.h"
#endif
#include "mem.h"
#include "opennmsmodem_common.h"
#include "station.h"
#include <signal.h>
#include <stdint.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#define PAYLOAD 3000
#define LIMIT_S 900 // Simulated time allowed for one mode.

typedef struct {
    bool connected, disconnected, pending;
    uint8_t *rx;
    size_t nrx, cap; // cap 0 means PAYLOAD.
} side;

static void drain(opennmsmodem_station *s, side *d) {
    opennmsmodem_report r;
    while (opennmsmodem_station_pop(s, &r)) {
        if (r.kind == OPENNMSMODEM_REP_HOST) {
            if (r.host.kind == OPENNMSMODEM_HE_CONNECTED)
                d->connected = true;
            else if (r.host.kind == OPENNMSMODEM_HE_PENDING)
                d->pending = true;
            else if (r.host.kind == OPENNMSMODEM_HE_DISCONNECTED || r.host.kind == OPENNMSMODEM_HE_TIMED_OUT ||
                     r.host.kind == OPENNMSMODEM_HE_UNABLE_TO_CONNECT)
                d->disconnected = true;
            else if (r.host.kind == OPENNMSMODEM_HE_DATA && d->nrx + r.host.data.n <= (d->cap ? d->cap : PAYLOAD)) {
                memcpy(d->rx + d->nrx, r.host.data.v, r.host.data.n);
                d->nrx += r.host.data.n;
            }
        }
        opennmsmodem_report_free(&r);
    }
}

static opennmsmodem_station *make(bool fm, int bw, const char *call) {
    (void) fm;
    opennmsmodem_station_opts o;
    memset(&o, 0, sizeof o);
    o.drive_db = OPENNMSMODEM_DEFAULT_DRIVE_DB;
#if OPENNMSMODEM_HAVE_FM
    if (fm) {
        opennmsmodem_fm_config c;
        opennmsmodem_fm_config_init(&c, (opennmsmodem_fmbw) bw, call);
        return opennmsmodem_station_new_fm(&c, &o, "");
    }
#endif
#if OPENNMSMODEM_HAVE_HF
    opennmsmodem_hf_config c;
    opennmsmodem_hf_config_init(&c, (opennmsmodem_bw) bw, call);
    return opennmsmodem_station_new_hf(&c, &o);
#else
    (void) bw;
    (void) call;
    return NULL;
#endif
}

// One link: the caller runs bandwidth bw_a and the answerer bw_b (an HF link then runs at the narrower of the two).
// With both set, both stations queue the payload at once after the link has been idle for idle_s seconds, so the
// turn is asked for by both sides at the same moment; otherwise only the caller sends.
static bool run_link(const char *name, bool fm, int bw_a, int bw_b, bool both, double idle_s) {
    opennmsmodem_station *a = make(fm, bw_a, "TEST1"), *b = make(fm, bw_b, "TEST2");
    opennmsmodem_station_set_listen(b, true);
    uint8_t *tx = malloc(PAYLOAD), *ty = malloc(PAYLOAD);
    side sa = {0}, sb = {0};
    sb.rx = malloc(PAYLOAD);
    sa.rx = malloc(PAYLOAD);
    for (size_t i = 0; i < PAYLOAD; i++) {
        tx[i] = (uint8_t) (i * 131u + (i >> 7));
        ty[i] = (uint8_t) (i * 71u + 5u);
    }
    double oa[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ob[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ia[OPENNMSMODEM_AUDIO_BLOCK], ib[OPENNMSMODEM_AUDIO_BLOCK];
    bool ok = opennmsmodem_station_connect(a, "TEST1", "TEST2", NULL, 0), sent = false, closing = false;
    long blocks = (long) LIMIT_S * OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK, t, up_at = -1;
    long idle_blocks = (long) (idle_s * OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK);
    for (t = 0; ok && t < blocks; t++) {
        memcpy(ia, ob, sizeof ia);
        memcpy(ib, oa, sizeof ib);
        opennmsmodem_station_process(a, ia, oa, OPENNMSMODEM_AUDIO_BLOCK);
        opennmsmodem_station_process(b, ib, ob, OPENNMSMODEM_AUDIO_BLOCK);
        drain(a, &sa);
        drain(b, &sb);
        if (sa.connected && up_at < 0)
            up_at = t;
        if (up_at >= 0 && !sent && t - up_at >= idle_blocks) {
            opennmsmodem_station_send(a, tx, PAYLOAD);
            if (both)
                opennmsmodem_station_send(b, ty, PAYLOAD);
            sent = true;
        }
        if (sent && !closing && sb.nrx == PAYLOAD && (!both || sa.nrx == PAYLOAD)) {
            opennmsmodem_station_disconnect(a);
            closing = true;
        }
        if (closing && sa.disconnected && sb.disconnected)
            break;
        if (!closing && (sa.disconnected || sb.disconnected))
            break;
    }
    bool pass = ok && sa.connected && sb.connected && sb.nrx == PAYLOAD && !memcmp(tx, sb.rx, PAYLOAD) && sa.disconnected && sb.disconnected;
    if (both)
        pass = pass && sa.nrx == PAYLOAD && !memcmp(ty, sa.rx, PAYLOAD);
    printf("%-22s %s: connected %d/%d, %zu and %zu of %d bytes, disconnected %d/%d, %.1f s simulated\n", name, pass ? "pass" : "FAIL", sa.connected,
           sb.connected, sb.nrx, both ? sa.nrx : (size_t) PAYLOAD, PAYLOAD, sa.disconnected, sb.disconnected,
           (double) t * OPENNMSMODEM_AUDIO_BLOCK / OPENNMSMODEM_AUDIO_RATE);
    free(tx);
    free(ty);
    free(sa.rx);
    free(sb.rx);
    opennmsmodem_station_free(a);
    opennmsmodem_station_free(b);
    return pass;
}

#if OPENNMSMODEM_HAVE_HF
// A 500 Hz station does not answer a wider caller: the caller gives up after its retries, and the listener reports
// neither PENDING nor a link.
static bool run_unanswered(const char *name, int bw_a, int bw_b) {
    opennmsmodem_station *a = make(false, bw_a, "TEST1"), *b = make(false, bw_b, "TEST2");
    opennmsmodem_station_set_listen(b, true);
    side sa = {0}, sb = {0};
    double oa[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ob[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ia[OPENNMSMODEM_AUDIO_BLOCK], ib[OPENNMSMODEM_AUDIO_BLOCK];
    bool ok = opennmsmodem_station_connect(a, "TEST1", "TEST2", NULL, 0);
    long blocks = (long) LIMIT_S * OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK, t;
    for (t = 0; ok && t < blocks && !sa.disconnected; t++) {
        memcpy(ia, ob, sizeof ia);
        memcpy(ib, oa, sizeof ib);
        opennmsmodem_station_process(a, ia, oa, OPENNMSMODEM_AUDIO_BLOCK);
        opennmsmodem_station_process(b, ib, ob, OPENNMSMODEM_AUDIO_BLOCK);
        drain(a, &sa);
        drain(b, &sb);
    }
    bool pass = ok && sa.disconnected && !sa.connected && !sb.connected && !sb.pending;
    printf("%-22s %s: caller gave up %d, listener pending %d, connected %d/%d, %.1f s simulated\n", name, pass ? "pass" : "FAIL", sa.disconnected, sb.pending,
           sa.connected, sb.connected, (double) t * OPENNMSMODEM_AUDIO_BLOCK / OPENNMSMODEM_AUDIO_RATE);
    opennmsmodem_station_free(a);
    opennmsmodem_station_free(b);
    return pass;
}

// Times of the PTT edges of a station, read from its reports.
typedef struct {
    double on[16], off[16];
    size_t non, noff;
    bool gave_up;
} ptt_log;

static void drain_ptt(opennmsmodem_station *s, ptt_log *p, double t) {
    opennmsmodem_report r;
    while (opennmsmodem_station_pop(s, &r)) {
        if (r.kind == OPENNMSMODEM_REP_PTT && r.on && p->non < 16)
            p->on[p->non++] = t;
        else if (r.kind == OPENNMSMODEM_REP_PTT && !r.on && p->noff < 16)
            p->off[p->noff++] = t;
        else if (r.kind == OPENNMSMODEM_REP_HOST && (r.host.kind == OPENNMSMODEM_HE_DISCONNECTED || r.host.kind == OPENNMSMODEM_HE_UNABLE_TO_CONNECT))
            p->gave_up = true;
        opennmsmodem_report_free(&r);
    }
}

// A caller whose retry falls due while a long signal is on the channel (a slow reply) keys its next request only
// after the signal has ended. The signal is a recorded connect request of another station, played back to back for
// hold_s seconds from half a second after the caller's first request; with hold_s 0 nothing is played, which gives
// the undisturbed retry time.
static bool caller_waits(double hold_s, double *retry_after) {
    // Record one connect request of a third station.
    opennmsmodem_station *c = make(false, OPENNMSMODEM_BW2300, "TEST6");
    opennmsmodem_station_connect(c, "TEST6", "TEST7", NULL, 0);
    size_t cap = (size_t) 4 * OPENNMSMODEM_AUDIO_RATE, nrec = 0;
    double *rec = calloc(cap, sizeof *rec), in[OPENNMSMODEM_AUDIO_BLOCK] = {0}, out[OPENNMSMODEM_AUDIO_BLOCK];
    ptt_log pc = {0};
    for (long t = 0; t < 4L * OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK && pc.noff == 0; t++) {
        opennmsmodem_station_process(c, in, out, OPENNMSMODEM_AUDIO_BLOCK);
        drain_ptt(c, &pc, 0);
        if (pc.non > 0 && nrec + OPENNMSMODEM_AUDIO_BLOCK <= cap) {
            memcpy(rec + nrec, out, sizeof out);
            nrec += OPENNMSMODEM_AUDIO_BLOCK;
        }
    }
    opennmsmodem_station_free(c);
    // The caller calls nobody; the recording is played into its input.
    opennmsmodem_station *a = make(false, OPENNMSMODEM_BW2300, "TEST1");
    bool ok = nrec > 0 && opennmsmodem_station_connect(a, "TEST1", "TEST2", NULL, 0);
    ptt_log pa = {0};
    double play_from = -1, play_to = -1;
    size_t pos = 0;
    long blocks = 40L * OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK;
    for (long t = 0; ok && t < blocks && pa.non < 2; t++) {
        double now = (double) t * OPENNMSMODEM_AUDIO_BLOCK / OPENNMSMODEM_AUDIO_RATE;
        if (play_from < 0 && pa.noff == 1) {
            play_from = now + 0.5;
            play_to = play_from + hold_s;
        }
        for (size_t i = 0; i < OPENNMSMODEM_AUDIO_BLOCK; i++) {
            double ti = now + (double) i / OPENNMSMODEM_AUDIO_RATE;
            in[i] = 0;
            if (hold_s > 0 && play_from >= 0 && ti >= play_from && ti < play_to) {
                in[i] = rec[pos];
                pos = (pos + 1) % nrec;
            }
        }
        opennmsmodem_station_process(a, in, out, OPENNMSMODEM_AUDIO_BLOCK);
        drain_ptt(a, &pa, now);
    }
    bool pass = ok && pa.non >= 2 && pa.noff >= 1;
    *retry_after = pass ? pa.on[1] - pa.off[0] : -1;
    if (pass && hold_s > 0)
        pass = pa.on[1] >= play_to;
    opennmsmodem_station_free(a);
    free(rec);
    return pass;
}

static bool run_caller_waits(void) {
    double free_retry, held_retry;
    bool ok = caller_waits(0, &free_retry);
    double hold = free_retry + 2.0;
    ok &= caller_waits(hold, &held_retry);
    printf("%-22s %s: retry %.2f s after the request on a quiet channel, %.2f s with %.2f s of signal from 0.5 s\n", "HF caller waits", ok ? "pass" : "FAIL",
           free_retry, held_retry, hold);
    return ok;
}

// An FM station with a real transmit latency (as with a sound server) sends KISS frames, its receiver is set again
// while they go out, and it must then still take a KISS frame from another station: broadcast reception comes back
// once its own transmission has left the air.
#endif // OPENNMSMODEM_HAVE_HF

#if OPENNMSMODEM_HAVE_FM
static bool run_fm_broadcast_after_tx(void) {
    static const uint8_t f[] = {0x82, 0xa0, 0xa4, 0xa6, 0x40, 0x40, 0x60, 0x96, 0x62, 0x82, 0x84, 0x86, 0x40, 0x61, 0x03, 0xf0, 'h', 'i'};
    opennmsmodem_station *a = make(true, OPENNMSMODEM_FM_NARROW, "TEST1"), *b = make(true, OPENNMSMODEM_FM_NARROW, "TEST2");
    opennmsmodem_station_set_tx_latency(a, OPENNMSMODEM_AUDIO_RATE / 4, 0);
    opennmsmodem_station_set_kiss_rx(a, true);
    opennmsmodem_station_set_kiss_rx(b, true);
    // Three frames from a, queued at once, then (once a is quiet) one from b.
    bool ok = opennmsmodem_station_kiss(a, OPENNMSMODEM_KISS_AX25, f, sizeof f) && opennmsmodem_station_kiss(a, OPENNMSMODEM_KISS_AX25, f, sizeof f) &&
              opennmsmodem_station_kiss(a, OPENNMSMODEM_KISS_AX25, f, sizeof f);
    double oa[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ob[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ia[OPENNMSMODEM_AUDIO_BLOCK], ib[OPENNMSMODEM_AUDIO_BLOCK];
    long blocks = 40L * OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK, t, quiet_at = -1;
    int got_b = 0, got_a = 0;
    bool sent_b = false;
    for (t = 0; ok && t < blocks && !got_a; t++) {
        memcpy(ia, ob, sizeof ia);
        memcpy(ib, oa, sizeof ib);
        opennmsmodem_station_process(a, ia, oa, OPENNMSMODEM_AUDIO_BLOCK);
        opennmsmodem_station_process(b, ib, ob, OPENNMSMODEM_AUDIO_BLOCK);
        opennmsmodem_report r;
        while (opennmsmodem_station_pop(a, &r)) {
            if (r.kind == OPENNMSMODEM_REP_KISS)
                got_a++;
            opennmsmodem_report_free(&r);
        }
        while (opennmsmodem_station_pop(b, &r)) {
            if (r.kind == OPENNMSMODEM_REP_KISS)
                got_b++;
            opennmsmodem_report_free(&r);
        }
        // The receiver is set again during a's own transmission (here by LISTEN), as host commands and session
        // events do.
        if (t == OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK)
            opennmsmodem_station_set_listen(a, true);
        if (quiet_at < 0 && got_b >= 3 && !opennmsmodem_station_ptt(a))
            quiet_at = t;
        if (!sent_b && quiet_at >= 0 && t > quiet_at + OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK) {
            ok = opennmsmodem_station_kiss(b, OPENNMSMODEM_KISS_AX25, f, sizeof f);
            sent_b = true;
        }
    }
    bool pass = ok && got_b >= 3 && got_a == 1;
    printf("%-22s %s: frames a->b %d, b->a %d, %.1f s simulated\n", "FM KISS after own tx", pass ? "pass" : "FAIL", got_b, got_a,
           (double) t * OPENNMSMODEM_AUDIO_BLOCK / OPENNMSMODEM_AUDIO_RATE);
    opennmsmodem_station_free(a);
    opennmsmodem_station_free(b);
    return pass;
}
#endif // OPENNMSMODEM_HAVE_FM

static bool run(const char *name, bool fm, int bw) {
    return run_link(name, fm, bw, bw, false, 0.0);
}

// Frame 0 keeps failing while frame 1 keeps arriving: the reorder buffer must stay within OPENNMSMODEM_REORDER_MAX, and the bytes
// that do not fit must be refused and reported.
static bool reorder_bounded(void) {
    opennmsmodem_reorder r;
    memset(&r, 0, sizeof r);
    uint8_t data[64];
    memset(data, 0xA5, sizeof data);
    size_t peak = 0;
    int refused = 0;
    for (int turn = 0; turn < 5000; turn++) {
        opennmsmodem_bytes out = {0};
        if (!opennmsmodem_reorder_put(&r, data, sizeof data, sizeof data, &out))
            refused++;
        if (r.s.n > peak)
            peak = r.s.n;
        opennmsmodem_vec_free(&out);
    }
    bool ok = peak <= OPENNMSMODEM_REORDER_MAX && refused > 0;
    printf("reorder bound: %s (peak %zu slots, %d overflows)\n", ok ? "ok" : "FAIL", peak, refused);
    opennmsmodem_vec_free(&r.s);
    return ok;
}

#if OPENNMSMODEM_HAVE_FM
// Record 0 callsigns: valid fields (including empty vias) parse; a field that is not a callsign, or an SSID no station sends,
// discards the record even though its CRC is correct.
static bool record0_callsigns(void) {
    opennmsmodem_record0 r, p;
    uint8_t b[OPENNMSMODEM_RECORD0_LEN];
    opennmsmodem_record0_connect(&r, "TEST1", "TEST2", "", "", false, false);
    bool ok = opennmsmodem_record0_to_bytes(&r, b) && opennmsmodem_record0_parse(b, sizeof b, &p) && !strcmp(p.source, "TEST1") && !strcmp(p.target, "TEST2") &&
              p.via1[0] == 0 && p.via2[0] == 0;
    opennmsmodem_record0_connect(&r, "K#ABC", "TEST2", "", "", false, false);
    ok &= opennmsmodem_record0_to_bytes(&r, b) && !opennmsmodem_record0_parse(b, sizeof b, &p);
    opennmsmodem_record0_connect(&r, "TEST1-200", "TEST2", "", "", false, false);
    ok &= opennmsmodem_record0_to_bytes(&r, b) && !opennmsmodem_record0_parse(b, sizeof b, &p);
    printf("record 0 callsigns: %s\n", ok ? "ok" : "FAIL");
    return ok;
}
#endif // OPENNMSMODEM_HAVE_FM

// A files-mode chunk that cannot be inflated cancels the transfer once, and later data on the link is discarded.
static bool files_cancel(void) {
    opennmsmodem_files_reader rd;
    memset(&rd, 0, sizeof rd);
    opennmsmodem_blocks out = {0};
    const uint8_t bad[] = {0x80, 4, 0xFF, 0xFF, 0xFF, 0xFF}; // Deflated, 4 bytes of an invalid block type.
    const uint8_t good[] = {0x00, 3, 'a', 'b', 'c'};         // Stored chunk.
    bool ok = !opennmsmodem_files_reader_push(&rd, bad, sizeof bad, &out) && out.n == 0 && rd.cancelled;
    ok &= opennmsmodem_files_reader_push(&rd, good, sizeof good, &out) && out.n == 0;
    printf("files transfer cancelled on a bad chunk: %s\n", ok ? "ok" : "FAIL");
    opennmsmodem_blocks_free(&out);
    opennmsmodem_vec_free(&rd.buf);
    return ok;
}

// Growing a vector past what a byte count can express aborts the process, like a failed allocation; below that limit the
// vector grows as usual.
static bool vec_overflow(void) {
    fflush(stdout);
    pid_t p = fork();
    if (p == 0) {
        // The abort is the expected outcome: no core file is wanted for it, and its "out of memory" line is not shown, as
        // it would look like a crash of the test.
        struct rlimit nocore = {0, 0};
        setrlimit(RLIMIT_CORE, &nocore);
        if (!freopen("/dev/null", "w", stderr))
            _exit(2);
        void *v = NULL;
        size_t cap = 0;
        opennmsmodem_vec_grow_(&v, &cap, 8, SIZE_MAX / 4);
        _exit(0);
    }
    int st = 0;
    bool ok = p > 0 && waitpid(p, &st, 0) == p && WIFSIGNALED(st) && WTERMSIG(st) == SIGABRT;
    void *v = NULL;
    size_t cap = 0;
    opennmsmodem_vec_grow_(&v, &cap, 8, 100);
    ok &= cap >= 100;
    opennmsmodem_free(v);
    printf("vector growth limit: %s\n", ok ? "ok" : "FAIL");
    return ok;
}

// A frame that would overflow the reorder buffer is refused whole: the buffer keeps its gap, the host gets nothing from
// the refused frame, and the gap is filled by the retransmission that follows.
static bool reorder_overflow_refused(void) {
    opennmsmodem_link l;
    opennmsmodem_link_init(&l);
    l.comp = OPENNMSMODEM_COMP_OFF;
    opennmsmodem_blocks out = {0};
    const uint8_t tail[4] = {'A', 'B', 'C', 'D'};
    const uint8_t head[3] = {'x', 'y', 'z'};
    bool ok = opennmsmodem_link_deliver(&l, tail, sizeof tail, 3, &out) == OPENNMSMODEM_DELIVER_OK && out.n == 0;
    size_t before = l.slots.s.n;
    ok &= opennmsmodem_link_deliver(&l, tail, sizeof tail, OPENNMSMODEM_REORDER_MAX, &out) == OPENNMSMODEM_DELIVER_REORDER_FULL;
    ok &= out.n == 0 && l.slots.s.n == before;
    ok &= opennmsmodem_link_deliver(&l, head, sizeof head, 0, &out) == OPENNMSMODEM_DELIVER_OK;
    ok &= out.n == 1 && out.v[0].n == 7 && !memcmp(out.v[0].v, "xyzABCD", 7);
    for (size_t i = 0; i < out.n; i++)
        opennmsmodem_vec_free(&out.v[i]);
    opennmsmodem_vec_free(&out);
    opennmsmodem_link_free(&l);
    printf("reorder overflow refused: %s\n", ok ? "ok" : "FAIL");
    return ok;
}

// A text-compressed frame that inflates past OPENNMSMODEM_TC_MAX_OUT is refused without growing the output, and a normal frame
// still inflates to the text it was compressed from.
static bool text_inflate_bounded(void) {
    size_t n = OPENNMSMODEM_TC_MAX_OUT + 100000;
    uint8_t *in = malloc(n);
    memset(in, 'E', n);
    opennmsmodem_tc_encoded e = opennmsmodem_tc_compress(in, n, n, 0);
    opennmsmodem_bytes out = {0};
    bool ok = !opennmsmodem_tc_decompress(e.bytes.v, e.bytes.n, &out, NULL) && out.n == 0 && out.cap <= 2 * OPENNMSMODEM_TC_MAX_OUT;
    opennmsmodem_vec_free(&out);
    opennmsmodem_vec_free(&e.bytes);
    free(in);

    const char *text = "the quick brown fox";
    opennmsmodem_tc_encoded s = opennmsmodem_tc_compress((const uint8_t *) text, strlen(text), 7302, 0);
    opennmsmodem_bytes back = {0};
    ok &= opennmsmodem_tc_decompress(s.bytes.v, s.bytes.n, &back, NULL) && back.n == s.consumed && back.n > 0 && !memcmp(back.v, text, back.n);
    opennmsmodem_vec_free(&back);
    opennmsmodem_vec_free(&s.bytes);
    printf("text inflate bounded: %s\n", ok ? "ok" : "FAIL");
    return ok;
}

// CLEANTXBUFFER during a link: the station answers OK only with a link up, the queue shrinks to what is already on the
// air, and the peer receives an unbroken prefix of the data followed by what is sent after the clear.
// refused: the modem keeps its queue during a link (VARA FM answers CLEANTXBUFFER FAILED), so the test only checks that
// nothing is dropped.
static bool run_clean(const char *name, bool fm, int bw, bool refused) {
    enum { BIG = 60000, CAP = BIG + 64 };
    static const uint8_t end[16] = {'-', '-', ' ', 'a', 'f', 't', 'e', 'r', ' ', 'c', 'l', 'e', 'a', 'r', ' ', '-'};
    opennmsmodem_station *a = make(fm, bw, "TEST1"), *b = make(fm, bw, "TEST2");
    opennmsmodem_station_set_listen(b, true);
    uint8_t *tx = malloc(BIG);
    side sa = {0}, sb = {0};
    sb.rx = malloc(CAP);
    sb.cap = CAP;
    sa.rx = malloc(PAYLOAD);
    for (size_t i = 0; i < BIG; i++)
        tx[i] = (uint8_t) (i * 37u + (i >> 5));
    double oa[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ob[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ia[OPENNMSMODEM_AUDIO_BLOCK], ib[OPENNMSMODEM_AUDIO_BLOCK];
    bool idle_refused = !opennmsmodem_station_clear_tx(a);
    bool ok = opennmsmodem_station_connect(a, "TEST1", "TEST2", NULL, 0), sent = false, cleared = false, tail = false, closing = false;
    size_t before = 0, after = 0;
    long blocks = (long) LIMIT_S * OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK, t;
    for (t = 0; ok && t < blocks; t++) {
        memcpy(ia, ob, sizeof ia);
        memcpy(ib, oa, sizeof ib);
        opennmsmodem_station_process(a, ia, oa, OPENNMSMODEM_AUDIO_BLOCK);
        opennmsmodem_station_process(b, ib, ob, OPENNMSMODEM_AUDIO_BLOCK);
        drain(a, &sa);
        drain(b, &sb);
        if (sa.connected && !sent) {
            opennmsmodem_station_send(a, tx, BIG);
            sent = true;
        }
        if (sent && !cleared && sb.nrx > 0) {
            before = opennmsmodem_station_buffered(a);
            cleared = opennmsmodem_station_clear_tx(a);
            after = opennmsmodem_station_buffered(a);
            if (!cleared || refused)
                break;
        }
        if (cleared && !tail && opennmsmodem_station_buffered(a) == 0) {
            opennmsmodem_station_send(a, end, sizeof end);
            tail = true;
        }
        if (tail && !closing && sb.nrx >= sizeof end && !memcmp(sb.rx + sb.nrx - sizeof end, end, sizeof end)) {
            opennmsmodem_station_disconnect(a);
            closing = true;
        }
        if (closing && sa.disconnected && sb.disconnected)
            break;
        if (!closing && (sa.disconnected || sb.disconnected))
            break;
    }
    size_t prefix = sb.nrx >= sizeof end ? sb.nrx - sizeof end : 0;
    bool pass = refused ? ok && idle_refused && !cleared && before > 0 && after == before
                        : ok && idle_refused && cleared && after < before && closing && prefix < BIG && !memcmp(sb.rx, tx, prefix) && sa.disconnected &&
                              sb.disconnected;
    printf("%-10s CLEANTXBUFFER %s: queue %zu -> %zu bytes, peer got %zu bytes of data then the tail, %.1f s simulated\n", name, pass ? "pass" : "FAIL", before,
           after, prefix, (double) t * OPENNMSMODEM_AUDIO_BLOCK / OPENNMSMODEM_AUDIO_RATE);
    free(tx);
    free(sa.rx);
    free(sb.rx);
    opennmsmodem_station_free(a);
    opennmsmodem_station_free(b);
    return pass;
}

// On a files-mode link the queue is cut only at a chunk boundary, and the stager is emptied.
static bool clear_files_boundary(void) {
    opennmsmodem_link l;
    opennmsmodem_link_init(&l);
    l.comp = OPENNMSMODEM_COMP_FILES;
    opennmsmodem_bytes q = {0};
    uint8_t raw[300];
    for (size_t i = 0; i < sizeof raw; i++)
        raw[i] = (uint8_t) (i * 151u);
    opennmsmodem_files_chunk(raw, 100, &q);
    size_t first = q.n;
    opennmsmodem_files_chunk(raw + 100, 200, &q);
    opennmsmodem_vec_append(&l.files.stage, raw, 10);
    size_t total = q.n;
    size_t dropped = opennmsmodem_link_clear_queue(&l, true, &q, 3);
    bool ok = q.n == first && dropped == total - first + 10 && l.files.stage.n == 0;
    dropped = opennmsmodem_link_clear_queue(&l, true, &q, 0);
    ok &= q.n == 0 && dropped == first;
    opennmsmodem_vec_free(&q);
    opennmsmodem_link_free(&l);
    printf("clear queue at a files-mode chunk boundary: %s\n", ok ? "ok" : "FAIL");
    return ok;
}

static bool files_chunk_largest(void) {
    enum { N = 0x7fff };
    uint8_t *raw = malloc(N);
    for (size_t i = 0; i < N; i++)
        raw[i] = (uint8_t) (i * 2654435761u >> 13);
    opennmsmodem_bytes q = {0};
    opennmsmodem_files_chunk(raw, N, &q);
    size_t len = ((size_t) (q.v[0] & 0x7f) << 8) | q.v[1];
    bool ok = q.n == 2 + len && len <= N && ((q.v[0] & 0x80) != 0 || len == N);
    opennmsmodem_vec_free(&q);
    free(raw);
    printf("files-mode chunk of the largest length: %s\n", ok ? "ok" : "FAIL");
    return ok;
}

#if OPENNMSMODEM_HAVE_FM
// Outputs of an FM session after one received record 0: the reply transmitted (if any), and whether PENDING or a log line
// was reported.
typedef struct {
    bool tx, pending, log;
    opennmsmodem_record0 reply;
} fm_seen;

static fm_seen fm_collect(opennmsmodem_fm_session *s) {
    fm_seen v;
    memset(&v, 0, sizeof v);
    opennmsmodem_fm_output o;
    while (opennmsmodem_fm_session_pop(s, &o)) {
        if (o.kind == OPENNMSMODEM_OUT_TX && o.tx.data && o.tx.record == OPENNMSMODEM_FMR_CONNECT && o.tx.frames.n == 1)
            v.tx = opennmsmodem_record0_parse(o.tx.frames.v[0].v, o.tx.frames.v[0].n, &v.reply);
        if (o.kind == OPENNMSMODEM_OUT_HOST && o.host.kind == OPENNMSMODEM_HE_PENDING)
            v.pending = true;
        if (o.kind == OPENNMSMODEM_OUT_HOST && o.host.kind == OPENNMSMODEM_HE_LOG)
            v.log = true;
        opennmsmodem_fm_output_free(&o);
    }
    return v;
}

static void fm_hear(opennmsmodem_fm_session *s, opennmsmodem_time now, const opennmsmodem_record0 *r, double snr_db) {
    uint8_t b[OPENNMSMODEM_RECORD0_LEN];
    opennmsmodem_record0_to_bytes(r, b);
    opennmsmodem_fm_data_in d;
    memset(&d, 0, sizeof d);
    d.record = OPENNMSMODEM_FMR_CONNECT;
    d.nframes = 1;
    d.t_end = now;
    d.frames[0].ok = true;
    d.frames[0].bytes = b;
    d.frames[0].n = sizeof b;
    d.frames[0].snr_db = snr_db;
    opennmsmodem_fm_session_on_data(s, now, &d);
}

// HF headers carry the encryption key slot in bits 4-5 of the flags byte; a header with a slot must not bring a link up.
// An FM connect request with the AES flag is not answered.
static bool encryption_refused(void) {
    bool ok = true;
#if OPENNMSMODEM_HAVE_HF
    opennmsmodem_hf_header h, p;
    memset(&h, 0, sizeof h);
    snprintf(h.call, sizeof h.call, "%s", "TEST1");
    h.valid = true;
    h.comp = 1;
    h.enc_slot = 2;
    uint8_t f[64];
    opennmsmodem_hf_header_frame(&h, 40, 0, 0, f);
    ok = opennmsmodem_hf_header_parse(f, 40, &p) && p.enc_slot == 2 && p.comp == 1 && p.valid && (f[7] & 0x30) == 0x20;
#endif // OPENNMSMODEM_HAVE_HF

    opennmsmodem_fm_config c;
    opennmsmodem_fm_config_init(&c, OPENNMSMODEM_FM_NARROW, "TEST2");
    opennmsmodem_fm_session *s = opennmsmodem_fm_session_new(&c);
    fm_collect(s);
    opennmsmodem_record0 r;
    opennmsmodem_record0_connect(&r, "TEST1", "TEST2", "", "", false, false);
    r.aes = true;
    fm_hear(s, 48000, &r, 20.0);
    fm_seen v = fm_collect(s);
    ok &= !v.pending && !v.tx && v.log && opennmsmodem_fm_session_state(s) == OPENNMSMODEM_FMS_LISTEN;
    r.aes = false;
    fm_hear(s, 96000, &r, 20.0);
    v = fm_collect(s);
    ok &= v.pending;
    opennmsmodem_fm_session_free(s);
    printf("encrypted links refused: %s\n", ok ? "ok" : "FAIL");
    return ok;
}

// A ping is answered with a reply from the called station back to the caller, its S/N byte and VU level; an autotune
// burst is answered after its last frame with the best S/N and the index it was heard at.
static bool fm_probes(void) {
    opennmsmodem_fm_config c;
    opennmsmodem_fm_config_init(&c, OPENNMSMODEM_FM_WIDE, "TEST2");
    opennmsmodem_fm_session *s = opennmsmodem_fm_session_new(&c);
    fm_collect(s);
    opennmsmodem_fm_session_set_rx_level(s, -12.4);
    opennmsmodem_record0 r;
    opennmsmodem_record0_connect(&r, "TEST1", "TEST2", "", "", false, true);
    r.kind = OPENNMSMODEM_R0_PING;
    r.control = 0;
    fm_hear(s, 48000, &r, 13.5);
    fm_seen v = fm_collect(s);
    bool ok = v.tx && v.reply.kind == OPENNMSMODEM_R0_REPLY && !strcmp(v.reply.source, "TEST2") && !strcmp(v.reply.target, "TEST1") && v.reply.wide &&
              v.reply.info == opennmsmodem_snr_byte(13.5 + OPENNMSMODEM_FM_SNR_OFFSET_DB) && v.reply.aux == 12 && v.reply.hop == 0;
    opennmsmodem_fm_session_on_tx_done(s, 96000);
    fm_collect(s);

    opennmsmodem_time now = 10 * OPENNMSMODEM_SECOND;
    const double snr[OPENNMSMODEM_AUTOTUNE_FRAMES] = {4, 8, 15, 22, 27, 30, 26, 21, 18, 12};
    r.kind = OPENNMSMODEM_R0_AUTOTUNE;
    bool early = false;
    for (int i = 1; i <= OPENNMSMODEM_AUTOTUNE_FRAMES; i++) {
        r.info = (uint8_t) i;
        fm_hear(s, now, &r, snr[i - 1] - OPENNMSMODEM_FM_SNR_OFFSET_DB);
        v = fm_collect(s);
        if (i < OPENNMSMODEM_AUTOTUNE_FRAMES)
            early |= v.tx;
        now += OPENNMSMODEM_SECOND;
    }
    ok &= !early && v.tx && v.reply.kind == OPENNMSMODEM_R0_REPLY && !strcmp(v.reply.target, "TEST1") && v.reply.info == opennmsmodem_snr_byte(30.0) &&
          v.reply.aux == 6 * 4 + OPENNMSMODEM_AUTOTUNE_NONE;
    opennmsmodem_fm_session_on_tx_done(s, now);
    fm_collect(s);

    // A burst whose last frames are lost is answered when its time runs out; the best frame is the highest index heard.
    for (int i = 1; i <= 7; i++) {
        r.info = (uint8_t) i;
        fm_hear(s, now, &r, 5.0 + i - OPENNMSMODEM_FM_SNR_OFFSET_DB);
        fm_collect(s);
        now += OPENNMSMODEM_SECOND;
    }
    opennmsmodem_time due = opennmsmodem_fm_session_next_deadline(s);
    ok &= due != OPENNMSMODEM_NO_TIME && due > now;
    opennmsmodem_fm_session_poll(s, due);
    v = fm_collect(s);
    ok &= v.tx && v.reply.aux == 7 * 4 + OPENNMSMODEM_AUTOTUNE_NONE && v.reply.info == opennmsmodem_snr_byte(12.0);
    opennmsmodem_fm_session_free(s);
    printf("FM ping and autotune answered: %s\n", ok ? "ok" : "FAIL");
    return ok;
}
#endif // OPENNMSMODEM_HAVE_FM

// A link between two calls whose SSIDs have several spellings ("-01" is "-1" and "-16" is "-T" on the air). The caller
// dials the answerer as the answerer's MYCALL spells it; the answerer shows the caller in its on-air form and itself
// with the spelling of its MYCALL, and the data must cross.
static bool run_calls(const char *name, bool fm, int bw, const char *ca, const char *cb, const char *want_a, const char *want_b) {
    opennmsmodem_station *a = make(fm, bw, ca), *b = make(fm, bw, cb);
    opennmsmodem_station_set_listen(b, true);
    uint8_t *tx = malloc(PAYLOAD);
    side sa = {0}, sb = {0};
    sa.rx = malloc(PAYLOAD);
    sb.rx = malloc(PAYLOAD);
    for (size_t i = 0; i < PAYLOAD; i++)
        tx[i] = (uint8_t) (i * 131u + 7u);
    double oa[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ob[OPENNMSMODEM_AUDIO_BLOCK] = {0}, ia[OPENNMSMODEM_AUDIO_BLOCK], ib[OPENNMSMODEM_AUDIO_BLOCK];
    bool ok = opennmsmodem_station_connect(a, ca, cb, NULL, 0), sent = false;
    char shown_a[OPENNMSMODEM_CALL_MAX] = "", shown_b[OPENNMSMODEM_CALL_MAX] = "";
    long blocks = (long) LIMIT_S * OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK, t;
    for (t = 0; ok && t < blocks; t++) {
        memcpy(ia, ob, sizeof ia);
        memcpy(ib, oa, sizeof ib);
        opennmsmodem_station_process(a, ia, oa, OPENNMSMODEM_AUDIO_BLOCK);
        opennmsmodem_station_process(b, ib, ob, OPENNMSMODEM_AUDIO_BLOCK);
        opennmsmodem_report r;
        while (opennmsmodem_station_pop(b, &r)) {
            if (r.kind == OPENNMSMODEM_REP_HOST && r.host.kind == OPENNMSMODEM_HE_CONNECTED) {
                sb.connected = true;
                snprintf(shown_a, sizeof shown_a, "%s", r.host.caller);
                snprintf(shown_b, sizeof shown_b, "%s", r.host.answerer);
            } else if (r.kind == OPENNMSMODEM_REP_HOST && r.host.kind == OPENNMSMODEM_HE_DATA && sb.nrx + r.host.data.n <= PAYLOAD) {
                memcpy(sb.rx + sb.nrx, r.host.data.v, r.host.data.n);
                sb.nrx += r.host.data.n;
            } else if (r.kind == OPENNMSMODEM_REP_HOST && (r.host.kind == OPENNMSMODEM_HE_DISCONNECTED || r.host.kind == OPENNMSMODEM_HE_TIMED_OUT))
                sb.disconnected = true;
            opennmsmodem_report_free(&r);
        }
        drain(a, &sa);
        if (sa.connected && !sent) {
            opennmsmodem_station_send(a, tx, PAYLOAD);
            sent = true;
        }
        if (sb.nrx == PAYLOAD || sa.disconnected || sb.disconnected)
            break;
    }
    bool pass = ok && sa.connected && sb.connected && sb.nrx == PAYLOAD && !memcmp(tx, sb.rx, PAYLOAD) && !strcmp(shown_a, want_a) && !strcmp(shown_b, want_b);
    printf("%-22s %s: %s -> %s shown as %s -> %s, connected %d/%d, %zu/%d bytes, %.1f s simulated\n", name, pass ? "pass" : "FAIL", ca, cb, shown_a, shown_b,
           sa.connected, sb.connected, sb.nrx, PAYLOAD, (double) t * OPENNMSMODEM_AUDIO_BLOCK / OPENNMSMODEM_AUDIO_RATE);
    opennmsmodem_station_free(a);
    opennmsmodem_station_free(b);
    free(tx);
    free(sa.rx);
    free(sb.rx);
    return pass;
}

int main(void) {
    mm_mem_install();
    printf("built: %s\n", opennmsmodem_features_text());
    bool ok = reorder_bounded();
    ok &= reorder_overflow_refused();
    ok &= text_inflate_bounded();
#if OPENNMSMODEM_HAVE_FM
    ok &= record0_callsigns();
#endif
    ok &= files_cancel();
    ok &= vec_overflow();
    ok &= clear_files_boundary();
    ok &= files_chunk_largest();
#if OPENNMSMODEM_HAVE_FM
    ok &= encryption_refused();
    ok &= fm_probes();
#endif
#if OPENNMSMODEM_HAVE_HF
    ok &= run("HF 500", false, OPENNMSMODEM_BW500);
    ok &= run("HF 2300", false, OPENNMSMODEM_BW2300);
    ok &= run("HF 2750", false, OPENNMSMODEM_BW2750);
#endif
#if OPENNMSMODEM_HAVE_FM
    ok &= run("FM narrow", true, OPENNMSMODEM_FM_NARROW);
    ok &= run("FM wide", true, OPENNMSMODEM_FM_WIDE);
#endif
#if OPENNMSMODEM_HAVE_HF
    // A 2300 Hz station answers a 500 Hz caller at 500 Hz; a 500 Hz station does not answer a 2300 Hz caller.
    ok &= run_link("HF 500 calls 2300", false, OPENNMSMODEM_BW500, OPENNMSMODEM_BW2300, false, 0.0);
    ok &= run_unanswered("HF 2300 calls 500", OPENNMSMODEM_BW2300, OPENNMSMODEM_BW500);
    // A caller keeps its next request back while a signal is on the channel.
    ok &= run_caller_waits();
#endif
#if OPENNMSMODEM_HAVE_FM
    // An FM station takes KISS frames again once its own have left the air.
    ok &= run_fm_broadcast_after_tx();
#endif
#if OPENNMSMODEM_HAVE_HF
    // Data queued on both sides at once after an idle poll: the turn is asked for by both, and one must yield.
    ok &= run_link("HF 2300 both, idle", false, OPENNMSMODEM_BW2300, OPENNMSMODEM_BW2300, true, 15.0);
#endif
#if OPENNMSMODEM_HAVE_FM
    ok &= run_link("FM narrow both, idle", true, OPENNMSMODEM_FM_NARROW, OPENNMSMODEM_FM_NARROW, true, 15.0);
#endif
#if OPENNMSMODEM_HAVE_HF
    ok &= run_clean("HF 500", false, OPENNMSMODEM_BW500, false);
    ok &= run_clean("HF 2300", false, OPENNMSMODEM_BW2300, false);
#endif
#if OPENNMSMODEM_HAVE_FM
    ok &= run_clean("FM narrow", true, OPENNMSMODEM_FM_NARROW, true);
#endif
    // SSID spellings that share one packed code.
#if OPENNMSMODEM_HAVE_HF
    ok &= run_calls("HF 2300 SSID -01", false, OPENNMSMODEM_BW2300, "TEST1-01", "TEST2", "TEST1-1", "TEST2");
    ok &= run_calls("HF 2300 SSID -16", false, OPENNMSMODEM_BW2300, "TEST1-16", "TEST2-17", "TEST1-T", "TEST2-17");
#endif
#if OPENNMSMODEM_HAVE_FM
    ok &= run_calls("FM narrow SSID -01", true, OPENNMSMODEM_FM_NARROW, "TEST1", "TEST2-01", "TEST1", "TEST2-01");
    ok &= run_calls("FM narrow SSID -16", true, OPENNMSMODEM_FM_NARROW, "TEST1-16", "TEST2-R", "TEST1-T", "TEST2-R");
    ok &= run_calls("FM narrow SSID -19", true, OPENNMSMODEM_FM_NARROW, "TEST1-19", "TEST2-18", "TEST1-L", "TEST2-18");
#endif
    return ok ? 0 : 1;
}
