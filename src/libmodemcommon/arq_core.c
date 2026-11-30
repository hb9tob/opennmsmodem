/// @file arq_core.c
/// @brief Shared ARQ building blocks: bits, PRNG, host events, files compression, text compression and CQ frames.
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

#include "arq_core.h"

#include <pthread.h>
#include <stdarg.h>
#include <zlib.h>

#include "crc.h"

// Bits.

void opennmsmodem_bits_push(opennmsmodem_bits *b, uint64_t v, size_t n) {
    for (size_t i = n; i-- > 0;)
        opennmsmodem_vec_push(b, (uint8_t) ((v >> i) & 1));
}

void opennmsmodem_bits_push_bfi(opennmsmodem_bits *b, uint64_t v, size_t n) {
    size_t w = v ? (size_t) (64 - __builtin_clzll(v)) : 1;
    if (w > n)
        opennmsmodem_bits_push(b, v >> (w - n), n);
    else
        opennmsmodem_bits_push(b, v, n);
}

void opennmsmodem_bits_push_text7(opennmsmodem_bits *b, const uint8_t *data, size_t n) {
    for (size_t i = 0; i < n; i++)
        opennmsmodem_bits_push(b, data[i], 7);
    bool pad = !(b->n > 0 && b->v[b->n - 1]);
    opennmsmodem_bits_bit(b, pad);
    while (b->n % 8 != 0)
        opennmsmodem_bits_bit(b, pad);
}

void opennmsmodem_bits_pack(const opennmsmodem_bits *b, opennmsmodem_bytes *out) {
    for (size_t i = 0; i < b->n; i += 8) {
        uint8_t a = 0;
        for (size_t k = 0; k < 8 && i + k < b->n; k++)
            a |= (uint8_t) (b->v[i + k] << (7 - k));
        opennmsmodem_vec_push(out, a);
    }
}

void opennmsmodem_bits_unpack(const uint8_t *bytes, size_t n, opennmsmodem_bits *out) {
    out->n = 0;
    opennmsmodem_vec_reserve(out, 8 * n);
    for (size_t i = 0; i < n; i++)
        for (int k = 7; k >= 0; k--)
            out->v[out->n++] = (uint8_t) ((bytes[i] >> k) & 1);
}

bool opennmsmodem_reader_bit(opennmsmodem_reader *r, bool *out) {
    if (r->pos >= r->n)
        return false;
    *out = r->bits[r->pos++] != 0;
    return true;
}

bool opennmsmodem_reader_take(opennmsmodem_reader *r, size_t n, uint64_t *out) {
    if (opennmsmodem_reader_remaining(r) < n)
        return false;
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++)
        v = (v << 1) | r->bits[r->pos + i];
    r->pos += n;
    *out = v;
    return true;
}

bool opennmsmodem_reader_text7(opennmsmodem_reader *r, opennmsmodem_bytes *out) {
    if (r->n == 0)
        return false;
    uint8_t pad = r->bits[r->n - 1];
    size_t end = 0;
    for (size_t i = r->n; i-- > 0;)
        if (r->bits[i] != pad) {
            end = i + 1;
            break;
        }
    while (r->pos + 7 <= end) {
        uint64_t v;
        if (!opennmsmodem_reader_take(r, 7, &v))
            return false;
        opennmsmodem_vec_push(out, (uint8_t) v);
    }
    return true;
}

bool opennmsmodem_reader_text(opennmsmodem_reader *r, size_t n, char *out) {
    if (opennmsmodem_reader_remaining(r) < n)
        return false;
    for (size_t i = 0; i < n; i++)
        out[i] = r->bits[r->pos + i] ? '1' : '0';
    out[n] = 0;
    r->pos += n;
    return true;
}

