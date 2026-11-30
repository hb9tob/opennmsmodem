/// @file hf_arq.c
/// @brief VARA HF ARQ: frames, adaptation, timing, turn control, session and unproto broadcast.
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

#include "hf_arq.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Frames.

double opennmsmodem_hf_ctrl_thr(opennmsmodem_fmt f) {
    const opennmsmodem_format *p = opennmsmodem_fmt_params(f);
    return (double) p->snr_db - (OPENNMSMODEM_SN_NORM_DB - (double) p->k_db);
}

opennmsmodem_fmt opennmsmodem_hf_format_for_level(opennmsmodem_bw bw, int level) {
    double thr = opennmsmodem_hf_step_thr(opennmsmodem_hf_level_get(bw, level));
    opennmsmodem_fmt out = OPENNMSMODEM_FMT0;
    for (int f = 0; f < 3; f++)
        if (opennmsmodem_hf_ctrl_thr((opennmsmodem_fmt) f) <= thr)
            out = (opennmsmodem_fmt) f;
    return out;
}

void opennmsmodem_reply_format_init(opennmsmodem_reply_format *r) {
    r->prev_snr = OPENNMSMODEM_NO_SNR;
    r->prev_missed = 0;
}

static opennmsmodem_fmt choose_reply_format(float snr, size_t missed, opennmsmodem_fmt rx) {
    static const double MAX_MISSED[3] = {31.0, 1.0, 0.0};
    double trx = (double) opennmsmodem_fmt_params(rx)->ntones;
    opennmsmodem_fmt out = OPENNMSMODEM_FMT0;
    for (int f = 0; f < 3; f++) {
        double tf = (double) opennmsmodem_fmt_params((opennmsmodem_fmt) f)->ntones;
        if (MAX_MISSED[f] < tf / trx * (double) missed || snr <= (float) opennmsmodem_hf_ctrl_thr((opennmsmodem_fmt) f))
            break;
        out = (opennmsmodem_fmt) f;
    }
    return out;
}

opennmsmodem_fmt opennmsmodem_reply_format_update(opennmsmodem_reply_format *r, double snr_norm, size_t hits, opennmsmodem_fmt rx, float *snr_out) {
    float norm = (float) snr_norm;
    float snr = fminf(norm, r->prev_snr);
    r->prev_snr = norm;
    const opennmsmodem_format *p = opennmsmodem_fmt_params(rx);
    size_t tot = ((size_t) p->nsym - 1) * p->ntones;
    size_t m = tot > hits ? tot - hits : 0;
    size_t missed = OPENNMSMODEM_MAX(m, r->prev_missed);
    r->prev_missed = m;
    *snr_out = snr;
    return choose_reply_format(snr, missed, rx);
}

size_t opennmsmodem_hf_payload_len(opennmsmodem_bw bw, int level) {
    return opennmsmodem_hfl_payload(opennmsmodem_hf_level_get(bw, level));
}

typedef struct {
    opennmsmodem_bw bw;
    int top;
    size_t queued;
    const uint8_t *q;
    size_t n;
    size_t state;
} hint_ctx;

static bool fits_raw(void *p, size_t l, size_t k) {
    hint_ctx *c = p;
    if (l < 1 || l > OPENNMSMODEM_HF_RECORDS || (int) l > c->top)
        return false;
    return c->queued < k * opennmsmodem_hf_payload_len(c->bw, (int) l);
}

static bool fits_text(void *p, size_t l, size_t k) {
    hint_ctx *c = p;
    if (l < 1 || l > OPENNMSMODEM_HF_RECORDS || (int) l > c->top)
        return false;
    size_t pl = opennmsmodem_hf_payload_len(c->bw, (int) l);
    return opennmsmodem_tc_fits_frames(c->q, c->n, k, pl, pl - 1, c->state);
}

static uint8_t hint_by(opennmsmodem_bw bw, int level, opennmsmodem_fits_fn fits, hint_ctx *c) {
    static const size_t UD[4] = {1, 2, 3, 4};
    static const uint8_t UH[4] = {3, 4, 5, 6};
    opennmsmodem_hint_row rows[2] = {{0, 2, UD, UH, 4}, {0, 1, UD, UH, 4}};
    int top = opennmsmodem_bw_num_levels(bw);
    c->top = top;
    return opennmsmodem_queue_hint_by((size_t) level, (size_t) top, rows, OPENNMSMODEM_HF_HINT_MAX, fits, c);
}

uint8_t opennmsmodem_hf_queue_hint(opennmsmodem_bw bw, int level, size_t queued) {
    hint_ctx c = {bw, 0, queued, NULL, 0, 0};
    return hint_by(bw, level, fits_raw, &c);
}

uint8_t opennmsmodem_hf_queue_hint_text(opennmsmodem_bw bw, int level, const uint8_t *q, size_t n, size_t state) {
    hint_ctx c = {bw, 0, 0, q, n, state};
    return hint_by(bw, level, fits_text, &c);
}

bool opennmsmodem_hf_parse(const uint8_t *frame, size_t n, uint8_t marker, opennmsmodem_hf_parsed *out) {
    if (n < 3)
        return false;
    size_t at = n - 3;
    memset(out, 0, sizeof *out);
    out->ctrl = opennmsmodem_hf_control_from(frame[at], &out->last, &out->full);
    if (out->last && at == 0)
        return true;
    size_t end = at - (out->last ? 1 : 0);
    if (out->last) {
        out->has_next_level = true;
        out->next_level = frame[end];
    }
    if (out->full) {
        out->has_data = true;
        out->data = frame;
        out->ndata = end;
        return true;
    }
    for (size_t i = end; i-- > 0;)
        if (frame[i] == OPENNMSMODEM_TERMINATOR) {
            bool none = i + 1 >= end;
            uint8_t after = none ? 0 : frame[i + 1];
            if (none || after == marker || after == 0) {
                out->has_data = true;
                out->data = frame;
                out->ndata = i;
            }
            break;
        }
    return true;
}

static int text_cap(int max, bool text) {
    return text && max > 1 ? max - 1 : max;
}

int opennmsmodem_hf_start_level_cap(opennmsmodem_bw bw, bool registered, bool fs, bool text, bool header_sent) {
    if (!registered)
        return OPENNMSMODEM_HF_UNREGISTERED_MAX_LEVEL;
    if (fs && !header_sent)
        return opennmsmodem_hf_qam_limit(bw);
    return text_cap(opennmsmodem_hf_start_level_max(bw), text);
}

uint8_t opennmsmodem_hf_hint_table_minimum(opennmsmodem_bw bw, int level, bool text) {
    static const uint8_t a[5] = {6, 6, 6, 5, 3}, b[4] = {6, 6, 5, 3}, c[4] = {6, 6, 4, 2}, d[3] = {6, 5, 3};
    const uint8_t *t;
    size_t n;
    if (bw == OPENNMSMODEM_BW500 && !text) {
        t = a;
        n = 5;
    } else if (bw == OPENNMSMODEM_BW500) {
        t = b;
        n = 4;
    } else if (!text) {
        t = c;
        n = 4;
    } else {
        t = d;
        n = 3;
    }
    size_t i = (size_t) level - 1;
    return i < n ? t[i] : 0;
}

// Adaptation.

double opennmsmodem_hf_step_thr(const opennmsmodem_hf_level *l) {
    return opennmsmodem_dec1(l->snr_thr_db) - (OPENNMSMODEM_SN_NORM_DB - opennmsmodem_dec1(l->papr_db));
}

static int rec_down(int l) {
    return l > 1 ? l - 1 : l;
}

static int skip_down(opennmsmodem_bw bw, int lv) {
    return lv > 1 && opennmsmodem_hf_level_get(bw, lv)->skip_on_step_down ? rec_down(lv) : lv;
}

int opennmsmodem_hf_step_down(opennmsmodem_bw bw, int level) {
    return skip_down(bw, rec_down(level));
}

static void trend_init(opennmsmodem_snr_trend *t) {
    t->prev = (double) OPENNMSMODEM_NO_SNR;
}

static double trend_push(opennmsmodem_snr_trend *t, double snr) {
    double out = snr > t->prev ? 0.5 * (t->prev + snr) : snr;
    t->prev = snr;
    return out;
}

static void adapt_reset(opennmsmodem_adapt *a) {
    a->margin = 2.0;
    a->margin_decay = 0.5 / 15.0;
    a->margin_prev = 0.0;
    a->ok_run = 1;
    a->qam = OPENNMSMODEM_QAM_NONE;
    a->last = 1;
    a->failed_climbs = 0;
    a->last_good = 1;
}

void opennmsmodem_adapt_init(opennmsmodem_adapt *a, opennmsmodem_bw bw) {
    memset(a, 0, sizeof *a);
    a->bw = bw;
    adapt_reset(a);
}

void opennmsmodem_adapt_frame_ok(opennmsmodem_adapt *a, int level) {
    a->ok_run++;
    if (opennmsmodem_hfl_is_qam(opennmsmodem_hf_level_get(a->bw, level)))
        a->qam = OPENNMSMODEM_QAM_RECEIVED;
    a->margin = fmax(a->margin - a->margin_decay, 1.5);
    a->last_good = level;
    if (a->last < level)
        a->failed_climbs = 0;
    a->last = level;
}

void opennmsmodem_adapt_frame_lost(opennmsmodem_adapt *a, int level) {
    if (a->last_good <= level && level > 1 && a->ok_run > 0) {
        if (a->qam == OPENNMSMODEM_QAM_NONE && opennmsmodem_hfl_is_qam(opennmsmodem_hf_level_get(a->bw, level)))
            a->qam = OPENNMSMODEM_QAM_LOST_FIRST;
        a->margin_prev = a->margin;
        a->margin += 1.0;
        if (a->last < level)
            a->margin += 4.0 * (double) a->failed_climbs;
        if (a->ok_run < 15)
            a->margin += 3.0 * (double) (15 - a->ok_run) / 15.0;
        a->margin_decay = (a->margin - a->margin_prev) / 15.0;
    }
    a->ok_run = 0;
    if (a->last < level)
        a->failed_climbs++;
    a->last = level;
}

void opennmsmodem_adapt_margins(const opennmsmodem_adapt *a, double snr_db, int level, opennmsmodem_margins out) {
    int top = opennmsmodem_bw_num_levels(a->bw);
    int lim = opennmsmodem_hf_qam_limit(a->bw);
    for (int d = 0; d < 5; d++) {
        int l = level + d;
        bool ok = l <= OPENNMSMODEM_HF_RECORDS &&
                  !(l > top || (d >= 2 && (a->failed_climbs != 0 || l > lim)) || (d == 1 && l > lim && a->qam == OPENNMSMODEM_QAM_LOST_FIRST));
        out[d] = ok ? snr_db - opennmsmodem_hf_step_thr(opennmsmodem_hf_level_get(a->bw, l)) - a->margin - (double) (d > 1 ? d - 1 : 0)
                    : OPENNMSMODEM_ADAPT_DISABLED;
    }
}

static int climb(opennmsmodem_adapt *a, double snr_db, int hi, double margin, bool offer) {
    double m = fmax(a->margin, margin);
    a->margin = fmax(a->margin, 2.0);
    int out = 1;
    for (int l = 2; l <= hi; l++) {
        double extra = 0.0;
        if (offer) {
            int good = a->last_good;
            int e = l - good - 1;
            extra = (double) (e < 0 ? 0 : e > 3 ? 3 : e);
        }
        if (snr_db - opennmsmodem_hf_step_thr(opennmsmodem_hf_level_get(a->bw, l)) <= m + extra)
            break;
        out = l;
    }
    return out;
}

int opennmsmodem_adapt_level_from_snr(opennmsmodem_adapt *a, double snr_db, int hi, double margin) {
    return climb(a, snr_db, hi, margin, false);
}

int opennmsmodem_adapt_offer_level(opennmsmodem_adapt *a, double snr_db, int hi) {
    return climb(a, snr_db, hi, 3.0, true);
}

opennmsmodem_decision opennmsmodem_ack_decision(opennmsmodem_bw bw, int level, const opennmsmodem_margins m, uint8_t hint, bool complete, int max) {
    static const struct {
        int s;
        uint32_t code;
        uint8_t need;
    } ups[4] = {{4, OPENNMSMODEM_HC_ACK_UP4, 6}, {3, OPENNMSMODEM_HC_ACK_UP3, 5}, {2, OPENNMSMODEM_HC_ACK_UP2, 4}, {1, OPENNMSMODEM_HC_ACK_UP1, 3}};
    opennmsmodem_decision d = {0, level, false};
    for (int i = 0; i < 4; i++) {
        int up = level + ups[i].s;
        if (up <= OPENNMSMODEM_HF_RECORDS && complete && up <= max && m[ups[i].s] > 0.0 && hint >= ups[i].need) {
            d.code = ups[i].code;
            d.level = up;
            return d;
        }
    }
    if (!complete) {
        d.code = OPENNMSMODEM_HC_ACK_SECOND_ONLY;
        d.level = opennmsmodem_hf_step_down(bw, level);
        return d;
    }
    if (level > 1 && (m[0] < 0.0 || hint == 0)) {
        d.code = OPENNMSMODEM_HC_ACK_DOWN;
        d.level = rec_down(level);
        return d;
    }
    d.code = OPENNMSMODEM_HC_ACK_STAY;
    d.stay_reset = hint == 2;
    return d;
}

static bool step_of(uint32_t code, int64_t *d) {
    switch (code) {
        case OPENNMSMODEM_HC_ACK_STAY:
            *d = 0;
            return true;
        case OPENNMSMODEM_HC_ACK_UP1:
            *d = 1;
            return true;
        case OPENNMSMODEM_HC_ACK_UP2:
            *d = 2;
            return true;
        case OPENNMSMODEM_HC_ACK_UP3:
            *d = 3;
            return true;
        case OPENNMSMODEM_HC_ACK_UP4:
            *d = 4;
            return true;
        case OPENNMSMODEM_HC_ACK_DOWN:
            *d = -1;
            return true;
        default:
            return false;
    }
}

static size_t step_count(uint32_t code, size_t upsteps, int level) {
    if (upsteps >= 6)
        return 3;
    if (upsteps == 4 || upsteps == 5)
        return 2;
    if (code == OPENNMSMODEM_HC_NACK_MISSED && level > 1)
        return 2;
    return 1;
}

static int clamped(int64_t n, int top) {
    return (int) (n < 1 ? 1 : n > top ? top : n);
}

static int step_down_n(opennmsmodem_bw bw, int level, size_t n) {
    return skip_down(bw, n <= (size_t) level ? clamped((int64_t) level - (int64_t) n, level) : level);
}

// Timing.

