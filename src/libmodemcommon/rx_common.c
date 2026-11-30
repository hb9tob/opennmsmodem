/// @file rx_common.c
/// @brief Receiver plumbing shared by the HF and FM modes: transmission assembly, mute windows and the energy
///        continuation test.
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

#include "rx_common.h"

opennmsmodem_rxframe opennmsmodem_rxframe_clone(const opennmsmodem_rxframe *f) {
    opennmsmodem_rxframe c = *f;
    c.bytes = f->nbytes ? opennmsmodem_memdup(f->bytes, f->nbytes) : NULL;
    return c;
}

void opennmsmodem_rxframe_free(opennmsmodem_rxframe *f) {
    opennmsmodem_free(f->bytes);
    f->bytes = NULL;
    f->nbytes = 0;
}

void opennmsmodem_rxevents_clear(opennmsmodem_rxevents *e) {
    for (size_t i = 0; i < e->n; i++) {
        opennmsmodem_rxframe_free(&e->v[i].frame);
        for (size_t k = 0; k < e->v[i].tx.nf; k++)
            opennmsmodem_rxframe_free(&e->v[i].tx.f[k]);
    }
    e->n = 0;
}

void opennmsmodem_rxevents_free(opennmsmodem_rxevents *e) {
    opennmsmodem_rxevents_clear(e);
    opennmsmodem_vec_free(e);
}

void opennmsmodem_assembly_init(opennmsmodem_assembly *a, size_t nframes) {
    memset(a, 0, sizeof *a);
    a->nframes = nframes;
    a->done_until = INT64_MIN / 2;
}

static void pending_free(opennmsmodem_pending *p) {
    for (size_t i = 0; i < p->nf; i++)
        opennmsmodem_rxframe_free(&p->f[i]);
    p->nf = 0;
}

void opennmsmodem_assembly_free(opennmsmodem_assembly *a) {
    if (a->has_cur)
        pending_free(&a->cur);
    a->has_cur = false;
}

static void push_frame_event(opennmsmodem_rxevents *ev, const opennmsmodem_rxframe *r) {
    opennmsmodem_rxevent e;
    memset(&e, 0, sizeof e);
    e.kind = OPENNMSMODEM_RXE_FRAME;
    e.frame = opennmsmodem_rxframe_clone(r);
    opennmsmodem_vec_push(ev, e);
}

void opennmsmodem_asm_finish(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, opennmsmodem_pending *cur, opennmsmodem_rxevents *ev) {
    int64_t span = ops->span(rx, cur->record);
    const opennmsmodem_rxframe *last = &cur->f[cur->nf - 1];
    int64_t t_end = last->t_end;
    size_t expected = ops->expected_frames(rx, cur);
    bool complete = cur->nf >= expected;
    for (size_t i = 0; i < cur->nf; i++)
        complete = complete && cur->f[i].ok;
    // A complete transmission blocks detections until its span has passed; an incomplete one blocks only those before its start, so a
    // stronger re-detection of the same transmission can still be decoded.
    a->done_until = complete ? last->t + span - 32 : last->t;
    ops->finished(rx, cur->f, cur->nf);
    opennmsmodem_rxevent e;
    memset(&e, 0, sizeof e);
    e.kind = OPENNMSMODEM_RXE_TX;
    e.tx.record = cur->record;
    e.tx.expected = expected;
    e.tx.complete = complete;
    e.tx.t_end = t_end;
    e.tx.nf = cur->nf;
    for (size_t i = 0; i < cur->nf; i++)
        e.tx.f[i] = cur->f[i];
    cur->nf = 0;
    opennmsmodem_vec_push(ev, e);
}

void opennmsmodem_asm_finalize(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, opennmsmodem_rxevents *ev) {
    if (!a->has_cur)
        return;
    opennmsmodem_pending cur = a->cur;
    a->has_cur = false;
    opennmsmodem_asm_finish(a, ops, rx, &cur, ev);
}

static void start(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, int record, opennmsmodem_rxframe *r, int hk, int64_t hd, double hf) {
    if (a->has_cur)
        pending_free(&a->cur);
    opennmsmodem_pending p;
    memset(&p, 0, sizeof p);
    p.record = record;
    p.t = r->t;
    p.two = a->nframes == 2;
    ops->wait(rx, record, r, hk, hd, hf, &p);
    p.f[0] = *r;
    p.nf = 1;
    a->cur = p;
    a->has_cur = true;
}