uint64_t opennmsmodem_vb_val(const uint8_t *s, size_t n) {
    uint64_t a = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = s[i];
        if (c == ' ')
            continue;
        if (c < '0' || c > '9')
            break;
        uint64_t m;
        if (__builtin_mul_overflow(a, (uint64_t) 10, &m))
            m = UINT64_MAX;
        uint64_t d = (uint64_t) (c - '0');
        a = m > UINT64_MAX - d ? UINT64_MAX : m + d;
    }
    return a;
}

void opennmsmodem_b2f_observe(opennmsmodem_b2f *b, const uint8_t *block, size_t n) {
    if (n == 3 && !memcmp(block, "FQ\r", 3))
        b->quit = true;
    if (n >= 5 && !memcmp(block, "FS ", 3) && block[n - 1] == '\r')
        b->fs = true;
}

// Files compression.

#define FILES_PAUSE (OPENNMSMODEM_SECOND * 3 / 20)
#define FILES_CHUNK 32500
#define MAX_INFLATED 50000

// zlib allocates through the installed provider, so every block the library owns is accounted for and bounded by the program.
static void *zlib_alloc(void *opaque, uInt items, uInt size) {
    (void) opaque;
    return opennmsmodem_calloc(items, size);
}

static void zlib_free(void *opaque, void *p) {
    (void) opaque;
    opennmsmodem_free(p);
}

static void zlib_provider(z_stream *z) {
    memset(z, 0, sizeof *z);
    z->zalloc = zlib_alloc;
    z->zfree = zlib_free;
}