#define TICKS_PER_SEC ((double) (OPENNMSMODEM_SECOND / OPENNMSMODEM_HF_TICK))
#define SYM_TICKS 32
#define WATCHDOG_LINKED (60 * OPENNMSMODEM_SECOND)
#define WATCHDOG_UNLINKED (30 * OPENNMSMODEM_SECOND)
#define DISC_SLACK 1.25
#define BREAK_SLACK 1.5
#define FQ_WAIT_REPLIES 9
#define IDLE_DATA_WAIT 201
#define BREAK_BACKOFF_STEP 1024

static const int64_t DECODE_ALLOW[3][17] = {
    {168, 135, 154, 142, 150, 150, 199, 204, 204, 212, 230, 236, 259},
    {162, 140, 148, 148, 150, 164, 172, 176, 190, 263, 303, 319, 365, 415, 480, 556},
    {150, 118, 140, 136, 136, 144, 152, 164, 172, 180, 276, 315, 340, 415, 450, 535, 636},
};

static int64_t decode_allow_at(opennmsmodem_bw bw, size_t i) {
    return DECODE_ALLOW[bw][i];
}

static int64_t codeword_ticks(opennmsmodem_fmt f) {
    return ((int64_t) opennmsmodem_fmt_params(f)->nsym - 1) * SYM_TICKS;
}

static int64_t lead_ticks(opennmsmodem_fmt f, uint32_t code) {
    return (int64_t) opennmsmodem_leadin_symbols(f, code, 0) * SYM_TICKS;
}

static int64_t ctrl_ticks(opennmsmodem_fmt f, uint32_t code) {
    return codeword_ticks(f) + lead_ticks(f, code);
}

// Full 128-bit product of two 64-bit values, as high and low halves.
static void mul_64x64(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo) {
    uint64_t al = a & 0xFFFFFFFFu, ah = a >> 32, bl = b & 0xFFFFFFFFu, bh = b >> 32;
    uint64_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    uint64_t mid = (ll >> 32) + (lh & 0xFFFFFFFFu) + (hl & 0xFFFFFFFFu);
    *lo = (ll & 0xFFFFFFFFu) | (mid << 32);
    *hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}

// Rounds 0.45 * k to the nearest integer with ties to even, exactly: the product of k and the binary significand of
// 0.45 is formed in 128 bits and shifted by the exponent, so no precision is lost for any 64-bit k.
static int64_t rint_045(int64_t k) {
    double h = 0.45;
    uint64_t bits;
    memcpy(&bits, &h, sizeof bits);
    uint64_t m = (bits & ((1ULL << 52) - 1)) | (1ULL << 52);
    unsigned e = (unsigned) (1075 - (int64_t) ((bits >> 52) & 0x7ff));
    uint64_t a = k < 0 ? (uint64_t) 0 - (uint64_t) k : (uint64_t) k, hi, lo;
    mul_64x64(m, a, &hi, &lo);
    // e is 54 for 0.45: quotient and remainder of the magnitude by 2^e.
    uint64_t mask = (1ULL << e) - 1;
    uint64_t qm = (lo >> e) | (hi << (64 - e)), rm = lo & mask;
    int64_t q;
    uint64_t r;
    if (k >= 0) {
        q = (int64_t) qm;
        r = rm;
    } else if (rm == 0) {
        q = -(int64_t) qm;
        r = 0;
    } else {
        // Floor division of the negative product, with a non-negative remainder.
        q = -(int64_t) qm - 1;
        r = (1ULL << e) - rm;
    }
    uint64_t half = 1ULL << (e - 1);
    return q + ((r > half || (r == half && (q & 1) != 0)) ? 1 : 0);
}

// Experiment switch, read from OPENNMSMODEM_EXP_BREAK as a comma-separated list. Unset or an unknown value leaves the protocol
// unchanged. Values:
// "timing": the chat timing base is used even without chat.
// "idle-data": with chat on, the end of a turn sends IDLE even when data is queued.
// "nohold": the answerer does not hold its turn start when chat is off.
// "lead": the answer carries no extra lead when chat is off.
// "chat-all": every internal chat branch behaves as if chat were on, without changing the CHAT command.
static bool exp_break_is(const char *name) {
    static bool announced = false;
    const char *v = getenv("OPENNMSMODEM_EXP_BREAK");
    if (v && !announced) {
        // Written once so that a run log shows whether the switch reached this binary.
        fprintf(stderr, "opennmsmodem: experiment OPENNMSMODEM_EXP_BREAK=%s is set\n", v);
        announced = true;
    }
    if (!v)
        return false;
    size_t n = strlen(name);
    const char *p = v;
    while (*p) {
        const char *e = strchr(p, ',');
        size_t len = e ? (size_t) (e - p) : strlen(p);
        if (len == n && strncmp(p, name, n) == 0)
            return true;
        if (!e)
            break;
        p = e + 1;
    }
    return false;
}

void opennmsmodem_hf_timing_reset(opennmsmodem_hf_timing *t, bool chat_or_p2p) {
    memset(t->sum, 0, sizeof t->sum);
    memset(t->count, 0, sizeof t->count);
    memset(t->ack_windows, 0, sizeof t->ack_windows);
    t->ctrl_n = t->ctrl_sum = 0;
    t->base = (chat_or_p2p || exp_break_is("timing")) ? 850 : 438;
    t->ctrl_allowance = t->base;
    t->unset = true;
}

void opennmsmodem_hf_timing_init(opennmsmodem_hf_timing *t, opennmsmodem_bw bw, bool chat_or_p2p) {
    memset(t, 0, sizeof *t);
    t->bw = bw;
    t->n = (size_t) opennmsmodem_bw_num_levels(bw);
    opennmsmodem_hf_timing_reset(t, chat_or_p2p);
}

static int64_t reply_window(const opennmsmodem_hf_timing *t, opennmsmodem_fmt f) {
    return codeword_ticks(f) + SYM_TICKS + t->ctrl_allowance;
}

static int64_t twait(const opennmsmodem_hf_timing *t, size_t l) {
    int64_t d = t->ack_delay[l];
    int64_t w = d + 400;
    return t->ctrl_delay < d ? w + rint_045(d - t->ctrl_delay) : w;
}

void opennmsmodem_hf_timing_ctrl(opennmsmodem_hf_timing *t, int64_t ticks, bool calling) {
    if (ticks < 0)
        ticks = 548;
    if (calling) {
        t->ctrl_delay = ticks;
    } else {
        t->ctrl_n++;
        t->ctrl_sum += ticks;
        t->ctrl_delay = opennmsmodem_rint((double) t->ctrl_sum / (double) t->ctrl_n);
    }
    t->ctrl_allowance = t->ctrl_delay + 150;
    if (t->unset) {
        t->unset = false;
        for (size_t l = 0; l < t->n; l++)
            if (t->ack_windows[l] == 0) {
                t->ack_delay[l] = decode_allow_at(t->bw, l) + t->ctrl_delay - 100;
                t->ack_windows[l] = twait(t, l);
            }
    }
}

void opennmsmodem_hf_timing_ack(opennmsmodem_hf_timing *t, int level, int64_t ticks) {
    if (ticks < 0 || (size_t) level > t->n)
        return;
    size_t i = (size_t) level - 1;
    t->count[i]++;
    t->sum[i] += ticks;
    t->ack_delay[i] = opennmsmodem_rint((double) t->sum[i] / (double) t->count[i]);
    for (size_t l = i + 1; l < t->n; l++) {
        if (t->count[l] != 0)
            break;
        t->ack_delay[l] = t->ack_delay[i] + decode_allow_at(t->bw, l) - decode_allow_at(t->bw, i);
    }
    for (size_t l = 0; l < t->n; l++)
        t->ack_windows[l] = twait(t, l);
}

static int64_t ack_window(const opennmsmodem_hf_timing *t, int level) {
    size_t i = (size_t) level - 1;
    if (i < t->n && t->ack_windows[i] != 0)
        return t->ack_windows[i];
    return decode_allow_at(t->bw, i) + t->ctrl_delay - 100 + 400;
}

void opennmsmodem_hf_timing_set_bw(opennmsmodem_hf_timing *t, opennmsmodem_bw bw) {
    if (bw == t->bw)
        return;
    t->bw = bw;
    size_t n = (size_t) opennmsmodem_bw_num_levels(bw);
    for (size_t l = t->n; l < n; l++)
        t->ack_delay[l] = t->ack_windows[l] = t->sum[l] = t->count[l] = 0;
    t->n = n;
    for (size_t l = 0; l < n; l++) {
        if (t->count[l] == 0)
            t->ack_delay[l] = decode_allow_at(bw, l) + t->ctrl_delay - 100;
        t->ack_windows[l] = twait(t, l);
    }
}

// Turn start.

#define HOLD_EMPTY_MS 3300
#define HOLD_QUEUED_MS 4500

typedef enum { TK_PARTIAL, TK_PROMPT, TK_OVERFLOW } turn_kind;
typedef enum { HO_OFF, HO_MAX, HO_TABLE_MINIMUM } hint_override;
typedef enum { TS_HOLD, TS_IDLE, TS_DATA } turn_start_kind;

typedef struct {
    bool answerer_hold, chat;
    size_t queued;
    int64_t since_header_ms;
    turn_kind kind;
    int offered, next_tx;
    bool text;
    size_t last_held;
} turn_state;

static turn_start_kind turn_start(opennmsmodem_bw bw, const turn_state *t, hint_override *ho, size_t *held) {
    *held = t->last_held;
    *ho = HO_OFF;
    if (t->answerer_hold && !t->chat && !exp_break_is("nohold")) {
        if (t->queued == 0)
            return t->since_header_ms < HOLD_EMPTY_MS ? TS_HOLD : TS_IDLE;
        if (t->since_header_ms < HOLD_QUEUED_MS && t->kind == TK_PARTIAL)
            return TS_HOLD;
        if (t->kind == TK_PROMPT)
            return TS_DATA;
        *ho = HO_TABLE_MINIMUM;
        return TS_DATA;
    }
    if (t->queued == 0)
        return TS_IDLE;
    int cap = text_cap(opennmsmodem_hf_start_level_max(bw), t->text);
    int n = OPENNMSMODEM_MIN(t->offered, opennmsmodem_bw_num_levels(bw));
    if (t->queued <= opennmsmodem_hf_payload_len(bw, n) && t->offered > cap && t->queued != t->last_held) {
        *held = t->queued;
        return TS_HOLD;
    }
    *ho = t->next_tx > cap ? HO_MAX : HO_OFF;
    return TS_DATA;
}

// Session.

#define HOST_SINCE_RX_CAP 500
#define ANSWER_LEVEL_MAX 4
#define SNR_REF_INIT_DB (-100.0)
// Two frames per turn are sent only while the peer's SNR exceeds the threshold of the current level by this margin: the
// second frame of a turn is the first one lost when the SNR drops, and a peer that misses it may stay silent.
#define TWO_FRAMES_MARGIN_DB 30.0
#define CALL_EXTRA_LEAD 9
// A calling station keeps its next attempt back while a signal is on the channel (a reply may still be coming in),
// checking again every CALL_HOLD_STEP, for at most CALL_HOLD_MAX per attempt.
#define CALL_HOLD_STEP (OPENNMSMODEM_SECOND / 4)
#define CALL_HOLD_MAX (8 * OPENNMSMODEM_SECOND)
#define ANSWER_EXTRA_LEAD 7
#define NONE_U32 UINT32_MAX

static const uint32_t QRT_CWID_BLANKS[3] = {9, 12, 10};

void opennmsmodem_hf_config_init(opennmsmodem_hf_config *c, opennmsmodem_bw bw, const char *mycall) {
    memset(c, 0, sizeof *c);
    c->bw = bw;
    opennmsmodem_host_settings_init(&c->host, mycall, 15);
    c->seed = 1;
}

void opennmsmodem_hf_output_free(opennmsmodem_hf_output *o) {
    if (o->kind == OPENNMSMODEM_OUT_TX)
        opennmsmodem_blocks_free(&o->tx.frames);
    else if (o->kind == OPENNMSMODEM_OUT_HOST)
        opennmsmodem_host_event_free(&o->host);
}

typedef OPENNMSMODEM_VEC(opennmsmodem_hf_output) out_queue;

typedef struct {
    out_queue out;
    size_t head;
    opennmsmodem_xorshift rng;
    bool transmitting;
    opennmsmodem_time tx_end;
} core_t;

typedef struct {
    uint8_t marker;
    bool has_break_draw;
    uint32_t break_draw;
    int rx_level, offered;
    opennmsmodem_fmt reply_fmt;
    float ctrl_snr_held;
    double snr_ref_db;
    opennmsmodem_hf_timing timing;
} carry_t;

typedef struct {
    opennmsmodem_bytes buf;
    opennmsmodem_sizev inflight;
    bool has_resend;
    size_t resend;
    bool final_sent;
    int text_turn; // -1 unset, 0 false, 1 true
    size_t state;
    opennmsmodem_sizev states;
    size_t owed; // Front bytes the peer still needs: they were sent and a frame after them was acknowledged.
} txbuf_t;

struct opennmsmodem_hf_session {
    core_t core;
    carry_t carry;
    opennmsmodem_hf_config cfg;
    opennmsmodem_bw bw;
    opennmsmodem_hfs_state state;
    char mycall[OPENNMSMODEM_CALL_MAX];
    char remote[OPENNMSMODEM_CALL_MAX];
    char remote_alt[OPENNMSMODEM_CALL_MAX]; // Second spelling of the caller's call (answerer), empty when it has none.
    uint32_t break_misses;                  // BREAKs of the answerer's first turn that the caller did not take.
    bool peer_heard;                        // The caller answered the first BREAK of the answerer.
    uint32_t header_sends;                  // Headers sent for the current call (caller).
    opennmsmodem_role role;
    bool connected, registered;
    bool has_header;
    int header_level, header_offer;
    int level, prev_level, upstep_from;
    size_t upsteps;
    int fallback[3];
    size_t nfallback;
    int next_tx_level, offered_by_peer;
    hint_override hint_ovr;
    bool has_stays;
    uint32_t stays;
    opennmsmodem_snr_trend trend;
    opennmsmodem_adapt adapt;
    opennmsmodem_fmt fmt;
    opennmsmodem_reply_format ctrl_snr;
    bool alt;
    uint32_t last_code;
    bool has_req_fmt;
    opennmsmodem_fmt req_fmt;
    uint32_t attempts;
    bool channel;
    opennmsmodem_time call_hold;
    opennmsmodem_time hold_from;
    bool dropped;
    txbuf_t tx;
    opennmsmodem_link link;
    turn_kind host_kind;
    opennmsmodem_bytes host_since_rx;
    size_t last_held;
};

static void push_out(opennmsmodem_hf_session *s, opennmsmodem_hf_output o) {
    opennmsmodem_vec_push(&s->core.out, o);
}

