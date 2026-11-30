/// @file fm_arq.c
/// @brief VARA FM ARQ: adaptation, timing, session and broadcast frames.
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

#include "fm_arq.h"

#include <strings.h>

// Adaptation.

static opennmsmodem_fm_level lvl(opennmsmodem_fmbw bw, int record) {
    return opennmsmodem_fm_level_get(bw, record);
}

static size_t frame_bytes(opennmsmodem_fmbw bw, int record) {
    opennmsmodem_fm_level l = lvl(bw, record);
    return opennmsmodem_fml_frame_bytes(&l);
}

size_t opennmsmodem_fm_payload(opennmsmodem_fmbw bw, int record, bool vias) {
    size_t p = 0;
    opennmsmodem_fm_payload_len(record, frame_bytes(bw, record), vias, &p);
    return p;
}

static double thr(opennmsmodem_fmbw bw, int record) {
    return opennmsmodem_dec1(lvl(bw, record).snr_thr_db);
}

static double wide_penalty(opennmsmodem_fmbw bw, int record) {
    return opennmsmodem_dec1(lvl(bw, record).wide_penalty_db);
}

static int64_t decode_allow(opennmsmodem_fmbw bw, int record) {
    return (int64_t) lvl(bw, record).decode_allow;
}

static int64_t frame_ticks(opennmsmodem_fmbw bw, int record) {
    opennmsmodem_fm_level l = lvl(bw, record);
    return (int64_t) opennmsmodem_fml_frame_ticks(&l);
}

static int qam_cap(opennmsmodem_fmbw bw) {
    int out = 1;
    for (int l = 1; l <= opennmsmodem_fmbw_num_levels(bw); l++)
        if (lvl(bw, l).layout.bps < 7)
            out = l;
    return out;
}

typedef struct {
    opennmsmodem_fmbw bw;
    bool vias, text;
    size_t q;
    const uint8_t *buf;
    size_t n, state;
} fm_hint_ctx;

static bool fm_fits(void *p, size_t i, size_t k) {
    fm_hint_ctx *c = p;
    if (i > 16)
        return false;
    int r = (int) i;
    size_t pl = opennmsmodem_fm_payload(c->bw, r, c->vias);
    if (!c->text)
        return c->q <= k * pl;
    return opennmsmodem_tc_fits_frames(c->buf, c->n, k, pl, pl, c->state);
}

static uint8_t fm_hint_by(opennmsmodem_fmbw bw, int record, fm_hint_ctx *c) {
    static const size_t UD[4] = {1, 2, 3, 6};
    static const uint8_t UH[4] = {4, 5, 6, 7};
    opennmsmodem_hint_row rows[2] = {{0, 2, UD, UH, 4}, {1, 3, UD, UH, 3}};
    size_t i = record == OPENNMSMODEM_FMR_START ? 1 : (size_t) record;
    return opennmsmodem_queue_hint_by(i, (size_t) opennmsmodem_fmbw_num_levels(bw), rows, OPENNMSMODEM_FM_HINT_MAX, fm_fits, c);
}

uint8_t opennmsmodem_fm_queue_hint(opennmsmodem_fmbw bw, int record, size_t q, bool vias) {
    fm_hint_ctx c = {bw, vias, false, q, NULL, 0, 0};
    return fm_hint_by(bw, record, &c);
}

uint8_t opennmsmodem_fm_queue_hint_text(opennmsmodem_fmbw bw, int record, const uint8_t *q, size_t n, size_t state, bool vias) {
    fm_hint_ctx c = {bw, vias, true, 0, q, n, state};
    return fm_hint_by(bw, record, &c);
}

void opennmsmodem_fm_adapt_init(opennmsmodem_fm_adapt *a) {
    memset(a, 0, sizeof *a);
    for (int i = 0; i < 4; i++)
        a->hist[i] = (double) OPENNMSMODEM_NO_SNR;
}

static double ratio(const opennmsmodem_fm_adapt *a) {
    return a->lost == 0 ? 100.0 : (double) a->good / (double) a->lost;
}

double opennmsmodem_fm_adapt_held(const opennmsmodem_fm_adapt *a) {
    double m = INFINITY;
    for (int i = 0; i < 4; i++)
        m = fmin(m, a->hist[i]);
    return m;
}

double opennmsmodem_fm_adapt_frame_ok(opennmsmodem_fm_adapt *a, double snr, int l, size_t n) {
    size_t lv = (size_t) l > n ? 1 : (size_t) l;
    memmove(a->hist, a->hist + 1, 3 * sizeof *a->hist);
    a->hist[3] = snr;
    if (a->n_good < 4)
        a->n_good++;
    if (a->max_level < lv) {
        a->max_level = lv;
        if (lv > 1)
            a->prev_max = lv - 1;
    }
    a->good++;
    return opennmsmodem_fm_adapt_held(a);
}

void opennmsmodem_fm_adapt_frame_lost(opennmsmodem_fm_adapt *a) {
    a->climb_fail = true;
    a->lost++;
}

static const size_t STEPS[5] = {0, 1, 2, 3, 6};
static const double PEN[5] = {0.5, 0.5, 1.0, 2.0, 3.0};
static const double MARGIN[4] = {1.0, 0.5, 0.0, 0.0};

static void margins(opennmsmodem_fmbw bw, const opennmsmodem_fm_adapt *ad, int l0, double s, double m[5]) {
    size_t n = (size_t) opennmsmodem_fmbw_num_levels(bw);
    size_t l = (size_t) l0 > n ? 1 : (size_t) l0;
    double a = ad->n_good > 0 ? MARGIN[ad->n_good - 1] : MARGIN[3];
    for (int i = 0; i < 5; i++) {
        size_t d = STEPS[i];
        bool room = d == 0 ? true : d == 6 ? l + 5 < n : l + d - 1 < n;
        size_t up = l + d;
        double v = 0.0;
        if (up <= 13 && room) {
            double pen = d > 0 ? wide_penalty(bw, (int) up) - wide_penalty(bw, (int) l) : 0.0;
            v = s - thr(bw, (int) up) - PEN[i] - pen;
        }
        m[i] = v - a;
    }
    if (ad->climb_fail)
        m[2] = m[3] = m[4] = 0.0;
    if (bw == OPENNMSMODEM_FM_NARROW) {
        size_t cap = (size_t) qam_cap(bw);
        for (int i = 2; i < 5; i++)
            if (l + STEPS[i] > cap)
                m[i] = 0.0;
    }
    if (l < n) {
        double x = ratio(ad);
        bool block = (x < 12.0 && l >= ad->max_level) || (l + 1 == ad->max_level && x < 10.0) || (l + 1 == ad->prev_max && x < 8.0) || x < 6.0;
        if (block)
            for (int i = 1; i < 5; i++)
                m[i] = 0.0;
    }
}

int opennmsmodem_fm_max_level(opennmsmodem_fmbw bw, bool registered) {
    return registered ? opennmsmodem_fmbw_num_levels(bw) : 2;
}

opennmsmodem_fm_decision opennmsmodem_fm_decide(opennmsmodem_fmbw bw, const opennmsmodem_fm_adapt *a, int record, uint8_t hint, bool complete, double s,
                                                bool registered) {
    int top = opennmsmodem_fm_max_level(bw, registered);
    bool was15 = record == OPENNMSMODEM_FMR_START;
    int l = opennmsmodem_fm_as_level(record);
    opennmsmodem_fm_decision d;
    memset(&d, 0, sizeof d);
    margins(bw, a, l, s, d.m);
    d.held = s;
    static const struct {
        int i;
        uint32_t code;
        uint8_t need;
    } ups[4] = {{4, OPENNMSMODEM_FC_ACK_UP6, 7}, {3, OPENNMSMODEM_FC_ACK_UP3, 6}, {2, OPENNMSMODEM_FC_ACK_UP2, 5}, {1, OPENNMSMODEM_FC_ACK_UP1, 4}};
    for (int k = 0; k < 4; k++) {
        int up = l + (int) STEPS[ups[k].i];
        if (up <= 13 && complete && up <= top && d.m[ups[k].i] > 0.0 && hint >= ups[k].need) {
            d.code = ups[k].code;
            d.record = up;
            d.stay_reset = true;
            return d;
        }
    }
    int down = l > 1 ? l - 1 : l;
    if (!complete) {
        d.code = OPENNMSMODEM_FC_ACK_SECOND_ONLY;
        d.record = down;
        return d;
    }
    if (l > 1 && hint == 0) {
        d.code = OPENNMSMODEM_FC_ACK_DOWN;
        d.record = down;
        d.stay_reset = true;
        return d;
    }
    if (l > 1 && (hint == 1 || d.m[0] < 0.0)) {
        d.code = OPENNMSMODEM_FC_ACK_DOWN;
        d.record = down;
        return d;
    }
    d.code = OPENNMSMODEM_FC_ACK_STAY;
    d.record = was15 ? OPENNMSMODEM_FMR_SHORT : l;
    d.stay_reset = hint == 2;
    return d;
}

int opennmsmodem_fm_sender_level_after(int record, uint32_t code) {
    int l;
    if (record == OPENNMSMODEM_FMR_START && code == OPENNMSMODEM_FC_ACK_STAY)
        return OPENNMSMODEM_FMR_SHORT;
    if (record == OPENNMSMODEM_FMR_START || record == OPENNMSMODEM_FMR_SHORT)
        l = 1;
    else if (record == OPENNMSMODEM_FMR_CONNECT || record == OPENNMSMODEM_FMR_BROADCAST)
        return record;
    else
        l = record;
#define UP(d) (l + (d) <= 16 ? l + (d) : OPENNMSMODEM_FM_DATA_MAX)
    switch (code) {
        case OPENNMSMODEM_FC_ACK_UP6:
            return UP(6);
        case OPENNMSMODEM_FC_ACK_UP3:
            return UP(3);
        case OPENNMSMODEM_FC_ACK_UP2:
            return UP(2);
        case OPENNMSMODEM_FC_ACK_UP1:
            return UP(1);
        case OPENNMSMODEM_FC_NACK:
        case OPENNMSMODEM_FC_ACK_DOWN:
        case OPENNMSMODEM_FC_ACK_SECOND_ONLY:
        case OPENNMSMODEM_FC_ACK_FIRST_ONLY:
            return l > 1 ? l - 1 : l;
        default:
            return l;
    }
#undef UP
}

int opennmsmodem_fm_recommend_level(opennmsmodem_fmbw bw, const opennmsmodem_fm_adapt *a, bool registered) {
    double s = opennmsmodem_fm_adapt_held(a);
    int top = opennmsmodem_fm_max_level(bw, registered);
    if (bw == OPENNMSMODEM_FM_NARROW)
        top = OPENNMSMODEM_MIN(top, qam_cap(bw));
    for (int l = top; l >= 1; l--)
        if (s - thr(bw, l) - (wide_penalty(bw, l) - wide_penalty(bw, 1)) > 3.0)
            return l;
    return 0;
}

// Timing.

#define CODE_GATE 80
#define DETECT_HOLD 4
#define IDLE_DATA_WAIT 101
#define FQ_WAIT_REPLIES 4
#define MISS_TICKS 38
#define MISS_LIMIT 4

static const double VIA_ACK_ADD[3] = {250.0, 353.5533905932738, 433.0127018922193};
static const double VIA_CTRL_ADD[3] = {75.0, 433.0127018922193, 559.0169943749474};
static const double VIA_SPAN[3] = {246.49999999999997, 739.4999999999999, 1232.4999999999998};
static const double VIA_GATES[3] = {80.0, 160.0, 240.0};
#define DIRECT_CONNECT_SPAN 326.5
#define SYNC_SLACK 520.0
#define ACTIVE_SCAN_SLACK 60.0
static const double BACKOFF[3] = {846.5, 1499.5, 2152.5};
static const int64_t WATCHDOG_MS[3] = {16400, 22400, 31400};

opennmsmodem_time opennmsmodem_fm_watchdog(size_t vias) {
    return WATCHDOG_MS[OPENNMSMODEM_MIN(vias, (size_t) 2)] * OPENNMSMODEM_SECOND / 1000;
}

static int64_t state2_backoff(size_t vias, uint64_t mult) {
    return opennmsmodem_rint(BACKOFF[OPENNMSMODEM_MIN(vias, (size_t) 2)] * (double) mult);
}

int64_t opennmsmodem_fm_caller_connect_window(opennmsmodem_fmbw bw, size_t vias, bool active_scan) {
    double u = (double) (decode_allow(bw, OPENNMSMODEM_FMR_CONNECT) - CODE_GATE), f = (double) frame_ticks(bw, OPENNMSMODEM_FMR_CONNECT);
    double x = vias == 0 ? u + DIRECT_CONNECT_SPAN : vias == 1 ? 2.0 * u + f + VIA_SPAN[1] + VIA_GATES[1] : 3.0 * u + 2.0 * f + VIA_SPAN[2] + VIA_GATES[2];
    return opennmsmodem_rint(x + (active_scan ? ACTIVE_SCAN_SLACK : SYNC_SLACK));
}

void opennmsmodem_fm_receiver_sync_window(opennmsmodem_fmbw bw, int record, size_t vias, bool two, double *lo, double *hi) {
    double f = (double) frame_ticks(bw, record), u = (double) decode_allow(bw, record);
    if (two) {
        *lo = f - 40.0;
        *hi = 2.0 * f + VIA_SPAN[0] + SYNC_SLACK;
        return;
    }
    *lo = ((double) vias + 1.0) * f - 40.0;
    double g = (double) CODE_GATE;
    if (vias == 0)
        *hi = f + VIA_SPAN[0] + SYNC_SLACK;
    else if (vias == 1)
        *hi = (u - g) + 2.0 * f + VIA_SPAN[1] + VIA_GATES[0] + SYNC_SLACK;
    else
        *hi = 2.0 * (u - g) + 3.0 * f + VIA_SPAN[2] + VIA_GATES[1] + SYNC_SLACK;
}

