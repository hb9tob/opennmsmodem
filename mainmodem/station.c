/// @file station.c
/// @brief Station: the HF or FM modem glued to its ARQ session, transmit scheduler, busy detector and reports.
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

#include "station.h"
#include "mainmodem_config.h"

#include <stdarg.h>

#include "busy.h"
#include "call.h"
#include "cwid.h"
#if OPENNMSMODEM_HAVE_FM
#include "fm_rx.h"
#include "fm_tx.h"
#endif
#if OPENNMSMODEM_HAVE_HF
#include "hf_rx.h"
#include "hf_tx.h"
#include "hf_unproto.h"
#endif
#include "rnd.h"
#include "runtime.h"

// Kind of station. A modem that is not built has no code in this file: ST_PICK and ST_RUN keep only the argument of the
// kind that exists (the other argument never reaches the compiler), and the station kind is not even tested.
#if OPENNMSMODEM_HAVE_HF && OPENNMSMODEM_HAVE_FM
#define ST_PICK(s, fm_expr, hf_expr) ((s)->fm ? (fm_expr) : (hf_expr))
#define ST_RUN(s, fm_stmt, hf_stmt)                                                                                                                            \
    do {                                                                                                                                                       \
        if ((s)->fm) {                                                                                                                                         \
            fm_stmt;                                                                                                                                           \
        } else {                                                                                                                                               \
            hf_stmt;                                                                                                                                           \
        }                                                                                                                                                      \
    } while (0)
#elif OPENNMSMODEM_HAVE_FM
#define ST_PICK(s, fm_expr, hf_expr) (fm_expr)
#define ST_RUN(s, fm_stmt, hf_stmt)                                                                                                                            \
    do {                                                                                                                                                       \
        (void) (s);                                                                                                                                            \
        fm_stmt;                                                                                                                                               \
    } while (0)
#else
#define ST_PICK(s, fm_expr, hf_expr) (hf_expr)
#define ST_RUN(s, fm_stmt, hf_stmt)                                                                                                                            \
    do {                                                                                                                                                       \
        (void) (s);                                                                                                                                            \
        hf_stmt;                                                                                                                                               \
    } while (0)
#endif

// Reports.

typedef OPENNMSMODEM_VEC(opennmsmodem_report) reports;

void opennmsmodem_report_free(opennmsmodem_report *r) {
    if (r->kind == OPENNMSMODEM_REP_HOST)
        opennmsmodem_host_event_free(&r->host);
    opennmsmodem_free(r->text);
    r->text = NULL;
    opennmsmodem_vec_free(&r->data);
}

static opennmsmodem_report rep_make(opennmsmodem_rep_kind k) {
    opennmsmodem_report r;
    memset(&r, 0, sizeof r);
    r.kind = k;
    return r;
}

static void rep_insert(reports *v, size_t i, opennmsmodem_report r) {
    opennmsmodem_vec_push(v, r);
    if (i < v->n - 1) {
        memmove(v->v + i + 1, v->v + i, (v->n - 1 - i) * sizeof *v->v);
        v->v[i] = r;
    }
}

static bool rep_pop_front(reports *v, opennmsmodem_report *out) {
    if (v->n == 0)
        return false;
    *out = v->v[0];
    opennmsmodem_vec_drain_front(v, 1);
    return true;
}

static void rep_trace(reports *v, const char *fmt, ...) OPENNMSMODEM_PRINTF(2, 3);

static void rep_trace(reports *v, const char *fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_TRACE);
    r.text = opennmsmodem_strdup(b);
    opennmsmodem_vec_push(v, r);
}

static void rep_host(reports *v, opennmsmodem_host_event e) {
    opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_HOST);
    r.host = e;
    opennmsmodem_vec_push(v, r);
}

static void rep_simple(reports *v, opennmsmodem_rep_kind k) {
    opennmsmodem_vec_push(v, rep_make(k));
}

#if OPENNMSMODEM_HAVE_GUI
static void rep_ind(reports *v, opennmsmodem_ind_kind k) {
    if (k == OPENNMSMODEM_IND_NONE)
        return;
    opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_IND);
    r.ind = k;
    opennmsmodem_vec_push(v, r);
}
#else
#define rep_ind(v, k) ((void) 0)
#endif // OPENNMSMODEM_HAVE_GUI

// Hexadecimal text of a frame for the trace, cut to what fits in out.
static void trace_hex(const uint8_t *b, size_t n, char *out, size_t cap) {
    size_t k = 0;
    for (size_t j = 0; j < n && k + 2 < cap; j++)
        k += (size_t) snprintf(out + k, cap - k, "%02x", b[j]);
    out[k] = 0;
}

#if OPENNMSMODEM_HAVE_HF && OPENNMSMODEM_HAVE_GUI
// Maps an HF control code to the indicator the operator sees.
static opennmsmodem_ind_kind hf_ind(uint32_t code) {
    opennmsmodem_bw bw;
    uint32_t alias, q;
    if (opennmsmodem_hc_connect_reply_q(code, &bw, &q))
        return OPENNMSMODEM_IND_ACK;
    if (opennmsmodem_hc_connect_req_alias(code, &bw, &alias) || opennmsmodem_hc_start_level(code) != 0)
        return OPENNMSMODEM_IND_REQ;
    switch (code) {
        case OPENNMSMODEM_HC_ACK_STAY:
        case OPENNMSMODEM_HC_ACK_UP2:
        case OPENNMSMODEM_HC_ACK_DOWN:
        case OPENNMSMODEM_HC_ACK_UP1:
        case OPENNMSMODEM_HC_ACK_UP3:
        case OPENNMSMODEM_HC_ACK_UP4:
        case OPENNMSMODEM_HC_ACK_SECOND_ONLY:
        case OPENNMSMODEM_HC_ACK_FIRST_ONLY:
        case OPENNMSMODEM_HC_GO_AHEAD:
            return OPENNMSMODEM_IND_ACK;
        case OPENNMSMODEM_HC_NACK:
        case OPENNMSMODEM_HC_NACK_MISSED:
            return OPENNMSMODEM_IND_NACK;
        case OPENNMSMODEM_HC_QRT:
        case OPENNMSMODEM_HC_QRT_NO_CWID:
            return OPENNMSMODEM_IND_QRT;
        case OPENNMSMODEM_HC_BREAK:
            return OPENNMSMODEM_IND_BREAK;
        case OPENNMSMODEM_HC_IDLE:
        case OPENNMSMODEM_HC_NO_TRAFFIC:
            return OPENNMSMODEM_IND_IDLE;
        case OPENNMSMODEM_HC_ACK_REQ_0:
        case OPENNMSMODEM_HC_ACK_REQ_1:
            return OPENNMSMODEM_IND_REQ;
        default:
            return OPENNMSMODEM_IND_NONE;
    }
}
#endif // OPENNMSMODEM_HAVE_HF

#if OPENNMSMODEM_HAVE_FM && OPENNMSMODEM_HAVE_GUI
// Maps an FM control code to the indicator the operator sees.
static opennmsmodem_ind_kind fm_ind(uint32_t code) {
    switch (code) {
        case OPENNMSMODEM_FC_ACK_STAY:
        case OPENNMSMODEM_FC_ACK_UP2:
        case OPENNMSMODEM_FC_ACK_DOWN:
        case OPENNMSMODEM_FC_ACK_UP1:
        case OPENNMSMODEM_FC_ACK_UP3:
        case OPENNMSMODEM_FC_ACK_UP6:
        case OPENNMSMODEM_FC_ACK_SECOND_ONLY:
        case OPENNMSMODEM_FC_ACK_FIRST_ONLY:
        case OPENNMSMODEM_FC_GO_AHEAD:
        case OPENNMSMODEM_FC_CONNECT_REPLY_NARROW:
        case OPENNMSMODEM_FC_CONNECT_REPLY_WIDE:
            return OPENNMSMODEM_IND_ACK;
        case OPENNMSMODEM_FC_NACK:
        case OPENNMSMODEM_FC_RELAY_FAILED:
            return OPENNMSMODEM_IND_NACK;
        case OPENNMSMODEM_FC_QRT:
            return OPENNMSMODEM_IND_QRT;
        case OPENNMSMODEM_FC_BREAK:
            return OPENNMSMODEM_IND_BREAK;
        case OPENNMSMODEM_FC_IDLE:
        case OPENNMSMODEM_FC_NO_TRAFFIC:
            return OPENNMSMODEM_IND_IDLE;
        case OPENNMSMODEM_FC_ACK_REQ_0:
        case OPENNMSMODEM_FC_ACK_REQ_1:
            return OPENNMSMODEM_IND_REQ;
        default:
            return OPENNMSMODEM_IND_NONE;
    }
}
#endif // OPENNMSMODEM_HAVE_FM

static double secs(opennmsmodem_time t) {
    return (double) t / (double) OPENNMSMODEM_SECOND;
}

// Transmit scheduler.

typedef enum { K_SESSION, K_DIGI, K_ANNOUNCE, K_FRAGMENT } burst_kind;

typedef struct {
    opennmsmodem_f64v samples;
    size_t tail, pos;
    opennmsmodem_time earliest;
    reports keyed;
    burst_kind kind;
    bool last;
} burst;

typedef struct {
    OPENNMSMODEM_VEC(burst) bursts;
    opennmsmodem_time hold_until;
    bool ptt;
    opennmsmodem_time latency, lag;
    bool has_unkey;
    opennmsmodem_time unkey_at;
    size_t unkey_ready;
    bool has_tune;
    opennmsmodem_f64v tone;
    size_t tone_pos;
    bool in_stream;
    bool air, air_block;
    opennmsmodem_time rekey_gap, rekey_at;
} sched;

static void burst_free(burst *b) {
    opennmsmodem_vec_free(&b->samples);
    for (size_t i = 0; i < b->keyed.n; i++)
        opennmsmodem_report_free(&b->keyed.v[i]);
    opennmsmodem_vec_free(&b->keyed);
}

static bool sched_empty(const sched *s) {
    return s->bursts.n == 0 && !s->has_unkey;
}

static void sched_hold(sched *s, opennmsmodem_time until) {
    s->hold_until = OPENNMSMODEM_MAX(s->hold_until, until - s->latency);
}

static opennmsmodem_time sched_after_hold(const sched *s, opennmsmodem_time now) {
    return OPENNMSMODEM_MAX(now, s->hold_until);
}

static opennmsmodem_time sched_next_start(const sched *s, opennmsmodem_time now) {
    return s->bursts.n > 0 || (s->ptt && !s->has_unkey) ? now : sched_after_hold(s, now);
}

static void sched_push(sched *s, opennmsmodem_f64v samples, size_t tail, opennmsmodem_time earliest, reports keyed, burst_kind kind, bool last) {
    burst b = {samples, tail, 0, earliest, keyed, kind, last};
    opennmsmodem_vec_push(&s->bursts, b);
}

static void sched_key(sched *s, reports *r) {
    s->has_unkey = false;
    if (!s->ptt) {
        s->ptt = true;
        opennmsmodem_report p = rep_make(OPENNMSMODEM_REP_PTT);
        p.on = true;
        opennmsmodem_vec_push(r, p);
    }
}

static void sched_unkey_at(sched *s, opennmsmodem_time end, reports *r, size_t mark) {
    opennmsmodem_time hold = s->latency - s->lag;
    if (hold <= 0) {
        s->ptt = false;
        opennmsmodem_report p = rep_make(OPENNMSMODEM_REP_PTT);
        p.on = false;
        rep_insert(r, mark, p);
    } else {
        s->has_unkey = true;
        s->unkey_at = end + hold;
        s->unkey_ready = mark;
    }
}

static void sched_unkey_if_empty(sched *s, opennmsmodem_time now, reports *r) {
    if (s->bursts.n == 0 && s->ptt)
        sched_unkey_at(s, now, r, r->n);
}

static void sched_stop_tune(sched *s) {
    s->has_tune = false;
}

static void sched_untune(sched *s, opennmsmodem_time now, reports *r) {
    if (s->has_tune) {
        s->has_tune = false;
        sched_unkey_if_empty(s, now, r);
    }
}

static bool sched_pop(sched *s, reports *r, opennmsmodem_report *out) {
    if (s->has_unkey) {
        if (s->unkey_ready == 0)
            return false;
        s->unkey_ready--;
    }
    return rep_pop_front(r, out);
}

typedef enum { NX_IDLE, NX_SAMPLE, NX_LAST } next_kind;

typedef struct {
    next_kind k;
    double sample;
    burst_kind kind;
    bool last;
    opennmsmodem_time start, end;
} next_t;