static void host(opennmsmodem_hf_session *s, opennmsmodem_host_event e) {
    opennmsmodem_hf_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_HOST;
    o.host = e;
    push_out(s, o);
}

static void host_kind(opennmsmodem_hf_session *s, opennmsmodem_host_kind k) {
    host(s, opennmsmodem_host_event_make(k));
}

static int top_level(const opennmsmodem_hf_session *s) {
    return opennmsmodem_bw_num_levels(s->bw);
}

static bool two_frames(const opennmsmodem_hf_session *s) {
    return s->has_stays && s->stays > 5;
}

static size_t nframes(const opennmsmodem_hf_session *s) {
    return two_frames(s) ? 2 : 1;
}

static size_t tx_nframes(const opennmsmodem_hf_session *s) {
    if (!two_frames(s))
        return 1;
    double thr = opennmsmodem_hf_step_thr(opennmsmodem_hf_level_get(s->bw, s->level));
    return s->carry.snr_ref_db - thr >= TWO_FRAMES_MARGIN_DB ? 2 : 1;
}

static int start_cap(const opennmsmodem_hf_session *s, bool header_sent) {
    int c = opennmsmodem_hf_start_level_cap(s->bw, s->registered, s->link.b2f.fs, opennmsmodem_link_text(&s->link), header_sent);
    return OPENNMSMODEM_MIN(c, top_level(s));
}

static int max_level(const opennmsmodem_hf_session *s) {
    return s->registered ? top_level(s) : OPENNMSMODEM_HF_UNREGISTERED_MAX_LEVEL;
}

static void fresh(opennmsmodem_hf_session *s) {
    opennmsmodem_bw bw = s->cfg.bw;
    s->bw = bw;
    s->state = OPENNMSMODEM_HFS_LISTEN;
    snprintf(s->mycall, sizeof s->mycall, "%s", opennmsmodem_host_primary_call(&s->cfg.host));
    s->remote[0] = 0;
    s->remote_alt[0] = 0;
    s->break_misses = 0;
    s->peer_heard = false;
    s->header_sends = 0;
    s->role = OPENNMSMODEM_ANSWERER;
    s->connected = false;
    s->registered = s->cfg.host.registered;
    s->has_header = false;
    s->level = s->prev_level = s->upstep_from = 1;
    s->upsteps = 0;
    s->nfallback = 0;
    s->next_tx_level = s->offered_by_peer = 1;
    s->hint_ovr = HO_OFF;
    s->has_stays = true;
    s->stays = 0;
    trend_init(&s->trend);
    opennmsmodem_adapt_init(&s->adapt, bw);
    s->fmt = OPENNMSMODEM_FMT0;
    opennmsmodem_reply_format_init(&s->ctrl_snr);
    s->alt = false;
    s->last_code = NONE_U32;
    s->has_req_fmt = false;
    s->attempts = 0;
    s->hold_from = OPENNMSMODEM_NO_TIME;
    s->dropped = false;
    memset(&s->tx, 0, sizeof s->tx);
    s->tx.text_turn = -1;
    opennmsmodem_link_init(&s->link);
    s->host_kind = TK_PARTIAL;
    memset(&s->host_since_rx, 0, sizeof s->host_since_rx);
    s->last_held = 0;
}

static void free_fresh(opennmsmodem_hf_session *s) {
    opennmsmodem_vec_free(&s->tx.buf);
    opennmsmodem_vec_free(&s->tx.inflight);
    opennmsmodem_vec_free(&s->tx.states);
    opennmsmodem_link_free(&s->link);
    opennmsmodem_vec_free(&s->host_since_rx);
}

static void keys(const opennmsmodem_hf_session *s, opennmsmodem_hf_keys *k) {
    memset(k, 0, sizeof *k);
    for (size_t i = 0; i < s->cfg.host.nmycalls && i < 5; i++)
        k->mycalls[i] = opennmsmodem_call_hash_str(s->cfg.host.mycalls[i]);
    opennmsmodem_role role = s->state == OPENNMSMODEM_HFS_LISTEN ? OPENNMSMODEM_ANSWERER : s->role;
    if (s->state == OPENNMSMODEM_HFS_LISTEN) {
        k->seed = 0;
    } else if (s->state == OPENNMSMODEM_HFS_CALLING) {
        k->seed = opennmsmodem_call_hash_str(s->remote);
    } else if (s->role == OPENNMSMODEM_CALLER) {
        k->seed = opennmsmodem_call_hash_str(s->remote);
        k->has_connect = true;
        k->connect = opennmsmodem_call_hash_str(s->mycall);
    } else {
        k->seed = opennmsmodem_call_hash_str(s->mycall);
        if (s->remote[0]) {
            k->has_connect = true;
            k->connect = opennmsmodem_call_hash_str(s->remote);
        }
    }
    k->role = role;
    k->connect_role = role;
}

// Connect requests a listening station answers. A 2300 or 2750 Hz station answers those of every bandwidth, as VARA
// HF answers a 500 Hz caller from 2300 Hz; a 500 Hz station answers only 500 Hz callers. on_request() picks the
// bandwidth of the link.
static size_t request_codes(const opennmsmodem_hf_session *s, uint32_t *out) {
    static const opennmsmodem_bw bws[3] = {OPENNMSMODEM_BW500, OPENNMSMODEM_BW2300, OPENNMSMODEM_BW2750};
    size_t n = 0;
    uint32_t k = (uint32_t) OPENNMSMODEM_MIN(s->cfg.host.nmycalls, (size_t) OPENNMSMODEM_HC_ALIASES);
    int nb = s->bw == OPENNMSMODEM_BW500 ? 1 : 3;
    for (int b = 0; b < nb; b++)
        for (uint32_t a = 0; a < k; a++)
            out[n++] = opennmsmodem_hc_connect_req(bws[b], a);
    return n;
}

static size_t put_codes(uint32_t *out, size_t n, const uint32_t *c, size_t m) {
    memcpy(out + n, c, m * sizeof *c);
    return n + m;
}

static size_t accepts(const opennmsmodem_hf_session *s, uint32_t *out) {
    size_t n = 0;
    switch (s->state) {
        case OPENNMSMODEM_HFS_LISTEN:
            return request_codes(s, out);
        case OPENNMSMODEM_HFS_ANSWERING: {
            static const uint32_t c[] = {OPENNMSMODEM_HC_QRT, OPENNMSMODEM_HC_ACK_REQ_0, OPENNMSMODEM_HC_ACK_REQ_1, OPENNMSMODEM_HC_QRT_NO_CWID};
            n = put_codes(out, 0, c, 4);
            return n + request_codes(s, out + n);
        }
        case OPENNMSMODEM_HFS_CALLING:
            // A 2750 Hz caller also takes the reply of a 2300 Hz station; on_reply() then moves the link to 2300 Hz.
            if (s->bw == OPENNMSMODEM_BW2750) {
                for (uint32_t q = 1; q <= OPENNMSMODEM_HC_QUALITIES; q++)
                    out[n++] = opennmsmodem_hc_connect_reply(OPENNMSMODEM_BW2300, q);
                for (uint32_t q = 1; q <= OPENNMSMODEM_HC_QUALITIES; q++)
                    out[n++] = opennmsmodem_hc_connect_reply(OPENNMSMODEM_BW2750, q);
            } else {
                for (uint32_t q = 1; q <= OPENNMSMODEM_HC_QUALITIES; q++)
                    out[n++] = opennmsmodem_hc_connect_reply(s->bw, q);
            }
            return n;
        case OPENNMSMODEM_HFS_HEADER_SENT: {
            static const uint32_t c[] = {OPENNMSMODEM_HC_NACK, OPENNMSMODEM_HC_QRT, OPENNMSMODEM_HC_QRT_NO_CWID, OPENNMSMODEM_HC_BREAK, OPENNMSMODEM_HC_IDLE};
            return put_codes(out, 0, c, 5);
        }
        case OPENNMSMODEM_HFS_RECEIVING: {
            static const uint32_t c[] = {OPENNMSMODEM_HC_QRT,         OPENNMSMODEM_HC_ACK_REQ_0, OPENNMSMODEM_HC_ACK_REQ_1,
                                         OPENNMSMODEM_HC_QRT_NO_CWID, OPENNMSMODEM_HC_BREAK,     OPENNMSMODEM_HC_IDLE};
            return put_codes(out, 0, c, 6);
        }
        case OPENNMSMODEM_HFS_BREAK:
            if (s->cfg.host.chat) {
                static const uint32_t c[] = {OPENNMSMODEM_HC_QRT,         OPENNMSMODEM_HC_ACK_REQ_0, OPENNMSMODEM_HC_ACK_REQ_1, OPENNMSMODEM_HC_GO_AHEAD,
                                             OPENNMSMODEM_HC_QRT_NO_CWID, OPENNMSMODEM_HC_BREAK,     OPENNMSMODEM_HC_IDLE};
                return put_codes(out, 0, c, 7);
            } else {
                // A peer's BREAK is heard here too: it means both stations asked for the turn at once (see ctrl_break()).
                static const uint32_t c[] = {OPENNMSMODEM_HC_QRT,         OPENNMSMODEM_HC_ACK_REQ_0, OPENNMSMODEM_HC_ACK_REQ_1, OPENNMSMODEM_HC_GO_AHEAD,
                                             OPENNMSMODEM_HC_QRT_NO_CWID, OPENNMSMODEM_HC_IDLE,      OPENNMSMODEM_HC_BREAK};
                n = put_codes(out, 0, c, 7);
                for (uint32_t l = 1; l <= OPENNMSMODEM_HC_START_LEVELS; l++)
                    out[n++] = opennmsmodem_hc_start_level_code(l);
                return n;
            }
        case OPENNMSMODEM_HFS_SENDING: {
            static const uint32_t c[] = {OPENNMSMODEM_HC_ACK_STAY,       OPENNMSMODEM_HC_NACK,        OPENNMSMODEM_HC_QRT,
                                         OPENNMSMODEM_HC_ACK_UP2,        OPENNMSMODEM_HC_ACK_DOWN,    OPENNMSMODEM_HC_ACK_UP1,
                                         OPENNMSMODEM_HC_ACK_UP3,        OPENNMSMODEM_HC_ACK_UP4,     OPENNMSMODEM_HC_ACK_SECOND_ONLY,
                                         OPENNMSMODEM_HC_ACK_FIRST_ONLY, OPENNMSMODEM_HC_NACK_MISSED, OPENNMSMODEM_HC_QRT_NO_CWID,
                                         OPENNMSMODEM_HC_BREAK,          OPENNMSMODEM_HC_IDLE};
            return put_codes(out, 0, c, 14);
        }
        case OPENNMSMODEM_HFS_QRT:
        case OPENNMSMODEM_HFS_CLOSING:
            return 0;
        case OPENNMSMODEM_HFS_IDLE_SENT: {
            static const uint32_t c[] = {OPENNMSMODEM_HC_QRT,        OPENNMSMODEM_HC_ACK_REQ_0,   OPENNMSMODEM_HC_ACK_REQ_1,
                                         OPENNMSMODEM_HC_NO_TRAFFIC, OPENNMSMODEM_HC_QRT_NO_CWID, OPENNMSMODEM_HC_BREAK};
            return put_codes(out, 0, c, 6);
        }
        case OPENNMSMODEM_HFS_IDLE: {
            static const uint32_t c[] = {OPENNMSMODEM_HC_QRT, OPENNMSMODEM_HC_QRT_NO_CWID, OPENNMSMODEM_HC_BREAK, OPENNMSMODEM_HC_IDLE};
            return put_codes(out, 0, c, 4);
        }
        case OPENNMSMODEM_HFS_FQ_WAIT: {
            static const uint32_t c[] = {OPENNMSMODEM_HC_QRT, OPENNMSMODEM_HC_ACK_REQ_0, OPENNMSMODEM_HC_ACK_REQ_1, OPENNMSMODEM_HC_QRT_NO_CWID};
            return put_codes(out, 0, c, 4);
        }
    }
    return 0;
}

static bool accepts_code(const opennmsmodem_hf_session *s, uint32_t code) {
    uint32_t c[64];
    size_t n = accepts(s, c);
    for (size_t i = 0; i < n; i++)
        if (c[i] == code)
            return true;
    return false;
}

static uint32_t ack_req(const opennmsmodem_hf_session *s) {
    return s->alt ? OPENNMSMODEM_HC_ACK_REQ_1 : OPENNMSMODEM_HC_ACK_REQ_0;
}

static int cmp_int(const void *a, const void *b) {
    return *(const int *) a - *(const int *) b;
}

static size_t expected_levels(const opennmsmodem_hf_session *s, int *out) {
    int v[5];
    size_t n = 0;
    int top = top_level(s);
    int cand[5] = {s->level, s->prev_level, 0, 0, 0};
    size_t nc = 2;
    for (size_t i = 0; i < s->nfallback; i++)
        cand[nc++] = s->fallback[i];
    for (size_t i = 0; i < nc; i++)
        if (cand[i] <= top)
            v[n++] = cand[i];
    qsort(v, n, sizeof *v, cmp_int);
    size_t m = 0;
    for (size_t i = 0; i < n; i++)
        if (m == 0 || out[m - 1] != v[i])
            out[m++] = v[i];
    return m;
}

static void announce(opennmsmodem_hf_session *s) {
    opennmsmodem_hf_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_LISTEN;
    opennmsmodem_hf_listen *l = &o.listen;
    l->bw = s->bw;
    keys(s, &l->keys);
    l->ncodes = accepts(s, l->codes);
    bool receiving = s->state == OPENNMSMODEM_HFS_RECEIVING || s->state == OPENNMSMODEM_HFS_ANSWERING;
    l->nlevels = receiving ? expected_levels(s, l->levels) : 0;
    l->nframes = nframes(s);
    l->linked = !(s->state == OPENNMSMODEM_HFS_LISTEN || s->state == OPENNMSMODEM_HFS_ANSWERING || s->state == OPENNMSMODEM_HFS_CALLING ||
                  s->state == OPENNMSMODEM_HFS_HEADER_SENT);
    push_out(s, o);
}

static void enter(opennmsmodem_hf_session *s, opennmsmodem_hfs_state st) {
    if (st != s->state) {
        if (!(s->state == OPENNMSMODEM_HFS_CALLING && st == OPENNMSMODEM_HFS_HEADER_SENT))
            s->alt = false;
        if (st == OPENNMSMODEM_HFS_SENDING) {
            s->tx.text_turn = -1;
            s->tx.state = OPENNMSMODEM_TC_START_STATE;
        }
        if (st == OPENNMSMODEM_HFS_RECEIVING) {
            s->link.has_turn_compressed = false;
            s->link.slots.s.n = 0;
            s->level = s->carry.rx_level;
            s->prev_level = s->level;
            s->nfallback = 0;
        }
        s->state = st;
        s->has_stays = true;
        s->stays = 0;
        s->upsteps = 0;
        s->has_req_fmt = false;
    }
    announce(s);
}