static int64_t recent_push(opennmsmodem_fm_recent *r, int64_t t) {
    if (r->n == 8) {
        r->head = (r->head + 1) % 8;
        r->n--;
    }
    r->v[(r->head + r->n) % 8] = t;
    r->n++;
    int64_t s = 0;
    for (size_t i = 0; i < r->n; i++)
        s += r->v[(r->head + i) % 8];
    return opennmsmodem_rint((double) s / (double) r->n);
}

void opennmsmodem_fm_timing_init(opennmsmodem_fm_timing *t, opennmsmodem_fmbw bw, size_t vias) {
    memset(t, 0, sizeof *t);
    t->bw = bw;
    t->vias = OPENNMSMODEM_MIN(vias, (size_t) 2);
}

static int64_t fm_ack_window(const opennmsmodem_fm_timing *t, int64_t mean) {
    return t->vias == 0 ? mean + 250 : opennmsmodem_rint((double) mean + VIA_ACK_ADD[t->vias]);
}

void opennmsmodem_fm_timing_ack(opennmsmodem_fm_timing *t, int64_t ticks, int record) {
    opennmsmodem_fmbw bw = t->bw;
    size_t v = t->vias;
    int i = record;
    if (record == OPENNMSMODEM_FMR_CONNECT && v > 0)
        ticks = opennmsmodem_rint((double) ticks + 40.0 * (double) v);
    t->count[i]++;
    t->mean[i] = recent_push(&t->recent[i], ticks);
    t->misses = 0;
    int base = opennmsmodem_fmr_data_level(record);
    int n = opennmsmodem_fmbw_num_levels(bw);
    for (int l = base + 1; l <= n; l++) {
        if (t->count[l] != 0)
            break;
        int64_t du = decode_allow(bw, l) - decode_allow(bw, record);
        int64_t df = frame_ticks(bw, l) - frame_ticks(bw, record);
        int64_t add[3] = {du, df + 2 * du, 2 * df + 3 * du};
        t->mean[l] = t->mean[i] + add[v];
    }
    static const int sr[2] = {OPENNMSMODEM_FMR_SHORT, OPENNMSMODEM_FMR_START};
    for (int k = 0; k < 2; k++)
        if (t->count[sr[k]] == 0)
            t->mean[sr[k]] = t->mean[1];
    for (int l = 1; l <= OPENNMSMODEM_FMR_START; l++)
        t->window[l] = fm_ack_window(t, t->mean[l]);
    if (t->ctrl_win == 0) {
        double fl = (double) (frame_ticks(bw, record) - 80);
        double m = (double) t->mean[i];
        t->ctrl_win = opennmsmodem_rint(v == 0 ? m + 75.0 : v == 1 ? m - fl + VIA_CTRL_ADD[1] : m - 2.0 * fl + VIA_CTRL_ADD[2]);
    }
}

void opennmsmodem_fm_timing_ctrl(opennmsmodem_fm_timing *t, int64_t ticks) {
    opennmsmodem_fmbw bw = t->bw;
    size_t v = t->vias;
    t->ctrl_n++;
    t->ctrl_mean = t->ctrl_n == 1 ? ticks : recent_push(&t->ctrl_recent, ticks);
    t->misses = 0;
    t->ctrl_win = v == 0 ? t->ctrl_mean + 75 : opennmsmodem_rint((double) t->ctrl_mean + VIA_CTRL_ADD[v]);
    if (t->ctrl_n != 1)
        return;
    for (int l = 1; l <= opennmsmodem_fmbw_num_levels(bw); l++) {
        if (t->window[l] != 0)
            break;
        double u = (double) (decode_allow(bw, l) - 80), f = (double) (frame_ticks(bw, l) - 80);
        double add[3] = {u, 2.0 * u + f, 3.0 * u + 2.0 * f};
        t->mean[l] = opennmsmodem_rint(add[v] + (double) t->ctrl_mean);
        t->window[l] = fm_ack_window(t, t->mean[l]);
    }
    static const int sr[2] = {OPENNMSMODEM_FMR_SHORT, OPENNMSMODEM_FMR_START};
    for (int k = 0; k < 2; k++)
        if (t->window[sr[k]] == 0)
            t->window[sr[k]] = t->window[1];
}

static void timing_miss(opennmsmodem_fm_timing *t) {
    t->misses = OPENNMSMODEM_MIN(t->misses + 1, (int64_t) MISS_LIMIT);
}

static int64_t data_window(const opennmsmodem_fm_timing *t, int record) {
    int64_t w = t->window[record];
    if (w == 0) {
        int r = opennmsmodem_fmr_level(record);
        w = fm_ack_window(t, decode_allow(t->bw, r ? r : record) + 300);
    }
    return w + t->misses * MISS_TICKS;
}

static int64_t ctrl_window(const opennmsmodem_fm_timing *t) {
    return (t->ctrl_win == 0 ? 500 : t->ctrl_win) + t->misses * MISS_TICKS;
}

// Session.

#define RX_GRACE ((opennmsmodem_time) 2400)
#define REPEAT_LIMIT 100
// Identical control frames or acknowledgement requests sent before the next one carries the full lead-in.
#define CTRL_FULL_LEAD_RUN 2

void opennmsmodem_fm_config_init(opennmsmodem_fm_config *c, opennmsmodem_fmbw bw, const char *mycall) {
    memset(c, 0, sizeof *c);
    c->bw = bw;
    opennmsmodem_host_settings_init(&c->host, mycall, 10);
    c->seed = 1;
}

void opennmsmodem_fm_output_free(opennmsmodem_fm_output *o) {
    if (o->kind == OPENNMSMODEM_OUT_TX)
        opennmsmodem_blocks_free(&o->tx.frames);
    else if (o->kind == OPENNMSMODEM_OUT_HOST)
        opennmsmodem_host_event_free(&o->host);
}

typedef enum { LT_NONE, LT_CTRL, LT_REQ, LT_DATA } last_tx_kind;

typedef struct {
    opennmsmodem_bytes buf;
    opennmsmodem_sizev inflight;
    opennmsmodem_sizev states;
    size_t state;
    int text_turn;
    uint8_t last_hint;
    size_t owed; // Front bytes the peer still needs: they were sent and a frame after them was acknowledged.
} fm_txbuf;

struct opennmsmodem_fm_session {
    OPENNMSMODEM_VEC(opennmsmodem_fm_output) out;
    size_t head;
    opennmsmodem_xorshift rng;
    bool transmitting;
    opennmsmodem_time tx_end;

    opennmsmodem_fm_config cfg;
    opennmsmodem_fmbw bw;
    opennmsmodem_fms_state state;
    char caller[OPENNMSMODEM_CALL_MAX], answerer[OPENNMSMODEM_CALL_MAX], mycall[OPENNMSMODEM_CALL_MAX];
    char caller_alt[OPENNMSMODEM_CALL_MAX]; // Second spelling of the caller's call (answerer), empty when it has none.
    bool alt_key;                           // key_u is the hash of caller_alt.
    char vias[2][OPENNMSMODEM_CALL_MAX];
    size_t nvias;
    uint32_t key_d, key_u;
    bool connected, registered, first_turn;
    int level, prev_level;
    int offer_rx, offer_tx;
    uint32_t stays;
    int stay_level;
    bool two;
    opennmsmodem_fm_adapt adapt;
    uint32_t nack_run;
    bool alt;
    uint32_t last_code;
    uint32_t ctrl_run; // identical control frames or requests sent in a row
    bool retx_full;    // the last transmission was not acknowledged: data frames carry the full lead-in
    last_tx_kind last_tx;
    int last_tx_rec;
    opennmsmodem_leadin_fm lead;
    uint8_t heard_row;
    uint32_t attempts, repeats;
    opennmsmodem_fm_timing timing;
    bool has_window;
    int64_t window;
    uint32_t qrt_left;
    fm_txbuf tx;
    opennmsmodem_link link;
    size_t last_held;
    bool data_stored;

    // Answering pings and autotune bursts (record 0 kinds OPENNMSMODEM_R0_PING and OPENNMSMODEM_R0_AUTOTUNE) while listening.
    double rx_level_db;            // Level of the received audio, dBFS (opennmsmodem_fm_session_set_rx_level()).
    opennmsmodem_record0 at_req;   // Last autotune frame heard of the burst in progress.
    double at_best_snr;            // Best S/N of the burst, dB.
    uint8_t at_best, at_min;       // Index of the best frame and lowest index heard.
    opennmsmodem_time at_deadline; // When the burst in progress is answered, OPENNMSMODEM_NO_TIME when none.
};

#define NONE_CODE UINT32_MAX

static void fpush(opennmsmodem_fm_session *s, opennmsmodem_fm_output o) {
    opennmsmodem_vec_push(&s->out, o);
}

static void fhost(opennmsmodem_fm_session *s, opennmsmodem_host_event e) {
    opennmsmodem_fm_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_HOST;
    o.host = e;
    fpush(s, o);
}

static void fhost_kind(opennmsmodem_fm_session *s, opennmsmodem_host_kind k) {
    fhost(s, opennmsmodem_host_event_make(k));
}

static void ffresh(opennmsmodem_fm_session *s) {
    s->bw = s->cfg.bw;
    s->state = OPENNMSMODEM_FMS_LISTEN;
    snprintf(s->mycall, sizeof s->mycall, "%s", opennmsmodem_host_primary_call(&s->cfg.host));
    s->caller[0] = s->answerer[0] = 0;
    s->caller_alt[0] = 0;
    s->alt_key = false;
    s->nvias = 0;
    s->key_d = s->key_u = 0;
    s->connected = false;
    s->registered = s->cfg.host.registered;
    s->first_turn = false;
    s->level = s->prev_level = OPENNMSMODEM_FMR_START;
    s->offer_rx = s->offer_tx = 0;
    s->stays = 0;
    s->stay_level = 0;
    s->two = false;
    opennmsmodem_fm_adapt_init(&s->adapt);
    s->nack_run = 0;
    s->alt = false;
    s->last_code = NONE_CODE;
    s->ctrl_run = 0;
    s->retx_full = false;
    s->last_tx = LT_NONE;
    s->last_tx_rec = 0;
    opennmsmodem_leadin_fm_init(&s->lead);
    s->heard_row = OPENNMSMODEM_FM_NO_LEAD_HEARD;
    s->attempts = s->repeats = 0;
    opennmsmodem_fm_timing_init(&s->timing, s->bw, 0);
    s->has_window = false;
    s->qrt_left = 0;
    memset(&s->tx, 0, sizeof s->tx);
    s->tx.text_turn = -1;
    opennmsmodem_link_init(&s->link);
    s->last_held = 0;
    s->data_stored = false;
}

static void ffree_fresh(opennmsmodem_fm_session *s) {
    opennmsmodem_vec_free(&s->tx.buf);
    opennmsmodem_vec_free(&s->tx.inflight);
    opennmsmodem_vec_free(&s->tx.states);
    opennmsmodem_link_free(&s->link);
}

static int ftop(const opennmsmodem_fm_session *s) {
    return opennmsmodem_fm_max_level(s->bw, s->registered);
}

static size_t fcodes(const opennmsmodem_fm_session *s, uint32_t *out) {
    static const uint32_t calling[] = {OPENNMSMODEM_FC_QRT, OPENNMSMODEM_FC_CONNECT_REPLY_NARROW, OPENNMSMODEM_FC_CONNECT_REPLY_WIDE};
    static const uint32_t recv[] = {OPENNMSMODEM_FC_QRT,
                                    OPENNMSMODEM_FC_BREAK,
                                    OPENNMSMODEM_FC_ACK_REQ_0,
                                    OPENNMSMODEM_FC_ACK_REQ_1,
                                    OPENNMSMODEM_FC_IDLE,
                                    OPENNMSMODEM_FC_RELAY_FAILED,
                                    OPENNMSMODEM_FC_CONNECT_REPLY_NARROW,
                                    OPENNMSMODEM_FC_CONNECT_REPLY_WIDE};
    static const uint32_t await_go[] = {OPENNMSMODEM_FC_QRT,      OPENNMSMODEM_FC_ACK_REQ_0, OPENNMSMODEM_FC_ACK_REQ_1,
                                        OPENNMSMODEM_FC_GO_AHEAD, OPENNMSMODEM_FC_IDLE,      OPENNMSMODEM_FC_BREAK};
    static const uint32_t sending[] = {OPENNMSMODEM_FC_ACK_STAY,        OPENNMSMODEM_FC_NACK,           OPENNMSMODEM_FC_QRT,
                                       OPENNMSMODEM_FC_BREAK,           OPENNMSMODEM_FC_ACK_UP2,        OPENNMSMODEM_FC_ACK_DOWN,
                                       OPENNMSMODEM_FC_ACK_UP1,         OPENNMSMODEM_FC_ACK_UP3,        OPENNMSMODEM_FC_ACK_UP6,
                                       OPENNMSMODEM_FC_ACK_SECOND_ONLY, OPENNMSMODEM_FC_ACK_FIRST_ONLY, OPENNMSMODEM_FC_IDLE};
    static const uint32_t idle_sent[] = {OPENNMSMODEM_FC_QRT, OPENNMSMODEM_FC_BREAK, OPENNMSMODEM_FC_ACK_REQ_0, OPENNMSMODEM_FC_ACK_REQ_1,
                                         OPENNMSMODEM_FC_NO_TRAFFIC};
    static const uint32_t idle[] = {OPENNMSMODEM_FC_QRT, OPENNMSMODEM_FC_BREAK, OPENNMSMODEM_FC_IDLE};
    static const uint32_t fq[] = {OPENNMSMODEM_FC_QRT, OPENNMSMODEM_FC_ACK_REQ_0, OPENNMSMODEM_FC_ACK_REQ_1};
    const uint32_t *c = NULL;
    size_t n = 0;
    switch (s->state) {
        case OPENNMSMODEM_FMS_LISTEN:
        case OPENNMSMODEM_FMS_QRT:
            break;
        case OPENNMSMODEM_FMS_CALLING:
            c = calling;
            n = 3;
            break;
        case OPENNMSMODEM_FMS_RECEIVING:
            c = recv;
            n = s->data_stored ? 6 : 8;
            break;
        case OPENNMSMODEM_FMS_AWAIT_GO:
            c = await_go;
            n = s->first_turn ? 5 : 6;
            break;
        case OPENNMSMODEM_FMS_SENDING:
            c = sending;
            n = 12;
            break;
        case OPENNMSMODEM_FMS_IDLE_SENT:
            c = idle_sent;
            n = 5;
            break;
        case OPENNMSMODEM_FMS_IDLE:
            c = idle;
            n = 3;
            break;
        case OPENNMSMODEM_FMS_FQ_WAIT:
            c = fq;
            n = 3;
            break;
    }
    if (n)
        memcpy(out, c, n * sizeof *c);
    return n;
}

