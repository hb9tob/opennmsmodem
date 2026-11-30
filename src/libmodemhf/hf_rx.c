/// @file hf_rx.c
/// @brief HF receiver: front end, AFC, control detection, frame engines and transmission assembly.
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

#include "hf_rx.h"

#include "hf_rx_int.h"

// Seconds of 3 kHz baseband kept by a receiver (a track holds up to twice this before it is trimmed). A build for a small device
// may define OPENNMSMODEM_HF_BUF_SECONDS lower, down to the longest frame plus the search margin.
#ifndef OPENNMSMODEM_HF_BUF_SECONDS
#define OPENNMSMODEM_HF_BUF_SECONDS 24.0
#endif
#define BUF_SECONDS OPENNMSMODEM_HF_BUF_SECONDS
#define SEARCH_HZ_LINKED 30.0
#define SEARCH_HZ_UNLINKED 117.0
#define GRACE ((int64_t) (0.04 * OPENNMSMODEM_FS3))
#define CONFIRM_GAP 8
#define CONFIRM_GAP_PSK 48
#define CONFIRM_LEN 60
#define CONFIRM_WINDOWS 10
#define FRAME2_LOOKAHEAD (3 * 32 + 16)
#define NHYP 3

struct opennmsmodem_hfrx {
    opennmsmodem_bw bw;
    opennmsmodem_frontend *fe;
    opennmsmodem_track buf;
    double afc_hz, ph;
    bool linked, ctrl_afc, confirm_end;
    opennmsmodem_hf_engine *engines[OPENNMSMODEM_HF_RECORDS + 1];
    opennmsmodem_assembly asm_;
    opennmsmodem_muted muted;
    opennmsmodem_hf_ctrldet *ctrl;
    opennmsmodem_hf_framedec dec;
    opennmsmodem_ofdm_stft *stfts[NHYP];
    opennmsmodem_hfrx_stats stats;
    opennmsmodem_cpxv b3;
    opennmsmodem_hfdets dets;
    opennmsmodem_ctrl_dets cdets;
};

static double search_hz(const opennmsmodem_hfrx *rx) {
    return rx->linked ? SEARCH_HZ_LINKED : SEARCH_HZ_UNLINKED;
}

static double lead_samples(const opennmsmodem_hfrx *rx, int record) {
    const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(rx->bw, record);
    return (double) opennmsmodem_hfl_lead_in(l) * opennmsmodem_hfl_symbol_period(l) * OPENNMSMODEM_FS3;
}

static int64_t max_extra(const opennmsmodem_hfrx *rx, int record) {
    const opennmsmodem_hf_engine *e0 = rx->engines[record];
    opennmsmodem_waveform k0 = opennmsmodem_hf_level_get(rx->bw, record)->wf;
    int64_t ext = 0;
    for (int r = 1; r <= OPENNMSMODEM_HF_RECORDS; r++) {
        const opennmsmodem_hf_engine *e = rx->engines[r];
        if (!e)
            continue;
        double lead = opennmsmodem_hf_level_get(rx->bw, r)->wf == k0 ? lead_samples(rx, r) - lead_samples(rx, record) : lead_samples(rx, r);
        int64_t v = (int64_t) ((double) opennmsmodem_hf_engine_span(e) + (double) opennmsmodem_hf_engine_tail(e) + lead -
                               (double) opennmsmodem_hf_engine_span(e0) - (double) opennmsmodem_hf_engine_tail(e0));
        if (v > ext)
            ext = v;
    }
    return ext;
}

static double percentile_sorted(const double *p, size_t n, double q) {
    double pos = q / 100.0 * (double) (n - 1);
    size_t i = (size_t) floor(pos);
    double f = pos - (double) i;
    return i + 1 < n ? p[i] * (1.0 - f) + p[i + 1] * f : p[i];
}

double opennmsmodem_hfrx_noise_floor(const opennmsmodem_hfrx *rx) {
    opennmsmodem_f64v p = {0};
    double v = 0.0;
    if (opennmsmodem_muted_quiet_blocks(&rx->muted, &rx->buf, OPENNMSMODEM_FS3, 30, &p) && p.n > 0)
        v = percentile_sorted(p.v, p.n, 5.0);
    opennmsmodem_vec_free(&p);
    return v;
}

// Assembly callbacks.

static const opennmsmodem_track *op_track(void *p) {
    return &((opennmsmodem_hfrx *) p)->buf;
}

static bool op_has(void *p, int record) {
    return ((opennmsmodem_hfrx *) p)->engines[record] != NULL;
}