static bool deflate_raw(const uint8_t *data, size_t n, opennmsmodem_bytes *out) {
    z_stream z;
    zlib_provider(&z);
    if (deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return false;
    uLong bound = deflateBound(&z, (uLong) n);
    opennmsmodem_vec_resize(out, bound + 16);
    z.next_in = (Bytef *) data;
    z.avail_in = (uInt) n;
    z.next_out = out->v;
    z.avail_out = (uInt) out->n;
    int rc = deflate(&z, Z_FINISH);
    out->n = z.total_out;
    deflateEnd(&z);
    return rc == Z_STREAM_END;
}

static bool inflate_raw(const uint8_t *data, size_t n, size_t limit, opennmsmodem_bytes *out) {
    z_stream z;
    zlib_provider(&z);
    if (inflateInit2(&z, -15) != Z_OK)
        return false;
    opennmsmodem_vec_resize(out, limit + 1);
    z.next_in = (Bytef *) data;
    z.avail_in = (uInt) n;
    z.next_out = out->v;
    z.avail_out = (uInt) (limit + 1);
    int rc = inflate(&z, Z_FINISH);
    size_t got = z.total_out;
    inflateEnd(&z);
    out->n = got;
    return rc == Z_STREAM_END && got <= limit;
}

void opennmsmodem_files_chunk(const uint8_t *data, size_t n, opennmsmodem_bytes *out) {
    if (n > 0x7fff)
        opennmsmodem_fatal("files chunk of %zu bytes does not fit its header", n);
    opennmsmodem_bytes z = {0};
    bool ok = deflate_raw(data, n, &z);
    bool use = ok && z.n < n;
    const uint8_t *body = use ? z.v : data;
    size_t len = use ? z.n : n;
    opennmsmodem_vec_push(out, (uint8_t) ((use ? 0x80 : 0) | (uint8_t) (len >> 8)));
    opennmsmodem_vec_push(out, (uint8_t) len);
    opennmsmodem_vec_append(out, body, len);
    opennmsmodem_vec_free(&z);
}

void opennmsmodem_chunk_queue(opennmsmodem_bytes *buf) {
    if (buf->n == 0)
        return;
    opennmsmodem_bytes raw = *buf;
    memset(buf, 0, sizeof *buf);
    for (size_t i = 0; i < raw.n; i += FILES_CHUNK)
        opennmsmodem_files_chunk(raw.v + i, OPENNMSMODEM_MIN((size_t) FILES_CHUNK, raw.n - i), buf);
    opennmsmodem_vec_free(&raw);
}

void opennmsmodem_files_stager_init(opennmsmodem_files_stager *s) {
    memset(s, 0, sizeof *s);
    s->flush_at = OPENNMSMODEM_NO_TIME;
}

void opennmsmodem_files_stager_free(opennmsmodem_files_stager *s) {
    opennmsmodem_vec_free(&s->stage);
    s->flush_at = OPENNMSMODEM_NO_TIME;
}

void opennmsmodem_files_stager_clear(opennmsmodem_files_stager *s) {
    s->stage.n = 0;
    s->flush_at = OPENNMSMODEM_NO_TIME;
}

void opennmsmodem_files_stager_push(opennmsmodem_files_stager *s, opennmsmodem_time now, const uint8_t *data, size_t n, opennmsmodem_bytes *out) {
    opennmsmodem_vec_append(&s->stage, data, n);
    s->flush_at = now + FILES_PAUSE;
    while (s->stage.n >= FILES_CHUNK) {
        opennmsmodem_files_chunk(s->stage.v, FILES_CHUNK, out);
        opennmsmodem_vec_drain_front(&s->stage, FILES_CHUNK);
    }
}

void opennmsmodem_files_stager_flush(opennmsmodem_files_stager *s, opennmsmodem_bytes *out) {
    s->flush_at = OPENNMSMODEM_NO_TIME;
    if (s->stage.n > 0) {
        opennmsmodem_files_chunk(s->stage.v, s->stage.n, out);
        s->stage.n = 0;
    }
}

void opennmsmodem_blocks_free(opennmsmodem_blocks *b) {
    for (size_t i = 0; i < b->n; i++)
        opennmsmodem_vec_free(&b->v[i]);
    opennmsmodem_vec_free(b);
}

bool opennmsmodem_files_reader_push(opennmsmodem_files_reader *r, const uint8_t *data, size_t n, opennmsmodem_blocks *out) {
    if (r->cancelled)
        return true;
    opennmsmodem_vec_append(&r->buf, data, n);
    for (;;) {
        const uint8_t *f = r->buf.v;
        if (r->buf.n < 2)
            return true;
        size_t len = ((size_t) (f[0] & 0x7f) << 8) | f[1];
        if (r->buf.n < 2 + len)
            return true;
        bool deflated = (f[0] & 0x80) != 0;
        opennmsmodem_bytes o = {0};
        if (deflated) {
            if (!inflate_raw(f + 2, len, MAX_INFLATED, &o)) {
                opennmsmodem_vec_free(&o);
                opennmsmodem_vec_free(&r->buf);
                r->cancelled = true;
                return false;
            }
        } else {
            opennmsmodem_vec_append(&o, f + 2, len);
        }
        opennmsmodem_vec_drain_front(&r->buf, 2 + len);
        if (o.n > 0)
            opennmsmodem_vec_push(out, o);
        else
            opennmsmodem_vec_free(&o);
    }
}

// Text compression.

#include "textcomp_dict.h"

#define MAX_CODE 10

typedef struct {
    uint8_t *phrase;
    size_t plen;
    uint8_t code[16];
    size_t clen;
    uint64_t key;
    size_t next;
} tc_entry;

typedef struct {
    uint8_t start[16];
    size_t slen;
    tc_entry *entries;
    size_t nentries;
    bool has_escape;
    uint8_t esc[16];
    size_t elen;
    uint64_t ekey;
    size_t enext;
    size_t byte_entry[256];
} tc_state;

static tc_state TC[8];
static pthread_once_t tc_once = PTHREAD_ONCE_INIT;

static size_t parse_bits(const char *s, uint8_t *out, uint64_t *key) {
    size_t n = 0;
    uint64_t k = 0;
    for (; *s && *s != ' '; s++) {
        out[n++] = *s == '1';
        k = (k << 1) | (uint64_t) (*s == '1');
    }
    if (key)
        *key = k;
    return n;
}

static int hexval(char c) {
    return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
}

static void tc_build(void) {
    size_t cur = 0;
    for (size_t li = 0; li < sizeof TEXTCOMP_DICT / sizeof *TEXTCOMP_DICT; li++) {
        const char *line = TEXTCOMP_DICT[li];
        char f[5][96];
        int nf = 0;
        const char *p = line;
        while (*p && nf < 5) {
            size_t k = 0;
            while (*p && *p != ' ' && k < sizeof f[0] - 1)
                f[nf][k++] = *p++;
            f[nf][k] = 0;
            nf++;
            while (*p == ' ')
                p++;
        }
        if (f[0][0] == 'S') {
            cur = (size_t) atoi(f[1]) - 1;
            tc_state *st = &TC[cur];
            st->slen = parse_bits(f[2], st->start, NULL);
            if (strcmp(f[3], "-") != 0) {
                st->has_escape = true;
                st->elen = parse_bits(f[3], st->esc, &st->ekey);
                st->enext = (size_t) atoi(f[4]);
            }
        } else {
            tc_state *st = &TC[cur];
            st->entries = opennmsmodem_realloc(st->entries, (st->nentries + 1) * sizeof *st->entries);
            tc_entry *e = &st->entries[st->nentries++];
            memset(e, 0, sizeof *e);
            if (strcmp(f[1], "-") != 0) {
                e->plen = strlen(f[1]) / 2;
                e->phrase = opennmsmodem_malloc(e->plen);
                for (size_t i = 0; i < e->plen; i++)
                    e->phrase[i] = (uint8_t) (hexval(f[1][2 * i]) * 16 + hexval(f[1][2 * i + 1]));
            }
            e->clen = parse_bits(f[2], e->code, &e->key);
            e->next = (size_t) atoi(f[3]);
        }
    }
    for (size_t s = 0; s < 8; s++) {
        tc_state *st = &TC[s];
        if (st->has_escape)
            continue;
        for (int b = 0; b < 256; b++) {
            st->byte_entry[b] = SIZE_MAX;
            for (size_t i = 0; i < st->nentries; i++)
                if (st->entries[i].plen == 1 && st->entries[i].phrase[0] == (uint8_t) b) {
                    st->byte_entry[b] = i;
                    break;
                }
        }
    }
}

static const tc_state *tc_tables(void) {
    pthread_once(&tc_once, tc_build);
    return TC;
}

static void tc_pad(opennmsmodem_bits *b) {
    bool p = !(b->n > 0 ? b->v[b->n - 1] != 0 : true);
    size_t n = b->n % 8 == 0 ? 8 : 8 - b->n % 8;
    for (size_t i = 0; i < n; i++)
        opennmsmodem_bits_bit(b, p);
}

opennmsmodem_tc_encoded opennmsmodem_tc_compress(const uint8_t *data, size_t n, size_t cap, size_t state) {
    const tc_state *t = tc_tables();
    if (state < 1 || state > 8)
        state = OPENNMSMODEM_TC_START_STATE;
    opennmsmodem_bits out = {0};
    opennmsmodem_vec_append(&out, t[state - 1].start, t[state - 1].slen);
    size_t consumed = 0, pos = 0;
    bool has_last = false;
    size_t last_len = 0, last_m = 0, last_st = 0;
    while (pos < n) {
        const tc_state *st = &t[state - 1];
        const uint8_t *code = NULL;
        size_t clen = 0, m = 0, next = 0;
        for (size_t i = 0; i < st->nentries; i++) {
            const tc_entry *e = &st->entries[i];
            if (e->plen > 0 && e->plen <= n - pos && !memcmp(data + pos, e->phrase, e->plen)) {
                code = e->code;
                clen = e->clen;
                m = e->plen;
                next = e->next;
                break;
            }
        }
        if (!code) {
            if (st->has_escape) {
                code = st->esc;
                clen = st->elen;
                m = 0;
                next = st->enext;
            } else {
                const tc_entry *e = &st->entries[st->byte_entry[data[pos]]];
                code = e->code;
                clen = e->clen;
                m = 1;
                next = e->next;
            }
        }
        bool full = out.n + clen > cap * 8;
        if (!full) {
            consumed += m;
            opennmsmodem_vec_append(&out, code, clen);
            has_last = true;
            last_len = clen;
            last_m = m;
            last_st = state;
        }
        // The state follows the code chosen for this position even when that code no longer fits: the next frame
        // continues from it, and its start bits give the decoder the state it begins with.
        if (next != 0)
            state = next;
        if (full)
            break;
        pos += m;
    }
    tc_pad(&out);
    if (out.n > cap * 8 && has_last) {
        out.n = out.n >= 8 + last_len ? out.n - 8 - last_len : 0;
        consumed -= last_m;
        state = last_st;
        tc_pad(&out);
    }
    opennmsmodem_tc_encoded r = {{0}, consumed, state};
    opennmsmodem_bits_pack(&out, &r.bytes);
    opennmsmodem_vec_free(&out);
    return r;
}

bool opennmsmodem_tc_turn_compresses(const uint8_t *q, size_t n) {
    size_t m = OPENNMSMODEM_MIN(n, (size_t) OPENNMSMODEM_TC_TRIAL_BYTES);
    opennmsmodem_tc_encoded c = opennmsmodem_tc_compress(q, m, m, OPENNMSMODEM_TC_START_STATE);
    bool r = c.bytes.n < c.consumed;
    opennmsmodem_vec_free(&c.bytes);
    return r;
}

opennmsmodem_tc_encoded opennmsmodem_tc_fill_frame(const uint8_t *q, size_t n, size_t room, size_t state) {
    return opennmsmodem_tc_compress(q, OPENNMSMODEM_MIN(n, opennmsmodem_tc_input_window(room)), room, state);
}

bool opennmsmodem_tc_fits_frames(const uint8_t *q, size_t n, size_t frames, size_t room, size_t last_room, size_t state) {
    if (n <= (frames - 1) * room + last_room)
        return true;
    if (frames == 1) {
        if (n > opennmsmodem_tc_input_window(room))
            return false;
        opennmsmodem_tc_encoded c = opennmsmodem_tc_compress(q, n, last_room, state);
        bool r = c.consumed == n;
        opennmsmodem_vec_free(&c.bytes);
        return r;
    }
    if (n > opennmsmodem_tc_input_window(2 * room))
        return false;
    opennmsmodem_tc_encoded c = opennmsmodem_tc_compress(q, n, room, state);
    size_t r = n - c.consumed;
    bool ok = r == 0;
    if (!ok) {
        opennmsmodem_tc_encoded d = opennmsmodem_tc_compress(q + c.consumed, r, OPENNMSMODEM_MIN(r, last_room), c.end_state);
        ok = d.consumed == r;
        opennmsmodem_vec_free(&d.bytes);
    }
    opennmsmodem_vec_free(&c.bytes);
    return ok;
}

bool opennmsmodem_tc_decompress(const uint8_t *payload, size_t n, opennmsmodem_bytes *out, size_t *end_state) {
    const tc_state *t = tc_tables();
    opennmsmodem_bits b = {0};
    opennmsmodem_bits_unpack(payload, n, &b);
    if (b.n == 0) {
        opennmsmodem_vec_free(&b);
        return false;
    }
    uint8_t p = b.v[b.n - 1];
    while (b.n > 0 && b.v[b.n - 1] == p)
        b.n--;
    if (b.n < 3) {
        opennmsmodem_vec_free(&b);
        return false;
    }
    size_t state = (size_t) ((b.v[0] << 2) | (b.v[1] << 1) | b.v[2]) + 1;
    size_t i = 3;
    size_t base = out->n;
    while (i < b.n) {
        const tc_state *st = &t[state - 1];
        bool found = false;
        size_t maxl = OPENNMSMODEM_MIN((size_t) MAX_CODE, b.n - i);
        for (size_t l = 1; l <= maxl && !found; l++) {
            uint64_t key = 0;
            for (size_t k = 0; k < l; k++)
                key = (key << 1) | b.v[i + k];
            for (size_t e = 0; e < st->nentries; e++)
                if (st->entries[e].clen == l && st->entries[e].key == key) {
                    if (out->n - base + st->entries[e].plen > OPENNMSMODEM_TC_MAX_OUT) {
                        out->n = base;
                        opennmsmodem_vec_free(&b);
                        return false;
                    }
                    opennmsmodem_vec_append(out, st->entries[e].phrase, st->entries[e].plen);
                    if (st->entries[e].next != 0)
                        state = st->entries[e].next;
                    i += l;
                    found = true;
                    break;
                }
            if (!found && st->has_escape && st->elen == l && st->ekey == key) {
                state = st->enext;
                i += l;
                found = true;
            }
        }
        if (!found) {
            out->n = base;
            opennmsmodem_vec_free(&b);
            return false;
        }
    }
    opennmsmodem_vec_free(&b);
    if (end_state)
        *end_state = state;
    return true;
}

// Host events.

void opennmsmodem_host_settings_init(opennmsmodem_host_settings *s, const char *mycall, uint32_t retries) {
    memset(s, 0, sizeof *s);
    snprintf(s->mycalls[0], sizeof s->mycalls[0], "%s", mycall);
    s->nmycalls = 1;
    s->retries = retries;
    s->compression = OPENNMSMODEM_COMP_TEXT;
}

void opennmsmodem_host_event_free(opennmsmodem_host_event *e) {
    opennmsmodem_vec_free(&e->data);
}

opennmsmodem_host_event opennmsmodem_host_event_make(opennmsmodem_host_kind kind) {
    opennmsmodem_host_event e;
    memset(&e, 0, sizeof e);
    e.kind = kind;
    return e;
}

opennmsmodem_host_event opennmsmodem_host_event_bytes(opennmsmodem_host_kind kind, const uint8_t *data, size_t n) {
    opennmsmodem_host_event e = opennmsmodem_host_event_make(kind);
    opennmsmodem_vec_append(&e.data, data, n);
    return e;
}

opennmsmodem_host_event opennmsmodem_host_event_log(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0)
        n = 0;
    if ((size_t) n >= sizeof buf)
        n = (int) sizeof buf - 1;
    return opennmsmodem_host_event_bytes(OPENNMSMODEM_HE_LOG, (const uint8_t *) buf, (size_t) n);
}