static bool fcode_ok(const opennmsmodem_fm_session *s, uint32_t code) {
    uint32_t c[16];
    size_t n = fcodes(s, c);
    for (size_t i = 0; i < n; i++)
        if (c[i] == code)
            return true;
    return false;
}

static int cmp_i(const void *a, const void *b) {
    return *(const int *) a - *(const int *) b;
}

static size_t frecords(const opennmsmodem_fm_session *s, int *out) {
    if (s->state == OPENNMSMODEM_FMS_LISTEN || (s->state == OPENNMSMODEM_FMS_AWAIT_GO && s->first_turn)) {
        out[0] = OPENNMSMODEM_FMR_CONNECT;
        return 1;
    }
    if (s->state != OPENNMSMODEM_FMS_RECEIVING)
        return 0;
    int cand[5] = {OPENNMSMODEM_FMR_START, OPENNMSMODEM_FMR_SHORT, s->level, s->prev_level, 1};
    int v[5];
    size_t n = 0;
    for (int i = 0; i < 5; i++) {
        int r = cand[i];
        bool keep = r == OPENNMSMODEM_FMR_START || r == OPENNMSMODEM_FMR_SHORT || (opennmsmodem_fmr_data_level(r) != 0 && r <= ftop(s));
        if (keep)
            v[n++] = r;
    }
    qsort(v, n, sizeof *v, cmp_i);
    size_t m = 0;
    for (size_t i = 0; i < n; i++)
        if (m == 0 || out[m - 1] != v[i])
            out[m++] = v[i];
    return m;
}

static size_t fnframes(const opennmsmodem_fm_session *s) {
    return s->two ? 2 : 1;
}

static void fannounce(opennmsmodem_fm_session *s) {
    opennmsmodem_fm_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_LISTEN;
    opennmsmodem_fm_listen *l = &o.listen;
    bool listening = s->state == OPENNMSMODEM_FMS_LISTEN;
    l->bw = s->bw;
    l->key = listening ? 0 : s->key_d;
    l->has_ctrl = !listening;
    l->key_d = s->key_d;
    l->key_u = s->key_u;
    l->ncodes = fcodes(s, l->codes);
    l->nrecords = frecords(s, l->records);
    l->nframes = s->state == OPENNMSMODEM_FMS_RECEIVING ? fnframes(s) : 1;
    l->linked = s->connected;
    fpush(s, o);
}

static void fenter(opennmsmodem_fm_session *s, opennmsmodem_fms_state st) {
    if (st != s->state) {
        s->alt = false;
        s->stays = 0;
        s->two = false;
        if (st == OPENNMSMODEM_FMS_SENDING) {
            s->tx.text_turn = -1;
            s->tx.state = OPENNMSMODEM_TC_START_STATE;
        }
        if (st == OPENNMSMODEM_FMS_RECEIVING) {
            s->link.has_turn_compressed = false;
            s->link.slots.s.n = 0;
            int start = s->offer_tx ? s->offer_tx : OPENNMSMODEM_FMR_START;
            s->offer_tx = 0;
            s->level = s->prev_level = start;
        }
        s->state = st;
    }
    fannounce(s);
}

static void fset_state(opennmsmodem_fm_session *s, opennmsmodem_fms_state st) {
    s->state = st;
    fannounce(s);
}

static void flisten(opennmsmodem_fm_session *s) {
    ffree_fresh(s);
    ffresh(s);
    fannounce(s);
}

static void fclose_(opennmsmodem_fm_session *s) {
    if (s->connected || s->state == OPENNMSMODEM_FMS_CALLING)
        fhost_kind(s, OPENNMSMODEM_HE_DISCONNECTED);
    fhost_kind(s, OPENNMSMODEM_HE_CANCEL_PENDING);
    flisten(s);
}

static void ffeed_watchdog(opennmsmodem_fm_session *s, opennmsmodem_time now) {
    s->link.watchdog = now + opennmsmodem_fm_watchdog(s->nvias);
}

static void fsend_ctrl(opennmsmodem_fm_session *s, uint32_t code) {
    bool req = code == OPENNMSMODEM_FC_ACK_REQ_0 || code == OPENNMSMODEM_FC_ACK_REQ_1;
    // A control frame or acknowledgement request that goes out again unchanged was not taken: from the third one on it
    // carries the full lead-in, so the peer's detector gets the whole lead-in grid to lock on, whatever length the lead
    // reports had shortened it to.
    uint8_t lead = s->lead.len;
    bool again = req ? s->last_tx == LT_REQ : s->last_tx == LT_CTRL && s->last_code == code;
    s->ctrl_run = again ? s->ctrl_run + 1 : 0;
    if (req)
        s->retx_full = true;
    if (s->ctrl_run >= CTRL_FULL_LEAD_RUN)
        lead = OPENNMSMODEM_FC_LEAD_ROWS;
    if (!req)
        s->last_code = code;
    s->last_tx = req ? LT_REQ : LT_CTRL;
    s->transmitting = true;
    s->link.deadline = OPENNMSMODEM_NO_TIME;
    s->has_window = false;
    s->link.idle_timer = OPENNMSMODEM_NO_TIME;
    opennmsmodem_fm_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_TX;
    o.tx.data = false;
    o.tx.code = code;
    o.tx.lead = lead;
    fpush(s, o);
}

static void say(opennmsmodem_fm_session *s, uint32_t code, opennmsmodem_fms_state next) {
    fsend_ctrl(s, code);
    fenter(s, next);
}

static void fresend_last(opennmsmodem_fm_session *s) {
    s->repeats++;
    if (s->last_code != NONE_CODE)
        fsend_ctrl(s, s->last_code);
}

static bool fwants_qrt(const opennmsmodem_fm_session *s) {
    return opennmsmodem_link_wants_qrt(&s->link, s->tx.buf.n);
}

static void fqrt(opennmsmodem_fm_session *s) {
    s->qrt_left = s->nvias == 0 && s->connected ? 1 : 0;
    fsend_ctrl(s, OPENNMSMODEM_FC_QRT);
    fset_state(s, OPENNMSMODEM_FMS_QRT);
}

opennmsmodem_fm_session *opennmsmodem_fm_session_new(const opennmsmodem_fm_config *cfg) {
    opennmsmodem_fm_session *s = opennmsmodem_calloc(1, sizeof *s);
    s->cfg = *cfg;
    s->rng = opennmsmodem_xorshift_new(cfg->seed);
    s->rx_level_db = -120.0;
    s->at_deadline = OPENNMSMODEM_NO_TIME;
    ffresh(s);
    fannounce(s);
    return s;
}

void opennmsmodem_fm_session_free(opennmsmodem_fm_session *s) {
    if (!s)
        return;
    for (size_t i = s->head; i < s->out.n; i++)
        opennmsmodem_fm_output_free(&s->out.v[i]);
    opennmsmodem_vec_free(&s->out);
    ffree_fresh(s);
    opennmsmodem_free(s);
}

bool opennmsmodem_fm_session_pop(opennmsmodem_fm_session *s, opennmsmodem_fm_output *out) {
    if (s->head >= s->out.n) {
        s->out.n = s->head = 0;
        return false;
    }
    *out = s->out.v[s->head++];
    if (s->head == s->out.n)
        s->out.n = s->head = 0;
    return true;
}

opennmsmodem_fms_state opennmsmodem_fm_session_state(const opennmsmodem_fm_session *s) {
    return s->state;
}

opennmsmodem_fmbw opennmsmodem_fm_session_bandwidth(const opennmsmodem_fm_session *s) {
    return s->bw;
}

opennmsmodem_fm_config *opennmsmodem_fm_session_config(opennmsmodem_fm_session *s) {
    return &s->cfg;
}

uint32_t opennmsmodem_fm_session_key(const opennmsmodem_fm_session *s) {
    return s->key_d;
}

size_t opennmsmodem_fm_session_vias(const opennmsmodem_fm_session *s) {
    return s->nvias;
}

size_t opennmsmodem_fm_session_buffered(const opennmsmodem_fm_session *s) {
    return s->tx.buf.n + s->link.files.stage.n;
}

bool opennmsmodem_fm_session_clear_tx(opennmsmodem_fm_session *s) {
    // VARA FM refuses CLEANTXBUFFER during a link as well as without one: the queue is kept.
    (void) s;
    return false;
}

opennmsmodem_time opennmsmodem_fm_session_next_deadline(const opennmsmodem_fm_session *s) {
    return s->transmitting ? OPENNMSMODEM_NO_TIME : opennmsmodem_tmin(opennmsmodem_link_next_deadline(&s->link), s->at_deadline);
}

void opennmsmodem_fm_session_set_rx_level(opennmsmodem_fm_session *s, double dbfs) {
    s->rx_level_db = dbfs;
}

// Sends a reply record 0 (ping or autotune) while listening.
static void send_reply(opennmsmodem_fm_session *s, const opennmsmodem_record0 *r) {
    opennmsmodem_bytes b = {0};
    opennmsmodem_vec_resize(&b, OPENNMSMODEM_RECORD0_LEN);
    if (!opennmsmodem_record0_to_bytes(r, b.v)) {
        opennmsmodem_vec_free(&b);
        return;
    }
    s->last_tx = LT_DATA;
    s->last_tx_rec = OPENNMSMODEM_FMR_CONNECT;
    s->transmitting = true;
    opennmsmodem_fm_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_TX;
    o.tx.data = true;
    o.tx.record = OPENNMSMODEM_FMR_CONNECT;
    o.tx.lead = OPENNMSMODEM_FM_CONNECT_LEAD_IN;
    opennmsmodem_vec_push(&o.tx.frames, b);
    fpush(s, o);
}

// Answers the autotune burst in progress: best S/N and the index it was heard at, flagged when it is the lowest index
// heard or the last frame of the burst.
static void autotune_answer(opennmsmodem_fm_session *s) {
    s->at_deadline = OPENNMSMODEM_NO_TIME;
    uint8_t flag = s->at_best == s->at_min                      ? OPENNMSMODEM_AUTOTUNE_LOWEST
                   : s->at_best == OPENNMSMODEM_AUTOTUNE_FRAMES ? OPENNMSMODEM_AUTOTUNE_HIGHEST
                                                                : OPENNMSMODEM_AUTOTUNE_NONE;
    opennmsmodem_record0 req = s->at_req;
    req.via1[0] = req.via2[0] = 0;
    opennmsmodem_record0 r;
    opennmsmodem_record0_reply(&r, &req, s->cfg.host.registered, s->cfg.bw == OPENNMSMODEM_FM_WIDE, opennmsmodem_snr_byte(s->at_best_snr),
                               (uint8_t) (s->at_best * 4u + flag));
    fhost(s, opennmsmodem_host_event_log("sending autotune response to %s: best S/N %.1f dB at frame %u", req.source, s->at_best_snr, s->at_best));
    send_reply(s, &r);
}

// A ping or autotune frame addressed to one of the own calls, heard while listening.
static void on_probe(opennmsmodem_fm_session *s, opennmsmodem_time now, const opennmsmodem_record0 *r, double snr_db) {
    double sn = snr_db + OPENNMSMODEM_FM_SNR_OFFSET_DB;
    if (r->kind == OPENNMSMODEM_R0_PING) {
        double vu = s->rx_level_db > 0.0 ? 0.0 : s->rx_level_db;
        uint8_t vub = (uint8_t) opennmsmodem_round_even(opennmsmodem_clamp(-vu, 0.0, 255.0));
        opennmsmodem_record0 rep;
        opennmsmodem_record0_reply(&rep, r, s->cfg.host.registered, s->cfg.bw == OPENNMSMODEM_FM_WIDE, opennmsmodem_snr_byte(sn), vub);
        fhost(s, opennmsmodem_host_event_log("ping received from %s, S/N %.1f dB; sending ping response, VU %d dB", r->source, sn, -(int) vub));
        send_reply(s, &rep);
        return;
    }
    uint8_t idx = r->info;
    if (idx < 1 || idx > OPENNMSMODEM_AUTOTUNE_FRAMES)
        return;
    if (s->at_deadline == OPENNMSMODEM_NO_TIME || strcmp(s->at_req.source, r->source)) {
        s->at_best_snr = -1e20;
        s->at_best = s->at_min = OPENNMSMODEM_AUTOTUNE_FRAMES + 1;
    }
    s->at_req = *r;
    if (sn > s->at_best_snr) {
        s->at_best_snr = sn;
        s->at_best = idx;
    }
    if (idx < s->at_min)
        s->at_min = idx;
    fhost(s, opennmsmodem_host_event_log("autotune %u/%d received from %s, S/N %.1f dB", idx, OPENNMSMODEM_AUTOTUNE_FRAMES, r->source, sn));
    if (idx == OPENNMSMODEM_AUTOTUNE_FRAMES) {
        autotune_answer(s);
        return;
    }
    // The remaining frames of the burst, one record 0 frame each, plus the decoding allowance and a margin.
    int64_t per = frame_ticks(s->bw, OPENNMSMODEM_FMR_CONNECT) + decode_allow(s->bw, OPENNMSMODEM_FMR_CONNECT);
    s->at_deadline = now + (int64_t) (OPENNMSMODEM_AUTOTUNE_FRAMES - idx + 1) * per * OPENNMSMODEM_FM_TICK + OPENNMSMODEM_SECOND;
}