static void set_state(opennmsmodem_hf_session *s, opennmsmodem_hfs_state st) {
    s->state = st;
    announce(s);
}

static void listen_(opennmsmodem_hf_session *s) {
    free_fresh(s);
    fresh(s);
    opennmsmodem_hf_timing_set_bw(&s->carry.timing, s->bw);
    opennmsmodem_hf_timing_reset(&s->carry.timing, s->cfg.host.chat || s->cfg.p2p);
    announce(s);
}

static void send_ctrl(opennmsmodem_hf_session *s, uint32_t code, opennmsmodem_fmt fmt, uint32_t extra) {
    s->fmt = fmt;
    if (code == OPENNMSMODEM_HC_IDLE)
        s->hold_from = OPENNMSMODEM_NO_TIME;
    if (code != OPENNMSMODEM_HC_ACK_REQ_0 && code != OPENNMSMODEM_HC_ACK_REQ_1)
        s->last_code = code;
    s->link.idle_timer = OPENNMSMODEM_NO_TIME;
    s->core.transmitting = true;
    s->link.deadline = OPENNMSMODEM_NO_TIME;
    opennmsmodem_hf_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_TX;
    o.tx.kind = OPENNMSMODEM_HTX_CTRL;
    o.tx.code = code;
    o.tx.fmt = fmt;
    o.tx.extra = extra;
    push_out(s, o);
}

static void resend_last(opennmsmodem_hf_session *s) {
    if (s->last_code != NONE_U32)
        send_ctrl(s, s->last_code, OPENNMSMODEM_FMT0, 0);
}

static void feed_watchdog(opennmsmodem_hf_session *s, opennmsmodem_time now) {
    s->link.watchdog = now + (s->connected || s->state == OPENNMSMODEM_HFS_HEADER_SENT ? WATCHDOG_LINKED : WATCHDOG_UNLINKED);
}

static void level_set(opennmsmodem_hf_session *s, int nl) {
    s->upsteps = nl <= s->upstep_from ? 0 : s->upsteps + (size_t) (nl - s->upstep_from);
    s->upstep_from = nl;
    s->prev_level = s->level;
    s->level = nl;
}

static bool cwid(const opennmsmodem_hf_session *s) {
    return s->cfg.cwid || opennmsmodem_is_us_call(s->mycall);
}

static void qrt(opennmsmodem_hf_session *s) {
    uint32_t code = cwid(s) ? OPENNMSMODEM_HC_QRT : OPENNMSMODEM_HC_QRT_NO_CWID;
    opennmsmodem_fmt fmt = s->state == OPENNMSMODEM_HFS_RECEIVING || s->state == OPENNMSMODEM_HFS_ANSWERING ? s->fmt : OPENNMSMODEM_FMT0;
    send_ctrl(s, code, fmt, 0);
    set_state(s, OPENNMSMODEM_HFS_QRT);
}

static void close_(opennmsmodem_hf_session *s, uint32_t blanks) {
    if (s->role == OPENNMSMODEM_ANSWERER && !s->connected) {
        host_kind(s, OPENNMSMODEM_HE_CANCEL_PENDING);
        listen_(s);
    } else if (cwid(s)) {
        opennmsmodem_hf_output o;
        memset(&o, 0, sizeof o);
        o.kind = OPENNMSMODEM_OUT_TX;
        o.tx.kind = OPENNMSMODEM_HTX_CWID;
        const char *d = strchr(s->mycall, '-');
        size_t bl = d ? (size_t) (d - s->mycall) : strlen(s->mycall);
        memcpy(o.tx.call, s->mycall, bl);
        o.tx.call[bl] = 0;
        o.tx.blanks = blanks;
        s->link.deadline = s->link.watchdog = s->link.idle_timer = OPENNMSMODEM_NO_TIME;
        s->core.transmitting = true;
        push_out(s, o);
        set_state(s, OPENNMSMODEM_HFS_CLOSING);
    } else {
        host_kind(s, OPENNMSMODEM_HE_DISCONNECTED);
        listen_(s);
    }
}

opennmsmodem_hf_session *opennmsmodem_hf_session_new(const opennmsmodem_hf_config *cfg) {
    opennmsmodem_hf_session *s = opennmsmodem_calloc(1, sizeof *s);
    s->cfg = *cfg;
    // Experiment "chat-all": every internal chat branch takes the chat behaviour, without changing the CHAT command.
    if (exp_break_is("chat-all"))
        s->cfg.host.chat = true;
    s->core.rng = opennmsmodem_xorshift_new(cfg->seed);
    s->carry.marker = 1;
    s->carry.rx_level = s->carry.offered = 1;
    s->carry.reply_fmt = OPENNMSMODEM_FMT0;
    s->carry.snr_ref_db = SNR_REF_INIT_DB;
    opennmsmodem_hf_timing_init(&s->carry.timing, cfg->bw, s->cfg.host.chat || cfg->p2p);
    fresh(s);
    announce(s);
    return s;
}

void opennmsmodem_hf_session_free(opennmsmodem_hf_session *s) {
    if (!s)
        return;
    for (size_t i = s->core.head; i < s->core.out.n; i++)
        opennmsmodem_hf_output_free(&s->core.out.v[i]);
    opennmsmodem_vec_free(&s->core.out);
    free_fresh(s);
    opennmsmodem_free(s);
}

bool opennmsmodem_hf_session_pop(opennmsmodem_hf_session *s, opennmsmodem_hf_output *out) {
    if (s->core.head >= s->core.out.n) {
        s->core.out.n = 0;
        s->core.head = 0;
        return false;
    }
    *out = s->core.out.v[s->core.head++];
    if (s->core.head == s->core.out.n) {
        s->core.out.n = 0;
        s->core.head = 0;
    }
    return true;
}

opennmsmodem_hfs_state opennmsmodem_hf_session_state(const opennmsmodem_hf_session *s) {
    return s->state;
}

uint32_t opennmsmodem_hf_session_header_sends(const opennmsmodem_hf_session *s) {
    return s->header_sends;
}

opennmsmodem_bw opennmsmodem_hf_session_bandwidth(const opennmsmodem_hf_session *s) {
    return s->bw;
}

opennmsmodem_hf_config *opennmsmodem_hf_session_config(opennmsmodem_hf_session *s) {
    return &s->cfg;
}

void opennmsmodem_hf_session_reset_timing(opennmsmodem_hf_session *s) {
    opennmsmodem_hf_timing_reset(&s->carry.timing, s->cfg.host.chat || s->cfg.p2p);
}

size_t opennmsmodem_hf_session_buffered(const opennmsmodem_hf_session *s) {
    return s->tx.buf.n + s->link.files.stage.n;
}

bool opennmsmodem_hf_session_clear_tx(opennmsmodem_hf_session *s) {
    if (!s->connected)
        return false;
    size_t keep = s->tx.owed;
    if (s->tx.has_resend)
        keep = OPENNMSMODEM_MAX(keep, s->tx.resend);
    size_t sent = 0;
    for (size_t i = 0; i < s->tx.inflight.n; i++)
        sent += s->tx.inflight.v[i];
    keep = OPENNMSMODEM_MAX(keep, sent);
    // VARA HF sends no BUFFER line for the data it drops here; the next one follows the next acknowledgement.
    opennmsmodem_link_clear_queue(&s->link, s->connected, &s->tx.buf, keep);
    return true;
}

opennmsmodem_time opennmsmodem_hf_session_next_deadline(const opennmsmodem_hf_session *s) {
    return s->core.transmitting ? OPENNMSMODEM_NO_TIME : opennmsmodem_link_next_deadline(&s->link);
}

static void request(opennmsmodem_hf_session *s, opennmsmodem_time now) {
    feed_watchdog(s, now);
    uint32_t code = opennmsmodem_hc_connect_req(s->bw, 0);
    s->call_hold = OPENNMSMODEM_NO_TIME;
    s->attempts++;
    send_ctrl(s, code, OPENNMSMODEM_FMT0, s->attempts == 1 ? CALL_EXTRA_LEAD : 0);
}

void opennmsmodem_hf_session_connect(opennmsmodem_hf_session *s, opennmsmodem_time now, const char *mycall, const char *remote) {
    if (s->state != OPENNMSMODEM_HFS_LISTEN)
        return;
    // The answerer hashes the caller's call as it unpacks it from the air: the own call goes out in that form.
    opennmsmodem_call_canonical(mycall ? mycall : opennmsmodem_host_primary_call(&s->cfg.host), s->mycall);
    snprintf(s->remote, sizeof s->remote, "%s", remote);
    s->role = OPENNMSMODEM_CALLER;
    s->header_sends = 0;
    s->carry.marker = opennmsmodem_term_marker((const uint8_t *) s->mycall, strlen(s->mycall));
    s->attempts = 0;
    set_state(s, OPENNMSMODEM_HFS_CALLING);
    feed_watchdog(s, now);
    request(s, now);
}

void opennmsmodem_hf_session_send(opennmsmodem_hf_session *s, opennmsmodem_time now, const uint8_t *data, size_t n) {
    if (s->hold_from != OPENNMSMODEM_NO_TIME && s->role == OPENNMSMODEM_ANSWERER) {
        size_t room = opennmsmodem_hf_payload_len(s->bw, OPENNMSMODEM_MIN(s->next_tx_level, top_level(s)));
        size_t cap = HOST_SINCE_RX_CAP > s->host_since_rx.n ? HOST_SINCE_RX_CAP - s->host_since_rx.n : 0;
        size_t keep = OPENNMSMODEM_MIN(cap, n);
        opennmsmodem_vec_append(&s->host_since_rx, data, keep);
        const opennmsmodem_bytes *acc = &s->host_since_rx;
        bool overflow = acc->n > room - 1;
        if (!overflow && opennmsmodem_link_text(&s->link)) {
            opennmsmodem_tc_encoded e = opennmsmodem_tc_compress(acc->v, acc->n, room - 1, OPENNMSMODEM_TC_START_STATE);
            overflow = e.consumed < acc->n;
            opennmsmodem_vec_free(&e.bytes);
        }
        if (n >= 6 && data[n - 2] == '>' && data[n - 1] == '\r')
            s->host_kind = TK_PROMPT;
        else if (overflow)
            s->host_kind = TK_OVERFLOW;
        else
            s->host_kind = TK_PARTIAL;
    }
    opennmsmodem_link_queue(&s->link, now, s->connected, data, n, &s->tx.buf);
    if (s->state == OPENNMSMODEM_HFS_IDLE && !s->core.transmitting && s->link.deadline == OPENNMSMODEM_NO_TIME)
        s->link.deadline = OPENNMSMODEM_MAX(now, s->core.tx_end + IDLE_DATA_WAIT * OPENNMSMODEM_HF_TICK);
}

static opennmsmodem_time disc_window(const opennmsmodem_hf_session *s) {
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(s->bw, s->level);
    int64_t frame = (int64_t) (opennmsmodem_hfl_airtime(l) * TICKS_PER_SEC);
    int64_t more = two_frames(s) ? frame - (int64_t) ((double) opennmsmodem_hfl_lead_in(l) * opennmsmodem_hfl_symbol_period(l) * TICKS_PER_SEC) : 0;
    return s->core.tx_end + (frame + more + (int64_t) (DISC_SLACK * (double) s->carry.timing.base)) * OPENNMSMODEM_HF_TICK;
}

void opennmsmodem_hf_session_abort(opennmsmodem_hf_session *s, opennmsmodem_time now) {
    switch (s->state) {
        case OPENNMSMODEM_HFS_LISTEN:
        case OPENNMSMODEM_HFS_CLOSING:
        case OPENNMSMODEM_HFS_QRT:
            return;
        case OPENNMSMODEM_HFS_CALLING:
            s->attempts = s->cfg.host.retries + 1;
            return;
        default:
            s->link.disc_now = true;
            if (s->state == OPENNMSMODEM_HFS_IDLE && !s->core.transmitting)
                s->link.deadline = now;
            else if (s->state == OPENNMSMODEM_HFS_RECEIVING && !s->core.transmitting)
                s->link.deadline = OPENNMSMODEM_MAX(now, disc_window(s));
            return;
    }
}

void opennmsmodem_hf_session_disconnect(opennmsmodem_hf_session *s, opennmsmodem_time now) {
    if (s->state == OPENNMSMODEM_HFS_FQ_WAIT)
        return;
    bool linking = s->connected || s->state == OPENNMSMODEM_HFS_CALLING || s->state == OPENNMSMODEM_HFS_ANSWERING || s->state == OPENNMSMODEM_HFS_HEADER_SENT;
    if (linking && opennmsmodem_hf_session_buffered(s) > 0)
        s->link.disc_after_tx = true;
    else
        opennmsmodem_hf_session_abort(s, now);
}

void opennmsmodem_hf_session_drop_link(opennmsmodem_hf_session *s) {
    switch (s->state) {
        case OPENNMSMODEM_HFS_LISTEN:
        case OPENNMSMODEM_HFS_CALLING:
        case OPENNMSMODEM_HFS_QRT:
        case OPENNMSMODEM_HFS_CLOSING:
            return;
        default:
            if (s->core.transmitting)
                s->dropped = true;
            else
                close_(s, 0);
    }
}

void opennmsmodem_hf_session_set_channel(opennmsmodem_hf_session *s, bool active) {
    s->channel = active;
}

void opennmsmodem_hf_session_set_break_draw(opennmsmodem_hf_session *s, uint32_t r) {
    s->carry.has_break_draw = true;
    s->carry.break_draw = r;
}