// Records whether sample t is transmitted by a stream-keyed transmitter. An idle sample stays on the air only between
// bursts that follow each other within the PTT hold; when the air ends, the next burst waits for the re-keying gap.
static void sched_air(sched *s, opennmsmodem_time t, bool sample) {
    bool air = sample;
    if (!air && s->air && s->ptt)
        air = !s->has_unkey || (s->bursts.n > 0 && s->bursts.v[0].earliest <= s->unkey_at);
    if (s->air && !air)
        s->rekey_at = t + s->rekey_gap;
    s->air = air;
    s->air_block |= air;
}

static next_t sched_next(sched *s, opennmsmodem_time t, reports *r) {
    next_t n = {NX_IDLE, 0.0, K_SESSION, false, 0, 0};
    burst *b = s->bursts.n ? &s->bursts.v[0] : NULL;
    bool gated = s->in_stream && !s->air && t < s->rekey_at;
    if (!(b && (b->pos > 0 || (t >= b->earliest && !gated)))) {
        if (s->has_unkey && t >= s->unkey_at) {
            s->has_unkey = false;
            s->ptt = false;
            opennmsmodem_report p = rep_make(OPENNMSMODEM_REP_PTT);
            p.on = false;
            rep_insert(r, s->unkey_ready, p);
        }
        if (!s->has_tune || gated) {
            sched_air(s, t, false);
            return n;
        }
        n.k = NX_SAMPLE;
        n.sample = s->tone.v[s->tone_pos];
        s->tone_pos = (s->tone_pos + 1) % s->tone.n;
        sched_key(s, r);
        sched_air(s, t, true);
        return n;
    }
    sched_key(s, r);
    sched_air(s, t, true);
    if (b->pos == 0) {
        for (size_t i = 0; i < b->keyed.n; i++)
            opennmsmodem_vec_push(r, b->keyed.v[i]);
        b->keyed.n = 0;
    }
    double sample = b->pos < b->samples.n ? b->samples.v[b->pos] : 0.0;
    size_t len = b->samples.n + b->tail;
    b->pos++;
    n.sample = sample;
    if (b->pos < len) {
        n.k = NX_SAMPLE;
        return n;
    }
    n.k = NX_LAST;
    n.kind = b->kind;
    n.last = b->last;
    n.end = t + 1;
    n.start = n.end - (opennmsmodem_time) len;
    burst_free(b);
    opennmsmodem_vec_drain_front(&s->bursts, 1);
    return n;
}

static void sched_release(sched *s, opennmsmodem_time end, reports *r, size_t mark) {
    if (s->bursts.n == 0 || s->bursts.v[0].earliest > end)
        sched_unkey_at(s, end, r, mark);
}

static void sched_free(sched *s) {
    for (size_t i = 0; i < s->bursts.n; i++)
        burst_free(&s->bursts.v[i]);
    opennmsmodem_vec_free(&s->bursts);
    opennmsmodem_vec_free(&s->tone);
}

// Station state.

#define HF_FRAGMENT_GAP 1920
#define KISS_SALT 0x6B697373ULL
#define FM_SILENT_TAIL (45 * 1152)
#define FM_WAVEOUT_QUEUE (200 * 256)
#define FM_DATA_OVERHANG (FM_SILENT_TAIL - FM_WAVEOUT_QUEUE)
#define FM_SEED_MIX 0x9E3779B97F4A7C15ULL
#if OPENNMSMODEM_HAVE_FM
#define FM_FRAGMENT_GAP 480
#define FM_PERSIST_TICK (OPENNMSMODEM_SECOND / 5) // Slot of the FM unproto p-persistence, as on HF.
#define FM_DCD_HOLD (OPENNMSMODEM_SECOND / 5)     // Clear time the FM channel needs before an unproto transmission is started, as on HF.

#endif

#if OPENNMSMODEM_HAVE_HF
typedef struct {
    opennmsmodem_hf_broadcast *bc;
    uint32_t codes[4];
    size_t ncodes;
    bool busy;
    uint8_t marker;
    opennmsmodem_reply_format reply;
    opennmsmodem_fmt reply_fmt;
} unproto;
#endif

#if OPENNMSMODEM_HAVE_FM

typedef struct {
    size_t len;
    opennmsmodem_blocks frames;
    bool cq; // A CQ frame: keyed as soon as the station is idle, without carrier sense, as on HF.
} fm_group;
#endif

// The receivers, modulators, keys and codebooks of the station.
typedef struct {
#if OPENNMSMODEM_HAVE_HF
    opennmsmodem_hfrx *hrx;
    opennmsmodem_hf_modulator hmodm;
    bool has_keys;
    opennmsmodem_hf_keys keys;
    opennmsmodem_ctrl_entries entries;
    opennmsmodem_codebook *cb;
    opennmsmodem_rnd tx_rnd;
    opennmsmodem_hfrx *urx; // Unproto (KISS and CQ) receiver.
    opennmsmodem_ctrl_entries uentries;
    opennmsmodem_codebook *ucb;
    opennmsmodem_hf_modulator umodm;
#endif
#if OPENNMSMODEM_HAVE_FM
    opennmsmodem_fmrx *frx;
    opennmsmodem_fm_modulator fmodm;
    bool has_fcb;
    opennmsmodem_fc_codebook fcb;
    bool has_digi_cb[2];
    opennmsmodem_fc_codebook digi_cb[2];
#endif
} chain;

struct opennmsmodem_station {
    bool fm;
    char version[32]; // VERSION answer.
    opennmsmodem_station_opts opts;
    chain ch;
    bool listen_on;
    opennmsmodem_time now;
    uint64_t block_serial;     // Serial of the audio block being processed; receivers that share a front end decimate it once.
    opennmsmodem_time rx_base; // Sample time of the start of the receiver clock (set when a receiver is rebuilt).
    sched tx;
    reports reps;
    opennmsmodem_bytes pending;
    opennmsmodem_busy busy;
#if OPENNMSMODEM_HAVE_GUI
    double vu_sq; // Sum of squares of the received samples since the last opennmsmodem_station_vu_take_db().
    size_t vu_n;  // Samples counted in vu_sq.
#endif
    double rx_ms; // Mean square of the received samples, averaged block by block (FM ping replies).

#if OPENNMSMODEM_HAVE_HF
    opennmsmodem_hf_session *hs;
    opennmsmodem_hf_config hcfg;
    bool has_hlisten;
    opennmsmodem_hf_listen hlisten;
    opennmsmodem_leadin grids;
    unproto un;
#endif

#if OPENNMSMODEM_HAVE_FM
    opennmsmodem_fm_session *fs;
    opennmsmodem_fm_config fcfg;
    bool has_flisten;
    opennmsmodem_fm_listen flisten;
    bool flisten_bc;  // The FM receiver also takes broadcast frames (KISS and CQ from other stations).
    bool fm_tx_quiet; // The transmit schedule was empty after the previous block.
    opennmsmodem_digi *digi;
    opennmsmodem_xorshift rng;
    OPENNMSMODEM_VEC(fm_group) unproto_q;
    // FM unproto channel access: p-persistence once the channel has been clear for FM_DCD_HOLD.
    opennmsmodem_xorshift unproto_rng;
    double persistence;
    opennmsmodem_time unproto_next_try, unproto_last_busy;
    opennmsmodem_fm_bc_reasm reasm;
#endif
    bool kiss_rx, ignore_dcd;

    opennmsmodem_rxevents ev;
    opennmsmodem_f64v fed;
    OPENNMSMODEM_VEC(bool) edges;
};

#if OPENNMSMODEM_HAVE_HF
static void quantise_scale(opennmsmodem_f64v *x, double g) {
    for (size_t i = 0; i < x->n; i++)
        x->v[i] = opennmsmodem_quantise(x->v[i] * g);
}
#endif // OPENNMSMODEM_HAVE_HF

#if OPENNMSMODEM_HAVE_HF
static uint32_t rnd_draw(void *ctx, uint32_t m) {
    return opennmsmodem_rnd_draw(ctx, m);
}
#endif // OPENNMSMODEM_HAVE_HF

#if OPENNMSMODEM_HAVE_FM
static uint32_t xs_below(void *ctx, uint32_t n) {
    return opennmsmodem_xorshift_below(ctx, n);
}
#endif // OPENNMSMODEM_HAVE_FM

static void drain_at(opennmsmodem_station *s, opennmsmodem_time now);
static void burst_done(opennmsmodem_station *s, burst_kind kind, bool last, opennmsmodem_time start, opennmsmodem_time end);

static void drain(opennmsmodem_station *s) {
    drain_at(s, s->now);
}

static void key_block(opennmsmodem_station *s, opennmsmodem_time t0, const double *input, double *output, size_t n) {
    s->tx.air_block = false;
    s->block_serial++;
    opennmsmodem_vec_resize(&s->fed, n);
    memcpy(s->fed.v, input, n * sizeof *input);
    for (size_t i = 0; i < n; i++) {
        next_t x = sched_next(&s->tx, t0 + (opennmsmodem_time) i, &s->reps);
        if (x.k == NX_IDLE) {
            output[i] = 0.0;
            continue;
        }
        if (x.k == NX_LAST)
            burst_done(s, x.kind, x.last, x.start, x.end);
        output[i] = x.sample;
        s->fed.v[i] = 0.0;
    }
}

// HF.

// The received symbols of each frame of a transmission, for the GUI constellation display. Frames without symbols
// (FSK) are left out.
#if OPENNMSMODEM_HAVE_GUI
static void const_reports(opennmsmodem_station *s, const opennmsmodem_rxtx *t) {
    for (size_t i = 0; i < t->nf; i++) {
        const opennmsmodem_rxframe *f = &t->f[i];
        if (!f->cst.n)
            continue;
        opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_CONST);
        r.level = (size_t) t->record;
        r.cst = f->cst;
        r.snr_db = f->snr_db;
        opennmsmodem_vec_push(&s->reps, r);
    }
}

// The symbols of the first frame of a transmission, for the GUI constellation display (report with tx set). A frame
// without symbols (FSK) gives no report.
static void tx_const_report(opennmsmodem_station *s, const opennmsmodem_cst *c, size_t level) {
    if (!c->n)
        return;
    opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_CONST);
    r.level = level;
    r.cst = *c;
    r.tx = true;
    opennmsmodem_vec_push(&s->reps, r);
}
#else
#define const_reports(s, t) ((void) 0)
#endif // OPENNMSMODEM_HAVE_GUI

#if OPENNMSMODEM_HAVE_HF
static opennmsmodem_report hf_bitrate(const opennmsmodem_station *s, int level, bool tx) {
    opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_BITRATE);
    r.level = (size_t) level;
    r.bps = (uint32_t) round(opennmsmodem_hfl_net_bps(opennmsmodem_hf_level_get(opennmsmodem_hf_session_bandwidth(s->hs), level)));
    r.tx = tx;
    return r;
}

static opennmsmodem_report unproto_bitrate(int level, bool tx) {
    int l = level == OPENNMSMODEM_CQ_RECORD ? 1 : level;
    opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_BITRATE);
    r.level = (size_t) l;
    r.bps = (uint32_t) round(opennmsmodem_hfl_net_bps(opennmsmodem_hf_level_get(OPENNMSMODEM_KISS_BW, l)));
    r.tx = tx;
    return r;
}

// Gives the receiver the control codes of the listen request that its codebook knows.
static void hf_filter_ctrl(const opennmsmodem_station *s, chain *w, const opennmsmodem_hf_listen *l) {
    opennmsmodem_ctrl_entries fil = {0};
    bool answering = s->listen_on || opennmsmodem_hf_session_state(s->hs) != OPENNMSMODEM_HFS_LISTEN;
    for (size_t i = 0; i < w->entries.n && answering; i++)
        for (size_t j = 0; j < l->ncodes; j++)
            if (w->entries.v[i].code == l->codes[j]) {
                opennmsmodem_vec_push(&fil, w->entries.v[i]);
                break;
            }
    opennmsmodem_hfrx_set_ctrl_entries(w->hrx, fil.n ? fil.v : NULL, fil.n);
    opennmsmodem_vec_free(&fil);
}

// Field-wise comparison: the structure has padding, so a byte comparison could report a difference between equal keys.
static bool keys_equal(const opennmsmodem_hf_keys *a, const opennmsmodem_hf_keys *b) {
    return a->seed == b->seed && memcmp(a->mycalls, b->mycalls, sizeof a->mycalls) == 0 && a->role == b->role && a->has_connect == b->has_connect &&
           a->connect == b->connect && a->connect_role == b->connect_role;
}