static void send_connect(opennmsmodem_fm_session *s) {
    s->attempts++;
    bool wide = s->cfg.bw == OPENNMSMODEM_FM_WIDE;
    opennmsmodem_record0 r;
    opennmsmodem_record0_connect(&r, s->caller, s->answerer, s->nvias > 0 ? s->vias[0] : "", s->nvias > 1 ? s->vias[1] : "", s->cfg.host.registered, wide);
    r.compression = (uint8_t) s->link.comp;
    opennmsmodem_bytes b = {0};
    opennmsmodem_vec_resize(&b, OPENNMSMODEM_RECORD0_LEN);
    if (!opennmsmodem_record0_to_bytes(&r, b.v)) {
        opennmsmodem_vec_free(&b);
        fhost_kind(s, OPENNMSMODEM_HE_DISCONNECTED);
        flisten(s);
        return;
    }
    fhost_kind(s, OPENNMSMODEM_HE_UNENCRYPTED);
    s->last_tx = LT_DATA;
    s->last_tx_rec = OPENNMSMODEM_FMR_CONNECT;
    s->transmitting = true;
    s->link.deadline = OPENNMSMODEM_NO_TIME;
    s->has_window = false;
    opennmsmodem_fm_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_TX;
    o.tx.data = true;
    o.tx.record = OPENNMSMODEM_FMR_CONNECT;
    o.tx.lead = OPENNMSMODEM_FM_CONNECT_LEAD_IN;
    opennmsmodem_vec_push(&o.tx.frames, b);
    fpush(s, o);
}

bool opennmsmodem_fm_session_connect(opennmsmodem_fm_session *s, opennmsmodem_time now, const char *mycall, const char *remote, const char *const *vias,
                                     size_t nvias) {
    if (s->state != OPENNMSMODEM_FMS_LISTEN || nvias > 2)
        return false;
    // The answerer hashes the caller's call as it unpacks it from the air: the own call goes out in that form.
    opennmsmodem_call_canonical(mycall ? mycall : opennmsmodem_host_primary_call(&s->cfg.host), s->mycall);
    snprintf(s->caller, sizeof s->caller, "%s", s->mycall);
    snprintf(s->answerer, sizeof s->answerer, "%s", remote);
    s->nvias = nvias;
    for (size_t i = 0; i < nvias; i++)
        snprintf(s->vias[i], OPENNMSMODEM_CALL_MAX, "%s", vias[i]);
    const char *d = nvias > 0 ? s->vias[0] : remote;
    s->key_d = opennmsmodem_call_hash_str(d);
    s->key_u = opennmsmodem_call_hash_str(s->mycall);
    opennmsmodem_fm_timing_init(&s->timing, s->bw, s->nvias);
    s->link.comp = s->cfg.host.registered ? s->cfg.host.compression : OPENNMSMODEM_COMP_OFF;
    opennmsmodem_leadin_fm_new_session(&s->lead);
    s->attempts = 0;
    fset_state(s, OPENNMSMODEM_FMS_CALLING);
    ffeed_watchdog(s, now);
    send_connect(s);
    return true;
}

static void idle_wake(opennmsmodem_fm_session *s, opennmsmodem_time now) {
    if (s->state == OPENNMSMODEM_FMS_IDLE && !s->transmitting && s->link.deadline == OPENNMSMODEM_NO_TIME && opennmsmodem_fm_session_buffered(s) > 0)
        s->link.deadline = OPENNMSMODEM_MAX(now, s->tx_end + IDLE_DATA_WAIT * OPENNMSMODEM_FM_TICK);
}

void opennmsmodem_fm_session_send(opennmsmodem_fm_session *s, opennmsmodem_time now, const uint8_t *data, size_t n) {
    opennmsmodem_link_queue(&s->link, now, s->connected, data, n, &s->tx.buf);
    idle_wake(s, now);
}

static opennmsmodem_time sync_end(const opennmsmodem_fm_session *s) {
    double lo, hi;
    opennmsmodem_fm_receiver_sync_window(s->bw, s->level, s->nvias, s->two, &lo, &hi);
    return s->tx_end + (int64_t) hi * OPENNMSMODEM_FM_TICK;
}

static void disc_wake(opennmsmodem_fm_session *s, opennmsmodem_time now) {
    if (s->transmitting || !fwants_qrt(s))
        return;
    if (s->state == OPENNMSMODEM_FMS_IDLE)
        s->link.deadline = OPENNMSMODEM_MAX(now, s->tx_end + IDLE_DATA_WAIT * OPENNMSMODEM_FM_TICK);
    else if (s->state == OPENNMSMODEM_FMS_RECEIVING)
        s->link.deadline = OPENNMSMODEM_MAX(now, sync_end(s));
}

void opennmsmodem_fm_session_abort(opennmsmodem_fm_session *s, opennmsmodem_time now) {
    if (s->state == OPENNMSMODEM_FMS_LISTEN || s->state == OPENNMSMODEM_FMS_QRT)
        return;
    s->link.disc_now = true;
    disc_wake(s, now);
}

void opennmsmodem_fm_session_disconnect(opennmsmodem_fm_session *s, opennmsmodem_time now) {
    if (opennmsmodem_fm_session_buffered(s) > 0 && s->connected)
        s->link.disc_after_tx = true;
    else
        opennmsmodem_fm_session_abort(s, now);
    disc_wake(s, now);
}

void opennmsmodem_fm_session_drop_link(opennmsmodem_fm_session *s) {
    if (s->state == OPENNMSMODEM_FMS_LISTEN || s->state == OPENNMSMODEM_FMS_QRT)
        return;
    s->link.disc_now = true;
    if (!s->transmitting)
        fclose_(s);
}

void opennmsmodem_fm_session_on_tx_done(opennmsmodem_fm_session *s, opennmsmodem_time now) {
    s->transmitting = false;
    s->tx_end = now;
    size_t vias = s->nvias;
    bool has = true;
    int64_t w = 0;
    switch (s->state) {
        case OPENNMSMODEM_FMS_CALLING:
            w = opennmsmodem_fm_caller_connect_window(s->bw, vias, false);
            break;
        case OPENNMSMODEM_FMS_SENDING:
            w = s->last_tx == LT_DATA ? data_window(&s->timing, s->last_tx_rec) : ctrl_window(&s->timing);
            break;
        case OPENNMSMODEM_FMS_IDLE_SENT:
            w = ctrl_window(&s->timing);
            break;
        case OPENNMSMODEM_FMS_FQ_WAIT:
            w = FQ_WAIT_REPLIES * ctrl_window(&s->timing);
            break;
        case OPENNMSMODEM_FMS_AWAIT_GO: {
            uint64_t m = opennmsmodem_xorshift_upto(&s->rng, 2) + 1;
            w = state2_backoff(vias, m);
            break;
        }
        case OPENNMSMODEM_FMS_RECEIVING:
            if (fwants_qrt(s))
                w = (sync_end(s) - now) / OPENNMSMODEM_FM_TICK;
            else
                has = false;
            break;
        case OPENNMSMODEM_FMS_IDLE:
            if (fwants_qrt(s) || opennmsmodem_fm_session_buffered(s) > 0)
                w = IDLE_DATA_WAIT;
            else
                has = false;
            break;
        case OPENNMSMODEM_FMS_QRT:
            if (s->qrt_left > 0) {
                s->qrt_left--;
                fsend_ctrl(s, OPENNMSMODEM_FC_QRT);
            } else {
                fclose_(s);
            }
            has = false;
            break;
        default:
            has = false;
    }
    s->has_window = has;
    s->window = w;
    s->link.deadline = has ? now + w * OPENNMSMODEM_FM_TICK + RX_GRACE : OPENNMSMODEM_NO_TIME;
}

static uint32_t fack_req(const opennmsmodem_fm_session *s) {
    return s->alt ? OPENNMSMODEM_FC_ACK_REQ_1 : OPENNMSMODEM_FC_ACK_REQ_0;
}

void opennmsmodem_fm_session_poll(opennmsmodem_fm_session *s, opennmsmodem_time now) {
    if (s->transmitting)
        return;
    if (opennmsmodem_fired(&s->at_deadline, now)) {
        if (s->state == OPENNMSMODEM_FMS_LISTEN)
            autotune_answer(s);
        return;
    }
    if (opennmsmodem_fired(&s->link.watchdog, now)) {
        fhost_kind(s, OPENNMSMODEM_HE_TIMED_OUT);
        fclose_(s);
        return;
    }
    if (opennmsmodem_files_stager_due(&s->link.files, now)) {
        opennmsmodem_files_stager_flush(&s->link.files, &s->tx.buf);
        idle_wake(s, now);
    }
    uint32_t ticks;
    if (opennmsmodem_link_idle_fired(&s->link, now, &ticks)) {
        if (!s->cfg.host.chat && ticks >= OPENNMSMODEM_IDLE_POLL_LIMIT) {
            fhost(s, opennmsmodem_host_event_log("stopped sending due to CMS failure"));
            fqrt(s);
        } else {
            say(s, OPENNMSMODEM_FC_IDLE, OPENNMSMODEM_FMS_IDLE_SENT);
        }
        return;
    }
    if (!opennmsmodem_fired(&s->link.deadline, now))
        return;
    s->has_window = false;
    if (s->repeats >= REPEAT_LIMIT) {
        fhost_kind(s, OPENNMSMODEM_HE_TIMED_OUT);
        fclose_(s);
        return;
    }
    switch (s->state) {
        case OPENNMSMODEM_FMS_CALLING:
            if (s->link.disc_now) {
                // A call cancelled by the host: VARA FM reports CANCELPENDING twice.
                fclose_(s);
                fhost_kind(s, OPENNMSMODEM_HE_CANCEL_PENDING);
            } else if (s->attempts < s->cfg.host.retries) {
                send_connect(s);
            } else {
                fhost_kind(s, OPENNMSMODEM_HE_UNABLE_TO_CONNECT);
                fclose_(s);
            }
            break;
        case OPENNMSMODEM_FMS_SENDING:
            if (fwants_qrt(s)) {
                s->link.disc_timeouts++;
                fhost(s, opennmsmodem_host_event_log("disconnecting %u/%u", s->link.disc_timeouts, OPENNMSMODEM_DISC_TIMEOUT_LIMIT));
                if (s->link.disc_timeouts >= OPENNMSMODEM_DISC_TIMEOUT_LIMIT) {
                    fqrt(s);
                    return;
                }
            }
            s->repeats++;
            timing_miss(&s->timing);
            fsend_ctrl(s, fack_req(s));
            break;
        case OPENNMSMODEM_FMS_IDLE_SENT:
        case OPENNMSMODEM_FMS_AWAIT_GO:
            timing_miss(&s->timing);
            fresend_last(s);
            break;
        case OPENNMSMODEM_FMS_FQ_WAIT:
            fhost_kind(s, OPENNMSMODEM_HE_DISCONNECTED);
            fhost_kind(s, OPENNMSMODEM_HE_CANCEL_PENDING);
            flisten(s);
            break;
        case OPENNMSMODEM_FMS_RECEIVING:
            if (fwants_qrt(s))
                fqrt(s);
            break;
        case OPENNMSMODEM_FMS_IDLE:
            if (fwants_qrt(s) || opennmsmodem_fm_session_buffered(s) > 0)
                say(s, OPENNMSMODEM_FC_BREAK, OPENNMSMODEM_FMS_AWAIT_GO);
            break;
        default:
            break;
    }
}

static void fgrant(opennmsmodem_fm_session *s) {
    s->repeats = 0;
    say(s, OPENNMSMODEM_FC_GO_AHEAD, OPENNMSMODEM_FMS_RECEIVING);
}

static void answer_poll(opennmsmodem_fm_session *s) {
    s->repeats = 0;
    if (fwants_qrt(s) || opennmsmodem_fm_session_buffered(s) > 0)
        say(s, OPENNMSMODEM_FC_BREAK, OPENNMSMODEM_FMS_AWAIT_GO);
    else
        say(s, OPENNMSMODEM_FC_NO_TRAFFIC, OPENNMSMODEM_FMS_IDLE);
}

static void connected_event(opennmsmodem_fm_session *s) {
    opennmsmodem_host_event e = opennmsmodem_host_event_make(OPENNMSMODEM_HE_CONNECTED);
    snprintf(e.caller, sizeof e.caller, "%s", s->caller);
    snprintf(e.answerer, sizeof e.answerer, "%s", s->answerer);
    e.nvias = s->nvias;
    for (size_t i = 0; i < s->nvias; i++)
        snprintf(e.vias[i], OPENNMSMODEM_CALL_MAX, "%s", s->vias[i]);
    e.bw.fm = true;
    e.bw.fmbw = s->bw;
    fhost(s, e);
}

static void on_connect_reply(opennmsmodem_fm_session *s, opennmsmodem_time now, uint32_t code) {
    if (code != OPENNMSMODEM_FC_CONNECT_REPLY_NARROW && code != OPENNMSMODEM_FC_CONNECT_REPLY_WIDE)
        return;
    s->bw = code == OPENNMSMODEM_FC_CONNECT_REPLY_WIDE ? OPENNMSMODEM_FM_WIDE : OPENNMSMODEM_FM_NARROW;
    if (s->bw != s->cfg.bw) {
        int64_t m = s->timing.mean[OPENNMSMODEM_FMR_CONNECT];
        opennmsmodem_fm_timing_init(&s->timing, s->bw, s->nvias);
        opennmsmodem_fm_timing_ack(&s->timing, m, OPENNMSMODEM_FMR_CONNECT);
    }
    opennmsmodem_leadin_fm_new_session(&s->lead);
    s->link.slots.s.n = 0;
    s->connected = true;
    opennmsmodem_link_start_files(&s->link, &s->tx.buf);
    ffeed_watchdog(s, now);
    fhost_kind(s, OPENNMSMODEM_HE_PENDING);
    connected_event(s);
    if (s->link.disc_now) {
        fqrt(s);
        return;
    }
    fgrant(s);
}