static int64_t op_span(void *p, int record) {
    opennmsmodem_hfrx *rx = p;
    return rx->engines[record] ? opennmsmodem_hf_engine_span(rx->engines[record]) : 0;
}

static bool op_decode(void *p, int record, int64_t t, size_t index, int hk, int64_t hd, double hf, opennmsmodem_rxframe *out) {
    opennmsmodem_hfrx *rx = p;
    opennmsmodem_hf_engine *e = rx->engines[record];
    if (!e)
        return false;
    if (!opennmsmodem_hf_engine_decode(e, &rx->buf, &rx->dec, t, index, hk, hd, hf, out))
        return false;
    rx->stats.decode.decodes++;
    if (out->ok)
        rx->stats.decode.crc_ok++;
    out->afc_hz = rx->afc_hz;
    out->missing = false;
    return true;
}

static bool op_pairs(void *p, const opennmsmodem_pending *cur, int record) {
    (void) record;
    opennmsmodem_hfrx *rx = p;
    return cur->f[0].ok || rx->asm_.nframes == 2 || cur->two;
}

static int64_t op_frame1_end(void *p, const opennmsmodem_pending *cur) {
    (void) p;
    return cur->w_t1_end;
}

static bool op_holds(void *p, const opennmsmodem_pending *cur, int64_t t) {
    opennmsmodem_hfrx *rx = p;
    return opennmsmodem_track_end(&rx->buf) < cur->w_deadline && t < cur->w_deadline;
}

static bool op_lost(void *p, int record, int64_t back, int64_t t, int64_t span, opennmsmodem_rxframe *out) {
    (void) span;
    opennmsmodem_hfrx *rx = p;
    if (!rx->asm_.has_tx_end48)
        return false;
    double te = (double) rx->asm_.tx_end48 / (double) OPENNMSMODEM_FE_DEC;
    if (!((double) back >= te + lead_samples(rx, record) - 16.0))
        return false;
    memset(out, 0, sizeof *out);
    out->record = record;
    out->t = back;
    out->t_end = t;
    out->afc_hz = rx->afc_hz;
    out->missing = true;
    return true;
}

static bool op_settled(void *p, const opennmsmodem_rxframe *r) {
    opennmsmodem_hfrx *rx = p;
    return r->ok && rx->asm_.nframes == 1 && !rx->confirm_end;
}

static void op_wait(void *p, int record, const opennmsmodem_rxframe *r, int hk, int64_t hd, double hf, opennmsmodem_pending *cur) {
    opennmsmodem_hfrx *rx = p;
    const opennmsmodem_hf_engine *e = rx->engines[record];
    int64_t span = opennmsmodem_hf_engine_span(e), tail = opennmsmodem_hf_engine_tail(e);
    bool psk = opennmsmodem_hf_engine_wf(e) == OPENNMSMODEM_WF_PSK;
    int64_t t = r->t;
    size_t nframes = rx->asm_.nframes;
    int64_t body = nframes == 2 ? 2 * span : span;
    cur->w_deadline = t + body + tail + GRACE + (r->ok ? 0 : max_extra(rx, record));
    cur->w_confirm = r->ok && nframes == 1 && rx->confirm_end;
    if (cur->w_confirm) {
        int64_t g = psk ? CONFIRM_GAP_PSK : CONFIRM_GAP;
        cur->w_ca = r->t_end + g;
        cur->w_cb = r->t_end + g + CONFIRM_WINDOWS * CONFIRM_LEN;
    }
    cur->w_t1_end = t + span;
    cur->w_hint_kind = hk;
    cur->w_hint_d = hd;
    cur->w_hint_fh = hf;
}

static size_t op_expected(void *p, const opennmsmodem_pending *cur) {
    (void) cur;
    return ((opennmsmodem_hfrx *) p)->asm_.nframes;
}

static void op_finished(void *p, const opennmsmodem_rxframe *f, size_t nf) {
    opennmsmodem_hfrx *rx = p;
    double s = 0.0;
    size_t n = 0;
    for (size_t i = 0; i < nf; i++)
        if (f[i].ok) {
            s += f[i].afc_res;
            n++;
        }
    if (n > 0) {
        double res = s / (double) n;
        rx->afc_hz += rx->linked ? res / 2.0 : res;
    }
    rx->stats.tx++;
}

static const opennmsmodem_asm_ops OPS = {
    .pair_tol = 8,
    .emit_bad = true,
    .close_on_miss = false,
    .lost_needs_ok = false,
    .track = op_track,
    .has = op_has,
    .span = op_span,
    .decode = op_decode,
    .pairs = op_pairs,
    .frame1_end = op_frame1_end,
    .lost = op_lost,
    .wait = op_wait,
    .expected_frames = op_expected,
    .finished = op_finished,
    .holds = op_holds,
    .keep = NULL,
    .settled = op_settled,
};