static void hf_apply(opennmsmodem_station *s, const opennmsmodem_hf_listen *l) {
    if (l->bw != opennmsmodem_hfrx_bw(s->ch.hrx)) {
        // The session runs another bandwidth than the receiver: a 500 Hz station and a wider one link at 500 Hz, and
        // the session goes back to its own bandwidth when the link ends.
        chain *w = &s->ch;
        opennmsmodem_hfrx_free(w->hrx);
        w->hrx = opennmsmodem_hfrx_idle(l->bw);
        opennmsmodem_hf_modulator_init(&w->hmodm, l->bw);
        opennmsmodem_hf_warm(l->bw);
        w->has_keys = false;
        s->rx_base = s->now;
    }
    bool changed = !s->has_hlisten || s->hlisten.nlevels != l->nlevels || memcmp(s->hlisten.levels, l->levels, l->nlevels * sizeof *l->levels) != 0 ||
                   s->hlisten.nframes != l->nframes;
    if (changed) {
        char b[64] = "[";
        for (size_t i = 0; i < l->nlevels; i++) {
            size_t k = strlen(b);
            snprintf(b + k, sizeof b - k, "%s%d", i ? ", " : "", l->levels[i]);
        }
        rep_trace(&s->reps, "expect %s] x%zu", b, l->nframes);
    }
    bool new_keys = !s->ch.has_keys || !keys_equal(&s->ch.keys, &l->keys);
    chain *w = &s->ch;
    if (new_keys) {
        const opennmsmodem_hf_keys *k = &l->keys;
        opennmsmodem_codebook *cb = opennmsmodem_codebook_new(k->seed, k->mycalls, k->role, l->bw);
        if (k->has_connect)
            w->tx_rnd = opennmsmodem_codebook_set_connect(cb, k->connect, k->connect_role);
        w->entries.n = 0;
        opennmsmodem_rx_entries(cb, 0, &w->entries);
        hf_filter_ctrl(s, w, l);
        opennmsmodem_free(w->cb);
        w->cb = cb;
        w->keys = l->keys;
        w->has_keys = true;
    } else {
        hf_filter_ctrl(s, w, l);
    }
    opennmsmodem_hfrx_expect(w->hrx, l->levels, l->nlevels, l->nframes);
    opennmsmodem_hfrx_set_linked(w->hrx, l->linked);
    s->hlisten = *l;
    s->has_hlisten = true;
}

static void hf_render(opennmsmodem_station *s, const opennmsmodem_hf_tx *t, opennmsmodem_f64v *x, reports *keyed) {
    double d = s->opts.drive_db;
    double g = 1.0;
    chain *w = &s->ch;
    if (t->kind == OPENNMSMODEM_HTX_CTRL) {
        if (t->code == OPENNMSMODEM_HC_BREAK) {
            uint32_t r = opennmsmodem_rnd_int(&w->tx_rnd, 2);
            opennmsmodem_hf_session_set_break_draw(s->hs, r);
        }
        opennmsmodem_hc_frame_audio(&s->grids, w->cb, t->fmt, t->code, t->extra, x);
        g = opennmsmodem_hc_gain(t->fmt, d);
    } else if (t->kind == OPENNMSMODEM_HTX_DATA) {
        opennmsmodem_vec_push(&s->reps, hf_bitrate(s, t->level, true));
        for (size_t i = 1; i < t->frames.n; i++)
            opennmsmodem_vec_push(keyed, hf_bitrate(s, t->level, true));
        const uint8_t *fr[2];
        size_t lens[2];
        for (size_t i = 0; i < t->frames.n && i < 2; i++) {
            fr[i] = t->frames.v[i].v;
            lens[i] = t->frames.v[i].n;
        }
        opennmsmodem_hf_transmission(&w->hmodm, t->level, fr, lens, t->frames.n, rnd_draw, &w->tx_rnd, x);
#if OPENNMSMODEM_HAVE_GUI
        if (t->frames.n) {
            opennmsmodem_cst sent;
            opennmsmodem_hf_tx_symbols(&w->hmodm, t->level, fr[0], lens[0], &sent);
            tx_const_report(s, &sent, (size_t) t->level);
        }
#endif
        g = opennmsmodem_hf_modulator_gain(&w->hmodm, t->level, d);
    } else {
        if (t->blanks == 0)
            opennmsmodem_vec_resize(x, OPENNMSMODEM_CWID_UNIT);
        opennmsmodem_cwid_synth(t->call, t->blanks, false, x);
        g = pow(10.0, (d - OPENNMSMODEM_CWID_BACKOFF_DB) / 20.0);
    }
    quantise_scale(x, g);
}

static void hf_drain_at(opennmsmodem_station *s, opennmsmodem_time now) {
    if (s->pending.n > 0 && opennmsmodem_hf_session_state(s->hs) != OPENNMSMODEM_HFS_LISTEN) {
        opennmsmodem_hf_session_send(s->hs, now, s->pending.v, s->pending.n);
        s->pending.n = 0;
    }
    OPENNMSMODEM_VEC(opennmsmodem_hf_tx) txs = {0};
    opennmsmodem_hf_output o;
    while (opennmsmodem_hf_session_pop(s->hs, &o)) {
        if (o.kind == OPENNMSMODEM_OUT_TX) {
            opennmsmodem_vec_push(&txs, o.tx);
        } else if (o.kind == OPENNMSMODEM_OUT_LISTEN) {
            hf_apply(s, &o.listen);
        } else {
            if (o.host.kind == OPENNMSMODEM_HE_CONNECTED) {
                s->un.marker = opennmsmodem_term_marker((const uint8_t *) o.host.caller, strlen(o.host.caller));
            }
            rep_host(&s->reps, o.host);
        }
    }
    static const char *const NAMES[] = {"Listen",  "Answering", "Calling", "HeaderSent", "Receiving", "Break",
                                        "Sending", "Qrt",       "Closing", "IdleSent",   "Idle",      "FqWait"};
    for (size_t i = 0; i < txs.n; i++) {
        opennmsmodem_hf_tx *t = &txs.v[i];
        const char *st = NAMES[opennmsmodem_hf_session_state(s->hs)];
        rep_ind(&s->reps, t->kind == OPENNMSMODEM_HTX_CTRL   ? hf_ind(t->code)
                          : t->kind == OPENNMSMODEM_HTX_DATA ? OPENNMSMODEM_IND_DATA
                                                             : OPENNMSMODEM_IND_NONE);
        if (t->kind == OPENNMSMODEM_HTX_CTRL)
            rep_trace(&s->reps, "tx c%u f%d%s %s", t->code, (int) t->fmt, t->extra > 0 ? "+" : "", st);
        else if (t->kind == OPENNMSMODEM_HTX_DATA)
            rep_trace(&s->reps, "tx L%dx%zu %s", t->level, t->frames.n, st);
        else
            rep_trace(&s->reps, "tx cw %s", st);
        sched_stop_tune(&s->tx);
        opennmsmodem_time earliest = t->kind == OPENNMSMODEM_HTX_CWID ? now : sched_next_start(&s->tx, now);
        // VARA HF reports UNENCRYPTED LINK with the first header of a call, not with the ones it sends again.
        if (t->kind == OPENNMSMODEM_HTX_DATA && opennmsmodem_hf_session_state(s->hs) == OPENNMSMODEM_HFS_HEADER_SENT &&
            opennmsmodem_hf_session_header_sends(s->hs) == 1)
            rep_simple(&s->reps, OPENNMSMODEM_REP_UNENCRYPTED);
        opennmsmodem_f64v x = {0};
        reports keyed = {0};
        hf_render(s, t, &x, &keyed);
        sched_push(&s->tx, x, 0, earliest, keyed, K_SESSION, false);
        opennmsmodem_blocks_free(&t->frames);
    }
    opennmsmodem_vec_free(&txs);
}

static void hf_send_unproto(opennmsmodem_station *s, opennmsmodem_time now, opennmsmodem_bc_plan *p) {
    rep_trace(&s->reps, "tx c%u L%dx%zu unproto", p->code, p->level, p->frames.n);
    // The frames as sent, in the form of the receive trace, so both can be compared in the run log.
    for (size_t k = 0; k < p->frames.n; k++) {
        char hex[2 * 96 + 1];
        trace_hex(p->frames.v[k].v, p->frames.v[k].n, hex, sizeof hex);
        rep_trace(&s->reps, "tx L%d unproto frame %s", p->level, hex);
    }
    sched_stop_tune(&s->tx);
    double d = s->opts.drive_db;
    chain *w = &s->ch;
    opennmsmodem_f64v ann = {0};
    opennmsmodem_hc_frame_audio(&s->grids, w->ucb, OPENNMSMODEM_FMT0, p->code, 0, &ann);
    quantise_scale(&ann, opennmsmodem_hc_gain(OPENNMSMODEM_FMT0, d));
    reports none = {0};
    sched_push(&s->tx, ann, 0, sched_after_hold(&s->tx, now), none, K_ANNOUNCE, false);
    double g = opennmsmodem_hf_modulator_gain(&w->umodm, p->level, d);
    for (size_t k = 0; k < p->frames.n; k++) {
        opennmsmodem_f64v x = {0};
        const uint8_t *fr = p->frames.v[k].v;
        size_t len = p->frames.v[k].n;
        opennmsmodem_hf_transmission(&w->umodm, p->level, &fr, &len, 1, rnd_draw, &w->tx_rnd, &x);
#if OPENNMSMODEM_HAVE_GUI
        opennmsmodem_cst sent;
        opennmsmodem_hf_tx_symbols(&w->umodm, p->level, fr, len, &sent);
        tx_const_report(s, &sent, (size_t) p->level);
#endif
        opennmsmodem_f64v samples = {0};
        opennmsmodem_vec_resize(&samples, HF_FRAGMENT_GAP);
        for (size_t i = 0; i < x.n; i++)
            opennmsmodem_vec_push(&samples, opennmsmodem_quantise(x.v[i] * g));
        opennmsmodem_vec_free(&x);
        reports keyed = {0};
        opennmsmodem_vec_push(&keyed, unproto_bitrate(p->level, true));
        sched_push(&s->tx, samples, 0, now, keyed, K_FRAGMENT, k + 1 == p->frames.n);
    }
}

static void hf_drain_unproto(opennmsmodem_station *s, opennmsmodem_time now) {
    opennmsmodem_bc_event e;
    while (opennmsmodem_hf_broadcast_pop(s->un.bc, &e)) {
        switch (e.kind) {
            case OPENNMSMODEM_BCE_PENDING:
                rep_host(&s->reps, opennmsmodem_host_event_make(OPENNMSMODEM_HE_PENDING));
                break;
            case OPENNMSMODEM_BCE_CANCEL_PENDING:
                rep_host(&s->reps, opennmsmodem_host_event_make(OPENNMSMODEM_HE_CANCEL_PENDING));
                break;
            case OPENNMSMODEM_BCE_SEND:
                hf_send_unproto(s, now, &e.plan);
                break;
            case OPENNMSMODEM_BCE_EXPECT: {
                int lv = e.level;
                opennmsmodem_hfrx_expect(s->ch.urx, &lv, e.level ? 1 : 0, 1);
                if (e.level)
                    opennmsmodem_vec_push(&s->reps, unproto_bitrate(e.level, false));
                break;
            }
            case OPENNMSMODEM_BCE_SN: {
                opennmsmodem_host_event h = opennmsmodem_host_event_make(OPENNMSMODEM_HE_SN);
                h.sn = e.sn;
                rep_host(&s->reps, h);
                break;
            }
            case OPENNMSMODEM_BCE_KISS: {
                opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_KISS);
                r.cmd = e.cmd;
                r.data = e.data;
                e.data.v = NULL;
                e.data.n = e.data.cap = 0;
                opennmsmodem_vec_push(&s->reps, r);
                break;
            }
            case OPENNMSMODEM_BCE_CQ: {
                char l[64];
                opennmsmodem_cq_host_line(&e.cq, l, sizeof l);
                opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_LINE);
                r.text = opennmsmodem_strdup(l);
                opennmsmodem_vec_push(&s->reps, r);
                break;
            }
        }
        opennmsmodem_bc_event_free(&e);
    }
}

static bool hf_idle(const opennmsmodem_station *s) {
    return opennmsmodem_hf_session_state(s->hs) == OPENNMSMODEM_HFS_LISTEN && sched_empty(&s->tx);
}