static void on_record0(opennmsmodem_fm_session *s, opennmsmodem_time now, const uint8_t *bytes, size_t n, double snr_db) {
    opennmsmodem_record0 r;
    if (!opennmsmodem_record0_parse(bytes, n, &r))
        return;
    if (r.kind == OPENNMSMODEM_R0_REPLY || (size_t) r.hop != opennmsmodem_record0_vias(&r))
        return;
    // The target is unpacked from the air; the MYCALL list keeps the spelling of the host, which is the text hashed.
    const char *me = NULL;
    for (size_t i = 0; i < s->cfg.host.nmycalls; i++)
        if (opennmsmodem_call_same(s->cfg.host.mycalls[i], r.target)) {
            me = s->cfg.host.mycalls[i];
            break;
        }
    if (!me)
        return;
    for (size_t i = 0; i < s->cfg.host.nmycalls; i++)
        if (opennmsmodem_call_same(s->cfg.host.mycalls[i], r.source))
            return;
    if (r.kind != OPENNMSMODEM_R0_CONNECT) {
        if (s->state == OPENNMSMODEM_FMS_LISTEN)
            on_probe(s, now, &r, snr_db);
        return;
    }
    if (s->state == OPENNMSMODEM_FMS_AWAIT_GO && s->first_turn && !strcmp(r.source, s->caller)) {
        // The caller did not take the reply. It keys the link with the hash of its call as its host spelled it, which
        // the packed call does not tell: every reply to a repeat goes out with the other spelling of a call that
        // has two ("-1" / "-01", "-T" / "-16").
        if (s->nvias == 0 && s->caller_alt[0]) {
            s->alt_key = !s->alt_key;
            s->key_u = opennmsmodem_call_hash_str(s->alt_key ? s->caller_alt : s->caller);
            fannounce(s);
        }
        ffeed_watchdog(s, now);
        fresend_last(s);
        return;
    }
    if (s->state != OPENNMSMODEM_FMS_LISTEN)
        return;
    if (r.aes) {
        // VARA encrypts the payload of a link whose connect request carries the AES flag; opennmsmodem has no AES, so the
        // request is not answered instead of delivering ciphertext to the host.
        fhost(s, opennmsmodem_host_event_log("encrypted link requested by %s: encryption is not supported, request ignored", r.source));
        return;
    }
    snprintf(s->mycall, sizeof s->mycall, "%s", me);
    snprintf(s->caller, sizeof s->caller, "%s", r.source);
    snprintf(s->answerer, sizeof s->answerer, "%s", me);
    s->nvias = 0;
    if (r.via1[0])
        snprintf(s->vias[s->nvias++], OPENNMSMODEM_CALL_MAX, "%s", r.via1);
    if (r.via2[0])
        snprintf(s->vias[s->nvias++], OPENNMSMODEM_CALL_MAX, "%s", r.via2);
    const char *up = s->nvias ? s->vias[s->nvias - 1] : r.source;
    s->key_d = opennmsmodem_call_hash_str(me);
    s->key_u = opennmsmodem_call_hash_str(up);
    opennmsmodem_call_alternate(s->caller, s->caller_alt);
    s->alt_key = false;
    s->registered = r.registered;
    s->link.comp = opennmsmodem_comp_from_bits(r.compression);
    opennmsmodem_leadin_fm_new_session(&s->lead);
    ffeed_watchdog(s, now);
    fhost_kind(s, OPENNMSMODEM_HE_UNENCRYPTED);
    opennmsmodem_host_event sn = opennmsmodem_host_event_make(OPENNMSMODEM_HE_SN);
    sn.sn = s->nvias == 0 ? snr_db + OPENNMSMODEM_FM_SNR_OFFSET_DB : (double) r.chain_snr / 7.0;
    fhost(s, sn);
    fhost_kind(s, OPENNMSMODEM_HE_PENDING);
    if (s->nvias > 0 && !r.registered) {
        opennmsmodem_fm_timing_init(&s->timing, s->cfg.bw, s->nvias);
        fqrt(s);
        return;
    }
    s->bw = r.wide && s->cfg.bw == OPENNMSMODEM_FM_WIDE ? OPENNMSMODEM_FM_WIDE : OPENNMSMODEM_FM_NARROW;
    opennmsmodem_fm_timing_init(&s->timing, s->bw, s->nvias);
    s->link.slots.s.n = 0;
    s->connected = true;
    s->first_turn = true;
    opennmsmodem_link_start_files(&s->link, &s->tx.buf);
    connected_event(s);
    opennmsmodem_host_event reg = opennmsmodem_host_event_make(OPENNMSMODEM_HE_REGISTERED);
    reg.flag = s->registered;
    fhost(s, reg);
    say(s, s->bw == OPENNMSMODEM_FM_WIDE ? OPENNMSMODEM_FC_CONNECT_REPLY_WIDE : OPENNMSMODEM_FC_CONNECT_REPLY_NARROW, OPENNMSMODEM_FMS_AWAIT_GO);
}

// Stands in for the data of an empty transmit buffer, whose pointer is NULL.
static const uint8_t no_bytes[1] = {0};

static void ftransmit(opennmsmodem_fm_session *s) {
    opennmsmodem_fmbw bw = s->bw;
    int rec = s->level;
    bool vias = s->nvias > 0;
    size_t flen = frame_bytes(bw, rec);
    size_t p = opennmsmodem_fm_payload(bw, rec, vias);
    bool text = opennmsmodem_link_text(&s->link);
    size_t nf = fnframes(s);
    uint8_t level_byte = rec == OPENNMSMODEM_FMR_START && s->offer_tx ? (uint8_t) s->offer_tx : 0;
    s->tx.inflight.n = 0;
    s->tx.states.n = 0;
    size_t state = OPENNMSMODEM_MAX(s->tx.state, (size_t) OPENNMSMODEM_TC_START_STATE);
    size_t pos = 0;
    opennmsmodem_fm_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_TX;
    o.tx.data = true;
    o.tx.record = rec;
    for (size_t i = 0; i < nf; i++) {
        const uint8_t *q = s->tx.buf.n ? s->tx.buf.v + pos : no_bytes;
        size_t rest = s->tx.buf.n - pos;
        bool squeeze = false;
        if (text && nf == 1 && rest > p) {
            if (s->tx.text_turn < 0)
                s->tx.text_turn = opennmsmodem_tc_turn_compresses(q, rest) ? 1 : 0;
            squeeze = s->tx.text_turn == 1;
        }
        opennmsmodem_bytes data = {0};
        size_t take;
        if (squeeze) {
            opennmsmodem_tc_encoded e = opennmsmodem_tc_fill_frame(q, rest, p, state);
            state = e.end_state;
            data = e.bytes;
            take = e.consumed;
        } else {
            take = OPENNMSMODEM_MIN(rest, p);
            opennmsmodem_vec_append(&data, q, take);
        }
        size_t nafter = rest - take;
        bool last = nafter == 0 && (nf == 1 || i == 1);
        uint8_t hint;
        if (level_byte != 0)
            hint = OPENNMSMODEM_FM_HINT_MAX;
        else if (s->tx.text_turn == 1)
            hint = opennmsmodem_fm_queue_hint_text(bw, rec, q + take, nafter, state, vias);
        else
            hint = opennmsmodem_fm_queue_hint(bw, rec, nafter, vias);
        opennmsmodem_fm_trailer t = {s->heard_row, level_byte, vias, 0};
        opennmsmodem_bytes fr = {0};
        opennmsmodem_vec_resize(&fr, flen);
        opennmsmodem_fm_build_data(rec, flen, data.v, data.n, squeeze, hint, last, t, fr.v);
        opennmsmodem_vec_free(&data);
        opennmsmodem_vec_push(&o.tx.frames, fr);
        opennmsmodem_vec_push(&s->tx.inflight, take);
        opennmsmodem_vec_push(&s->tx.states, state);
        s->tx.last_hint = hint;
        pos += take;
    }
    if (rec != OPENNMSMODEM_FMR_START)
        s->offer_tx = 0;
    s->last_tx = LT_DATA;
    s->last_tx_rec = rec;
    s->transmitting = true;
    s->link.deadline = OPENNMSMODEM_NO_TIME;
    s->has_window = false;
    o.tx.lead = s->retx_full ? opennmsmodem_fm_data_lead_in(OPENNMSMODEM_FC_LEAD_ROWS) : opennmsmodem_leadin_fm_data_symbols(&s->lead);
    fpush(s, o);
}

static void start_turn(opennmsmodem_fm_session *s) {
    opennmsmodem_files_stager_flush(&s->link.files, &s->tx.buf);
    int start = s->offer_rx;
    s->offer_rx = 0;
    fenter(s, OPENNMSMODEM_FMS_SENDING);
    s->level = start ? OPENNMSMODEM_MIN(start, ftop(s)) : OPENNMSMODEM_FMR_START;
    s->prev_level = s->level;
    s->offer_tx = s->link.b2f.fs ? opennmsmodem_fm_recommend_level(s->bw, &s->adapt, s->registered) : 0;
    ftransmit(s);
}

static void ctrl_await_go(opennmsmodem_fm_session *s, uint32_t code) {
    if (code == OPENNMSMODEM_FC_GO_AHEAD) {
        s->repeats = 0;
        if (fwants_qrt(s)) {
            fqrt(s);
            return;
        }
        if (s->first_turn) {
            s->first_turn = false;
            start_turn(s);
            return;
        }
        size_t q = opennmsmodem_fm_session_buffered(s);
        if (q == 0) {
            s->link.idle_ticks = 0;
            say(s, OPENNMSMODEM_FC_IDLE, OPENNMSMODEM_FMS_IDLE_SENT);
        } else if (s->offer_rx && q <= opennmsmodem_fm_payload(s->bw, s->offer_rx, s->nvias > 0) && q != s->last_held) {
            s->last_held = q;
            fsend_ctrl(s, OPENNMSMODEM_FC_BREAK);
            fannounce(s);
        } else {
            start_turn(s);
        }
    } else if (code == OPENNMSMODEM_FC_IDLE) {
        answer_poll(s);
    } else if (code == OPENNMSMODEM_FC_BREAK) {
        // Both stations asked for the turn at once. A VARA FM peer keeps asking and never yields, so this station gives
        // it the turn; the random back-off of the repeated BREAK makes one of two such stations hear the other first.
        fgrant(s);
    } else {
        fresend_last(s);
    }
}

static bool compressed_turn(const opennmsmodem_fm_session *s) {
    if (s->state == OPENNMSMODEM_FMS_SENDING)
        return s->tx.text_turn == 1;
    return s->link.has_turn_compressed && s->link.turn_compressed;
}

static void count_frame(opennmsmodem_fm_session *s, int record) {
    int l = opennmsmodem_fm_as_level(record);
    if (compressed_turn(s))
        s->stays = 0;
    else if (l > s->stay_level)
        s->stays = 1;
    else
        s->stays++;
    s->stay_level = l;
}

static void update_two(opennmsmodem_fm_session *s) {
    s->two = s->nvias == 0 && s->stays > 1 && !compressed_turn(s);
}

// keep[i] tells whether in-flight frame i was acknowledged; frames from nkeep on count as lost. A NULL keep means
// none was acknowledged, whatever nkeep says.
static void accept_keep(opennmsmodem_fm_session *s, const bool *keep, size_t nkeep) {
    if (!keep)
        nkeep = 0;
    int rec = s->level;
    size_t n = s->tx.inflight.n;
    bool any = false;
    for (size_t i = 0; i < n && i < nkeep; i++)
        any = any || keep[i];
    if (n > 0)
        s->retx_full = !any;
    for (size_t i = 0; i < n; i++) {
        if (i < nkeep && keep[i])
            count_frame(s, rec);
        else
            s->stays = 0;
    }
    // Bytes of a lost frame before an acknowledged one (or inside the earlier gap) stay owed to the peer.
    size_t limit = s->tx.owed, off = 0, owed = 0;
    for (size_t i = 0; i < n; i++) {
        if (i < nkeep && keep[i])
            limit = OPENNMSMODEM_MAX(limit, off + s->tx.inflight.v[i]);
        off += s->tx.inflight.v[i];
    }
    off = 0;
    for (size_t i = 0; i < n; i++) {
        size_t k = s->tx.inflight.v[i];
        if (!(i < nkeep && keep[i]) && off < limit)
            owed += OPENNMSMODEM_MIN(off + k, limit) - off;
        off += k;
    }
    if (off < s->tx.owed)
        owed += s->tx.owed - off;
    s->tx.owed = owed;
    size_t pos = 0;
    for (size_t i = 0; i < n; i++) {
        size_t k = s->tx.inflight.v[i];
        if (i < nkeep && keep[i]) {
            size_t e = OPENNMSMODEM_MIN(pos + k, s->tx.buf.n);
            if (pos < e) {
                memmove(s->tx.buf.v + pos, s->tx.buf.v + e, s->tx.buf.n - e);
                s->tx.buf.n -= e - pos;
            }
            if (k > 0) {
                opennmsmodem_host_event ev = opennmsmodem_host_event_make(OPENNMSMODEM_HE_BUFFER);
                ev.count = s->tx.buf.n + s->link.files.stage.n;
                fhost(s, ev);
            }
            if (i < s->tx.states.n)
                s->tx.state = s->tx.states.v[i];
        } else {
            pos += k;
        }
    }
    s->tx.inflight.n = 0;
    s->tx.states.n = 0;
}