static void begin(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, int record, opennmsmodem_rxframe *r, int hk, int64_t hd, double hf,
                  opennmsmodem_rxevents *ev) {
    bool settled = ops->settled ? ops->settled(rx, r) : false;
    start(a, ops, rx, record, r, hk, hd, hf);
    if (settled)
        opennmsmodem_asm_finalize(a, ops, rx, ev);
}

void opennmsmodem_asm_close(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, opennmsmodem_rxframe *r, bool emit_bad,
                            opennmsmodem_rxevents *ev) {
    if (!a->has_cur) {
        opennmsmodem_rxframe_free(r);
        return;
    }
    opennmsmodem_pending cur = a->cur;
    a->has_cur = false;
    if (r->ok || emit_bad)
        push_frame_event(ev, r);
    cur.f[cur.nf++] = *r;
    opennmsmodem_asm_finish(a, ops, rx, &cur, ev);
}

static void frame2(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, int record, int64_t t, int hk, int64_t hd, double hf,
                   opennmsmodem_rxevents *ev) {
    opennmsmodem_rxframe r;
    if (ops->decode(rx, record, t, 1, hk, hd, hf, &r))
        opennmsmodem_asm_close(a, ops, rx, &r, true, ev);
    else if (ops->close_on_miss)
        opennmsmodem_asm_finalize(a, ops, rx, ev);
}

void opennmsmodem_asm_on_det(opennmsmodem_assembly *a, const opennmsmodem_asm_ops *ops, void *rx, int record, int64_t t, int hk, int64_t hd, double hf,
                             opennmsmodem_rxevents *ev) {
    if (!ops->has(rx, record) || t < a->done_until - 64)
        return;
    int64_t span = ops->span(rx, record);
    if (a->has_cur) {
        opennmsmodem_pending *cur = &a->cur;
        int64_t gap = t - (cur->t + span);
        if (gap < 0)
            gap = -gap;
        if (cur->record == record && gap <= ops->pair_tol && ops->pairs(rx, cur, record)) {
            frame2(a, ops, rx, record, t, hk, hd, hf, ev);
            return;
        }
        if (t < ops->frame1_end(rx, cur) - 64) {
            if (cur->f[0].ok)
                return;
            opennmsmodem_rxframe r;
            if (!ops->decode(rx, record, t, 0, hk, hd, hf, &r))
                return;
            if (r.ok || ops->emit_bad)
                push_frame_event(ev, &r);
            if (r.ok)
                begin(a, ops, rx, record, &r, hk, hd, hf, ev);
            else
                opennmsmodem_rxframe_free(&r);
            return;
        }
        if (ops->holds && ops->holds(rx, cur, t))
            return;
        opennmsmodem_asm_finalize(a, ops, rx, ev);
    }
    if (a->nframes == 2) {
        int64_t back = t - span;
        const opennmsmodem_track *tr = ops->track(rx);
        if (back - 8 >= tr->base && t > a->done_until) {
            opennmsmodem_rxframe rb;
            if (ops->decode(rx, record, back, 0, hk, hd, hf, &rb)) {
                if (rb.ok) {
                    push_frame_event(ev, &rb);
                    start(a, ops, rx, record, &rb, hk, hd, hf);
                    frame2(a, ops, rx, record, t, hk, hd, hf, ev);
                    return;
                }
                opennmsmodem_rxframe_free(&rb);
            }
        }
        opennmsmodem_rxframe lost;
        if (ops->lost(rx, record, back, t, span, &lost)) {
            opennmsmodem_rxframe r;
            bool got = ops->decode(rx, record, t, 1, hk, hd, hf, &r);
            if (got && (r.ok || !ops->lost_needs_ok)) {
                start(a, ops, rx, record, &lost, hk, hd, hf);
                opennmsmodem_asm_close(a, ops, rx, &r, true, ev);
                return;
            }
            if (got)
                opennmsmodem_rxframe_free(&r);
            opennmsmodem_rxframe_free(&lost);
            if (!ops->lost_needs_ok)
                return;
        }
    }
    opennmsmodem_rxframe r;
    if (!ops->decode(rx, record, t, 0, hk, hd, hf, &r))
        return;
    if (ops->keep && !ops->keep(rx, &r)) {
        opennmsmodem_rxframe_free(&r);
        return;
    }
    if (r.ok || ops->emit_bad)
        push_frame_event(ev, &r);
    begin(a, ops, rx, record, &r, hk, hd, hf, ev);
}