static void hf_poll_unproto(opennmsmodem_station *s) {
    bool listening = opennmsmodem_hf_session_state(s->hs) == OPENNMSMODEM_HFS_LISTEN;
    uint32_t codes[4];
    size_t nc = 0;
    if (listening && opennmsmodem_hf_broadcast_kiss_rx(s->un.bc)) {
        codes[nc++] = OPENNMSMODEM_HC_KISS_L1;
        codes[nc++] = OPENNMSMODEM_HC_KISS_L2;
        codes[nc++] = OPENNMSMODEM_HC_KISS_L4;
    }
    opennmsmodem_hf_broadcast_set_cq_rx(s->un.bc, s->hcfg.host.chat);
    if (listening && s->hcfg.host.chat)
        codes[nc++] = OPENNMSMODEM_HC_CQ;
    if (nc != s->un.ncodes || memcmp(codes, s->un.codes, nc * sizeof *codes) != 0) {
        chain *w = &s->ch;
        opennmsmodem_ctrl_entries e = {0};
        for (size_t i = 0; i < w->uentries.n; i++)
            for (size_t j = 0; j < nc; j++)
                if (w->uentries.v[i].code == codes[j]) {
                    opennmsmodem_vec_push(&e, w->uentries.v[i]);
                    break;
                }
        opennmsmodem_hfrx_set_ctrl_entries(w->urx, e.n ? e.v : NULL, e.n);
        opennmsmodem_vec_free(&e);
        memcpy(s->un.codes, codes, sizeof codes);
        s->un.ncodes = nc;
    }
    opennmsmodem_bc_ctx ctx;
    ctx.idle = hf_idle(s) && !s->tx.ptt && !s->tx.has_tune;
    ctx.busy = s->un.busy || s->busy.on;
    ctx.reply = s->un.reply_fmt;
    ctx.marker = s->un.marker;
    ctx.queued = s->pending.n + opennmsmodem_hf_session_buffered(s->hs);
    opennmsmodem_hf_broadcast_poll(s->un.bc, s->now, &ctx);
    hf_drain_unproto(s, s->now);
}

static void data_frames_hf(const opennmsmodem_rxtx *t, opennmsmodem_hf_data_in *d, opennmsmodem_time t_end) {
    d->level = t->record;
    d->nframes = t->nf;
    d->t_end = t_end;
    for (size_t i = 0; i < t->nf; i++) {
        const opennmsmodem_rxframe *f = &t->f[i];
        d->frames[i].ok = f->ok && !f->missing;
        d->frames[i].bytes = f->ok ? f->bytes : NULL;
        d->frames[i].n = f->ok ? f->nbytes : 0;
        d->frames[i].snr_db = f->has_avg ? f->snr_avg_db : f->snr_db;
    }
}

static const char *hf_state_name(const opennmsmodem_station *s) {
    static const char *const NAMES[] = {"Listen",  "Answering", "Calling", "HeaderSent", "Receiving", "Break",
                                        "Sending", "Qrt",       "Closing", "IdleSent",   "Idle",      "FqWait"};
    return NAMES[opennmsmodem_hf_session_state(s->hs)];
}

static void hf_handle_event(opennmsmodem_station *s, opennmsmodem_rxevent *ev) {
    opennmsmodem_time now = s->now;
    if (ev->kind == OPENNMSMODEM_RXE_FRAME) {
        drain(s);
        return;
    }
    opennmsmodem_time t_end = s->rx_base + (ev->kind == OPENNMSMODEM_RXE_CTRL ? ev->ctrl.t_end : ev->tx.t_end) * OPENNMSMODEM_FE_DEC;
    sched_hold(&s->tx, t_end + OPENNMSMODEM_MIN_GAP);
    if (ev->kind == OPENNMSMODEM_RXE_CTRL) {
        const opennmsmodem_ctrl_det *d = &ev->ctrl;
        float snr;
        s->un.reply_fmt = opennmsmodem_reply_format_update(&s->un.reply, d->snr_norm, d->hits, (opennmsmodem_fmt) d->fmt, &snr);
        if (!opennmsmodem_hf_broadcast_idle(s->un.bc))
            return;
        rep_trace(&s->reps, "rx c%u f%d hits %zu sn %.1f end %.3f %s", d->code, d->fmt, d->hits, d->snr_norm, secs(t_end), hf_state_name(s));
        rep_ind(&s->reps, hf_ind(d->code));
        opennmsmodem_hf_ctrl_in c = {d->code, (opennmsmodem_fmt) d->fmt, d->hits, d->snr_norm, t_end};
        opennmsmodem_hf_session_on_ctrl(s->hs, now, &c);
    } else {
        if (!opennmsmodem_hf_broadcast_idle(s->un.bc))
            return;
        const opennmsmodem_rxtx *t = &ev->tx;
        const_reports(s, t);
        opennmsmodem_hfs_state was = opennmsmodem_hf_session_state(s->hs);
        if (was == OPENNMSMODEM_HFS_RECEIVING && t->nf == 2 && t->f[0].ok)
            opennmsmodem_vec_push(&s->reps, hf_bitrate(s, t->record, false));
        char ok[4] = {0};
        for (size_t i = 0; i < t->nf; i++) {
            const opennmsmodem_rxframe *f = &t->f[i];
            ok[i] = f->ok && f->nbytes >= 3 && (f->bytes[f->nbytes - 3] & 0x20) ? 'z' : f->ok ? '+' : '-';
        }
        rep_trace(&s->reps, "rx L%d [%s] end %.3f %s", t->record, ok, secs(t_end), hf_state_name(s));
        rep_ind(&s->reps, OPENNMSMODEM_IND_DATA);
        opennmsmodem_hf_data_in d;
        data_frames_hf(t, &d, t_end);
        opennmsmodem_hf_session_on_data(s->hs, now, &d);
        size_t mark = s->reps.n;
        drain(s);
        if (was == OPENNMSMODEM_HFS_ANSWERING)
            for (size_t i = mark; i < s->reps.n; i++)
                if (s->reps.v[i].kind == OPENNMSMODEM_REP_HOST && s->reps.v[i].host.kind == OPENNMSMODEM_HE_CONNECTED) {
                    rep_insert(&s->reps, i, rep_make(OPENNMSMODEM_REP_UNENCRYPTED));
                    break;
                }
        if (was == OPENNMSMODEM_HFS_RECEIVING && t->nf > 0 && t->f[t->nf - 1].ok && opennmsmodem_hf_session_state(s->hs) != OPENNMSMODEM_HFS_QRT)
            opennmsmodem_vec_push(&s->reps, hf_bitrate(s, t->record, false));
    }
    drain(s);
}

static void hf_on_unproto_event(opennmsmodem_station *s, opennmsmodem_rxevent *ev) {
    if (ev->kind == OPENNMSMODEM_RXE_CTRL) {
        const opennmsmodem_ctrl_det *d = &ev->ctrl;
        if (opennmsmodem_hf_session_state(s->hs) == OPENNMSMODEM_HFS_LISTEN && sched_empty(&s->tx)) {
            opennmsmodem_time t_end = d->t_end * OPENNMSMODEM_FE_DEC;
            bool took = opennmsmodem_hf_broadcast_on_ctrl(s->un.bc, d->code, t_end);
            rep_trace(&s->reps, "rx c%u f%d hits %zu unproto%s", d->code, d->fmt, d->hits, took ? "" : " ignored");
            sched_hold(&s->tx, t_end + OPENNMSMODEM_MIN_GAP);
        }
    } else if (ev->kind == OPENNMSMODEM_RXE_TX) {
        const opennmsmodem_rxtx *t = &ev->tx;
        if (t->nf == 0)
            rep_trace(&s->reps, "rx L%d unproto without frames", t->record);
        for (size_t i = 0; i < t->nf; i++) {
            const opennmsmodem_rxframe *f = &t->f[i];
            if (!f->ok || f->missing) {
                rep_trace(&s->reps, "rx L%d unproto frame %zu not decoded%s sn %.1f", t->record, i, f->missing ? " (missing)" : "", f->snr_db);
                continue;
            }
            double sn = f->has_avg ? f->snr_avg_db : f->snr_db;
            // The frame as received, for the run log: the fragment layout of another modem can be read from it.
            char hex[2 * 96 + 1];
            trace_hex(f->bytes, f->nbytes, hex, sizeof hex);
            rep_trace(&s->reps, "rx L%d unproto frame %s", t->record, hex);
            opennmsmodem_hf_broadcast_on_frame(s->un.bc, t->record, f->bytes, f->nbytes, sn, f->t_end * OPENNMSMODEM_FE_DEC);
        }
        sched_hold(&s->tx, t->t_end * OPENNMSMODEM_FE_DEC + OPENNMSMODEM_MIN_GAP);
    }
    hf_drain_unproto(s, s->now);
}

static void hf_reset_session(opennmsmodem_station *s) {
    opennmsmodem_hf_session_free(s->hs);
    s->hs = opennmsmodem_hf_session_new(&s->hcfg);
    s->ch.has_keys = false;
    drain(s);
}
#endif // OPENNMSMODEM_HAVE_HF

#if OPENNMSMODEM_HAVE_FM
// FM.

static const char *fm_state_name(const opennmsmodem_station *s) {
    static const char *const NAMES[] = {"Listen", "Receiving", "AwaitGo", "Calling", "Sending", "Qrt", "IdleSent", "Idle", "FqWait"};
    return NAMES[opennmsmodem_fm_session_state(s->fs)];
}

static opennmsmodem_report fm_bitrate(opennmsmodem_fmbw bw, int record, bool tx) {
    int shown = opennmsmodem_fmr_data_level(record);
    opennmsmodem_fm_level l = opennmsmodem_fm_level_get(bw, record);
    opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_BITRATE);
    r.level = (size_t) (shown ? shown : 1);
    r.bps = (uint32_t) opennmsmodem_round_even(opennmsmodem_fml_net_bps(&l));
    r.tx = tx;
    return r;
}

static bool fm_idle(const opennmsmodem_station *s) {
    return opennmsmodem_fm_session_state(s->fs) == OPENNMSMODEM_FMS_LISTEN && !opennmsmodem_digi_active(s->digi) && sched_empty(&s->tx) && s->unproto_q.n == 0;
}

static void fm_host(opennmsmodem_station *s, opennmsmodem_host_event h) {
    if (h.kind == OPENNMSMODEM_HE_UNENCRYPTED) {
        rep_simple(&s->reps, OPENNMSMODEM_REP_UNENCRYPTED);
        opennmsmodem_host_event_free(&h);
    } else if (h.kind == OPENNMSMODEM_HE_RX_FRAME) {
        opennmsmodem_vec_push(&s->reps, fm_bitrate(opennmsmodem_fm_session_bandwidth(s->fs), h.record, false));
        opennmsmodem_host_event_free(&h);
    } else if (h.kind == OPENNMSMODEM_HE_LOG) {
        opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_TRACE);
        r.text = opennmsmodem_malloc(h.data.n + 1);
        memcpy(r.text, h.data.v, h.data.n);
        r.text[h.data.n] = 0;
        opennmsmodem_host_event_free(&h);
        opennmsmodem_vec_push(&s->reps, r);
    } else {
        rep_host(&s->reps, h);
    }
}

static void fm_apply(opennmsmodem_station *s, const opennmsmodem_fm_listen *l) {
    if (opennmsmodem_digi_active(s->digi)) {
        s->flisten = *l;
        s->has_flisten = true;
        return;
    }
    opennmsmodem_fms_state st = opennmsmodem_fm_session_state(s->fs);
    // Broadcast frames are taken while the session listens and nothing of ours is waiting to go out.
    bool bc = s->kiss_rx && st == OPENNMSMODEM_FMS_LISTEN && sched_empty(&s->tx);
    bool changed = !s->has_flisten || s->flisten.nrecords != l->nrecords || memcmp(s->flisten.records, l->records, l->nrecords * sizeof *l->records) != 0 ||
                   s->flisten.nframes != l->nframes || bc != s->flisten_bc;
    if (changed) {
        char b[64] = "[";
        for (size_t i = 0; i < l->nrecords; i++) {
            size_t k = strlen(b);
            snprintf(b + k, sizeof b - k, "%s%d", i ? ", " : "", l->records[i]);
        }
        rep_trace(&s->reps, "expect %s] x%zu%s", b, l->nframes, bc ? " +broadcast" : "");
    }
    s->flisten_bc = bc;
    bool answering = s->listen_on || l->linked || st != OPENNMSMODEM_FMS_LISTEN;
    int recs[10];
    size_t n = 0;
    if (answering)
        for (size_t i = 0; i < l->nrecords; i++)
            recs[n++] = l->records[i];
    bool has_connect = false;
    for (size_t i = 0; i < n; i++)
        has_connect = has_connect || recs[i] == OPENNMSMODEM_FMR_CONNECT;
    if (opennmsmodem_digi_call(s->digi)[0] && st == OPENNMSMODEM_FMS_LISTEN && !has_connect)
        recs[n++] = OPENNMSMODEM_FMR_CONNECT;
    if (bc)
        recs[n++] = OPENNMSMODEM_FMR_BROADCAST;
    chain *w = &s->ch;
    opennmsmodem_fmrx_set_bandwidth(w->frx, l->bw);
    opennmsmodem_fmrx_set_key(w->frx, l->key);
    opennmsmodem_fmrx_expect(w->frx, recs, n, true, l->nframes);
    w->has_fcb = l->has_ctrl;
    if (l->has_ctrl)
        opennmsmodem_fc_codebook_init(&w->fcb, l->key_d, l->key_u);
    if (w->has_fcb && l->ncodes > 0)
        opennmsmodem_fmrx_set_ctrl(w->frx, OPENNMSMODEM_SIDE_SOURCE, &w->fcb, l->codes, l->ncodes);
    else
        opennmsmodem_fmrx_set_ctrl(w->frx, OPENNMSMODEM_SIDE_SOURCE, NULL, NULL, 0);
    s->flisten = *l;
    s->has_flisten = true;
}