// Receiver.

opennmsmodem_hfrx *opennmsmodem_hfrx_new(opennmsmodem_bw bw, const int *records, size_t nrec, size_t nframes, const opennmsmodem_ctrl_entry *ctrl,
                                         size_t nctrl) {
    opennmsmodem_hfrx *rx = opennmsmodem_calloc(1, sizeof *rx);
    rx->bw = bw;
    rx->fe = opennmsmodem_frontend_new();
    opennmsmodem_track_init(&rx->buf, sizeof(cpx), (size_t) (BUF_SECONDS * OPENNMSMODEM_FS3));
    rx->ctrl_afc = true;
    rx->confirm_end = true;
    opennmsmodem_assembly_init(&rx->asm_, nframes);
    if (ctrl)
        rx->ctrl = opennmsmodem_hf_ctrldet_new(bw, ctrl, nctrl);
    rx->dec.bw = bw;
    rx->dec.tables = opennmsmodem_hf_tables(bw);
    rx->dec.white = opennmsmodem_hf_whitening();
    rx->dec.kind = opennmsmodem_turbo_default();
    rx->dec.early = true;
    for (size_t i = 0; i < NHYP; i++)
        rx->stfts[i] = opennmsmodem_ofdm_stft_new(i);
    opennmsmodem_hfrx_expect(rx, records, nrec, nframes);
    return rx;
}

opennmsmodem_hfrx *opennmsmodem_hfrx_idle(opennmsmodem_bw bw) {
    return opennmsmodem_hfrx_new(bw, NULL, 0, 1, NULL, 0);
}

void opennmsmodem_hfrx_free(opennmsmodem_hfrx *rx) {
    if (!rx)
        return;
    opennmsmodem_frontend_free(rx->fe);
    opennmsmodem_track_free(&rx->buf);
    for (int r = 0; r <= OPENNMSMODEM_HF_RECORDS; r++)
        opennmsmodem_hf_engine_free(rx->engines[r]);
    opennmsmodem_assembly_free(&rx->asm_);
    opennmsmodem_muted_free(&rx->muted);
    opennmsmodem_hf_ctrldet_free(rx->ctrl);
    for (size_t i = 0; i < NHYP; i++)
        opennmsmodem_ofdm_stft_free(rx->stfts[i]);
    opennmsmodem_vec_free(&rx->b3);
    opennmsmodem_vec_free(&rx->dets);
    opennmsmodem_vec_free(&rx->cdets);
    opennmsmodem_free(rx);
}

opennmsmodem_bw opennmsmodem_hfrx_bw(const opennmsmodem_hfrx *rx) {
    return rx->bw;
}

double opennmsmodem_hfrx_afc(const opennmsmodem_hfrx *rx) {
    return rx->afc_hz;
}

void opennmsmodem_hfrx_set_linked(opennmsmodem_hfrx *rx, bool linked) {
    rx->linked = linked;
}

void opennmsmodem_hfrx_set_confirm_end(opennmsmodem_hfrx *rx, bool on) {
    rx->confirm_end = on;
}

void opennmsmodem_hfrx_expect(opennmsmodem_hfrx *rx, const int *records, size_t nrec, size_t nframes) {
    bool want[OPENNMSMODEM_HF_RECORDS + 1] = {false};
    for (size_t i = 0; i < nrec; i++)
        if (records[i] >= 1 && records[i] <= OPENNMSMODEM_HF_RECORDS)
            want[records[i]] = true;
    for (int r = 1; r <= OPENNMSMODEM_HF_RECORDS; r++) {
        if (want[r] && !rx->engines[r]) {
            opennmsmodem_hf_engine *e = opennmsmodem_hf_engine_new(rx->bw, r, &rx->dec.tables[r - 1]);
            int64_t back = OPENNMSMODEM_MAX(opennmsmodem_track_end(&rx->buf) - opennmsmodem_hf_engine_span(e) - (int64_t) OPENNMSMODEM_FS3,
                                            rx->asm_.done_until - 64 - (int64_t) OPENNMSMODEM_FS3 / 4);
            opennmsmodem_hf_engine_start_at(e, OPENNMSMODEM_MAX(rx->buf.base, back));
            rx->engines[r] = e;
        } else if (!want[r] && rx->engines[r]) {
            opennmsmodem_hf_engine_free(rx->engines[r]);
            rx->engines[r] = NULL;
        }
    }
    if (nframes > 0)
        rx->asm_.nframes = nframes;
}