static void ctrl_sending(opennmsmodem_fm_session *s, uint32_t code) {
    s->alt = !s->alt;
    s->repeats = 0;
    int was = s->level;
    static const bool both[2] = {true, true}, second[2] = {false, true}, first[2] = {true, false}, none[2] = {false, false};
    switch (code) {
        case OPENNMSMODEM_FC_ACK_STAY:
        case OPENNMSMODEM_FC_ACK_UP2:
        case OPENNMSMODEM_FC_ACK_DOWN:
        case OPENNMSMODEM_FC_ACK_UP1:
        case OPENNMSMODEM_FC_ACK_UP3:
        case OPENNMSMODEM_FC_ACK_UP6:
            accept_keep(s, both, 2);
            break;
        case OPENNMSMODEM_FC_ACK_SECOND_ONLY:
            accept_keep(s, second, 2);
            break;
        case OPENNMSMODEM_FC_ACK_FIRST_ONLY:
            accept_keep(s, first, 2);
            break;
        case OPENNMSMODEM_FC_NACK:
            accept_keep(s, none, 2);
            break;
        case OPENNMSMODEM_FC_BREAK:
        case OPENNMSMODEM_FC_IDLE:
            accept_keep(s, both, 2);
            opennmsmodem_link_turn_quit(&s->link, &s->tx.buf);
            if (fwants_qrt(s))
                fqrt(s);
            else if (code == OPENNMSMODEM_FC_BREAK)
                fgrant(s);
            else
                answer_poll(s);
            return;
        default:
            return;
    }
    if (code == OPENNMSMODEM_FC_NACK && opennmsmodem_fm_as_level(was) == 1)
        s->nack_run++;
    else
        s->nack_run = 0;
    uint8_t h = s->tx.last_hint;
    if (code == OPENNMSMODEM_FC_ACK_UP2 || code == OPENNMSMODEM_FC_ACK_UP1 || code == OPENNMSMODEM_FC_ACK_UP3 || code == OPENNMSMODEM_FC_ACK_UP6 ||
        code == OPENNMSMODEM_FC_ACK_FIRST_ONLY || (code == OPENNMSMODEM_FC_ACK_DOWN && h == 0) || (code == OPENNMSMODEM_FC_ACK_STAY && h == 2))
        s->stays = 0;
    s->prev_level = was;
    int r = opennmsmodem_fm_sender_level_after(was, code);
    int top = opennmsmodem_fmbw_num_levels(s->bw);
    if (r == OPENNMSMODEM_FMR_SHORT || r == OPENNMSMODEM_FMR_START)
        s->level = r;
    else if (r == OPENNMSMODEM_FMR_CONNECT || r == OPENNMSMODEM_FMR_BROADCAST)
        s->level = top;
    else
        s->level = OPENNMSMODEM_MIN(r, top);
    update_two(s);
    if (s->nack_run >= 4) {
        fhost(s, opennmsmodem_host_event_log("disconnecting due to poor conditions"));
        fqrt(s);
    } else if (fwants_qrt(s)) {
        fqrt(s);
    } else {
        ftransmit(s);
    }
}

static int step_down_rec(int record) {
    int l = opennmsmodem_fm_as_level(record);
    return l > 1 ? l - 1 : l;
}

static void ctrl_receiving(opennmsmodem_fm_session *s, uint32_t code) {
    bool req = code == OPENNMSMODEM_FC_ACK_REQ_0 || code == OPENNMSMODEM_FC_ACK_REQ_1;
    if ((req || code == OPENNMSMODEM_FC_RELAY_FAILED) && (code == fack_req(s) || code == OPENNMSMODEM_FC_RELAY_FAILED)) {
        s->alt = !s->alt;
        size_t n = code == OPENNMSMODEM_FC_RELAY_FAILED ? 1 : fnframes(s);
        for (size_t i = 0; i < n; i++)
            opennmsmodem_fm_adapt_frame_lost(&s->adapt);
        s->stays = 0;
        s->two = false;
        s->prev_level = s->level;
        s->level = step_down_rec(s->level);
        fsend_ctrl(s, OPENNMSMODEM_FC_NACK);
        fannounce(s);
    } else if (req) {
        fresend_last(s);
    } else if (code == OPENNMSMODEM_FC_BREAK || code == OPENNMSMODEM_FC_CONNECT_REPLY_NARROW || code == OPENNMSMODEM_FC_CONNECT_REPLY_WIDE) {
        fsend_ctrl(s, OPENNMSMODEM_FC_GO_AHEAD);
    } else if (code == OPENNMSMODEM_FC_IDLE) {
        answer_poll(s);
    }
}

void opennmsmodem_fm_session_on_ctrl(opennmsmodem_fm_session *s, opennmsmodem_time now, uint32_t code, uint8_t lead_row, opennmsmodem_time t_end) {
    if (s->transmitting || !fcode_ok(s, code))
        return;
    int64_t ticks = opennmsmodem_div_euclid(t_end - s->tx_end, OPENNMSMODEM_FM_TICK) + DETECT_HOLD;
    // A BREAK that ends shortly after this station's own request was sent while this station was waiting for the turn:
    // both stations asked at once, so the request is not an echo of the control frame that was just sent and it is taken
    // like any other BREAK of that state.
    bool asked_at_once = s->state == OPENNMSMODEM_FMS_AWAIT_GO && !s->first_turn && code == OPENNMSMODEM_FC_BREAK && s->last_tx == LT_CTRL && ticks > 0;
    if ((ticks < CODE_GATE && !asked_at_once) || (s->has_window && ticks > s->window))
        return;
    if (s->state != OPENNMSMODEM_FMS_CALLING)
        ffeed_watchdog(s, now);
    s->heard_row = lead_row;
    if (s->last_tx == LT_DATA && !(code == OPENNMSMODEM_FC_NACK && s->nvias > 0))
        opennmsmodem_fm_timing_ack(&s->timing, ticks, s->last_tx_rec);
    else if (s->last_tx == LT_CTRL && !(s->state == OPENNMSMODEM_FMS_SENDING && (code == OPENNMSMODEM_FC_BREAK || code == OPENNMSMODEM_FC_GO_AHEAD)))
        opennmsmodem_fm_timing_ctrl(&s->timing, ticks);
    if (code == OPENNMSMODEM_FC_QRT) {
        fhost(s, opennmsmodem_host_event_bytes(OPENNMSMODEM_HE_LOG, (const uint8_t *) OPENNMSMODEM_QRT_RECEIVED, strlen(OPENNMSMODEM_QRT_RECEIVED)));
        fclose_(s);
        return;
    }
    switch (s->state) {
        case OPENNMSMODEM_FMS_CALLING:
            on_connect_reply(s, now, code);
            break;
        case OPENNMSMODEM_FMS_RECEIVING:
            ctrl_receiving(s, code);
            break;
        case OPENNMSMODEM_FMS_AWAIT_GO:
            ctrl_await_go(s, code);
            break;
        case OPENNMSMODEM_FMS_SENDING:
            ctrl_sending(s, code);
            break;
        case OPENNMSMODEM_FMS_IDLE_SENT:
            if (code == OPENNMSMODEM_FC_NO_TRAFFIC && fwants_qrt(s)) {
                fqrt(s);
            } else if (code == OPENNMSMODEM_FC_NO_TRAFFIC && opennmsmodem_fm_session_buffered(s) == 0) {
                s->repeats = 0;
                fenter(s, OPENNMSMODEM_FMS_IDLE);
                s->link.idle_timer = now + OPENNMSMODEM_IDLE_POLL;
            } else if (code == OPENNMSMODEM_FC_NO_TRAFFIC) {
                say(s, OPENNMSMODEM_FC_BREAK, OPENNMSMODEM_FMS_AWAIT_GO);
            } else if (code == OPENNMSMODEM_FC_BREAK) {
                fgrant(s);
            } else {
                fresend_last(s);
            }
            break;
        case OPENNMSMODEM_FMS_IDLE:
            if (code == OPENNMSMODEM_FC_IDLE)
                answer_poll(s);
            else if (code == OPENNMSMODEM_FC_BREAK)
                fgrant(s);
            break;
        case OPENNMSMODEM_FMS_FQ_WAIT:
            fresend_last(s);
            break;
        default:
            break;
    }
}

typedef struct {
    bool good;
    opennmsmodem_fm_data p;
    opennmsmodem_bytes data;
} fparsed;

static void step_back(opennmsmodem_fm_session *s, int rec, uint32_t code) {
    s->prev_level = rec;
    s->level = step_down_rec(rec);
    s->two = false;
    fsend_ctrl(s, code);
    fannounce(s);
}

static void fend_turn(opennmsmodem_fm_session *s, int rec, uint8_t offer, bool fq) {
    if (rec == OPENNMSMODEM_FMR_START) {
        int o = OPENNMSMODEM_MIN((int) offer, ftop(s));
        s->offer_rx = o >= 1 && o <= OPENNMSMODEM_FM_DATA_MAX ? o : 0;
    }
    if (fwants_qrt(s)) {
        fqrt(s);
        return;
    }
    uint32_t code = s->cfg.host.chat && opennmsmodem_fm_session_buffered(s) == 0 ? OPENNMSMODEM_FC_IDLE : OPENNMSMODEM_FC_BREAK;
    s->level = rec;
    if (code == OPENNMSMODEM_FC_IDLE)
        s->link.idle_ticks = 0;
    say(s, code, code == OPENNMSMODEM_FC_BREAK ? (fq ? OPENNMSMODEM_FMS_FQ_WAIT : OPENNMSMODEM_FMS_AWAIT_GO) : OPENNMSMODEM_FMS_IDLE_SENT);
}

// Index of the last accepted frame of a receive, -1 when none was accepted.
static int last_ok(const bool *ok, size_t nframes) {
    for (int i = (int) nframes - 1; i >= 0; i--)
        if (ok[i])
            return i;
    return -1;
}

static void receive(opennmsmodem_fm_session *s, const opennmsmodem_fm_data_in *d) {
    int rec = d->record;
    bool vias = s->nvias > 0;
    bool two = d->nframes == 2;
    fparsed p[2];
    memset(p, 0, sizeof p);
    for (size_t i = 0; i < d->nframes; i++) {
        const opennmsmodem_fm_frame_in *f = &d->frames[i];
        if (!f->ok || !opennmsmodem_fm_parse_data(rec, f->bytes, f->n, vias, &p[i].p))
            continue;
        if (!opennmsmodem_link_inflate(&s->link, i == 1, p[i].p.control.compressed, p[i].p.data, p[i].p.n, &p[i].data)) {
            opennmsmodem_vec_free(&p[i].data);
            continue;
        }
        p[i].good = true;
    }
    if (p[0].good && !s->link.has_turn_compressed) {
        s->link.has_turn_compressed = true;
        s->link.turn_compressed = p[0].p.control.compressed;
    }
    bool ok[2] = {p[0].good, d->nframes > 1 && p[1].good};
    s->data_stored = true;
    s->alt = !s->alt;
    s->repeats = 0;
    int lastok = last_ok(ok, d->nframes);
    bool has_held = false;
    double held = 0.0;
    size_t n = (size_t) opennmsmodem_fmbw_num_levels(s->bw);
    for (size_t i = 0; i < d->nframes; i++) {
        if (p[i].good) {
            opennmsmodem_leadin_fm_report(&s->lead, p[i].p.trailer.lead_report);
            double snr = d->frames[i].snr_db + OPENNMSMODEM_FM_SNR_OFFSET_DB;
            held = opennmsmodem_fm_adapt_frame_ok(&s->adapt, snr, opennmsmodem_fm_as_level(rec), n);
            has_held = true;
            count_frame(s, rec);
            if ((int) i == lastok) {
                opennmsmodem_host_event e = opennmsmodem_host_event_make(OPENNMSMODEM_HE_SN);
                e.sn = snr;
                fhost(s, e);
            }
            opennmsmodem_host_event r = opennmsmodem_host_event_make(OPENNMSMODEM_HE_RX_FRAME);
            r.record = rec;
            fhost(s, r);
        } else {
            opennmsmodem_fm_adapt_frame_lost(&s->adapt);
            s->stays = 0;
        }
    }
    size_t skip = opennmsmodem_fm_payload(s->bw, rec, vias);
    for (size_t i = 0; i < d->nframes; i++)
        if (p[i].good) {
            opennmsmodem_blocks out = {0};
            switch (opennmsmodem_link_deliver(&s->link, p[i].data.v, p[i].data.n, i == 1 && !ok[0] ? skip : 0, &out)) {
                case OPENNMSMODEM_DELIVER_REORDER_FULL:
                    fhost(s, opennmsmodem_host_event_log("receive reordering buffer full: frame not acknowledged"));
                    ok[i] = false;
                    break;
                case OPENNMSMODEM_DELIVER_FILE_CORRUPT:
                    fhost(s, opennmsmodem_host_event_log("files transfer cancelled: a chunk could not be decoded"));
                    break;
                default:
                    break;
            }
            for (size_t k = 0; k < out.n; k++) {
                opennmsmodem_host_event e = opennmsmodem_host_event_make(OPENNMSMODEM_HE_DATA);
                e.data = out.v[k];
                fhost(s, e);
            }
            opennmsmodem_vec_free(&out);
        }
    lastok = last_ok(ok, d->nframes);
    if (lastok < 0 || !has_held) {
        step_back(s, rec, OPENNMSMODEM_FC_NACK);
        goto done;
    }
    const fparsed *lastf = &p[lastok];
    if ((two && ok[0] && !ok[1]) || (!two && s->two && ok[0])) {
        if (!two) {
            opennmsmodem_fm_adapt_frame_lost(&s->adapt);
            s->stays = 0;
        }
        step_back(s, rec, OPENNMSMODEM_FC_ACK_FIRST_ONLY);
        goto done;
    }
    bool all = ok[0] && (!two || ok[1]);
    if (lastf->p.control.last && all) {
        bool fq = !two && !lastf->p.control.full && lastf->data.n == 3 && !memcmp(lastf->data.v, "FQ\r", 3);
        fend_turn(s, rec, lastf->p.trailer.level, fq);
        goto done;
    }
    opennmsmodem_fm_decision dec = opennmsmodem_fm_decide(s->bw, &s->adapt, rec, lastf->p.control.hint, ok[0], held, s->registered);
    if (dec.stay_reset)
        s->stays = 0;
    s->prev_level = rec;
    s->level = dec.record;
    update_two(s);
    fsend_ctrl(s, dec.code);
    fannounce(s);
done:
    opennmsmodem_vec_free(&p[0].data);
    opennmsmodem_vec_free(&p[1].data);
}