static void fm_refresh_listen(opennmsmodem_station *s) {
    if (s->has_flisten) {
        opennmsmodem_fm_listen l = s->flisten;
        fm_apply(s, &l);
    }
}

static void fm_apply_digi(opennmsmodem_station *s, const opennmsmodem_digi_listen *l) {
    char b[96] = "[";
    for (size_t i = 0; i < l->nrecords; i++) {
        size_t k = strlen(b);
        snprintf(b + k, sizeof b - k, "%s%d", i ? ", " : "", l->records[i]);
    }
    rep_trace(&s->reps, "digi expect %s] data key %08x", b, l->data_key);
    chain *w = &s->ch;
    opennmsmodem_fmrx_set_bandwidth(w->frx, l->bw);
    opennmsmodem_fmrx_set_key(w->frx, l->data_key);
    opennmsmodem_fmrx_expect(w->frx, l->records, l->nrecords, true, 1);
    for (int side = 0; side < 2; side++) {
        opennmsmodem_fc_codebook_init(&w->digi_cb[side], l->ctrl[side].key_d, l->ctrl[side].key_u);
        w->has_digi_cb[side] = true;
        opennmsmodem_fmrx_set_ctrl(w->frx, (opennmsmodem_side) side, &w->digi_cb[side], l->ctrl[side].codes, l->ctrl[side].ncodes);
    }
}

static void fm_modulate(opennmsmodem_station *s, opennmsmodem_fmbw bw, int record, uint32_t key, const opennmsmodem_blocks *frames, size_t lead,
                        opennmsmodem_f64v *x) {
    chain *w = &s->ch;
    w->fmodm.bw = bw;
    const uint8_t *fr[2];
    size_t lens[2];
    for (size_t i = 0; i < frames->n && i < 2; i++) {
        fr[i] = frames->v[i].v;
        lens[i] = frames->v[i].n;
    }
    opennmsmodem_fm_txopt opt = {s->opts.drive_db, false};
    opennmsmodem_fm_transmission(&w->fmodm, record, key, fr, lens, frames->n, lead, opt, xs_below, &s->rng, x);
#if OPENNMSMODEM_HAVE_GUI
    if (frames->n) {
        opennmsmodem_cst sent;
        opennmsmodem_fm_tx_symbols(&w->fmodm, record, fr[0], lens[0], &sent);
        tx_const_report(s, &sent, (size_t) record);
    }
#endif
    for (size_t i = 0; i < x->n; i++)
        x->v[i] = opennmsmodem_quantise(x->v[i]);
}

static void level_note(int record, const opennmsmodem_bytes *f, bool vias, char *out, size_t cap) {
    out[0] = 0;
    opennmsmodem_fm_data d;
    if (record == OPENNMSMODEM_FMR_START && opennmsmodem_fm_parse_data(record, f->v, f->n, vias, &d) && d.trailer.level != 0)
        snprintf(out, cap, " lvl %u", d.trailer.level);
}

static void fm_drain_at(opennmsmodem_station *s, opennmsmodem_time now) {
    if (s->pending.n > 0 && opennmsmodem_fm_session_state(s->fs) != OPENNMSMODEM_FMS_LISTEN) {
        opennmsmodem_fm_session_send(s->fs, now, s->pending.v, s->pending.n);
        s->pending.n = 0;
    }
    OPENNMSMODEM_VEC(opennmsmodem_fm_tx) txs = {0};
    opennmsmodem_fm_output o;
    while (opennmsmodem_fm_session_pop(s->fs, &o)) {
        if (o.kind == OPENNMSMODEM_OUT_TX)
            opennmsmodem_vec_push(&txs, o.tx);
        else if (o.kind == OPENNMSMODEM_OUT_LISTEN)
            fm_apply(s, &o.listen);
        else
            fm_host(s, o.host);
    }
    bool vias = opennmsmodem_fm_session_vias(s->fs) > 0;
    for (size_t i = 0; i < txs.n; i++) {
        opennmsmodem_fm_tx *t = &txs.v[i];
        rep_ind(&s->reps, t->data ? OPENNMSMODEM_IND_DATA : fm_ind(t->code));
        if (!t->data) {
            rep_trace(&s->reps, "tx c%u lead %zu %s", t->code, t->lead, fm_state_name(s));
        } else {
            char note[32] = "";
            if (t->frames.n)
                level_note(t->record, &t->frames.v[t->frames.n - 1], vias, note, sizeof note);
            rep_trace(&s->reps, "tx rec%dx%zu%s lead %zu %s", t->record, t->frames.n, note, t->lead, fm_state_name(s));
        }
        sched_stop_tune(&s->tx);
        opennmsmodem_time earliest = sched_next_start(&s->tx, now);
        opennmsmodem_f64v x = {0};
        reports keyed = {0};
        size_t tail = 0;
        if (!t->data) {
            opennmsmodem_fc_frame_audio(&s->ch.fcb, t->code, t->lead, s->opts.drive_db, &x);
            for (size_t k = 0; k < x.n; k++)
                x.v[k] = opennmsmodem_quantise(x.v[k]);
        } else {
            opennmsmodem_fmbw bw = t->record == OPENNMSMODEM_FMR_CONNECT ? s->fcfg.bw : opennmsmodem_fm_session_bandwidth(s->fs);
            opennmsmodem_vec_push(&s->reps, fm_bitrate(bw, t->record, true));
            for (size_t k = 1; k < t->frames.n; k++)
                opennmsmodem_vec_push(&keyed, fm_bitrate(bw, t->record, true));
            fm_modulate(s, bw, t->record, opennmsmodem_fm_session_key(s->fs), &t->frames, t->lead, &x);
            tail = FM_DATA_OVERHANG;
        }
        sched_push(&s->tx, x, tail, earliest, keyed, K_SESSION, false);
        opennmsmodem_blocks_free(&t->frames);
    }
    opennmsmodem_vec_free(&txs);
    opennmsmodem_digi_output d;
    while (opennmsmodem_digi_pop(s->digi, &d)) {
        if (d.kind == OPENNMSMODEM_DIGI_TX_CTRL || d.kind == OPENNMSMODEM_DIGI_TX_DATA) {
            if (d.kind == OPENNMSMODEM_DIGI_TX_CTRL)
                rep_trace(&s->reps, "tx c%u lead %zu Digi side %d", d.code, d.lead, (int) d.side);
            else
                rep_trace(&s->reps, "tx rec%dx1 lead %zu Digi side %d", d.record, d.lead, (int) d.side);
            sched_stop_tune(&s->tx);
            opennmsmodem_time earliest = sched_next_start(&s->tx, now);
            opennmsmodem_f64v x = {0};
            size_t tail = 0;
            if (d.kind == OPENNMSMODEM_DIGI_TX_CTRL) {
                opennmsmodem_fc_frame_audio(&s->ch.digi_cb[d.side], d.code, d.lead, s->opts.drive_db, &x);
                for (size_t k = 0; k < x.n; k++)
                    x.v[k] = opennmsmodem_quantise(x.v[k]);
            } else {
                opennmsmodem_fmbw bw = d.record == OPENNMSMODEM_FMR_CONNECT ? s->fcfg.bw : opennmsmodem_digi_bandwidth(s->digi);
                opennmsmodem_blocks one = {0};
                opennmsmodem_vec_push(&one, d.frame);
                fm_modulate(s, bw, d.record, opennmsmodem_digi_key(s->digi, d.side), &one, d.lead, &x);
                opennmsmodem_blocks_free(&one);
                memset(&d.frame, 0, sizeof d.frame);
                tail = FM_DATA_OVERHANG;
            }
            reports none = {0};
            sched_push(&s->tx, x, tail, earliest, none, K_DIGI, false);
        } else if (d.kind == OPENNMSMODEM_DIGI_LISTEN) {
            fm_apply_digi(s, &d.listen);
        } else if (d.kind == OPENNMSMODEM_DIGI_HOST) {
            fm_host(s, d.host);
            d.host.data.v = NULL;
        } else {
            s->ch.has_digi_cb[0] = s->ch.has_digi_cb[1] = false;
            opennmsmodem_fmrx_set_ctrl(s->ch.frx, OPENNMSMODEM_SIDE_TARGET, NULL, NULL, 0);
            fm_refresh_listen(s);
        }
        if (d.kind == OPENNMSMODEM_DIGI_TX_DATA)
            opennmsmodem_vec_free(&d.frame);
    }
}

// Whether an FM unproto frame may start now: with IGNOREKISSDCD ON at once; otherwise once the channel has been clear
// for FM_DCD_HOLD, at a free slot of FM_PERSIST_TICK taken with probability persistence.
static bool fm_unproto_clear(opennmsmodem_station *s) {
    if (s->ignore_dcd)
        return true;
    if (s->busy.on) {
        s->unproto_last_busy = s->now;
        return false;
    }
    if (s->unproto_last_busy != OPENNMSMODEM_NO_TIME && s->now < s->unproto_last_busy + FM_DCD_HOLD)
        return false;
    if (s->unproto_next_try != OPENNMSMODEM_NO_TIME && s->now < s->unproto_next_try)
        return false;
    if (s->persistence < opennmsmodem_xorshift_uniform(&s->unproto_rng)) {
        s->unproto_next_try = s->now + FM_PERSIST_TICK;
        return false;
    }
    return true;
}

static void fm_send_unproto(opennmsmodem_station *s) {
    if (opennmsmodem_fm_session_state(s->fs) != OPENNMSMODEM_FMS_LISTEN || opennmsmodem_digi_active(s->digi) || !sched_empty(&s->tx) || s->tx.ptt ||
        s->unproto_q.n == 0)
        return;
    if (!s->unproto_q.v[0].cq && !fm_unproto_clear(s))
        return;
    fm_group g = s->unproto_q.v[0];
    opennmsmodem_vec_drain_front(&s->unproto_q, 1);
    opennmsmodem_fmbw bw = s->fcfg.bw;
    size_t n = g.frames.n;
    for (size_t i = 0; i < n; i++) {
        opennmsmodem_blocks one = {0};
        opennmsmodem_vec_push(&one, g.frames.v[i]);
        opennmsmodem_f64v x = {0};
        fm_modulate(s, bw, OPENNMSMODEM_FMR_BROADCAST, 0, &one, OPENNMSMODEM_FM_IDLE_BEACON_LEAD_IN, &x);
        opennmsmodem_vec_free(&one);
        size_t tail = i + 1 == n ? FM_DATA_OVERHANG : FM_FRAGMENT_GAP;
        reports keyed = {0};
        rep_host(&keyed, opennmsmodem_host_event_make(OPENNMSMODEM_HE_PENDING));
        opennmsmodem_vec_push(&keyed, fm_bitrate(bw, OPENNMSMODEM_FMR_BROADCAST, true));
        char hex[2 * 160 + 1];
        trace_hex(g.frames.v[i].v, g.frames.v[i].n, hex, sizeof hex);
        rep_trace(&keyed, "tx rec16 unproto %zu/%zu frame %s", i + 1, n, hex);
        if (i == 0) {
            for (size_t k = 0; k < keyed.n; k++)
                opennmsmodem_vec_push(&s->reps, keyed.v[k]);
            keyed.n = 0;
        }
        sched_push(&s->tx, x, tail, s->now, keyed, K_FRAGMENT, i + 1 == n);
    }
    opennmsmodem_blocks_free(&g.frames);
}