// CQ frames.

const char OPENNMSMODEM_CALL_ALPHABET[38] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

bool opennmsmodem_call_parse(const char *call, size_t *base_len, uint8_t *ssid) {
    const char *dash = strchr(call, '-');
    size_t bl = dash ? (size_t) (dash - call) : strlen(call);
    unsigned s = 0;
    if (dash) {
        const char *q = dash + 1;
        if (!*q)
            return false;
        if (*q == '+')
            q++;
        if (!*q)
            return false;
        for (; *q; q++) {
            if (*q < '0' || *q > '9')
                return false;
            s = s * 10 + (unsigned) (*q - '0');
            if (s > 255)
                return false;
        }
        if (s > 15)
            return false;
    }
    if (bl < 1 || bl > 7)
        return false;
    for (size_t i = 0; i < bl; i++) {
        char c = call[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
            return false;
    }
    if (base_len)
        *base_len = bl;
    if (ssid)
        *ssid = (uint8_t) s;
    return true;
}

void opennmsmodem_cq_host_line(const opennmsmodem_cq *cq, char *out, size_t cap) {
    static const uint32_t hz[3] = {500, 2300, 2750};
    if (!cq->has_bw)
        snprintf(out, cap, "CQFRAME %s", cq->call);
    else if (cq->bw_known)
        snprintf(out, cap, "CQFRAME %s %u", cq->call, hz[cq->bw]);
    else
        snprintf(out, cap, "CQFRAME %s ", cq->call);
}