void opennmsmodem_muted_mute(opennmsmodem_muted *m, const opennmsmodem_track *buf, double fs, int64_t a, int64_t b) {
    int64_t keep = opennmsmodem_track_end(buf) - 8 * (int64_t) fs;
    size_t j = 0;
    for (size_t i = 0; i < m->a.n; i++) {
        if (m->b.v[i] > keep) {
            m->a.v[j] = m->a.v[i];
            m->b.v[j] = m->b.v[i];
            j++;
        }
    }
    m->a.n = m->b.n = j;
    opennmsmodem_vec_push(&m->a, a - 64);
    opennmsmodem_vec_push(&m->b, b + 64);
}

static bool overlaps(const opennmsmodem_muted *m, int64_t a, int64_t b) {
    for (size_t i = 0; i < m->a.n; i++)
        if (a < m->b.v[i] && b > m->a.v[i])
            return true;
    return false;
}

static int cmp_d(const void *a, const void *b) {
    double x = *(const double *) a, y = *(const double *) b;
    return (x > y) - (x < y);
}

#define NOISE_SEG_STACK 128

bool opennmsmodem_muted_quiet_blocks(const opennmsmodem_muted *m, const opennmsmodem_track *buf, double fs, size_t block, opennmsmodem_f64v *out) {
    out->n = 0;
    int64_t end = opennmsmodem_track_end(buf);
    int64_t from = OPENNMSMODEM_MAX(buf->base, end - 6 * (int64_t) fs);
    size_t len = (size_t) (end - from);
    size_t nb = len / block;
    cpx stack[NOISE_SEG_STACK];
    cpx *seg = block <= NOISE_SEG_STACK ? stack : opennmsmodem_malloc(block * sizeof *seg);
    for (size_t i = 0; i < nb; i++) {
        int64_t a = from + (int64_t) (block * i), b = from + (int64_t) (block * (i + 1));
        if (overlaps(m, a, b))
            continue;
        opennmsmodem_track_fill(buf, a, b, seg);
        double s = 0.0;
        for (size_t k = 0; k < block; k++)
            s += opennmsmodem_norm2(seg[k]);
        opennmsmodem_vec_push(out, s / (double) block);
    }
    if (seg != stack)
        opennmsmodem_free(seg);
    if (out->n < 4)
        return false;
    qsort(out->v, out->n, sizeof *out->v, cmp_d);
    return true;
}

void opennmsmodem_muted_free(opennmsmodem_muted *m) {
    opennmsmodem_vec_free(&m->a);
    opennmsmodem_vec_free(&m->b);
}

static double mean_power(const opennmsmodem_track *buf, int64_t a, int64_t b) {
    if (b <= a)
        return 0.0;
    size_t n = (size_t) (b - a);
    cpx chunk[NOISE_SEG_STACK];
    double s = 0.0;
    for (size_t done = 0; done < n;) {
        size_t m = OPENNMSMODEM_MIN(n - done, (size_t) NOISE_SEG_STACK);
        opennmsmodem_track_fill(buf, a + (int64_t) done, a + (int64_t) (done + m), chunk);
        for (size_t i = 0; i < m; i++)
            s += opennmsmodem_norm2(chunk[i]);
        done += m;
    }
    return s / (double) n;
}

bool opennmsmodem_continues(const opennmsmodem_track *buf, int64_t a0, int64_t b0, int64_t a1, int64_t b1, double noise) {
    double after = mean_power(buf, a0, b0), frame = mean_power(buf, a1, b1);
    double d = frame - noise;
    if (d < 1e-30)
        d = 1e-30;
    return after - noise > 0.3 * d && frame > 4.0 * noise;
}