void opennmsmodem_fm_session_on_data(opennmsmodem_fm_session *s, opennmsmodem_time now, const opennmsmodem_fm_data_in *d) {
    if (s->transmitting || d->nframes == 0 || d->t_end < s->tx_end)
        return;
    if (d->record == OPENNMSMODEM_FMR_CONNECT) {
        for (size_t i = 0; i < d->nframes; i++)
            if (d->frames[i].ok) {
                on_record0(s, now, d->frames[i].bytes, d->frames[i].n, d->frames[i].snr_db);
                break;
            }
        return;
    }
    int recs[8];
    size_t nr = frecords(s, recs);
    bool listed = false;
    for (size_t i = 0; i < nr; i++)
        listed = listed || recs[i] == d->record;
    if (s->state != OPENNMSMODEM_FMS_RECEIVING || !listed)
        return;
    ffeed_watchdog(s, now);
    if (fwants_qrt(s)) {
        fqrt(s);
        return;
    }
    receive(s, d);
}

// Broadcast frames.

static bool address(const char *call, bool last, uint8_t a[7]) {
    size_t bl;
    uint8_t ssid;
    if (!opennmsmodem_call_parse(call, &bl, &ssid) || bl > 6)
        return false;
    memset(a, 0x40, 7);
    for (size_t i = 0; i < bl; i++)
        a[i] = (uint8_t) (call[i] << 1);
    a[6] = (uint8_t) (0x60 | (ssid << 1) | (last ? 1 : 0));
    return true;
}

bool opennmsmodem_fm_cq_ax25(const char *call, const char *word, opennmsmodem_bytes *out) {
    uint8_t a[7], b[7], c[7];
    if (!address(OPENNMSMODEM_FM_CQ_DEST, false, a) || !address(call, word == NULL, b) || (word && !address(word, true, c)))
        return false;
    opennmsmodem_vec_append(out, a, 7);
    opennmsmodem_vec_append(out, b, 7);
    if (word)
        opennmsmodem_vec_append(out, c, 7);
    opennmsmodem_vec_push(out, OPENNMSMODEM_UI_CTRL);
    opennmsmodem_vec_push(out, OPENNMSMODEM_PID_NO_L3);
    return true;
}

bool opennmsmodem_fm_cq_buffer(const char *call, const char *word, opennmsmodem_bytes *out) {
    opennmsmodem_bytes f = {0};
    if (!opennmsmodem_fm_cq_ax25(call, word, &f)) {
        opennmsmodem_vec_free(&f);
        return false;
    }
    opennmsmodem_kiss_buffer kb;
    bool ok = opennmsmodem_kiss_encode(OPENNMSMODEM_KISS_AX25, f.v, f.n, &kb) == OPENNMSMODEM_AX25_OK;
    opennmsmodem_vec_free(&f);
    if (ok)
        *out = kb.bytes;
    else
        opennmsmodem_vec_free(&kb.bytes);
    return ok;
}

static size_t bc_frame_len(opennmsmodem_fmbw bw) {
    return frame_bytes(bw, OPENNMSMODEM_FMR_BROADCAST);
}

static size_t bc_room(opennmsmodem_fmbw bw) {
    size_t r = 0;
    opennmsmodem_fm_payload_len(OPENNMSMODEM_FMR_BROADCAST, bc_frame_len(bw), false, &r);
    return r;
}

bool opennmsmodem_fm_bc_frames(opennmsmodem_fmbw bw, const uint8_t *buffer, size_t n, opennmsmodem_blocks *out) {
    size_t room = bc_room(bw);
    size_t count = opennmsmodem_kiss_count_for_field(n, room);
    if (n == 0 || count > OPENNMSMODEM_KISS_FM_MAX_FRAGMENTS)
        return false;
    opennmsmodem_blocks f = {0};
    opennmsmodem_kiss_split(buffer, n, count, room, OPENNMSMODEM_KISS_FM_CRC_MASK, &f);
    size_t flen = bc_frame_len(bw);
    opennmsmodem_fm_trailer t = {0, 0, false, 0};
    for (size_t i = 0; i < f.n; i++) {
        if (f.v[i].n > room) {
            opennmsmodem_blocks_free(&f);
            return false;
        }
    }
    for (size_t i = 0; i < f.n; i++) {
        opennmsmodem_bytes fr = {0};
        opennmsmodem_vec_resize(&fr, flen);
        opennmsmodem_fm_build_data(OPENNMSMODEM_FMR_BROADCAST, flen, f.v[i].v, f.v[i].n, false, 1, true, t, fr.v);
        opennmsmodem_vec_push(out, fr);
    }
    opennmsmodem_blocks_free(&f);
    return true;
}

static bool interpret(const uint8_t *buf, size_t n, opennmsmodem_fm_received *out) {
    memset(out, 0, sizeof *out);
    opennmsmodem_kiss_cmd cmd;
    opennmsmodem_bytes f = {0};
    if (!opennmsmodem_kiss_decode(buf, n, &cmd, &f)) {
        opennmsmodem_vec_free(&f);
        return false;
    }
    if (cmd == OPENNMSMODEM_KISS_AX25) {
        opennmsmodem_ax25_rec r;
        if (opennmsmodem_ax25_parse(f.v, f.n, cmd, &r) != OPENNMSMODEM_AX25_OK) {
            opennmsmodem_vec_free(&f);
            return false;
        }
        if (!strcmp(r.dest, OPENNMSMODEM_FM_CQ_DEST) && r.ctrl == OPENNMSMODEM_UI_CTRL && r.pid == OPENNMSMODEM_PID_NO_L3) {
            out->cq = true;
            snprintf(out->c.call, sizeof out->c.call, "%s", r.src);
            out->c.has_bw = false;
            opennmsmodem_vec_free(&f);
            return true;
        }
    }
    out->cmd = cmd;
    out->data = f;
    return true;
}

void opennmsmodem_fm_bc_reasm_init(opennmsmodem_fm_bc_reasm *r) {
    opennmsmodem_reassembler_init(&r->r, OPENNMSMODEM_KISS_FM_CRC_MASK);
}

void opennmsmodem_fm_bc_reasm_free(opennmsmodem_fm_bc_reasm *r) {
    opennmsmodem_reassembler_free(&r->r);
}

void opennmsmodem_fm_bc_reasm_reset(opennmsmodem_fm_bc_reasm *r) {
    opennmsmodem_reassembler_reset(&r->r);
}

bool opennmsmodem_fm_bc_reasm_push(opennmsmodem_fm_bc_reasm *r, const uint8_t *frame, size_t n, opennmsmodem_fm_received *out) {
    opennmsmodem_fm_data d;
    if (!opennmsmodem_fm_parse_data(OPENNMSMODEM_FMR_BROADCAST, frame, n, false, &d))
        return false;
    if (r->r.buf.n > 0 && d.n > 0 && ((r->r.buf.v[0] ^ d.data[0]) & 0x7F) != 0)
        opennmsmodem_reassembler_reset(&r->r);
    opennmsmodem_bytes buf = {0};
    bool got = false;
    if (opennmsmodem_reassembler_join(&r->r, d.data, d.n, d.n, &buf) == OPENNMSMODEM_PUSH_DONE)
        got = interpret(buf.v, buf.n, out);
    opennmsmodem_vec_free(&buf);
    return got;
}

// Digipeater.

#define POLL_CAP 99

struct opennmsmodem_digi {
    char call[OPENNMSMODEM_CALL_MAX];
    opennmsmodem_fmbw own_bw;
    bool active;
    char path[128];
    uint32_t keys[2][2];
    opennmsmodem_leadin_fm lead[2];
    uint8_t heard[2];
    opennmsmodem_side data_side;
    bool link_up, linked;
    opennmsmodem_fmbw bw;
    int mask[16];
    size_t nmask;
    int last_level, expected;
    size_t nack_run;
    int offer;
    uint32_t polls;
    opennmsmodem_time interval;
    opennmsmodem_time deadline;
    bool quitting;
    OPENNMSMODEM_VEC(opennmsmodem_digi_output) out;
    size_t head;
};

void opennmsmodem_digi_output_free(opennmsmodem_digi_output *o) {
    if (o->kind == OPENNMSMODEM_DIGI_TX_DATA)
        opennmsmodem_vec_free(&o->frame);
    else if (o->kind == OPENNMSMODEM_DIGI_HOST)
        opennmsmodem_host_event_free(&o->host);
}

static void upper_copy(char *dst, const char *src) {
    size_t i = 0;
    for (; src[i] && i + 1 < OPENNMSMODEM_CALL_MAX; i++)
        dst[i] = (char) (src[i] >= 'a' && src[i] <= 'z' ? src[i] - 32 : src[i]);
    dst[i] = 0;
}

static void dpush(opennmsmodem_digi *d, opennmsmodem_digi_output o) {
    opennmsmodem_vec_push(&d->out, o);
}

static void dhost(opennmsmodem_digi *d, opennmsmodem_host_event e) {
    opennmsmodem_digi_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_DIGI_HOST;
    o.host = e;
    dpush(d, o);
}

opennmsmodem_digi *opennmsmodem_digi_new(const char *call, opennmsmodem_fmbw bw) {
    opennmsmodem_digi *d = opennmsmodem_calloc(1, sizeof *d);
    upper_copy(d->call, call);
    d->own_bw = d->bw = bw;
    d->heard[0] = d->heard[1] = OPENNMSMODEM_FM_NO_LEAD_HEARD;
    opennmsmodem_leadin_fm_init(&d->lead[0]);
    opennmsmodem_leadin_fm_init(&d->lead[1]);
    d->data_side = OPENNMSMODEM_SIDE_TARGET;
    d->last_level = d->expected = 1;
    d->interval = opennmsmodem_fm_watchdog(1);
    d->deadline = OPENNMSMODEM_NO_TIME;
    return d;
}

void opennmsmodem_digi_free(opennmsmodem_digi *d) {
    if (!d)
        return;
    for (size_t i = d->head; i < d->out.n; i++)
        opennmsmodem_digi_output_free(&d->out.v[i]);
    opennmsmodem_vec_free(&d->out);
    opennmsmodem_free(d);
}

const char *opennmsmodem_digi_call(const opennmsmodem_digi *d) {
    return d->call;
}

void opennmsmodem_digi_set_call(opennmsmodem_digi *d, const char *call) {
    upper_copy(d->call, call);
}

void opennmsmodem_digi_set_bandwidth(opennmsmodem_digi *d, opennmsmodem_fmbw bw) {
    d->own_bw = bw;
    if (!d->active)
        d->bw = bw;
}

bool opennmsmodem_digi_active(const opennmsmodem_digi *d) {
    return d->active;
}

opennmsmodem_fmbw opennmsmodem_digi_bandwidth(const opennmsmodem_digi *d) {
    return d->bw;
}

uint32_t opennmsmodem_digi_key(const opennmsmodem_digi *d, opennmsmodem_side side) {
    return d->keys[side][0];
}

uint32_t opennmsmodem_digi_data_key(const opennmsmodem_digi *d) {
    return opennmsmodem_digi_key(d, d->data_side);
}

opennmsmodem_time opennmsmodem_digi_next_deadline(const opennmsmodem_digi *d) {
    return d->deadline;
}

bool opennmsmodem_digi_pop(opennmsmodem_digi *d, opennmsmodem_digi_output *out) {
    if (d->head >= d->out.n) {
        d->out.n = d->head = 0;
        return false;
    }
    *out = d->out.v[d->head++];
    if (d->head == d->out.n)
        d->out.n = d->head = 0;
    return true;
}

static void restart(opennmsmodem_digi *d, opennmsmodem_time now) {
    d->deadline = now + d->interval;
}

static uint8_t snr_in(double snr_db, uint8_t chain) {
    double s = snr_db + OPENNMSMODEM_FM_SNR_OFFSET_DB;
    return opennmsmodem_snr_byte(chain != 0 ? fmin(s, (double) chain / 7.0) : s);
}

static size_t dcodes(const opennmsmodem_digi *d, opennmsmodem_side side, uint32_t *out) {
    static const uint32_t DATA[9] = {OPENNMSMODEM_FC_QRT,
                                     OPENNMSMODEM_FC_BREAK,
                                     OPENNMSMODEM_FC_ACK_REQ_0,
                                     OPENNMSMODEM_FC_ACK_REQ_1,
                                     OPENNMSMODEM_FC_IDLE,
                                     OPENNMSMODEM_FC_NO_TRAFFIC,
                                     OPENNMSMODEM_FC_RELAY_FAILED,
                                     OPENNMSMODEM_FC_CONNECT_REPLY_NARROW,
                                     OPENNMSMODEM_FC_CONNECT_REPLY_WIDE};
    static const uint32_t ACKS[17] = {
        OPENNMSMODEM_FC_ACK_STAY,       OPENNMSMODEM_FC_NACK,        OPENNMSMODEM_FC_QRT,       OPENNMSMODEM_FC_BREAK,    OPENNMSMODEM_FC_ACK_UP2,
        OPENNMSMODEM_FC_ACK_DOWN,       OPENNMSMODEM_FC_ACK_UP1,     OPENNMSMODEM_FC_ACK_UP3,   OPENNMSMODEM_FC_ACK_UP6,  OPENNMSMODEM_FC_ACK_SECOND_ONLY,
        OPENNMSMODEM_FC_ACK_FIRST_ONLY, OPENNMSMODEM_FC_ACK_REQ_0,   OPENNMSMODEM_FC_ACK_REQ_1, OPENNMSMODEM_FC_GO_AHEAD, OPENNMSMODEM_FC_IDLE,
        OPENNMSMODEM_FC_NO_TRAFFIC,     OPENNMSMODEM_FC_RELAY_FAILED};
    const uint32_t *c;
    size_t n;
    if (side != d->data_side) {
        c = ACKS;
        n = 17;
    } else if (d->data_side == OPENNMSMODEM_SIDE_TARGET) {
        c = DATA;
        n = 9;
    } else {
        c = DATA;
        n = 7;
    }
    memcpy(out, c, n * sizeof *c);
    return n;
}