static void fm_on_session_data(opennmsmodem_station *s, opennmsmodem_time now, const opennmsmodem_rxtx *t, opennmsmodem_time t_end) {
    char ok[4] = {0};
    for (size_t i = 0; i < t->nf; i++)
        ok[i] = t->f[i].ok ? '+' : '-';
    char lvl[32] = "";
    if (t->nf && t->f[t->nf - 1].ok) {
        opennmsmodem_bytes b = {t->f[t->nf - 1].bytes, t->f[t->nf - 1].nbytes, t->f[t->nf - 1].nbytes};
        level_note(t->record, &b, opennmsmodem_fm_session_vias(s->fs) > 0, lvl, sizeof lvl);
    }
    rep_trace(&s->reps, "rx rec%d [%s]%s end %.3f %s", t->record, ok, lvl, secs(t_end), fm_state_name(s));
    rep_ind(&s->reps, OPENNMSMODEM_IND_DATA);
    opennmsmodem_fm_data_in d;
    d.record = t->record;
    d.nframes = t->nf;
    d.t_end = t_end;
    for (size_t i = 0; i < t->nf; i++) {
        d.frames[i].ok = t->f[i].ok && !t->f[i].missing;
        d.frames[i].bytes = t->f[i].ok ? t->f[i].bytes : NULL;
        d.frames[i].n = t->f[i].ok ? t->f[i].nbytes : 0;
        d.frames[i].snr_db = t->f[i].snr_db;
    }
    opennmsmodem_fm_session_on_data(s->fs, now, &d);
}

static void fm_handle_event(opennmsmodem_station *s, opennmsmodem_rxevent *ev) {
    opennmsmodem_time now = s->now;
    if (ev->kind == OPENNMSMODEM_RXE_FRAME) {
        drain(s);
        return;
    }
    opennmsmodem_time t_end = s->rx_base + (ev->kind == OPENNMSMODEM_RXE_CTRL ? ev->ctrl.t_end : ev->tx.t_end) * OPENNMSMODEM_FM_DEC;
    sched_hold(&s->tx, t_end + OPENNMSMODEM_MIN_GAP);
    if (ev->kind == OPENNMSMODEM_RXE_CTRL) {
        const opennmsmodem_ctrl_det *d = &ev->ctrl;
        bool digi = opennmsmodem_digi_active(s->digi);
        if (digi)
            rep_trace(&s->reps, "rx c%u hits %zu lead %u end %.3f Digi side %d", d->code, d->hits, d->lead_row, secs(t_end), d->side);
        else
            rep_trace(&s->reps, "rx c%u hits %zu lead %u end %.3f %s", d->code, d->hits, d->lead_row, secs(t_end), fm_state_name(s));
        if (digi) {
            opennmsmodem_digi_on_ctrl(s->digi, now, d->code, d->lead_row, (opennmsmodem_side) d->side);
            drain(s);
            return;
        }
        if (d->side != OPENNMSMODEM_SIDE_SOURCE)
            return;
        rep_ind(&s->reps, fm_ind(d->code));
        opennmsmodem_fm_session_on_ctrl(s->fs, now, d->code, d->lead_row, t_end);
    } else {
        const opennmsmodem_rxtx *t = &ev->tx;
        const_reports(s, t);
        if (t->record == OPENNMSMODEM_FMR_BROADCAST) {
            if (t->nf == 0 || !t->f[0].ok) {
                // A broadcast frame was found but did not decode: the run log tells this apart from no frame at all.
                rep_trace(&s->reps, "rx rec16 end %.3f not decoded", secs(t_end));
                opennmsmodem_fm_bc_reasm_reset(&s->reasm);
                return;
            }
            const opennmsmodem_rxframe *f = &t->f[0];
            char hex[256];
            size_t k = 0;
            for (size_t i = 0; i < f->nbytes && k + 3 < sizeof hex; i++)
                k += (size_t) snprintf(hex + k, sizeof hex - k, "%02x", f->bytes[i]);
            hex[k] = 0;
            rep_trace(&s->reps, "rx rec16 end %.3f %s", secs(t_end), hex);
            opennmsmodem_host_event sn = opennmsmodem_host_event_make(OPENNMSMODEM_HE_SN);
            sn.sn = f->snr_db + OPENNMSMODEM_FM_SNR_OFFSET_DB;
            rep_host(&s->reps, sn);
            opennmsmodem_fm_received r;
            if (opennmsmodem_fm_bc_reasm_push(&s->reasm, f->bytes, f->nbytes, &r)) {
                if (r.cq && s->fcfg.host.chat) {
                    char l[64];
                    opennmsmodem_cq_host_line(&r.c, l, sizeof l);
                    opennmsmodem_report rp = rep_make(OPENNMSMODEM_REP_LINE);
                    rp.text = opennmsmodem_strdup(l);
                    opennmsmodem_vec_push(&s->reps, rp);
                } else if (!r.cq) {
                    opennmsmodem_report rp = rep_make(OPENNMSMODEM_REP_KISS);
                    rp.cmd = r.cmd;
                    rp.data = r.data;
                    r.data.v = NULL;
                    opennmsmodem_vec_push(&s->reps, rp);
                }
                opennmsmodem_vec_free(&r.data);
            }
        } else if (opennmsmodem_digi_active(s->digi) ||
                   (t->record == OPENNMSMODEM_FMR_CONNECT && opennmsmodem_fm_session_state(s->fs) == OPENNMSMODEM_FMS_LISTEN)) {
            const opennmsmodem_rxframe *first = NULL;
            for (size_t i = 0; i < t->nf && !first; i++)
                if (t->f[i].ok)
                    first = &t->f[i];
            bool took =
                t->record == OPENNMSMODEM_FMR_CONNECT && first && opennmsmodem_digi_on_record0(s->digi, now, first->bytes, first->nbytes, first->snr_db);
            if (took || opennmsmodem_digi_active(s->digi)) {
                char ok[4] = {0};
                for (size_t i = 0; i < t->nf; i++)
                    ok[i] = t->f[i].ok ? '+' : '-';
                rep_trace(&s->reps, "rx rec%d [%s] end %.3f Digi", t->record, ok, secs(t_end));
                if (!took) {
                    opennmsmodem_digi_on_sync(s->digi, now);
                    for (size_t i = 0; i < t->nf; i++)
                        opennmsmodem_digi_on_data(s->digi, now, t->record, t->f[i].ok && !t->f[i].missing, t->f[i].bytes, t->f[i].nbytes, t->f[i].snr_db);
                }
            } else {
                fm_on_session_data(s, now, t, t_end);
            }
        } else {
            fm_on_session_data(s, now, t, t_end);
        }
    }
    drain(s);
}

#endif // OPENNMSMODEM_HAVE_FM

// Shared.

static void drain_at(opennmsmodem_station *s, opennmsmodem_time now) {
    ST_RUN(s, fm_drain_at(s, now), hf_drain_at(s, now));
}