void opennmsmodem_hf_session_on_tx_done(opennmsmodem_hf_session *s, opennmsmodem_time now) {
    s->core.transmitting = false;
    s->core.tx_end = now;
    if (s->dropped) {
        s->dropped = false;
        s->link.deadline = OPENNMSMODEM_NO_TIME;
        close_(s, 0);
        return;
    }
    bool has_draw = s->carry.has_break_draw;
    uint32_t draw = s->carry.break_draw;
    s->carry.has_break_draw = false;
    bool has_w = true;
    int64_t w = 0;
    const opennmsmodem_hf_timing *t = &s->carry.timing;
    switch (s->state) {
        case OPENNMSMODEM_HFS_CALLING:
            w = reply_window(t, OPENNMSMODEM_FMT1);
            break;
        case OPENNMSMODEM_HFS_HEADER_SENT:
        case OPENNMSMODEM_HFS_SENDING:
            if (s->has_req_fmt) {
                w = reply_window(t, OPENNMSMODEM_FMT0);
            } else {
                opennmsmodem_fmt f = s->fmt < s->carry.reply_fmt ? s->fmt : s->carry.reply_fmt;
                uint32_t code = s->tx.final_sent ? OPENNMSMODEM_HC_BREAK : OPENNMSMODEM_HC_ACK_STAY;
                w = ack_window(t, s->level) + lead_ticks(f, code) + codeword_ticks(f);
            }
            break;
        case OPENNMSMODEM_HFS_BREAK: {
            uint64_t r = has_draw ? draw : opennmsmodem_xorshift_upto(&s->core.rng, 2);
            w = (int64_t) (BREAK_SLACK * (double) t->base) + ((int64_t) r + 1) * BREAK_BACKOFF_STEP;
            break;
        }
        case OPENNMSMODEM_HFS_IDLE_SENT:
            w = reply_window(t, OPENNMSMODEM_FMT0);
            break;
        case OPENNMSMODEM_HFS_FQ_WAIT:
            w = FQ_WAIT_REPLIES * reply_window(t, OPENNMSMODEM_FMT0);
            break;
        case OPENNMSMODEM_HFS_RECEIVING:
            if (s->link.disc_now)
                w = (disc_window(s) - now) / OPENNMSMODEM_HF_TICK;
            else
                has_w = false;
            break;
        case OPENNMSMODEM_HFS_IDLE:
            if (s->link.disc_now || s->tx.buf.n > 0)
                w = IDLE_DATA_WAIT;
            else
                has_w = false;
            break;
        case OPENNMSMODEM_HFS_QRT:
            close_(s, 0);
            has_w = false;
            break;
        case OPENNMSMODEM_HFS_CLOSING:
            host_kind(s, OPENNMSMODEM_HE_DISCONNECTED);
            listen_(s);
            has_w = false;
            break;
        default:
            has_w = false;
    }
    s->link.deadline = has_w ? now + w * OPENNMSMODEM_HF_TICK : OPENNMSMODEM_NO_TIME;
}

static void take_turn(opennmsmodem_hf_session *s) {
    send_ctrl(s, OPENNMSMODEM_HC_BREAK, s->fmt, 0);
    enter(s, OPENNMSMODEM_HFS_BREAK);
}

static void grant(opennmsmodem_hf_session *s) {
    send_ctrl(s, OPENNMSMODEM_HC_GO_AHEAD, s->fmt, 0);
    enter(s, OPENNMSMODEM_HFS_RECEIVING);
}

static bool wants_qrt(const opennmsmodem_hf_session *s) {
    return opennmsmodem_link_wants_qrt(&s->link, s->tx.buf.n);
}

static void answer_idle(opennmsmodem_hf_session *s) {
    if (wants_qrt(s)) {
        qrt(s);
    } else if (s->tx.buf.n == 0) {
        send_ctrl(s, OPENNMSMODEM_HC_NO_TRAFFIC, s->fmt, 0);
        enter(s, OPENNMSMODEM_HFS_IDLE);
    } else {
        take_turn(s);
    }
}

// The answerer's first BREAK went unanswered. The caller keys its replies with the hash of its call as its host spelled
// it, which the packed call does not tell: from the second miss on, every new BREAK goes out with the other spelling of
// a call that has two ("-1" / "-01", "-T" / "-16").
static void first_break_missed(opennmsmodem_hf_session *s) {
    if (s->role != OPENNMSMODEM_ANSWERER || s->peer_heard || !s->remote_alt[0])
        return;
    s->break_misses++;
    if (s->break_misses < 2)
        return;
    char t[OPENNMSMODEM_CALL_MAX];
    snprintf(t, sizeof t, "%s", s->remote);
    snprintf(s->remote, sizeof s->remote, "%s", s->remote_alt);
    snprintf(s->remote_alt, sizeof s->remote_alt, "%s", t);
    s->carry.marker = opennmsmodem_term_marker((const uint8_t *) s->remote, strlen(s->remote));
    announce(s);
}

void opennmsmodem_hf_session_poll(opennmsmodem_hf_session *s, opennmsmodem_time now) {
    if (s->core.transmitting)
        return;
    if (opennmsmodem_fired(&s->link.watchdog, now)) {
        if (s->state != OPENNMSMODEM_HFS_ANSWERING)
            host_kind(s, OPENNMSMODEM_HE_TIMED_OUT);
        close_(s, 0);
        return;
    }
    if (opennmsmodem_files_stager_due(&s->link.files, now)) {
        opennmsmodem_files_stager_flush(&s->link.files, &s->tx.buf);
        if (s->state == OPENNMSMODEM_HFS_IDLE && s->link.deadline == OPENNMSMODEM_NO_TIME && s->tx.buf.n > 0)
            s->link.deadline = OPENNMSMODEM_MAX(now, s->core.tx_end + IDLE_DATA_WAIT * OPENNMSMODEM_HF_TICK);
    }
    uint32_t ticks;
    if (opennmsmodem_link_idle_fired(&s->link, now, &ticks)) {
        if (!s->cfg.host.chat && ticks >= OPENNMSMODEM_IDLE_POLL_LIMIT) {
            qrt(s);
        } else {
            send_ctrl(s, OPENNMSMODEM_HC_IDLE, OPENNMSMODEM_FMT0, 0);
            enter(s, OPENNMSMODEM_HFS_IDLE_SENT);
        }
        return;
    }
    if (!opennmsmodem_fired(&s->link.deadline, now))
        return;
    if ((s->state == OPENNMSMODEM_HFS_HEADER_SENT || s->state == OPENNMSMODEM_HFS_SENDING || s->state == OPENNMSMODEM_HFS_BREAK ||
         s->state == OPENNMSMODEM_HFS_IDLE_SENT) &&
        s->link.disc_now) {
        s->link.disc_timeouts++;
        if (s->link.disc_timeouts >= OPENNMSMODEM_DISC_TIMEOUT_LIMIT) {
            qrt(s);
            return;
        }
    }
    switch (s->state) {
        case OPENNMSMODEM_HFS_CALLING:
            // VARA HF sends the first request and then RETRIES more before it gives up.
            if (s->attempts <= s->cfg.host.retries) {
                if (s->channel && (s->call_hold == OPENNMSMODEM_NO_TIME || now < s->call_hold + CALL_HOLD_MAX)) {
                    if (s->call_hold == OPENNMSMODEM_NO_TIME)
                        s->call_hold = now;
                    s->link.deadline = now + CALL_HOLD_STEP;
                    break;
                }
                request(s, now);
            } else {
                host_kind(s, OPENNMSMODEM_HE_UNABLE_TO_CONNECT);
                close_(s, 0);
            }
            break;
        case OPENNMSMODEM_HFS_HEADER_SENT:
        case OPENNMSMODEM_HFS_SENDING: {
            opennmsmodem_fmt f;
            if (s->has_req_fmt)
                f = opennmsmodem_fmt_more_robust(s->req_fmt);
            else if (s->state == OPENNMSMODEM_HFS_SENDING)
                f = opennmsmodem_hf_format_for_level(s->bw, rec_down(s->level));
            else
                f = s->fmt < s->carry.reply_fmt ? s->fmt : s->carry.reply_fmt;
            s->has_req_fmt = true;
            s->req_fmt = f;
            send_ctrl(s, ack_req(s), f, 0);
            break;
        }
        case OPENNMSMODEM_HFS_BREAK:
            first_break_missed(s);
            send_ctrl(s, OPENNMSMODEM_HC_BREAK, OPENNMSMODEM_FMT0, 0);
            break;
        case OPENNMSMODEM_HFS_IDLE_SENT:
            send_ctrl(s, OPENNMSMODEM_HC_IDLE, OPENNMSMODEM_FMT0, 0);
            break;
        case OPENNMSMODEM_HFS_RECEIVING:
            if (s->link.disc_now)
                qrt(s);
            break;
        case OPENNMSMODEM_HFS_FQ_WAIT:
            close_(s, 0);
            break;
        case OPENNMSMODEM_HFS_IDLE:
            if (s->link.disc_now || s->tx.buf.n > 0)
                take_turn(s);
            break;
        default:
            break;
    }
}

static int64_t ticks_since_tx(const opennmsmodem_hf_session *s, const opennmsmodem_hf_ctrl_in *c) {
    return (c->t_end - s->core.tx_end) / OPENNMSMODEM_HF_TICK - ctrl_ticks(c->fmt, c->code);
}

static void switch_bw(opennmsmodem_hf_session *s, opennmsmodem_bw bw) {
    if (bw != s->bw) {
        s->bw = bw;
        opennmsmodem_hf_timing_set_bw(&s->carry.timing, bw);
        opennmsmodem_adapt_init(&s->adapt, bw);
    }
}

static void on_request(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_ctrl_in *c) {
    opennmsmodem_bw req_bw;
    uint32_t alias;
    if (!opennmsmodem_hc_connect_req_alias(c->code, &req_bw, &alias))
        return;
    opennmsmodem_bw bw = req_bw;
    if ((req_bw == OPENNMSMODEM_BW2300 && s->bw == OPENNMSMODEM_BW500) || req_bw == OPENNMSMODEM_BW2750)
        bw = s->bw;
    switch_bw(s, bw);
    if (alias < s->cfg.host.nmycalls)
        snprintf(s->mycall, sizeof s->mycall, "%s", s->cfg.host.mycalls[alias]);
    s->role = OPENNMSMODEM_ANSWERER;
    int q = opennmsmodem_adapt_level_from_snr(&s->adapt, c->snr_norm, ANSWER_LEVEL_MAX, 6.0);
    s->level = s->prev_level = s->upstep_from = s->carry.rx_level = q;
    s->nfallback = 0;
    uint32_t ctrl_reply = opennmsmodem_hc_connect_reply(s->bw, (uint32_t) q);
    if (s->state == OPENNMSMODEM_HFS_LISTEN) {
        host_kind(s, OPENNMSMODEM_HE_PENDING);
        s->state = OPENNMSMODEM_HFS_ANSWERING;
        feed_watchdog(s, now);
    }
    send_ctrl(s, ctrl_reply, OPENNMSMODEM_FMT1, s->cfg.host.chat || exp_break_is("lead") ? 0 : ANSWER_EXTRA_LEAD);
    announce(s);
}

static void fallback_below(opennmsmodem_hf_session *s, int level) {
    s->nfallback = 0;
    for (int d = 1; d <= 3; d++)
        if (level - d >= 1)
            s->fallback[s->nfallback++] = level - d;
}

static void header_nack(opennmsmodem_hf_session *s, int nl) {
    int old = s->level;
    s->prev_level = old;
    s->level = nl;
    fallback_below(s, old);
    send_ctrl(s, OPENNMSMODEM_HC_NACK, s->fmt, 0);
    announce(s);
}

static void ctrl_answering(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_ctrl_in *c) {
    if (c->code == OPENNMSMODEM_HC_ACK_REQ_0 || c->code == OPENNMSMODEM_HC_ACK_REQ_1) {
        if (c->code == ack_req(s)) {
            s->alt = !s->alt;
            header_nack(s, opennmsmodem_hf_step_down(s->bw, s->level));
        } else {
            resend_last(s);
        }
        return;
    }
    on_request(s, now, c);
}

static void link_up(opennmsmodem_hf_session *s, opennmsmodem_time now) {
    s->connected = true;
    opennmsmodem_link_start_files(&s->link, &s->tx.buf);
    feed_watchdog(s, now);
    opennmsmodem_host_event e = opennmsmodem_host_event_make(OPENNMSMODEM_HE_CONNECTED);
    const char *caller = s->role == OPENNMSMODEM_CALLER ? s->mycall : s->remote;
    const char *answerer = s->role == OPENNMSMODEM_CALLER ? s->remote : s->mycall;
    snprintf(e.caller, sizeof e.caller, "%s", caller);
    snprintf(e.answerer, sizeof e.answerer, "%s", answerer);
    e.bw.fm = false;
    e.bw.hf = s->bw;
    host(s, e);
}

static void on_header(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_data_in *d) {
    const opennmsmodem_hf_frame_in *f = &d->frames[0];
    opennmsmodem_hf_header h;
    if (!f->ok || !opennmsmodem_hf_header_parse(f->bytes, f->n, &h)) {
        s->alt = !s->alt;
        int nl = opennmsmodem_hf_step_down(s->bw, d->level);
        s->level = d->level;
        header_nack(s, nl);
        return;
    }
    snprintf(s->remote, sizeof s->remote, "%s", h.call);
    opennmsmodem_call_alternate(s->remote, s->remote_alt);
    s->break_misses = 0;
    s->peer_heard = false;
    if (h.spare != 0 || h.spare_flags != 0)
        host(s, opennmsmodem_host_event_log("header of %s carries byte 6 = %02X and flag bits %02X that VARA HF 4.9.1 sends as 0", h.call, h.spare,
                                            h.spare_flags));
    s->carry.marker = opennmsmodem_term_marker((const uint8_t *) s->remote, strlen(s->remote));
    s->carry.snr_ref_db = trend_push(&s->trend, f->snr_db);
    opennmsmodem_adapt_frame_ok(&s->adapt, d->level);
    opennmsmodem_host_event sn = opennmsmodem_host_event_make(OPENNMSMODEM_HE_SN);
    sn.sn = f->snr_db;
    host(s, sn);
    s->fmt = opennmsmodem_fmt_from_bits(h.reply);
    s->carry.rx_level = d->level;
    s->next_tx_level = clamped(h.offer, top_level(s));
    s->offered_by_peer = s->next_tx_level;
    for (size_t i = 0; i < s->cfg.host.nmycalls; i++)
        if (opennmsmodem_call_same(h.call, s->cfg.host.mycalls[i])) {
            // A request that carries one of the own calls as the caller is not a link to another station.
            host(s, opennmsmodem_host_event_log("connect request from the own call %s refused", h.call));
            send_ctrl(s, OPENNMSMODEM_HC_REJECT, s->fmt, 0);
            set_state(s, OPENNMSMODEM_HFS_QRT);
            return;
        }
    if (!h.valid || h.enc_slot != 0) {
        // VARA encrypts the payload of a link whose header carries a key slot; opennmsmodem has no AES, so such a link is
        // rejected before it comes up instead of delivering ciphertext to the host.
        if (h.enc_slot != 0)
            host(s,
                 opennmsmodem_host_event_log("encrypted link requested by %s (key slot %u): encryption is not supported, link rejected", h.call, h.enc_slot));
        send_ctrl(s, OPENNMSMODEM_HC_REJECT, s->fmt, 0);
        set_state(s, OPENNMSMODEM_HFS_QRT);
        return;
    }
    s->registered = h.registered;
    s->link.comp = opennmsmodem_comp_from_bits(h.comp);
    s->host_kind = TK_PARTIAL;
    s->last_held = 0;
    s->host_since_rx.n = 0;
    link_up(s, now);
    opennmsmodem_host_event r = opennmsmodem_host_event_make(OPENNMSMODEM_HE_REGISTERED);
    r.flag = s->registered;
    host(s, r);
    if (s->link.disc_now) {
        qrt(s);
    } else if (s->cfg.host.chat) {
        send_ctrl(s, OPENNMSMODEM_HC_IDLE, s->fmt, 0);
        enter(s, OPENNMSMODEM_HFS_IDLE_SENT);
    } else {
        s->hold_from = now;
        send_ctrl(s, OPENNMSMODEM_HC_BREAK, s->fmt, 0);
        enter(s, OPENNMSMODEM_HFS_BREAK);
    }
}