void opennmsmodem_hfrx_set_ctrl_entries(opennmsmodem_hfrx *rx, const opennmsmodem_ctrl_entry *e, size_t n) {
    if (!e) {
        opennmsmodem_hf_ctrldet_free(rx->ctrl);
        rx->ctrl = NULL;
    } else if (rx->ctrl) {
        opennmsmodem_hf_ctrldet_set_entries(rx->ctrl, e, n);
    } else {
        rx->ctrl = opennmsmodem_hf_ctrldet_new(rx->bw, e, n);
        opennmsmodem_hf_ctrldet_start_at(rx->ctrl, OPENNMSMODEM_MAX(rx->buf.base, opennmsmodem_track_end(&rx->buf) - 40 * 128));
    }
}

void opennmsmodem_hfrx_mute(opennmsmodem_hfrx *rx, int64_t a48, int64_t b48) {
    opennmsmodem_muted_mute(&rx->muted, &rx->buf, OPENNMSMODEM_FS3, a48 / OPENNMSMODEM_FE_DEC, b48 / OPENNMSMODEM_FE_DEC);
}

void opennmsmodem_hfrx_mark_tx_end(opennmsmodem_hfrx *rx, int64_t n48) {
    rx->asm_.has_tx_end48 = true;
    rx->asm_.tx_end48 = n48;
}

static void finish_cur(opennmsmodem_hfrx *rx, opennmsmodem_pending *cur, opennmsmodem_rxevents *ev) {
    opennmsmodem_asm_finish(&rx->asm_, &OPS, rx, cur, ev);
}

static void pending(opennmsmodem_hfrx *rx, opennmsmodem_rxevents *ev) {
    if (!rx->asm_.has_cur)
        return;
    opennmsmodem_pending cur = rx->asm_.cur;
    rx->asm_.has_cur = false;
    const opennmsmodem_hf_engine *e = rx->engines[cur.record];
    if (!e) {
        finish_cur(rx, &cur, ev);
        return;
    }
    int64_t span = opennmsmodem_hf_engine_span(e), tail = opennmsmodem_hf_engine_tail(e);
    int64_t end = opennmsmodem_track_end(&rx->buf);
    if (cur.w_confirm) {
        int64_t a = cur.w_ca, b = cur.w_cb;
        int64_t fe = cur.f[0].t_end;
        double nf = opennmsmodem_hfrx_noise_floor(rx);
        while (a < b && a + CONFIRM_LEN <= end) {
            if (!opennmsmodem_continues(&rx->buf, a, a + CONFIRM_LEN, fe - 300, fe - 8, nf)) {
                finish_cur(rx, &cur, ev);
                return;
            }
            a += CONFIRM_LEN;
        }
        if (a < b) {
            cur.w_ca = a;
            rx->asm_.cur = cur;
            rx->asm_.has_cur = true;
            return;
        }
        cur.w_confirm = false;
        cur.two = true;
        cur.w_deadline = cur.t + 2 * span + tail + GRACE;
        rx->stats.unexpected_frame2++;
    }
    if (rx->asm_.nframes == 2 || cur.two) {
        int64_t t2 = cur.t + span;
        if (end >= t2 + span + tail + FRAME2_LOOKAHEAD) {
            opennmsmodem_rxframe r;
            bool got = op_decode(rx, cur.record, t2, 1, cur.w_hint_kind, cur.w_hint_d, cur.w_hint_fh, &r);
            if (got && (r.ok || rx->asm_.nframes == 2)) {
                rx->asm_.cur = cur;
                rx->asm_.has_cur = true;
                opennmsmodem_asm_close(&rx->asm_, &OPS, rx, &r, true, ev);
                return;
            }
            if (got)
                opennmsmodem_rxframe_free(&r);
            finish_cur(rx, &cur, ev);
            return;
        }
    }
    if (end >= cur.w_deadline) {
        finish_cur(rx, &cur, ev);
        return;
    }
    rx->asm_.cur = cur;
    rx->asm_.has_cur = true;
}

static int cmp_det(const void *a, const void *b) {
    const opennmsmodem_hfdet *x = a, *y = b;
    return (x->t > y->t) - (x->t < y->t);
}

static void stable_sort_dets(opennmsmodem_hfdets *d) {
    // Insertion sort keeps equal starts in engine order, like a stable sort.
    for (size_t i = 1; i < d->n; i++) {
        opennmsmodem_hfdet v = d->v[i];
        size_t j = i;
        while (j > 0 && cmp_det(&d->v[j - 1], &v) > 0) {
            d->v[j] = d->v[j - 1];
            j--;
        }
        d->v[j] = v;
    }
}