static void burst_done(opennmsmodem_station *s, burst_kind kind, bool last, opennmsmodem_time start, opennmsmodem_time end) {
    opennmsmodem_time heard = end + s->tx.latency;
    // The transmitter tail and the receive guard (relay and receiver muting) follow the burst on the air.
    opennmsmodem_time quiet = heard + s->opts.ptt_tail + s->opts.rx_guard;
    size_t mark;
#if OPENNMSMODEM_HAVE_HF
#if OPENNMSMODEM_HAVE_FM
    if (!s->fm) {
#else
    {
#endif
        opennmsmodem_hfrx_mute(s->ch.hrx, start - s->rx_base, quiet - s->rx_base);
        opennmsmodem_hfrx_mark_tx_end(s->ch.hrx, heard - s->rx_base);
        opennmsmodem_hfrx_mute(s->ch.urx, start, quiet);
        mark = s->reps.n;
        if (kind == K_SESSION) {
            opennmsmodem_hf_session_on_tx_done(s->hs, quiet);
            drain_at(s, end);
        }
        sched_release(&s->tx, end, &s->reps, mark);
        if (kind == K_FRAGMENT && last) {
            opennmsmodem_hf_broadcast_tx_done(s->un.bc);
            hf_drain_unproto(s, end);
        }
        return;
    }
#endif
#if OPENNMSMODEM_HAVE_FM
    opennmsmodem_fmrx_mute(s->ch.frx, start - s->rx_base, quiet - s->rx_base);
    opennmsmodem_fmrx_mark_tx_end(s->ch.frx, heard - s->rx_base);
    mark = s->reps.n;
    if (kind == K_DIGI) {
        opennmsmodem_digi_on_tx_done(s->digi);
        drain_at(s, end);
    } else if (kind == K_SESSION) {
        opennmsmodem_fm_session_on_tx_done(s->fs, quiet);
        drain_at(s, end);
    }
    sched_release(&s->tx, end, &s->reps, mark);
    if (kind == K_FRAGMENT && last)
        rep_host(&s->reps, opennmsmodem_host_event_make(OPENNMSMODEM_HE_CANCEL_PENDING));
#endif
}

static void common_init(opennmsmodem_station *s, const opennmsmodem_station_opts *opts) {
    s->opts = *opts;
    s->listen_on = true;
    s->tx.latency = opts->tx_latency;
    s->tx.lag = opts->rx_lag;
    s->tx.in_stream = opts->ptt_in_stream;
    s->tx.rekey_gap = opts->rekey_gap;
}

#if OPENNMSMODEM_HAVE_HF
opennmsmodem_station *opennmsmodem_station_new_hf(const opennmsmodem_hf_config *cfg, const opennmsmodem_station_opts *opts) {
    opennmsmodem_station *s = opennmsmodem_calloc(1, sizeof *s);
    s->fm = false;
    common_init(s, opts);
    s->hcfg = *cfg;
    s->un.bc = opennmsmodem_hf_broadcast_new(cfg->seed ^ KISS_SALT);
    opennmsmodem_reply_format_init(&s->un.reply);
    s->un.reply_fmt = OPENNMSMODEM_FMT0;
    s->hs = opennmsmodem_hf_session_new(cfg);
    opennmsmodem_busy_init(&s->busy, cfg->bw);
    chain *w = &s->ch;
    opennmsmodem_hf_warm(cfg->bw);
    w->ucb = opennmsmodem_kiss_unproto_codebook();
    opennmsmodem_kiss_unproto_entries(w->ucb, &w->uentries);
    w->urx = opennmsmodem_hfrx_idle(OPENNMSMODEM_KISS_BW);
    opennmsmodem_hfrx_set_confirm_end(w->urx, false);
    opennmsmodem_hf_modulator_init(&w->umodm, OPENNMSMODEM_KISS_BW);
    w->hrx = opennmsmodem_hfrx_idle(cfg->bw);
    opennmsmodem_hf_modulator_init(&w->hmodm, cfg->bw);
    w->tx_rnd = opennmsmodem_rnd_new();
    opennmsmodem_hfrx_share_frontend(w->urx, w->hrx);
    opennmsmodem_leadin_grids(&s->grids);
    drain(s);
    return s;
}

#endif // OPENNMSMODEM_HAVE_HF

#if OPENNMSMODEM_HAVE_FM
opennmsmodem_station *opennmsmodem_station_new_fm(const opennmsmodem_fm_config *cfg, const opennmsmodem_station_opts *opts, const char *digi) {
    opennmsmodem_station *s = opennmsmodem_calloc(1, sizeof *s);
    s->fm = true;
    common_init(s, opts);
    s->fcfg = *cfg;
    s->rng = opennmsmodem_xorshift_new(cfg->seed * FM_SEED_MIX);
    s->unproto_rng = opennmsmodem_xorshift_new(cfg->seed ^ KISS_SALT);
    s->persistence = OPENNMSMODEM_BC_DEFAULT_PERSISTENCE;
    s->unproto_next_try = s->unproto_last_busy = OPENNMSMODEM_NO_TIME;
    s->fs = opennmsmodem_fm_session_new(cfg);
    opennmsmodem_busy_init_fm(&s->busy);
    int r0 = OPENNMSMODEM_FMR_CONNECT;
    chain *w = &s->ch;
    opennmsmodem_fm_warm_bw(cfg->bw);
    w->frx = opennmsmodem_fmrx_new(cfg->bw, 0, &r0, 1, 1);
    w->fmodm.bw = cfg->bw;
    s->digi = opennmsmodem_digi_new("", cfg->bw);
    opennmsmodem_fm_bc_reasm_init(&s->reasm);
    drain(s);
    opennmsmodem_digi_set_call(s->digi, digi ? digi : "");
    fm_refresh_listen(s);
    return s;
}

#endif // OPENNMSMODEM_HAVE_FM

void opennmsmodem_station_free(opennmsmodem_station *s) {
    if (!s)
        return;
    sched_free(&s->tx);
    for (size_t i = 0; i < s->reps.n; i++)
        opennmsmodem_report_free(&s->reps.v[i]);
    opennmsmodem_vec_free(&s->reps);
    opennmsmodem_vec_free(&s->pending);
    opennmsmodem_busy_free(&s->busy);
    opennmsmodem_rxevents_free(&s->ev);
    opennmsmodem_vec_free(&s->fed);
    opennmsmodem_vec_free(&s->edges);
#if OPENNMSMODEM_HAVE_HF
#if OPENNMSMODEM_HAVE_FM
    if (!s->fm)
#endif
    {
        opennmsmodem_hf_session_free(s->hs);
        opennmsmodem_hf_broadcast_free(s->un.bc);
        chain *w = &s->ch;
        opennmsmodem_hfrx_free(w->hrx);
        opennmsmodem_vec_free(&w->entries);
        opennmsmodem_free(w->cb);
        opennmsmodem_hfrx_free(w->urx);
        opennmsmodem_vec_free(&w->uentries);
        opennmsmodem_free(w->ucb);
    }
#endif
#if OPENNMSMODEM_HAVE_HF && OPENNMSMODEM_HAVE_FM
    else
#endif
#if OPENNMSMODEM_HAVE_FM
    {
        opennmsmodem_fm_session_free(s->fs);
        opennmsmodem_fmrx_free(s->ch.frx);
        opennmsmodem_digi_free(s->digi);
        for (size_t i = 0; i < s->unproto_q.n; i++)
            opennmsmodem_blocks_free(&s->unproto_q.v[i].frames);
        opennmsmodem_vec_free(&s->unproto_q);
        opennmsmodem_fm_bc_reasm_free(&s->reasm);
    }
#endif
    opennmsmodem_free(s);
}

bool opennmsmodem_station_is_fm(const opennmsmodem_station *s) {
    return s->fm;
}

// Reads "A.B.C" (one to three digits each, nothing else) into v[3].
static bool version_parse(const char *t, unsigned v[3]) {
    for (int i = 0; i < 3; i++) {
        unsigned n = 0;
        int d = 0;
        while (*t >= '0' && *t <= '9' && d < 4) {
            n = n * 10 + (unsigned) (*t++ - '0');
            d++;
        }
        if (d == 0 || d > 3)
            return false;
        v[i] = n;
        if (i < 2 && *t++ != '.')
            return false;
    }
    return *t == 0;
}

bool opennmsmodem_station_version_known(bool fm, const char *version) {
    unsigned v[3], lo[3];
    if (!version_parse(version, v) || !version_parse(fm ? OPENNMSMODEM_VARA_FM_VERSION_OLD : OPENNMSMODEM_VARA_HF_VERSION_OLD, lo))
        return false;
    for (int i = 0; i < 3; i++)
        if (v[i] != lo[i])
            return v[i] > lo[i];
    return true;
}

bool opennmsmodem_station_set_version(opennmsmodem_station *s, const char *version) {
    if (!opennmsmodem_station_version_known(s->fm, version))
        return false;
    snprintf(s->version, sizeof s->version, "VERSION VARA %s v%s", s->fm ? "FM" : "HF", version);
    return true;
}

const char *opennmsmodem_station_version(const opennmsmodem_station *s) {
    if (s->version[0])
        return s->version;
    return s->fm ? VERSION_RESPONSE_FM : VERSION_RESPONSE_HF;
}

bool opennmsmodem_station_vias(const opennmsmodem_station *s) {
    return s->fm;
}

bool opennmsmodem_station_kiss_rx_follows_clients(const opennmsmodem_station *s) {
    return !s->fm;
}

bool opennmsmodem_station_cwid_gateway(const opennmsmodem_station *s) {
    return !s->fm;
}

void opennmsmodem_station_set_persistence(opennmsmodem_station *s, double p) {
    ST_RUN(s, s->persistence = p, opennmsmodem_hf_broadcast_set_persistence(s->un.bc, p));
}

void opennmsmodem_station_process(opennmsmodem_station *s, const double *input, double *output, size_t n) {
    opennmsmodem_time t0 = s->now;
#if OPENNMSMODEM_HAVE_GUI || OPENNMSMODEM_HAVE_FM
    double sq = 0.0;
    for (size_t i = 0; i < n; i++)
        sq += input[i] * input[i];
#endif
#if OPENNMSMODEM_HAVE_GUI
    s->vu_sq += sq;
    s->vu_n += n;
#endif
#if OPENNMSMODEM_HAVE_FM
    if (ST_PICK(s, true, false) && n > 0) {
        // Received level for ping replies: mean square averaged over about 0.1 s, then peak-equivalent dBFS of a sine.
        s->rx_ms = 0.9 * s->rx_ms + 0.1 * (sq / (double) n);
        opennmsmodem_fm_session_set_rx_level(s->fs, s->rx_ms > 1e-12 ? 10.0 * log10(2.0 * s->rx_ms) : -120.0);
    }
#endif
    key_block(s, t0, input, output, n);
    s->now = t0 + (opennmsmodem_time) n;
#if OPENNMSMODEM_HAVE_FM
    if (ST_PICK(s, true, false)) {
        // Broadcast frames are taken only while nothing of ours is scheduled, and the schedule empties when the PTT
        // drops, after the transmit latency: set the receiver again at that moment.
        bool quiet = sched_empty(&s->tx);
        if (quiet && !s->fm_tx_quiet)
            fm_refresh_listen(s);
        s->fm_tx_quiet = quiet;
    }
#endif
    opennmsmodem_vec_resize(&s->edges, 2 * n + 1);
    bool *edges = s->edges.v;
#if OPENNMSMODEM_HAVE_HF
#if OPENNMSMODEM_HAVE_FM
    if (!s->fm)
#endif
    {
        opennmsmodem_busy_set_bw(&s->busy, opennmsmodem_hf_session_bandwidth(s->hs));
        bool forced = s->tx.ptt || !sched_empty(&s->tx) || opennmsmodem_hf_session_state(s->hs) != OPENNMSMODEM_HFS_LISTEN;
        size_t ne = opennmsmodem_busy_feed(&s->busy, input, n, forced, edges);
        for (size_t i = 0; i < ne; i++) {
            opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_BUSY);
            r.on = edges[i];
            opennmsmodem_vec_push(&s->reps, r);
        }
        opennmsmodem_hf_session_set_channel(s->hs, !s->tx.ptt && opennmsmodem_busy_sensing(&s->busy));
        opennmsmodem_rxevents_clear(&s->ev);
        opennmsmodem_hfrx_feed_block(s->ch.hrx, s->block_serial, s->fed.v, n, &s->ev);
        for (size_t i = 0; i < s->ev.n; i++)
            hf_handle_event(s, &s->ev.v[i]);
        opennmsmodem_rxevents_clear(&s->ev);
        opennmsmodem_hfrx_feed_block(s->ch.urx, s->block_serial, s->fed.v, n, &s->ev);
        for (size_t i = 0; i < s->ev.n; i++)
            hf_on_unproto_event(s, &s->ev.v[i]);
        opennmsmodem_rxevents_clear(&s->ev);
        opennmsmodem_time d = opennmsmodem_hf_session_next_deadline(s->hs);
        if (d != OPENNMSMODEM_NO_TIME && d <= s->now)
            opennmsmodem_hf_session_poll(s->hs, s->now);
        drain(s);
        hf_poll_unproto(s);
        return;
    }
#endif
#if OPENNMSMODEM_HAVE_FM
    bool forced = s->tx.ptt || !sched_empty(&s->tx) || opennmsmodem_fm_session_state(s->fs) != OPENNMSMODEM_FMS_LISTEN || opennmsmodem_digi_active(s->digi);
    size_t ne = opennmsmodem_busy_feed(&s->busy, input, n, forced, edges);
    for (size_t i = 0; i < ne; i++) {
        opennmsmodem_report r = rep_make(OPENNMSMODEM_REP_BUSY);
        r.on = edges[i];
        opennmsmodem_vec_push(&s->reps, r);
    }
    opennmsmodem_rxevents_clear(&s->ev);
    opennmsmodem_fmrx_feed(s->ch.frx, s->fed.v, n, &s->ev);
    for (size_t i = 0; i < s->ev.n; i++)
        fm_handle_event(s, &s->ev.v[i]);
    opennmsmodem_rxevents_clear(&s->ev);
    opennmsmodem_time d = opennmsmodem_fm_session_next_deadline(s->fs);
    if (d != OPENNMSMODEM_NO_TIME && d <= s->now)
        opennmsmodem_fm_session_poll(s->fs, s->now);
    d = opennmsmodem_digi_next_deadline(s->digi);
    if (d != OPENNMSMODEM_NO_TIME && d <= s->now)
        opennmsmodem_digi_poll(s->digi, s->now);
    drain(s);
    fm_send_unproto(s);
#endif
}

bool opennmsmodem_station_pop(opennmsmodem_station *s, opennmsmodem_report *out) {
    return sched_pop(&s->tx, &s->reps, out);
}

opennmsmodem_time opennmsmodem_station_now(const opennmsmodem_station *s) {
    return s->now;
}

bool opennmsmodem_station_idle(const opennmsmodem_station *s) {
    return ST_PICK(s, fm_idle(s), hf_idle(s));
}

bool opennmsmodem_station_link_idle(const opennmsmodem_station *s) {
    return ST_PICK(s, opennmsmodem_fm_session_state(s->fs) == OPENNMSMODEM_FMS_LISTEN && !opennmsmodem_digi_active(s->digi),
                   opennmsmodem_hf_session_state(s->hs) == OPENNMSMODEM_HFS_LISTEN);
}

bool opennmsmodem_station_ptt(const opennmsmodem_station *s) {
    return s->tx.ptt;
}

bool opennmsmodem_station_air(const opennmsmodem_station *s) {
    return s->tx.air_block;
}

bool opennmsmodem_station_busy(const opennmsmodem_station *s) {
    return s->busy.on;
}

size_t opennmsmodem_station_buffered(const opennmsmodem_station *s) {
    return s->pending.n + ST_PICK(s, opennmsmodem_fm_session_buffered(s->fs), opennmsmodem_hf_session_buffered(s->hs));
}

bool opennmsmodem_station_clear_tx(opennmsmodem_station *s) {
    bool up = ST_PICK(s, opennmsmodem_fm_session_clear_tx(s->fs), opennmsmodem_hf_session_clear_tx(s->hs));
    if (up)
        s->pending.n = 0;
    return up;
}

#if OPENNMSMODEM_HAVE_GUI
double opennmsmodem_station_vu_take_db(opennmsmodem_station *s) {
    double db = -120.0;
    if (s->vu_n > 0) {
        double rms = sqrt(s->vu_sq / (double) s->vu_n);
        db = rms > 1e-6 ? 20.0 * log10(rms) : -120.0;
    }
    s->vu_sq = 0.0;
    s->vu_n = 0;
    return db;
}
#endif // OPENNMSMODEM_HAVE_GUI

#if OPENNMSMODEM_HAVE_GUI
double opennmsmodem_station_afc_hz(const opennmsmodem_station *s) {
#if OPENNMSMODEM_HAVE_HF
    return (ST_PICK(s, true, false) || !s->ch.hrx) ? 0.0 : opennmsmodem_hfrx_afc(s->ch.hrx);
#else
    (void) s;
    return 0.0;
#endif
}

const char *opennmsmodem_station_state_name(const opennmsmodem_station *s) {
    return ST_PICK(s, fm_state_name(s), hf_state_name(s));
}
#endif // OPENNMSMODEM_HAVE_GUI

bool opennmsmodem_station_tuning(const opennmsmodem_station *s) {
    return s->tx.has_tune;
}

static void tune_tone(const opennmsmodem_station *s, double db, opennmsmodem_f64v *out) {
    out->n = 0;
    ST_RUN(s, opennmsmodem_fm_tune_block(db, out), opennmsmodem_hf_tune_symbol(db, out));
    for (size_t i = 0; i < out->n; i++)
        out->v[i] = opennmsmodem_quantise(out->v[i]);
}

bool opennmsmodem_station_tune(opennmsmodem_station *s, bool on) {
    if (!on) {
        sched_untune(&s->tx, s->now, &s->reps);
        return true;
    }
    if (!opennmsmodem_station_idle(s) || s->tx.ptt)
        return false;
    tune_tone(s, s->opts.drive_db, &s->tx.tone);
    s->tx.tone_pos = 0;
    s->tx.has_tune = true;
    return true;
}