static void send_header(opennmsmodem_hf_session *s) {
    if (!s->has_header)
        return;
    int q = s->header_level, n = s->header_offer;
    opennmsmodem_hf_header h;
    memset(&h, 0, sizeof h);
    snprintf(h.call, sizeof h.call, "%s", s->mycall);
    h.valid = true;
    h.registered = s->cfg.host.registered;
    h.comp = (uint8_t) s->link.comp;
    h.reply = (uint8_t) s->carry.reply_fmt;
    h.offer = (uint8_t) n;
    size_t flen = opennmsmodem_hfl_frame_bytes(opennmsmodem_hf_level_get(s->bw, q));
    opennmsmodem_bytes fb = {0};
    opennmsmodem_vec_resize(&fb, flen);
    opennmsmodem_hf_header_frame(&h, flen, opennmsmodem_hf_queue_hint(s->bw, q, 0), s->carry.marker, fb.v);
    s->fmt = opennmsmodem_hf_format_for_level(s->bw, q);
    s->tx.final_sent = true;
    s->header_sends++;
    s->core.transmitting = true;
    s->link.deadline = OPENNMSMODEM_NO_TIME;
    opennmsmodem_hf_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_TX;
    o.tx.kind = OPENNMSMODEM_HTX_DATA;
    o.tx.level = q;
    opennmsmodem_vec_push(&o.tx.frames, fb);
    push_out(s, o);
}

static void on_reply(opennmsmodem_hf_session *s, const opennmsmodem_hf_ctrl_in *c) {
    opennmsmodem_bw reply_bw;
    uint32_t q0;
    if (!opennmsmodem_hc_connect_reply_q(c->code, &reply_bw, &q0))
        return;
    opennmsmodem_bw bw = reply_bw == OPENNMSMODEM_BW2300 && s->bw == OPENNMSMODEM_BW500 ? s->bw : reply_bw;
    switch_bw(s, bw);
    int q = clamped(q0, OPENNMSMODEM_HF_RECORDS);
    s->link.comp = s->cfg.host.registered ? s->cfg.host.compression : OPENNMSMODEM_COMP_OFF;
    int n = s->cfg.offer_level > 0 ? OPENNMSMODEM_MIN(s->cfg.offer_level, start_cap(s, true))
                                   : opennmsmodem_adapt_level_from_snr(&s->adapt, (double) s->carry.ctrl_snr_held, start_cap(s, true), 3.0);
    s->level = q;
    s->upstep_from = q;
    s->carry.rx_level = n;
    s->next_tx_level = q;
    s->carry.offered = n;
    s->has_header = true;
    s->header_level = q;
    s->header_offer = n;
    set_state(s, OPENNMSMODEM_HFS_HEADER_SENT);
    feed_watchdog(s, c->t_end);
    send_header(s);
}

static void ctrl_header_sent(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_ctrl_in *c) {
    switch (c->code) {
        case OPENNMSMODEM_HC_BREAK: {
            link_up(s, now);
            opennmsmodem_fmt fmt = opennmsmodem_hf_format_for_level(s->bw, s->level);
            send_ctrl(s, opennmsmodem_hc_start_level_code((uint32_t) s->carry.offered), fmt, 0);
            enter(s, OPENNMSMODEM_HFS_RECEIVING);
            break;
        }
        case OPENNMSMODEM_HC_IDLE:
            link_up(s, now);
            answer_idle(s);
            break;
        case OPENNMSMODEM_HC_NACK:
            // The header is sent once and then again for each refusal, up to RETRIES times, as a call request is.
            if (s->header_sends > s->cfg.host.retries) {
                host_kind(s, OPENNMSMODEM_HE_UNABLE_TO_CONNECT);
                qrt(s);
                break;
            }
            if (s->has_header) {
                s->header_level = rec_down(s->header_level);
                s->level = s->header_level;
                s->next_tx_level = s->level;
            }
            s->has_req_fmt = false;
            send_header(s);
            break;
        default:
            break;
    }
}

static void tx_drain_front(txbuf_t *t, size_t n) {
    size_t k = OPENNMSMODEM_MIN(n, t->buf.n);
    opennmsmodem_vec_drain_front(&t->buf, k);
    t->owed = t->owed > k ? t->owed - k : 0;
}

static size_t tx_accept_all(txbuf_t *t, size_t *left) {
    size_t nl = 0;
    for (size_t i = 0; i < t->inflight.n; i++) {
        size_t n = t->inflight.v[i];
        tx_drain_front(t, n);
        if (n > 0)
            left[nl++] = t->buf.n;
    }
    t->inflight.n = 0;
    if (t->states.n > 0)
        t->state = t->states.v[t->states.n - 1];
    t->states.n = 0;
    return nl;
}

static void tx_first_only(txbuf_t *t) {
    size_t a = t->inflight.n > 0 ? t->inflight.v[0] : 0;
    tx_drain_front(t, a);
    if (t->states.n > 0)
        t->state = t->states.v[0];
    t->inflight.n = 0;
}

static void tx_second_only(txbuf_t *t) {
    if (t->inflight.n == 2) {
        size_t a = OPENNMSMODEM_MIN(t->inflight.v[0], t->buf.n), b = OPENNMSMODEM_MIN(t->inflight.v[1], t->buf.n - a);
        memmove(t->buf.v + a, t->buf.v + a + b, t->buf.n - a - b);
        t->buf.n -= b;
        t->has_resend = true;
        t->resend = t->inflight.v[0];
        t->owed = OPENNMSMODEM_MAX(t->owed, a);
    }
    t->inflight.n = 0;
}

static void accept_all_report(opennmsmodem_hf_session *s) {
    size_t left[4];
    size_t nl = tx_accept_all(&s->tx, left);
    for (size_t i = 0; i < nl; i++) {
        opennmsmodem_host_event e = opennmsmodem_host_event_make(OPENNMSMODEM_HE_BUFFER);
        e.count = left[i] + s->link.files.stage.n;
        host(s, e);
    }
}

// Stands in for the data of an empty transmit buffer, whose pointer is NULL.
static const uint8_t no_bytes[1] = {0};

static void transmit(opennmsmodem_hf_session *s) {
    opennmsmodem_bw bw = s->bw;
    int level = s->level;
    size_t flen = opennmsmodem_hfl_frame_bytes(opennmsmodem_hf_level_get(bw, level));
    size_t room = opennmsmodem_hf_payload_len(bw, level);
    size_t nf = s->tx.has_resend ? 1 : tx_nframes(s);
    size_t pos = 0;
    opennmsmodem_hf_output o;
    memset(&o, 0, sizeof o);
    o.kind = OPENNMSMODEM_OUT_TX;
    o.tx.kind = OPENNMSMODEM_HTX_DATA;
    o.tx.level = level;
    s->tx.inflight.n = 0;
    s->tx.final_sent = false;
    int n = s->cfg.offer_level > 0 ? OPENNMSMODEM_MIN(s->cfg.offer_level, top_level(s))
                                   : opennmsmodem_adapt_offer_level(&s->adapt, s->carry.snr_ref_db, start_cap(s, false));
    bool text = opennmsmodem_link_text(&s->link);
    size_t state = OPENNMSMODEM_MAX(s->tx.state, (size_t) OPENNMSMODEM_TC_START_STATE);
    s->tx.states.n = 0;
    for (size_t i = 0; i < nf; i++) {
        size_t rest = s->tx.buf.n - pos;
        size_t limit = s->tx.has_resend ? s->tx.resend : SIZE_MAX;
        s->tx.has_resend = false;
        bool lastable = nf == 1 || i == 1;
        bool raw_last = lastable && rest < room && limit >= rest;
        const uint8_t *q = s->tx.buf.n ? s->tx.buf.v + pos : no_bytes;
        bool squeeze = false;
        if (text && nf == 1 && !raw_last) {
            if (s->tx.text_turn < 0)
                s->tx.text_turn = opennmsmodem_tc_turn_compresses(q, rest) ? 1 : 0;
            squeeze = s->tx.text_turn == 1;
        }
        opennmsmodem_bytes data = {0};
        size_t take;
        bool last, compressed = false;
        if (squeeze) {
            opennmsmodem_tc_encoded e = opennmsmodem_tc_fill_frame(q, OPENNMSMODEM_MIN(rest, limit), room, state);
            state = e.end_state;
            last = lastable && e.consumed == rest && e.bytes.n < room;
            compressed = true;
            take = e.consumed;
            data = e.bytes;
        } else if (nf == 2) {
            take = OPENNMSMODEM_MIN(rest, room);
            last = i == 1 && rest == 0;
            opennmsmodem_vec_append(&data, q, take);
        } else {
            take = OPENNMSMODEM_MIN(OPENNMSMODEM_MIN(rest, raw_last ? room - 1 : room), limit);
            last = raw_last;
            opennmsmodem_vec_append(&data, q, take);
        }
        const uint8_t *after = q + take;
        size_t nafter = rest - take;
        uint8_t hint =
            text && s->tx.text_turn == 1 ? opennmsmodem_hf_queue_hint_text(bw, level, after, nafter, state) : opennmsmodem_hf_queue_hint(bw, level, nafter);
        hint_override ho = s->hint_ovr;
        s->hint_ovr = HO_OFF;
        if (ho == HO_MAX)
            hint = OPENNMSMODEM_HF_HINT_MAX;
        else if (ho == HO_TABLE_MINIMUM)
            hint = OPENNMSMODEM_MAX(hint, opennmsmodem_hf_hint_table_minimum(bw, level, text));
        opennmsmodem_hf_control ctrl = {(uint8_t) s->carry.reply_fmt, compressed, hint};
        opennmsmodem_bytes fr = {0};
        opennmsmodem_vec_resize(&fr, flen);
        opennmsmodem_build_frame(flen, data.v, data.n, ctrl, last, (uint8_t) n, s->carry.marker, fr.v);
        opennmsmodem_vec_free(&data);
        opennmsmodem_vec_push(&o.tx.frames, fr);
        opennmsmodem_vec_push(&s->tx.inflight, take);
        opennmsmodem_vec_push(&s->tx.states, state);
        s->tx.final_sent |= last;
        pos += take;
    }
    if (s->tx.final_sent) {
        s->carry.offered = n;
        s->carry.rx_level = n;
    }
    s->fmt = opennmsmodem_hf_format_for_level(bw, level);
    s->has_req_fmt = false;
    s->core.transmitting = true;
    s->link.deadline = OPENNMSMODEM_NO_TIME;
    push_out(s, o);
}

static void ctrl_break(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_ctrl_in *c) {
    uint32_t sl = opennmsmodem_hc_start_level(c->code);
    if (c->code == OPENNMSMODEM_HC_GO_AHEAD || sl != 0 || c->code == OPENNMSMODEM_HC_BREAK)
        s->peer_heard = true;
    if (c->code == OPENNMSMODEM_HC_GO_AHEAD || sl != 0) {
        if (sl != 0) {
            s->next_tx_level = clamped(sl, OPENNMSMODEM_HF_RECORDS);
            s->offered_by_peer = s->next_tx_level;
        }
        if (s->link.disc_now) {
            qrt(s);
            return;
        }
        turn_state t;
        t.answerer_hold = s->hold_from != OPENNMSMODEM_NO_TIME && s->role == OPENNMSMODEM_ANSWERER;
        t.chat = s->cfg.host.chat;
        t.queued = s->tx.buf.n;
        t.since_header_ms = s->hold_from != OPENNMSMODEM_NO_TIME ? (now - s->hold_from) * 1000 / OPENNMSMODEM_SECOND : 0;
        t.kind = s->host_kind;
        t.offered = s->offered_by_peer;
        t.next_tx = s->next_tx_level;
        t.text = opennmsmodem_link_text(&s->link);
        t.last_held = s->last_held;
        hint_override ho;
        size_t held;
        turn_start_kind st = turn_start(s->bw, &t, &ho, &held);
        s->last_held = held;
        switch (st) {
            case TS_HOLD:
                send_ctrl(s, OPENNMSMODEM_HC_BREAK, s->fmt, 0);
                break;
            case TS_IDLE:
                s->link.idle_ticks = 0;
                send_ctrl(s, OPENNMSMODEM_HC_IDLE, s->fmt, 0);
                enter(s, OPENNMSMODEM_HFS_IDLE_SENT);
                break;
            case TS_DATA:
                s->hint_ovr = ho;
                s->level = OPENNMSMODEM_MIN(s->next_tx_level, top_level(s));
                s->upstep_from = s->level;
                s->hold_from = OPENNMSMODEM_NO_TIME;
                enter(s, OPENNMSMODEM_HFS_SENDING);
                transmit(s);
                break;
        }
        return;
    }
    // Both stations want the turn. With chat the answerer yields. Without chat a VARA HF peer keeps asking for the turn
    // in either role and never yields, so this station gives it the turn; the back-off of the repeated BREAK makes one
    // of two such stations hear the other first.
    if (c->code == OPENNMSMODEM_HC_BREAK && (!s->cfg.host.chat || s->role == OPENNMSMODEM_ANSWERER)) {
        grant(s);
        return;
    }
    if (c->code == OPENNMSMODEM_HC_ACK_REQ_0 || c->code == OPENNMSMODEM_HC_ACK_REQ_1)
        first_break_missed(s);
    send_ctrl(s, OPENNMSMODEM_HC_BREAK, OPENNMSMODEM_FMT0, 0);
}

static uint32_t stay_bump(bool has, uint32_t n) {
    return has ? n + 1 : 0;
}