static int dtop(const opennmsmodem_digi *d) {
    return opennmsmodem_fmbw_num_levels(d->bw);
}

static size_t at_level(const opennmsmodem_digi *d, size_t l, int *out) {
    int v = (int) l < 1 ? 1 : (int) l > dtop(d) ? dtop(d) : (int) l;
    out[0] = v;
    if (v == 1) {
        out[1] = OPENNMSMODEM_FMR_SHORT;
        return 2;
    }
    return 1;
}

static void set_mask(opennmsmodem_digi *d, const int *m, size_t n) {
    int v[24];
    size_t k = 0;
    for (size_t i = 0; i < n && k < 23; i++)
        v[k++] = m[i];
    if (!d->link_up)
        v[k++] = OPENNMSMODEM_FMR_CONNECT;
    qsort(v, k, sizeof *v, cmp_i);
    d->nmask = 0;
    for (size_t i = 0; i < k && d->nmask < 16; i++)
        if (d->nmask == 0 || d->mask[d->nmask - 1] != v[i])
            d->mask[d->nmask++] = v[i];
}

static void dannounce(opennmsmodem_digi *d) {
    opennmsmodem_digi_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_DIGI_LISTEN;
    o.listen.bw = d->bw;
    o.listen.data_key = opennmsmodem_digi_data_key(d);
    memcpy(o.listen.records, d->mask, d->nmask * sizeof *d->mask);
    o.listen.nrecords = d->nmask;
    for (int s = 0; s < 2; s++) {
        o.listen.ctrl[s].key_d = d->keys[s][0];
        o.listen.ctrl[s].key_u = d->keys[s][1];
        o.listen.ctrl[s].ncodes = dcodes(d, (opennmsmodem_side) s, o.listen.ctrl[s].codes);
    }
    dpush(d, o);
}

static void dend(opennmsmodem_digi *d, bool timeout) {
    if (d->linked)
        dhost(d, opennmsmodem_host_event_log("Digipeater is disconnected%s", timeout ? " (Timeout)" : ""));
    d->active = false;
    d->deadline = OPENNMSMODEM_NO_TIME;
    d->quitting = false;
    d->bw = d->own_bw;
    memset(d->keys, 0, sizeof d->keys);
    dhost(d, opennmsmodem_host_event_make(OPENNMSMODEM_HE_CANCEL_PENDING));
    opennmsmodem_digi_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_DIGI_DONE;
    dpush(d, o);
}

static void dsend_ctrl(opennmsmodem_digi *d, uint32_t code, opennmsmodem_side side) {
    opennmsmodem_digi_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_DIGI_TX_CTRL;
    o.code = code;
    o.lead = d->lead[side].len;
    o.side = side;
    dpush(d, o);
}

static bool ceq(const char *a, const char *b) {
    return a[0] && !strcasecmp(a, b);
}

bool opennmsmodem_digi_on_record0(opennmsmodem_digi *d, opennmsmodem_time now, const uint8_t *bytes, size_t n, double snr_db) {
    if (!d->call[0] || n != OPENNMSMODEM_RECORD0_LEN)
        return false;
    opennmsmodem_record0 r;
    if (!opennmsmodem_record0_parse(bytes, n, &r) || r.kind != OPENNMSMODEM_R0_CONNECT)
        return false;
    // A digipeated link needs a registered caller, the same rule the destination applies to any link through a digipeater.
    if (!r.registered)
        return false;
    if (ceq(r.via1, r.source) || ceq(r.via2, r.source) || ceq(r.via1, r.target) || ceq(r.via2, r.target) || ceq(r.via1, r.via2))
        return false;
    uint8_t hop;
    if (ceq(r.via1, d->call) && r.hop == 0)
        hop = 1;
    else if (ceq(r.via2, d->call) && r.hop == 1)
        hop = 2;
    else
        return false;
    if (hop == 1) {
        const char *next = r.via2[0] ? r.via2 : r.target;
        d->keys[0][0] = opennmsmodem_call_hash_str(d->call);
        d->keys[0][1] = opennmsmodem_call_hash_str(r.source);
        d->keys[1][0] = opennmsmodem_call_hash_str(next);
        d->keys[1][1] = opennmsmodem_call_hash_str(r.via1);
    } else {
        d->keys[0][0] = opennmsmodem_call_hash_str(d->call);
        d->keys[0][1] = opennmsmodem_call_hash_str(r.via1);
        d->keys[1][0] = opennmsmodem_call_hash_str(r.target);
        d->keys[1][1] = opennmsmodem_call_hash_str(r.via2);
    }
    d->interval = opennmsmodem_fm_watchdog(hop == 1 && !r.via2[0] ? 1 : 2);
    bool fresh = !d->active;
    d->active = true;
    restart(d, now);
    if (fresh) {
        opennmsmodem_leadin_fm_init(&d->lead[0]);
        opennmsmodem_leadin_fm_init(&d->lead[1]);
        d->heard[0] = d->heard[1] = OPENNMSMODEM_FM_NO_LEAD_HEARD;
        d->link_up = d->linked = d->quitting = false;
        d->polls = 0;
        d->last_level = d->expected = 1;
        d->nack_run = 0;
        d->offer = 0;
        d->bw = d->own_bw;
        char vias[64] = "";
        if (r.via1[0])
            snprintf(vias, sizeof vias, "%s", r.via1);
        if (r.via2[0]) {
            size_t k = strlen(vias);
            snprintf(vias + k, sizeof vias - k, "%s%s", k ? " <-> " : "", r.via2);
        }
        snprintf(d->path, sizeof d->path, "%s <-> %s <-> %s", r.source, vias, r.target);
        dhost(d, opennmsmodem_host_event_make(OPENNMSMODEM_HE_PENDING));
        dhost(d, opennmsmodem_host_event_log("Starting Digipeater: %s", d->path));
    }
    opennmsmodem_record0 fwd = r;
    fwd.hop = hop;
    fwd.wide = d->own_bw == OPENNMSMODEM_FM_WIDE && r.wide;
    fwd.chain_snr = snr_in(snr_db, r.chain_snr);
    opennmsmodem_digi_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_DIGI_TX_DATA;
    o.record = OPENNMSMODEM_FMR_CONNECT;
    opennmsmodem_vec_resize(&o.frame, OPENNMSMODEM_RECORD0_LEN);
    opennmsmodem_record0_restamp(&fwd, bytes, o.frame.v);
    o.lead = OPENNMSMODEM_FM_CONNECT_LEAD_IN;
    o.side = OPENNMSMODEM_SIDE_TARGET;
    d->data_side = OPENNMSMODEM_SIDE_TARGET;
    set_mask(d, NULL, 0);
    dpush(d, o);
    dannounce(d);
    return true;
}

void opennmsmodem_digi_on_sync(opennmsmodem_digi *d, opennmsmodem_time now) {
    if (d->active)
        restart(d, now);
}

static void mask_after_frame(opennmsmodem_digi *d, int record) {
    int l = opennmsmodem_fmr_data_level(record);
    if (l == 0 || l > dtop(d))
        l = 1;
    d->last_level = l;
    d->nack_run = 0;
    if (record != OPENNMSMODEM_FMR_START)
        d->offer = 0;
    int m[2];
    size_t n = at_level(d, (size_t) l, m);
    set_mask(d, m, n);
}

void opennmsmodem_digi_on_data(opennmsmodem_digi *d, opennmsmodem_time now, int record, bool ok, const uint8_t *bytes, size_t n, double snr_db) {
    if (!d->active || d->quitting || record == OPENNMSMODEM_FMR_CONNECT)
        return;
    restart(d, now);
    opennmsmodem_side from = d->data_side, to = from == OPENNMSMODEM_SIDE_SOURCE ? OPENNMSMODEM_SIDE_TARGET : OPENNMSMODEM_SIDE_SOURCE;
    if (!ok) {
        dhost(d, opennmsmodem_host_event_log("rec%d from side %d failed: relay failed", record, (int) from));
        dsend_ctrl(d, OPENNMSMODEM_FC_RELAY_FAILED, to);
        return;
    }
    opennmsmodem_fm_trailer t;
    if (!opennmsmodem_fm_trailer_read(record, bytes, n, true, &t) || !t.has_chain_snr)
        return;
    uint8_t chain = t.chain_snr;
    opennmsmodem_leadin_fm_report(&d->lead[from], t.lead_report);
    t.lead_report = d->heard[to];
    if (record == OPENNMSMODEM_FMR_START)
        d->offer = t.level;
    t.chain_snr = snr_in(snr_db, chain);
    opennmsmodem_digi_output o;
    memset(&o, 0, sizeof o);
    if (!opennmsmodem_fm_trailer_restamp(t, record, bytes, n, &o.frame)) {
        opennmsmodem_vec_free(&o.frame);
        return;
    }
    mask_after_frame(d, record);
    o.kind = OPENNMSMODEM_DIGI_TX_DATA;
    o.record = record;
    o.lead = opennmsmodem_leadin_fm_data_symbols(&d->lead[to]);
    o.side = to;
    dpush(d, o);
    dannounce(d);
}

static void mask_after_code(opennmsmodem_digi *d, uint32_t code) {
    size_t l = (size_t) d->last_level;
    int m[32] = {0};
    size_t n = 0;
    switch (code) {
        case OPENNMSMODEM_FC_ACK_STAY:
            d->expected = d->last_level;
            n = at_level(d, l, m);
            break;
        case OPENNMSMODEM_FC_ACK_UP1:
            n = at_level(d, l + 1, m);
            break;
        case OPENNMSMODEM_FC_ACK_UP2:
            n = at_level(d, l + 2, m);
            break;
        case OPENNMSMODEM_FC_ACK_UP3:
            n = at_level(d, l + 3, m);
            break;
        case OPENNMSMODEM_FC_ACK_UP6:
            n = at_level(d, l + 6, m);
            break;
        case OPENNMSMODEM_FC_ACK_DOWN:
            n = at_level(d, l > 1 ? l - 1 : l, m);
            break;
        case OPENNMSMODEM_FC_GO_AHEAD:
            d->expected = 1;
            if (d->offer) {
                n = at_level(d, (size_t) d->offer, m);
            } else {
                m[0] = OPENNMSMODEM_FMR_START;
                n = 1;
            }
            break;
        case OPENNMSMODEM_FC_NACK: {
            size_t e = (size_t) d->expected;
            if (e >= 2) {
                size_t lo = e > 2 + d->nack_run ? e - 2 - d->nack_run : 0;
                if (lo < 1)
                    lo = 1;
                for (size_t k = lo; k < e && n < 28; k++)
                    n += at_level(d, k, m + n);
            } else {
                n = at_level(d, 1, m);
            }
            d->nack_run++;
            break;
        }
        default:
            break;
    }
    set_mask(d, m, n);
}

void opennmsmodem_digi_on_ctrl(opennmsmodem_digi *d, opennmsmodem_time now, uint32_t code, uint8_t lead_row, opennmsmodem_side side) {
    if (!d->active || d->quitting)
        return;
    uint32_t c[17];
    size_t nc = dcodes(d, side, c);
    bool ok = false;
    for (size_t i = 0; i < nc; i++)
        ok = ok || c[i] == code;
    if (!ok)
        return;
    restart(d, now);
    d->heard[side] = lead_row;
    opennmsmodem_side to = side == OPENNMSMODEM_SIDE_SOURCE ? OPENNMSMODEM_SIDE_TARGET : OPENNMSMODEM_SIDE_SOURCE;
    if (code == OPENNMSMODEM_FC_QRT)
        dhost(d, opennmsmodem_host_event_bytes(OPENNMSMODEM_HE_LOG, (const uint8_t *) OPENNMSMODEM_QRT_RECEIVED, strlen(OPENNMSMODEM_QRT_RECEIVED)));
    if (code == OPENNMSMODEM_FC_ACK_REQ_0 || code == OPENNMSMODEM_FC_ACK_REQ_1) {
        d->polls++;
        if (d->polls > POLL_CAP) {
            dend(d, true);
            return;
        }
    } else {
        d->polls = 0;
    }
    if (side == OPENNMSMODEM_SIDE_SOURCE && code == OPENNMSMODEM_FC_GO_AHEAD)
        d->link_up = true;
    mask_after_code(d, code);
    if (side == OPENNMSMODEM_SIDE_TARGET && (code == OPENNMSMODEM_FC_CONNECT_REPLY_NARROW || code == OPENNMSMODEM_FC_CONNECT_REPLY_WIDE)) {
        if (!d->linked)
            dhost(d, opennmsmodem_host_event_log("Digipeating: %s", d->path));
        d->linked = true;
        d->bw = code == OPENNMSMODEM_FC_CONNECT_REPLY_WIDE ? OPENNMSMODEM_FM_WIDE : OPENNMSMODEM_FM_NARROW;
    }
    dsend_ctrl(d, code, to);
    if (code == OPENNMSMODEM_FC_BREAK)
        d->data_side = side;
    if (code == OPENNMSMODEM_FC_QRT)
        d->quitting = true;
    dannounce(d);
}

void opennmsmodem_digi_on_tx_done(opennmsmodem_digi *d) {
    if (d->quitting)
        dend(d, false);
}

void opennmsmodem_digi_poll(opennmsmodem_digi *d, opennmsmodem_time now) {
    if (d->deadline != OPENNMSMODEM_NO_TIME && d->deadline <= now) {
        if (d->link_up)
            dhost(d, opennmsmodem_host_event_log("Connection timed out"));
        dend(d, true);
    }
}