void opennmsmodem_station_set_drive(opennmsmodem_station *s, double db) {
    s->opts.drive_db = db;
    if (s->tx.has_tune)
        tune_tone(s, db, &s->tx.tone);
}

double opennmsmodem_station_drive(const opennmsmodem_station *s) {
    return s->opts.drive_db;
}

void opennmsmodem_station_set_stream_timing(opennmsmodem_station *s, opennmsmodem_time rx_guard, opennmsmodem_time rekey_gap) {
    s->opts.rx_guard = rx_guard;
    s->opts.rekey_gap = rekey_gap;
    s->tx.rekey_gap = rekey_gap;
}

void opennmsmodem_station_set_tx_latency(opennmsmodem_station *s, opennmsmodem_time t, opennmsmodem_time lag) {
    s->opts.tx_latency = t;
    s->opts.rx_lag = lag;
    s->tx.latency = t;
    s->tx.lag = lag;
}

const opennmsmodem_host_settings *opennmsmodem_station_host(const opennmsmodem_station *s) {
    return ST_PICK(s, &s->fcfg.host, &s->hcfg.host);
}

void opennmsmodem_station_update(opennmsmodem_station *s, const opennmsmodem_host_settings *h) {
    ST_RUN(s, (s->fcfg.host = *h, opennmsmodem_fm_session_config(s->fs)->host = *h), (s->hcfg.host = *h, opennmsmodem_hf_session_config(s->hs)->host = *h));
}

#if OPENNMSMODEM_HAVE_HF
static bool hf_reconfigure(opennmsmodem_station *s, const opennmsmodem_hf_config *cfg) {
    if (!hf_idle(s))
        return false;
    if (cfg->bw != opennmsmodem_hfrx_bw(s->ch.hrx)) {
        chain *w = &s->ch;
        opennmsmodem_hfrx_free(w->hrx);
        w->hrx = opennmsmodem_hfrx_idle(cfg->bw);
        opennmsmodem_hf_modulator_init(&w->hmodm, cfg->bw);
        opennmsmodem_hf_warm(cfg->bw);
        s->rx_base = s->now;
    }
    s->hcfg = *cfg;
    hf_reset_session(s);
    return true;
}

#endif // OPENNMSMODEM_HAVE_HF

#if OPENNMSMODEM_HAVE_FM
static bool fm_reconfigure(opennmsmodem_station *s, const opennmsmodem_fm_config *cfg) {
    if (!fm_idle(s))
        return false;
    s->fcfg = *cfg;
    opennmsmodem_digi_set_bandwidth(s->digi, cfg->bw);
    opennmsmodem_fm_session_free(s->fs);
    s->fs = opennmsmodem_fm_session_new(&s->fcfg);
    drain(s);
    return true;
}

#endif // OPENNMSMODEM_HAVE_FM

bool opennmsmodem_station_reconfigure(opennmsmodem_station *s, const opennmsmodem_host_settings *h) {
    // The MYCALL list keeps the spelling of the host: VARA hashes its own calls as they were given.
#if OPENNMSMODEM_HAVE_FM
    if (ST_PICK(s, true, false)) {
        opennmsmodem_fm_config c = s->fcfg;
        c.host = *h;
        return fm_reconfigure(s, &c);
    }
#endif
#if OPENNMSMODEM_HAVE_HF
    opennmsmodem_hf_config c = s->hcfg;
    c.host = *h;
    return hf_reconfigure(s, &c);
#else
    return false;
#endif
}

void opennmsmodem_station_send(opennmsmodem_station *s, const uint8_t *data, size_t n) {
    bool listening =
        ST_PICK(s, opennmsmodem_fm_session_state(s->fs) == OPENNMSMODEM_FMS_LISTEN, opennmsmodem_hf_session_state(s->hs) == OPENNMSMODEM_HFS_LISTEN);
    if (listening) {
        // Everything is kept: the data port is held once OPENNMSMODEM_TX_RING_BYTES are buffered, so what can still arrive is
        // bounded by the host input queue.
        opennmsmodem_vec_append(&s->pending, data, n);
        return;
    }
    ST_RUN(s, opennmsmodem_fm_session_send(s->fs, s->now, data, n), opennmsmodem_hf_session_send(s->hs, s->now, data, n));
    drain(s);
}

void opennmsmodem_station_disconnect(opennmsmodem_station *s) {
    ST_RUN(s, opennmsmodem_fm_session_disconnect(s->fs, s->now), opennmsmodem_hf_session_disconnect(s->hs, s->now));
    drain(s);
}

void opennmsmodem_station_abort(opennmsmodem_station *s) {
    ST_RUN(s, opennmsmodem_fm_session_abort(s->fs, s->now), opennmsmodem_hf_session_abort(s->hs, s->now));
    drain(s);
}

void opennmsmodem_station_drop_link(opennmsmodem_station *s) {
    ST_RUN(s, opennmsmodem_fm_session_drop_link(s->fs), opennmsmodem_hf_session_drop_link(s->hs));
    drain(s);
}

void opennmsmodem_station_set_listen(opennmsmodem_station *s, bool on) {
    s->listen_on = on;
#if OPENNMSMODEM_HAVE_FM
    if (ST_PICK(s, true, false)) {
        fm_refresh_listen(s);
        return;
    }
#endif
#if OPENNMSMODEM_HAVE_HF
    if (s->has_hlisten) {
        opennmsmodem_hf_listen l = s->hlisten;
        hf_apply(s, &l);
    }
#endif
}

bool opennmsmodem_station_connect(opennmsmodem_station *s, const char *mycall_in, const char *remote_in, const char *const *vias_in, size_t nvias) {
    // Calls are hashed as text. The own call and the digipeaters are hashed by the peer as it unpacks them from the air
    // (canonical form); the target hashes its own call as its host spelled it, so the remote call keeps the spelling
    // the host gave.
    char mycall[OPENNMSMODEM_CALL_MAX], remote[OPENNMSMODEM_CALL_MAX], via[2][OPENNMSMODEM_CALL_MAX];
    const char *vias[2] = {NULL, NULL};
    (void) vias;
    opennmsmodem_call_canonical(mycall_in, mycall);
    snprintf(remote, sizeof remote, "%s", remote_in);
    if (nvias > 2)
        return false;
    for (size_t i = 0; i < nvias; i++) {
        opennmsmodem_call_canonical(vias_in[i], via[i]);
        vias[i] = via[i];
    }
#if OPENNMSMODEM_HAVE_HF
#if OPENNMSMODEM_HAVE_FM
    if (!s->fm)
#endif
    {
        if (nvias > 0)
            return false;
        if (opennmsmodem_hf_session_state(s->hs) == OPENNMSMODEM_HFS_ANSWERING && !s->tx.ptt && sched_empty(&s->tx))
            hf_reset_session(s);
        if (opennmsmodem_hf_session_state(s->hs) != OPENNMSMODEM_HFS_LISTEN || !opennmsmodem_hf_broadcast_idle(s->un.bc))
            return false;
        opennmsmodem_hf_session_connect(s->hs, s->now, mycall, remote);
        drain(s);
        return true;
    }
#endif
#if OPENNMSMODEM_HAVE_FM
    bool linked = s->has_flisten && s->flisten.linked;
    if (opennmsmodem_fm_session_state(s->fs) == OPENNMSMODEM_FMS_AWAIT_GO && !s->tx.ptt && sched_empty(&s->tx) && !linked) {
        opennmsmodem_fm_session_free(s->fs);
        s->fs = opennmsmodem_fm_session_new(&s->fcfg);
    }
    if (opennmsmodem_fm_session_state(s->fs) != OPENNMSMODEM_FMS_LISTEN || opennmsmodem_digi_active(s->digi))
        return false;
    bool ok = opennmsmodem_fm_session_connect(s->fs, s->now, mycall, remote, vias, nvias);
    drain(s);
    return ok;
#endif
}

bool opennmsmodem_station_kiss(opennmsmodem_station *s, opennmsmodem_kiss_cmd cmd, const uint8_t *data, size_t n) {
#if OPENNMSMODEM_HAVE_HF
#if OPENNMSMODEM_HAVE_FM
    if (!s->fm)
#endif
    {
        bool ok = opennmsmodem_hf_broadcast_kiss(s->un.bc, cmd, data, n);
        hf_poll_unproto(s);
        return ok;
    }
#endif
#if OPENNMSMODEM_HAVE_FM
    size_t queued = 0;
    for (size_t i = 0; i < s->unproto_q.n; i++)
        queued += s->unproto_q.v[i].len;
    if (queued + n > OPENNMSMODEM_KISS_MAX_QUEUED_BYTES)
        return false;
    opennmsmodem_kiss_buffer kb;
    if (opennmsmodem_kiss_encode(cmd, data, n, &kb) == OPENNMSMODEM_AX25_OK) {
        fm_group g = {n, {0}, false};
        if (opennmsmodem_fm_bc_frames(s->fcfg.bw, kb.bytes.v, kb.bytes.n, &g.frames))
            opennmsmodem_vec_push(&s->unproto_q, g);
        else
            opennmsmodem_blocks_free(&g.frames);
    }
    opennmsmodem_vec_free(&kb.bytes);
    return true;
#endif
}

bool opennmsmodem_station_cq_frame(opennmsmodem_station *s, const char *call, const char *bw) {
    // The SSID field of a CQ frame holds 0 .. 15: a letter suffix (T, R, X, L) goes out as the base call.
    char air[OPENNMSMODEM_CALL_MAX];
    opennmsmodem_call_canonical(call, air);
    char *dash = strchr(air, '-');
    if (dash && dash[1] && strchr("TRXL", dash[1]) && !dash[2])
        *dash = 0;
#if OPENNMSMODEM_HAVE_HF
#if OPENNMSMODEM_HAVE_FM
    if (!s->fm)
#endif
    {
        if (!bw)
            return false;
        opennmsmodem_bw b = OPENNMSMODEM_BW2750;
        if (!strcmp(bw, "500"))
            b = OPENNMSMODEM_BW500;
        else if (!strcmp(bw, "2300"))
            b = OPENNMSMODEM_BW2300;
        bool is_free = hf_idle(s) && !s->tx.ptt && !s->tx.has_tune && opennmsmodem_hf_broadcast_idle(s->un.bc);
        bool ok = is_free && opennmsmodem_hf_broadcast_cq_frame(s->un.bc, air, b);
        hf_poll_unproto(s);
        return ok;
    }
#endif
#if OPENNMSMODEM_HAVE_FM
    if (!fm_idle(s))
        return false;
    opennmsmodem_bytes buf = {0};
    fm_group g = {0, {0}, true};
    bool ok = opennmsmodem_fm_cq_buffer(air, bw, &buf) && opennmsmodem_fm_bc_frames(s->fcfg.bw, buf.v, buf.n, &g.frames);
    opennmsmodem_vec_free(&buf);
    if (ok)
        opennmsmodem_vec_push(&s->unproto_q, g);
    else
        opennmsmodem_blocks_free(&g.frames);
    return ok;
#endif
}

void opennmsmodem_station_set_ignore_dcd(opennmsmodem_station *s, bool on) {
    s->ignore_dcd = on;
#if OPENNMSMODEM_HAVE_HF
    if (ST_PICK(s, false, true))
        opennmsmodem_hf_broadcast_set_ignore_dcd(s->un.bc, on);
#endif
}

bool opennmsmodem_station_set_bw(opennmsmodem_station *s, opennmsmodem_bw bw) {
#if OPENNMSMODEM_HAVE_HF
    if (ST_PICK(s, true, false))
        return false;
    opennmsmodem_hf_config c = s->hcfg;
    c.bw = bw;
    return hf_reconfigure(s, &c);
#else
    (void) s;
    (void) bw;
    return false;
#endif
}

void opennmsmodem_station_set_p2p(opennmsmodem_station *s, bool on) {
#if OPENNMSMODEM_HAVE_HF
    if (ST_PICK(s, true, false))
        return;
    s->hcfg.p2p = on;
    opennmsmodem_hf_session_config(s->hs)->p2p = on;
    opennmsmodem_hf_session_reset_timing(s->hs);
#else
    (void) s;
    (void) on;
#endif
}

void opennmsmodem_station_set_kiss_rx(opennmsmodem_station *s, bool on) {
    s->kiss_rx = on;
    ST_RUN(s, fm_refresh_listen(s), opennmsmodem_hf_broadcast_set_kiss_rx(s->un.bc, on));
}