static void ctrl_sending(opennmsmodem_hf_session *s, const opennmsmodem_hf_ctrl_in *c) {
    int top = top_level(s);
    size_t before = s->tx.buf.n;
    int64_t d;
    if (step_of(c->code, &d)) {
        accept_all_report(s);
        int nl = clamped(OPENNMSMODEM_MAX((int64_t) s->level + d, (int64_t) 1), top);
        s->stays = c->code == OPENNMSMODEM_HC_ACK_STAY && s->tx.text_turn != 1 ? stay_bump(s->has_stays, s->stays) : 0;
        s->has_stays = true;
        level_set(s, nl);
    } else if (c->code == OPENNMSMODEM_HC_ACK_SECOND_ONLY) {
        tx_second_only(&s->tx);
        s->has_stays = true;
        s->stays = 0;
        level_set(s, opennmsmodem_hf_step_down(s->bw, s->level));
    } else if (c->code == OPENNMSMODEM_HC_ACK_FIRST_ONLY) {
        tx_first_only(&s->tx);
        s->has_stays = true;
        s->stays = 0;
        level_set(s, opennmsmodem_hf_step_down(s->bw, s->level));
    } else if (c->code == OPENNMSMODEM_HC_NACK || c->code == OPENNMSMODEM_HC_NACK_MISSED) {
        s->tx.inflight.n = 0;
        size_t n = step_count(c->code, s->upsteps, s->level);
        int nl = step_down_n(s->bw, s->level, n);
        s->has_stays = true;
        s->stays = 0;
        if (c->code == OPENNMSMODEM_HC_NACK_MISSED)
            s->fmt = opennmsmodem_fmt_more_robust(s->fmt);
        level_set(s, nl);
    } else if (c->code == OPENNMSMODEM_HC_BREAK || c->code == OPENNMSMODEM_HC_IDLE) {
        accept_all_report(s);
        opennmsmodem_link_turn_quit(&s->link, &s->tx.buf);
        if (wants_qrt(s))
            qrt(s);
        else if (c->code == OPENNMSMODEM_HC_BREAK)
            grant(s);
        else
            answer_idle(s);
        return;
    } else if (c->code == OPENNMSMODEM_HC_ACK_REQ_0 || c->code == OPENNMSMODEM_HC_ACK_REQ_1) {
        resend_last(s);
        return;
    } else {
        return;
    }
    if ((c->code == OPENNMSMODEM_HC_ACK_SECOND_ONLY || c->code == OPENNMSMODEM_HC_ACK_FIRST_ONLY) && s->tx.buf.n != before) {
        opennmsmodem_host_event e = opennmsmodem_host_event_make(OPENNMSMODEM_HE_BUFFER);
        e.count = opennmsmodem_hf_session_buffered(s);
        host(s, e);
    }
    if (s->link.disc_now)
        qrt(s);
    else
        transmit(s);
}

static void ctrl_receiving(opennmsmodem_hf_session *s, const opennmsmodem_hf_ctrl_in *c) {
    if ((c->code == OPENNMSMODEM_HC_ACK_REQ_0 || c->code == OPENNMSMODEM_HC_ACK_REQ_1) && c->code == ack_req(s)) {
        for (size_t i = 0; i < nframes(s); i++)
            opennmsmodem_adapt_frame_lost(&s->adapt, s->level);
        size_t n = step_count(OPENNMSMODEM_HC_NACK_MISSED, s->upsteps, s->level);
        int nl = step_down_n(s->bw, s->level, n);
        s->alt = !s->alt;
        s->has_stays = true;
        s->stays = 0;
        level_set(s, nl);
        fallback_below(s, s->prev_level);
        send_ctrl(s, OPENNMSMODEM_HC_NACK_MISSED, opennmsmodem_fmt_more_robust(s->fmt), 0);
        announce(s);
    } else if (c->code == OPENNMSMODEM_HC_ACK_REQ_0 || c->code == OPENNMSMODEM_HC_ACK_REQ_1 || c->code == OPENNMSMODEM_HC_BREAK) {
        resend_last(s);
    } else if (c->code == OPENNMSMODEM_HC_IDLE) {
        answer_idle(s);
    }
}

void opennmsmodem_hf_session_on_ctrl(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_ctrl_in *c) {
    if (s->core.transmitting || !accepts_code(s, c->code))
        return;
    // A refused header does not keep the call alive: the header phase ends WATCHDOG_LINKED after the answer at most.
    if (!(s->state == OPENNMSMODEM_HFS_HEADER_SENT && c->code == OPENNMSMODEM_HC_NACK))
        feed_watchdog(s, now);
    // Anything but a repeated acknowledgement request during the first BREAK shows that the caller takes this
    // station's replies (first_break_missed()).
    bool ack_req_code = c->code == OPENNMSMODEM_HC_ACK_REQ_0 || c->code == OPENNMSMODEM_HC_ACK_REQ_1;
    if (s->connected && !(s->state == OPENNMSMODEM_HFS_BREAK && ack_req_code))
        s->peer_heard = true;
    s->link.idle_timer = OPENNMSMODEM_NO_TIME;
    float snr;
    opennmsmodem_fmt fmt = opennmsmodem_reply_format_update(&s->ctrl_snr, c->snr_norm, c->hits, c->fmt, &snr);
    s->carry.ctrl_snr_held = snr;
    s->carry.snr_ref_db = (double) snr;
    s->carry.reply_fmt = fmt;
    if (c->code == OPENNMSMODEM_HC_QRT || c->code == OPENNMSMODEM_HC_QRT_NO_CWID) {
        close_(s, c->code == OPENNMSMODEM_HC_QRT ? QRT_CWID_BLANKS[c->fmt] : 0);
        return;
    }
    if (s->link.disc_now && s->state != OPENNMSMODEM_HFS_LISTEN && s->state != OPENNMSMODEM_HFS_CALLING) {
        if (s->state == OPENNMSMODEM_HFS_SENDING) {
            switch (c->code) {
                case OPENNMSMODEM_HC_ACK_STAY:
                case OPENNMSMODEM_HC_ACK_UP2:
                case OPENNMSMODEM_HC_ACK_DOWN:
                case OPENNMSMODEM_HC_ACK_UP1:
                case OPENNMSMODEM_HC_ACK_UP3:
                case OPENNMSMODEM_HC_ACK_UP4:
                case OPENNMSMODEM_HC_BREAK: {
                    size_t left[4];
                    tx_accept_all(&s->tx, left);
                    break;
                }
                case OPENNMSMODEM_HC_ACK_SECOND_ONLY:
                    tx_second_only(&s->tx);
                    break;
                case OPENNMSMODEM_HC_ACK_FIRST_ONLY:
                    tx_first_only(&s->tx);
                    break;
                default:
                    break;
            }
        }
        qrt(s);
        return;
    }
    if (s->state == OPENNMSMODEM_HFS_HEADER_SENT || s->state == OPENNMSMODEM_HFS_SENDING) {
        s->alt = !s->alt;
        if (!s->has_req_fmt)
            opennmsmodem_hf_timing_ack(&s->carry.timing, s->level, ticks_since_tx(s, c));
    }
    bool measured = false;
    if (s->state == OPENNMSMODEM_HFS_CALLING)
        measured = true;
    else if (s->state == OPENNMSMODEM_HFS_BREAK)
        measured = c->code == OPENNMSMODEM_HC_GO_AHEAD || opennmsmodem_hc_start_level(c->code) != 0;
    else if (s->state == OPENNMSMODEM_HFS_IDLE_SENT)
        measured = c->code == OPENNMSMODEM_HC_NO_TRAFFIC;
    if (measured)
        opennmsmodem_hf_timing_ctrl(&s->carry.timing, ticks_since_tx(s, c), s->state == OPENNMSMODEM_HFS_CALLING);
    switch (s->state) {
        case OPENNMSMODEM_HFS_LISTEN:
            on_request(s, now, c);
            break;
        case OPENNMSMODEM_HFS_ANSWERING:
            ctrl_answering(s, now, c);
            break;
        case OPENNMSMODEM_HFS_CALLING:
            on_reply(s, c);
            break;
        case OPENNMSMODEM_HFS_HEADER_SENT:
            ctrl_header_sent(s, now, c);
            break;
        case OPENNMSMODEM_HFS_RECEIVING:
            ctrl_receiving(s, c);
            break;
        case OPENNMSMODEM_HFS_BREAK:
            ctrl_break(s, now, c);
            break;
        case OPENNMSMODEM_HFS_SENDING:
            ctrl_sending(s, c);
            break;
        case OPENNMSMODEM_HFS_IDLE_SENT:
            if (c->code == OPENNMSMODEM_HC_NO_TRAFFIC && s->tx.buf.n == 0) {
                s->link.idle_timer = now + OPENNMSMODEM_IDLE_POLL;
                enter(s, OPENNMSMODEM_HFS_IDLE);
            } else if (c->code == OPENNMSMODEM_HC_NO_TRAFFIC) {
                take_turn(s);
            } else if (c->code == OPENNMSMODEM_HC_BREAK) {
                grant(s);
            } else {
                resend_last(s);
            }
            break;
        case OPENNMSMODEM_HFS_FQ_WAIT:
            resend_last(s);
            break;
        case OPENNMSMODEM_HFS_IDLE:
            if (c->code == OPENNMSMODEM_HC_BREAK) {
                grant(s);
            } else if (c->code == OPENNMSMODEM_HC_IDLE) {
                s->fmt = OPENNMSMODEM_FMT0;
                answer_idle(s);
            }
            break;
        default:
            break;
    }
}

static void reply(opennmsmodem_hf_session *s, uint32_t code, int nl) {
    int old = s->level;
    if (code == OPENNMSMODEM_HC_ACK_STAY) {
        s->stays = s->link.has_turn_compressed && s->link.turn_compressed ? 0 : stay_bump(s->has_stays, s->stays);
        s->has_stays = true;
    } else if (nl != old || code == OPENNMSMODEM_HC_NACK || code == OPENNMSMODEM_HC_ACK_SECOND_ONLY || code == OPENNMSMODEM_HC_ACK_FIRST_ONLY ||
               code == OPENNMSMODEM_HC_NACK_MISSED) {
        s->has_stays = true;
        s->stays = 0;
    }
    level_set(s, nl);
    if (code == OPENNMSMODEM_HC_NACK)
        fallback_below(s, old);
    else
        s->nfallback = 0;
    if (code != OPENNMSMODEM_HC_BREAK && code != OPENNMSMODEM_HC_IDLE)
        s->alt = !s->alt;
    send_ctrl(s, code, s->fmt, 0);
}

typedef struct {
    bool good;
    opennmsmodem_hf_parsed meta;
    opennmsmodem_bytes data;
} good_t;

static void parse_frames(opennmsmodem_hf_session *s, const opennmsmodem_hf_data_in *d, good_t *g) {
    for (size_t i = 0; i < d->nframes; i++) {
        memset(&g[i], 0, sizeof g[i]);
        const opennmsmodem_hf_frame_in *f = &d->frames[i];
        opennmsmodem_hf_parsed p;
        if (!f->ok || !opennmsmodem_hf_parse(f->bytes, f->n, s->carry.marker, &p) || !p.has_data)
            continue;
        if (!opennmsmodem_link_inflate(&s->link, i == 1, p.ctrl.compressed, p.data, p.ndata, &g[i].data)) {
            opennmsmodem_vec_free(&g[i].data);
            continue;
        }
        g[i].good = true;
        g[i].meta = p;
    }
}

static bool rx_stats(opennmsmodem_hf_session *s, const opennmsmodem_hf_data_in *d, const bool *ok, int level, double *out) {
    bool has = false;
    for (size_t i = 0; i < d->nframes; i++) {
        if (!ok[i])
            continue;
        *out = trend_push(&s->trend, d->frames[i].snr_db);
        has = true;
        opennmsmodem_adapt_frame_ok(&s->adapt, level);
        if (i + 1 == d->nframes) {
            opennmsmodem_host_event e = opennmsmodem_host_event_make(OPENNMSMODEM_HE_SN);
            e.sn = d->frames[i].snr_db;
            host(s, e);
        }
    }
    return has;
}

static void end_turn(opennmsmodem_hf_session *s, const opennmsmodem_hf_parsed *lastf, bool fq) {
    s->next_tx_level = clamped(lastf->has_next_level ? lastf->next_level : 1, top_level(s));
    s->offered_by_peer = s->next_tx_level;
    // With chat on, an idle end of turn sends IDLE. The "idle-data" experiment also sends IDLE when data is queued.
    bool chat_idle = s->cfg.host.chat && (s->tx.buf.n == 0 || exp_break_is("idle-data"));
    uint32_t code = chat_idle ? OPENNMSMODEM_HC_IDLE : OPENNMSMODEM_HC_BREAK;
    if (code == OPENNMSMODEM_HC_IDLE)
        s->link.idle_ticks = 0;
    if (wants_qrt(s)) {
        qrt(s);
        return;
    }
    reply(s, code, s->level);
    enter(s, code == OPENNMSMODEM_HC_BREAK ? (fq ? OPENNMSMODEM_HFS_FQ_WAIT : OPENNMSMODEM_HFS_BREAK) : OPENNMSMODEM_HFS_IDLE_SENT);
}

// Answers a receive that was not stored with a NACK at a lower level.
static void nack_frame(opennmsmodem_hf_session *s, int l) {
    opennmsmodem_adapt_frame_lost(&s->adapt, l);
    size_t n = step_count(OPENNMSMODEM_HC_NACK, s->upsteps, l);
    s->level = l;
    reply(s, OPENNMSMODEM_HC_NACK, step_down_n(s->bw, l, n));
    announce(s);
}

static void ack_data(opennmsmodem_hf_session *s, double snr, uint8_t hint, const bool *ok, size_t nok) {
    int l = s->level;
    bool two = nok == 2;
    if ((two && ok[0] && !ok[1]) || (!two && two_frames(s))) {
        opennmsmodem_adapt_frame_lost(&s->adapt, l);
        reply(s, OPENNMSMODEM_HC_ACK_FIRST_ONLY, opennmsmodem_hf_step_down(s->bw, l));
    } else {
        bool complete = nok >= nframes(s);
        for (size_t i = 0; i < nok; i++)
            complete = complete && ok[i];
        opennmsmodem_margins m;
        opennmsmodem_adapt_margins(&s->adapt, snr, l, m);
        opennmsmodem_decision d = opennmsmodem_ack_decision(s->bw, l, m, hint, complete, max_level(s));
        if (d.stay_reset)
            s->has_stays = false;
        reply(s, d.code, d.level);
    }
    if (s->link.disc_now)
        s->link.deadline = OPENNMSMODEM_NO_TIME;
    announce(s);
}

