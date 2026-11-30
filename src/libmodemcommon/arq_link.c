/// @file arq_link.c
/// @brief Link state shared by the HF and FM ARQ sessions: timers, compression, receive reordering and queue hints.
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

#include "arq_link.h"

bool opennmsmodem_reorder_put(opennmsmodem_reorder *r, const uint8_t *data, size_t n, size_t skip, opennmsmodem_bytes *out) {
    size_t free_slots = 0;
    for (size_t j = 0; j < r->s.n; j++)
        if (r->s.v[j] < 0)
            free_slots++;
    size_t extra = skip + n > free_slots ? skip + n - free_slots : 0;
    if (r->s.n + extra > OPENNMSMODEM_REORDER_MAX)
        return false;
    size_t i = 0, free_ = 0, k = 0;
    while (k < n) {
        if (i == r->s.n) {
            opennmsmodem_vec_push(&r->s, (int16_t) -1);
        }
        if (r->s.v[i] < 0) {
            if (free_ >= skip)
                r->s.v[i] = data[k++];
            free_++;
        }
        i++;
    }
    size_t m = 0;
    while (m < r->s.n && r->s.v[m] >= 0)
        m++;
    for (size_t j = 0; j < m; j++)
        opennmsmodem_vec_push(out, (uint8_t) r->s.v[j]);
    opennmsmodem_vec_drain_front(&r->s, m);
    return true;
}

void opennmsmodem_link_init(opennmsmodem_link *l) {
    memset(l, 0, sizeof *l);
    opennmsmodem_files_stager_init(&l->files);
    l->deadline = l->watchdog = l->idle_timer = OPENNMSMODEM_NO_TIME;
}

void opennmsmodem_link_free(opennmsmodem_link *l) {
    opennmsmodem_vec_free(&l->slots.s);
    opennmsmodem_files_stager_free(&l->files);
    opennmsmodem_vec_free(&l->reader.buf);
}

opennmsmodem_time opennmsmodem_link_next_deadline(const opennmsmodem_link *l) {
    return opennmsmodem_tmin(opennmsmodem_tmin(l->deadline, l->watchdog), opennmsmodem_tmin(l->idle_timer, l->files.flush_at));
}

bool opennmsmodem_link_idle_fired(opennmsmodem_link *l, opennmsmodem_time now, uint32_t *ticks) {
    if (!opennmsmodem_fired(&l->idle_timer, now))
        return false;
    l->idle_ticks++;
    *ticks = l->idle_ticks;
    return true;
}

void opennmsmodem_link_queue(opennmsmodem_link *l, opennmsmodem_time now, bool connected, const uint8_t *data, size_t n, opennmsmodem_bytes *buf) {
    opennmsmodem_b2f_observe(&l->b2f, data, n);
    if (connected && l->comp == OPENNMSMODEM_COMP_FILES)
        opennmsmodem_files_stager_push(&l->files, now, data, n, buf);
    else
        opennmsmodem_vec_append(buf, data, n);
}

void opennmsmodem_link_start_files(const opennmsmodem_link *l, opennmsmodem_bytes *buf) {
    if (l->comp == OPENNMSMODEM_COMP_FILES)
        opennmsmodem_chunk_queue(buf);
}

size_t opennmsmodem_link_clear_queue(opennmsmodem_link *l, bool connected, opennmsmodem_bytes *buf, size_t keep) {
    size_t end = OPENNMSMODEM_MIN(keep, buf->n);
    if (connected && l->comp == OPENNMSMODEM_COMP_FILES && end > 0) {
        // Walk the chunk headers (2 bytes: length high 7 bits, length low byte) up to the first boundary at or past end.
        size_t p = 0;
        while (p < end && p + 2 <= buf->n)
            p += 2 + (((size_t) (buf->v[p] & 0x7f) << 8) | buf->v[p + 1]);
        end = OPENNMSMODEM_MIN(OPENNMSMODEM_MAX(p, end), buf->n);
    }
    size_t dropped = buf->n - end + l->files.stage.n;
    buf->n = end;
    opennmsmodem_files_stager_clear(&l->files);
    return dropped;
}

bool opennmsmodem_link_inflate(const opennmsmodem_link *l, bool second, bool compressed, const uint8_t *data, size_t n, opennmsmodem_bytes *out) {
    out->n = 0;
    if (opennmsmodem_link_text(l) && !second && compressed)
        return opennmsmodem_tc_decompress(data, n, out, NULL);
    opennmsmodem_vec_append(out, data, n);
    return true;
}

void opennmsmodem_link_turn_quit(opennmsmodem_link *l, opennmsmodem_bytes *buf) {
    l->b2f.fs = false;
    bool q = l->b2f.quit;
    l->b2f.quit = false;
    if (q) {
        l->disc_after_tx = true;
        buf->n = 0;
    }
}

opennmsmodem_deliver opennmsmodem_link_deliver(opennmsmodem_link *l, const uint8_t *data, size_t n, size_t skip, opennmsmodem_blocks *out) {
    opennmsmodem_bytes got = {0};
    opennmsmodem_deliver st = opennmsmodem_reorder_put(&l->slots, data, n, skip, &got) ? OPENNMSMODEM_DELIVER_OK : OPENNMSMODEM_DELIVER_REORDER_FULL;
    if (got.n == 0) {
        opennmsmodem_vec_free(&got);
        return st;
    }
    if (l->comp != OPENNMSMODEM_COMP_FILES) {
        opennmsmodem_vec_push(out, got);
        return st;
    }
    if (!opennmsmodem_files_reader_push(&l->reader, got.v, got.n, out))
        st = OPENNMSMODEM_DELIVER_FILE_CORRUPT;
    opennmsmodem_vec_free(&got);
    return st;
}

uint8_t opennmsmodem_queue_hint_by(size_t l, size_t n, const opennmsmodem_hint_row rows[2], uint8_t max, opennmsmodem_fits_fn fits, void *ctx) {
    for (size_t r = 0; r < 2; r++) {
        size_t k = r + 1;
        if (l > 1 && fits(ctx, l - 1, k))
            return rows[r].down;
        if (fits(ctx, l, k))
            return rows[r].same;
        for (size_t i = 0; i < rows[r].nup; i++)
            if (l + rows[r].up_d[i] <= n && fits(ctx, l + rows[r].up_d[i], k))
                return rows[r].up_h[i];
    }
    return max;
}