bool opennmsmodem_hfrx_share_frontend(opennmsmodem_hfrx *rx, opennmsmodem_hfrx *peer) {
    if (rx->fe == peer->fe)
        return true;
    if (!opennmsmodem_frontend_pristine(rx->fe) || !opennmsmodem_frontend_pristine(peer->fe))
        return false;
    opennmsmodem_frontend_free(rx->fe);
    rx->fe = opennmsmodem_frontend_retain(peer->fe);
    return true;
}

void opennmsmodem_hfrx_feed_block(opennmsmodem_hfrx *rx, uint64_t serial, const double *x, size_t n, opennmsmodem_rxevents *ev) {
    int64_t m0 = opennmsmodem_frontend_process_shared(rx->fe, serial, x, n, &rx->b3);
    if (rx->b3.n > 0) {
        double w = -2.0 * M_PI * rx->afc_hz / OPENNMSMODEM_FS3;
        double ph0 = rx->ph;
        for (size_t i = 0; i < rx->b3.n; i++)
            rx->b3.v[i] *= opennmsmodem_polar(1.0, ph0 + w * (double) i);
        double ph = fmod(ph0 + w * (double) rx->b3.n, 2.0 * M_PI);
        if (ph < 0.0)
            ph += 2.0 * M_PI;
        rx->ph = ph;
        opennmsmodem_track_append(&rx->buf, m0, rx->b3.v, rx->b3.n);
    }
    bool linked = rx->linked;
    if (rx->ctrl) {
        rx->cdets.n = 0;
        opennmsmodem_hf_ctrldet_step(rx->ctrl, &rx->buf, linked, &rx->cdets);
        for (size_t i = 0; i < rx->cdets.n; i++) {
            opennmsmodem_ctrl_det d = rx->cdets.v[i];
            if (rx->ctrl_afc)
                rx->afc_hz += linked ? d.df_hz / 2.0 : d.df_hz;
            d.afc_hz = rx->afc_hz;
            opennmsmodem_rxevent e;
            memset(&e, 0, sizeof e);
            e.kind = OPENNMSMODEM_RXE_CTRL;
            e.ctrl = d;
            opennmsmodem_vec_push(ev, e);
        }
    }
    size_t nh = linked ? 1 : NHYP;
    for (size_t i = 0; i < nh; i++) {
        bool any = false;
        int64_t lo = 0, hi = 0;
        for (int r = 1; r <= OPENNMSMODEM_HF_RECORDS; r++) {
            int64_t a, b;
            if (rx->engines[r] && opennmsmodem_hf_engine_rows_needed(rx->engines[r], i, &rx->buf, &a, &b)) {
                if (!any) {
                    lo = a;
                    hi = b;
                    any = true;
                } else {
                    lo = OPENNMSMODEM_MIN(lo, a);
                    hi = OPENNMSMODEM_MAX(hi, b);
                }
            }
        }
        if (any)
            opennmsmodem_ofdm_stft_update(rx->stfts[i], &rx->buf, lo, hi);
    }
    opennmsmodem_hfctx ctx = {&rx->buf, linked, search_hz(rx), rx->stfts};
    rx->dets.n = 0;
    for (int r = 1; r <= OPENNMSMODEM_HF_RECORDS; r++)
        if (rx->engines[r])
            opennmsmodem_hf_engine_step(rx->engines[r], &ctx, &rx->dets);
    for (size_t i = 0; i < NHYP; i++) {
        bool any = false;
        int64_t m = 0;
        for (int r = 1; r <= OPENNMSMODEM_HF_RECORDS; r++)
            if (rx->engines[r] && opennmsmodem_hf_engine_wf(rx->engines[r]) == OPENNMSMODEM_WF_OFDM) {
                int64_t k = opennmsmodem_hf_engine_rows_kept(rx->engines[r], i);
                m = any ? OPENNMSMODEM_MIN(m, k) : k;
                any = true;
            }
        opennmsmodem_ofdm_stft_keep_from(rx->stfts[i], any, m);
    }
    stable_sort_dets(&rx->dets);
    for (size_t i = 0; i < rx->dets.n; i++) {
        opennmsmodem_hfdet d = rx->dets.v[i];
        opennmsmodem_asm_on_det(&rx->asm_, &OPS, rx, d.record, d.t, d.hk, d.hd, d.hf, ev);
    }
    pending(rx, ev);
}