void opennmsmodem_hf_session_on_data(opennmsmodem_hf_session *s, opennmsmodem_time now, const opennmsmodem_hf_data_in *d) {
    if (s->core.transmitting || d->nframes == 0)
        return;
    if (s->state == OPENNMSMODEM_HFS_ANSWERING) {
        feed_watchdog(s, now);
        on_header(s, now, d);
        return;
    }
    if (s->state != OPENNMSMODEM_HFS_RECEIVING || d->t_end < s->core.tx_end)
        return;
    feed_watchdog(s, now);
    if (s->link.disc_now) {
        qrt(s);
        return;
    }
    s->host_since_rx.n = 0;
    s->last_held = 0;
    int l = d->level;
    s->carry.rx_level = l;
    bool two = d->nframes == 2;
    good_t g[2] = {{0}};
    parse_frames(s, d, g);
    if (g[0].good && !s->link.has_turn_compressed) {
        s->link.has_turn_compressed = true;
        s->link.turn_compressed = g[0].meta.ctrl.compressed;
    }
    bool ok[2] = {g[0].good, d->nframes > 1 && g[1].good};
    double snr = 0.0;
    bool has_s = rx_stats(s, d, ok, l, &snr);
    if (two && !ok[0])
        opennmsmodem_adapt_frame_lost(&s->adapt, l);
    if (has_s)
        s->carry.snr_ref_db = snr;
    int newest = -1;
    for (int i = (int) d->nframes - 1; i >= 0; i--)
        if (g[i].good) {
            newest = i;
            break;
        }
    if (newest < 0 || !has_s) {
        nack_frame(s, l);
        goto done;
    }
    opennmsmodem_hf_parsed lastf = g[newest].meta;
    bool fq_data = g[newest].data.n == 3 && !memcmp(g[newest].data.v, "FQ\r", 3);
    s->fmt = opennmsmodem_fmt_from_bits(lastf.ctrl.reply);
    size_t skip = opennmsmodem_hf_payload_len(s->bw, l);
    for (size_t i = 0; i < d->nframes; i++)
        if (g[i].good) {
            opennmsmodem_blocks out = {0};
            switch (opennmsmodem_link_deliver(&s->link, g[i].data.v, g[i].data.n, i == 1 && !ok[0] ? skip : 0, &out)) {
                case OPENNMSMODEM_DELIVER_REORDER_FULL:
                    host(s, opennmsmodem_host_event_log("receive reordering buffer full: frame not acknowledged"));
                    ok[i] = false;
                    break;
                case OPENNMSMODEM_DELIVER_FILE_CORRUPT:
                    host(s, opennmsmodem_host_event_log("files transfer cancelled: a chunk could not be decoded"));
                    break;
                default:
                    break;
            }
            for (size_t k = 0; k < out.n; k++) {
                opennmsmodem_host_event e = opennmsmodem_host_event_make(OPENNMSMODEM_HE_DATA);
                e.data = out.v[k];
                host(s, e);
            }
            opennmsmodem_vec_free(&out);
        }
    if (!ok[0] && !ok[1]) {
        nack_frame(s, l);
        goto done;
    }
    s->level = l;
    bool all = ok[0] && (d->nframes < 2 || ok[1]);
    if (lastf.last && all && (two || !two_frames(s))) {
        bool fq = !two && !two_frames(s) && !lastf.full && fq_data;
        end_turn(s, &lastf, fq);
    } else {
        ack_data(s, snr, lastf.ctrl.hint, ok, d->nframes);
    }
done:
    opennmsmodem_vec_free(&g[0].data);
    if (d->nframes > 1)
        opennmsmodem_vec_free(&g[1].data);
}

// Broadcast.

#define PERSIST_TICK (OPENNMSMODEM_SECOND / 5)
#define DCD_HOLD (OPENNMSMODEM_SECOND / 5)

typedef struct {
    opennmsmodem_kiss_cmd cmd;
    opennmsmodem_bytes data;
} bc_item;

typedef enum { PH_IDLE, PH_TX, PH_RX } bc_phase;

struct opennmsmodem_hf_broadcast {
    double persistence;
    bool ignore_dcd, kiss_rx, cq_rx;
    OPENNMSMODEM_VEC(bc_item) queue;
    size_t queued;
    bool has_cq;
    uint8_t cq[8];
    bc_phase phase;
    int rx_level;
    opennmsmodem_time rx_until;
    opennmsmodem_reassembler reasm;
    opennmsmodem_time last_busy;
    opennmsmodem_time next_try;
    opennmsmodem_xorshift rng;
    OPENNMSMODEM_VEC(opennmsmodem_bc_event) out;
    size_t head;
};

void opennmsmodem_bc_event_free(opennmsmodem_bc_event *e) {
    if (e->kind == OPENNMSMODEM_BCE_SEND)
        opennmsmodem_blocks_free(&e->plan.frames);
    else if (e->kind == OPENNMSMODEM_BCE_KISS)
        opennmsmodem_vec_free(&e->data);
}

opennmsmodem_time opennmsmodem_hf_broadcast_window(int level) {
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(OPENNMSMODEM_KISS_BW, level);
    double lead = (double) opennmsmodem_hfl_lead_in(l) * opennmsmodem_hfl_symbol_period(l);
    return (opennmsmodem_time) ((4.0 * lead + opennmsmodem_hfl_airtime(l)) * (double) OPENNMSMODEM_SECOND);
}

opennmsmodem_hf_broadcast *opennmsmodem_hf_broadcast_new(uint64_t seed) {
    opennmsmodem_hf_broadcast *b = opennmsmodem_calloc(1, sizeof *b);
    b->persistence = OPENNMSMODEM_BC_DEFAULT_PERSISTENCE;
    b->phase = PH_IDLE;
    opennmsmodem_reassembler_init(&b->reasm, OPENNMSMODEM_KISS_HF_CRC_MASK);
    b->last_busy = OPENNMSMODEM_NO_TIME;
    b->rng = opennmsmodem_xorshift_new(seed);
    return b;
}

void opennmsmodem_hf_broadcast_free(opennmsmodem_hf_broadcast *b) {
    if (!b)
        return;
    for (size_t i = 0; i < b->queue.n; i++)
        opennmsmodem_vec_free(&b->queue.v[i].data);
    opennmsmodem_vec_free(&b->queue);
    for (size_t i = b->head; i < b->out.n; i++)
        opennmsmodem_bc_event_free(&b->out.v[i]);
    opennmsmodem_vec_free(&b->out);
    opennmsmodem_reassembler_free(&b->reasm);
    opennmsmodem_free(b);
}

static void bc_push(opennmsmodem_hf_broadcast *b, opennmsmodem_bc_event e) {
    opennmsmodem_vec_push(&b->out, e);
}

static void bc_simple(opennmsmodem_hf_broadcast *b, opennmsmodem_bce_kind k) {
    opennmsmodem_bc_event e;
    memset(&e, 0, sizeof e);
    e.kind = k;
    bc_push(b, e);
}

bool opennmsmodem_hf_broadcast_pop(opennmsmodem_hf_broadcast *b, opennmsmodem_bc_event *out) {
    if (b->head >= b->out.n) {
        b->out.n = b->head = 0;
        return false;
    }
    *out = b->out.v[b->head++];
    if (b->head == b->out.n)
        b->out.n = b->head = 0;
    return true;
}

bool opennmsmodem_hf_broadcast_idle(const opennmsmodem_hf_broadcast *b) {
    return b->phase == PH_IDLE && !b->has_cq;
}

void opennmsmodem_hf_broadcast_set_persistence(opennmsmodem_hf_broadcast *b, double p) {
    b->persistence = p;
}

void opennmsmodem_hf_broadcast_set_ignore_dcd(opennmsmodem_hf_broadcast *b, bool on) {
    b->ignore_dcd = on;
}

void opennmsmodem_hf_broadcast_set_kiss_rx(opennmsmodem_hf_broadcast *b, bool on) {
    b->kiss_rx = on;
}

bool opennmsmodem_hf_broadcast_kiss_rx(const opennmsmodem_hf_broadcast *b) {
    return b->kiss_rx;
}

void opennmsmodem_hf_broadcast_set_cq_rx(opennmsmodem_hf_broadcast *b, bool on) {
    b->cq_rx = on;
}

bool opennmsmodem_hf_broadcast_kiss(opennmsmodem_hf_broadcast *b, opennmsmodem_kiss_cmd cmd, const uint8_t *data, size_t n) {
    if (b->queued + n > OPENNMSMODEM_KISS_MAX_QUEUED_BYTES)
        return false;
    b->queued += n;
    bc_item it = {cmd, {0}};
    opennmsmodem_vec_append(&it.data, data, n);
    opennmsmodem_vec_push(&b->queue, it);
    return true;
}

bool opennmsmodem_hf_broadcast_cq_frame(opennmsmodem_hf_broadcast *b, const char *call, opennmsmodem_bw bw) {
    uint8_t f[8];
    if (!opennmsmodem_hf_broadcast_idle(b) || !opennmsmodem_cq_frame(call, bw, f))
        return false;
    memcpy(b->cq, f, 8);
    b->has_cq = true;
    return true;
}

static void bc_start(opennmsmodem_hf_broadcast *b, opennmsmodem_bc_plan p) {
    b->phase = PH_TX;
    bc_simple(b, OPENNMSMODEM_BCE_PENDING);
    opennmsmodem_bc_event e;
    memset(&e, 0, sizeof e);
    e.kind = OPENNMSMODEM_BCE_SEND;
    e.plan = p;
    bc_push(b, e);
}

static void bc_end_rx(opennmsmodem_hf_broadcast *b) {
    b->phase = PH_IDLE;
    opennmsmodem_reassembler_reset(&b->reasm);
    opennmsmodem_bc_event e;
    memset(&e, 0, sizeof e);
    e.kind = OPENNMSMODEM_BCE_EXPECT;
    e.level = 0;
    bc_push(b, e);
}

void opennmsmodem_hf_broadcast_poll(opennmsmodem_hf_broadcast *b, opennmsmodem_time now, const opennmsmodem_bc_ctx *ctx) {
    if (ctx->busy)
        b->last_busy = now;
    if (b->phase == PH_RX && now >= b->rx_until)
        bc_end_rx(b);
    if (b->phase != PH_IDLE || !ctx->idle)
        return;
    if (b->has_cq) {
        b->has_cq = false;
        opennmsmodem_bc_plan p = {OPENNMSMODEM_HC_CQ, OPENNMSMODEM_CQ_RECORD, {0}};
        opennmsmodem_bytes f = {0};
        opennmsmodem_vec_append(&f, b->cq, 8);
        opennmsmodem_vec_push(&p.frames, f);
        bc_start(b, p);
        return;
    }
    if (b->queue.n == 0 || now < b->next_try)
        return;
    if (!b->ignore_dcd) {
        if (ctx->busy || (b->last_busy != OPENNMSMODEM_NO_TIME && now < b->last_busy + DCD_HOLD))
            return;
        if (b->persistence < opennmsmodem_xorshift_uniform(&b->rng)) {
            b->next_try = now + PERSIST_TICK;
            return;
        }
    }
    while (b->queue.n > 0) {
        bc_item it = b->queue.v[0];
        opennmsmodem_vec_drain_front(&b->queue, 1);
        b->queued -= it.data.n;
        opennmsmodem_kiss_buffer kb;
        opennmsmodem_blocks fields = {0};
        int level = 0;
        bool ok = opennmsmodem_kiss_encode(it.cmd, it.data.v, it.data.n, &kb) == OPENNMSMODEM_AX25_OK &&
                  opennmsmodem_kiss_fragments(&kb, &level, &fields) == OPENNMSMODEM_AX25_OK;
        opennmsmodem_vec_free(&kb.bytes);
        opennmsmodem_vec_free(&it.data);
        if (!ok) {
            opennmsmodem_blocks_free(&fields);
            continue;
        }
        opennmsmodem_bc_plan p = {opennmsmodem_kiss_code_for_level(level), level, {0}};
        for (size_t i = 0; i < fields.n; i++) {
            size_t q = ctx->queued > fields.v[i].n ? ctx->queued - fields.v[i].n : 0;
            uint8_t hint = opennmsmodem_hf_queue_hint(OPENNMSMODEM_KISS_BW, level, q);
            opennmsmodem_hf_control c = {(uint8_t) ctx->reply, false, hint};
            opennmsmodem_bytes fr = {0};
            opennmsmodem_kiss_frame(fields.v[i].v, fields.v[i].n, level, c, ctx->marker, &fr);
            opennmsmodem_vec_push(&p.frames, fr);
        }
        opennmsmodem_blocks_free(&fields);
        bc_start(b, p);
        return;
    }
}

void opennmsmodem_hf_broadcast_tx_done(opennmsmodem_hf_broadcast *b) {
    if (b->phase == PH_TX) {
        b->phase = PH_IDLE;
        bc_simple(b, OPENNMSMODEM_BCE_CANCEL_PENDING);
    }
}

bool opennmsmodem_hf_broadcast_on_ctrl(opennmsmodem_hf_broadcast *b, uint32_t code, opennmsmodem_time t_end) {
    if (b->phase != PH_IDLE)
        return false;
    int level = opennmsmodem_kiss_level_for_code(code);
    if (level != 0) {
        if (!b->kiss_rx)
            return false;
    } else if (code == OPENNMSMODEM_HC_CQ && b->cq_rx) {
        level = OPENNMSMODEM_CQ_RECORD;
    } else {
        return false;
    }
    opennmsmodem_reassembler_reset(&b->reasm);
    b->phase = PH_RX;
    b->rx_level = level;
    b->rx_until = t_end + opennmsmodem_hf_broadcast_window(level);
    opennmsmodem_bc_event e;
    memset(&e, 0, sizeof e);
    e.kind = OPENNMSMODEM_BCE_EXPECT;
    e.level = level;
    bc_push(b, e);
    return true;
}

void opennmsmodem_hf_broadcast_on_frame(opennmsmodem_hf_broadcast *b, int level, const uint8_t *bytes, size_t n, double snr_db, opennmsmodem_time t_end) {
    if (b->phase != PH_RX || level != b->rx_level)
        return;
    opennmsmodem_bc_event e;
    memset(&e, 0, sizeof e);
    e.kind = OPENNMSMODEM_BCE_SN;
    e.sn = snr_db;
    bc_push(b, e);
    if (level == OPENNMSMODEM_CQ_RECORD) {
        opennmsmodem_bc_event c;
        memset(&c, 0, sizeof c);
        if (opennmsmodem_cq_parse(bytes, n, &c.cq)) {
            c.kind = OPENNMSMODEM_BCE_CQ;
            bc_push(b, c);
        }
        bc_end_rx(b);
        return;
    }
    opennmsmodem_bytes buf = {0};
    switch (opennmsmodem_reassembler_push(&b->reasm, bytes, n, level, &buf)) {
        case OPENNMSMODEM_PUSH_MORE:
            b->rx_until = t_end + opennmsmodem_hf_broadcast_window(level);
            break;
        case OPENNMSMODEM_PUSH_DONE: {
            opennmsmodem_bc_event k;
            memset(&k, 0, sizeof k);
            if (opennmsmodem_kiss_decode(buf.v, buf.n, &k.cmd, &k.data)) {
                k.kind = OPENNMSMODEM_BCE_KISS;
                bc_push(b, k);
            } else {
                opennmsmodem_vec_free(&k.data);
            }
            bc_end_rx(b);
            break;
        }
        case OPENNMSMODEM_PUSH_DROPPED:
            break;
    }
    opennmsmodem_vec_free(&buf);
}
