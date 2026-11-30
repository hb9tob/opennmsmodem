/// @file ax25.c
/// @brief VARA compact encoding of AX.25 / APRS frames and KISS unproto fragmentation.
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

#include "ax25.h"

#include <ctype.h>
#include <string.h>

#include "crc.h"

static const char LONG[54] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789!:#$%&'()*+,-./;";
static const char *const ALIASES[5] = {"WIDE", "PNW", "MW", "OR", "WA"};
static const char *const DICTIONARY[9] = {"/A=00", "VARA", "PinPoint", "HF ", "ack", "APRS", "ping{", "Digi", "Gate"};
static const char SYMBOL_TABLES[9] = "/\\IRVTDS";
static const char SYMBOL_TABLES_CODED[8] = "/\\IRVDS";
static const char *const WIDE_TOKENS[8] = {"WIDE1-1", "WIDE1", "WIDE1-2", "WIDE1-3", "WIDE2", "WIDE2-1", "WIDE2-2", "WIDE2-3"};

typedef struct {
    char sym;
    const char *name;
    size_t ni, si, w;
} pair_t;

static const pair_t PAIRS[5] = {{'!', "WIDE", 4, 6, 2}, {':', "PNW", 3, 5, 1}, {'#', "MW", 2, 4, 1}, {'$', "OR", 2, 4, 1}, {'%', "WA", 2, 4, 1}};

typedef struct {
    const char *name;
    char sym;
} fixed_t;

static const fixed_t FIXED[7] = {{"ALL", '&'}, {"CQ", '\''}, {"APBPQ1", '+'}, {"APJYC1", ','}, {"APOPYT", '-'}, {"APU25N", '.'}, {"APVARA", '/'}};

typedef struct {
    char sym;
    const char *pre;
    uint64_t lo, hi;
    size_t w;
} numbered_t;

static const numbered_t NUMBERED[3] = {{'(', "APIN", 20, 36, 4}, {')', "APWW", 11, 19, 3}, {'*', "APDR", 16, 48, 5}};

static size_t call_len(opennmsmodem_kiss_cmd cmd) {
    return cmd == OPENNMSMODEM_KISS_AX25_LONG ? 7 : 6;
}

static size_t addr_end(size_t digis, size_t l) {
    return (digis + 2) * (l + 1);
}

static uint64_t sym(char c) {
    return (uint64_t) (strchr(LONG, c) - LONG);
}

static bool alpha(char c, uint64_t *out) {
    if (!c)
        return false;
    const char *p = strchr(OPENNMSMODEM_CALL_ALPHABET, c);
    if (!p)
        return false;
    *out = (uint64_t) (p - OPENNMSMODEM_CALL_ALPHABET);
    return true;
}

static bool starts(const char *s, const char *p) {
    return strncmp(s, p, strlen(p)) == 0;
}

static uint64_t num(const char *c, size_t a, size_t b) {
    size_t n = strlen(c);
    a = OPENNMSMODEM_MIN(a, n);
    b = OPENNMSMODEM_MIN(b, n);
    return b > a ? opennmsmodem_vb_val((const uint8_t *) c + a, b - a) : 0;
}

static uint64_t nbit(const char *c, size_t i) {
    return i < strlen(c) && c[i] == '2' ? 1 : 0;
}

opennmsmodem_ax25_err opennmsmodem_token_encode(const char *call, size_t cl, opennmsmodem_bits *out) {
    for (int i = 0; i < 8; i++)
        if (!strcmp(call, WIDE_TOKENS[i])) {
            opennmsmodem_bits_push(out, sym('!'), 6);
            opennmsmodem_bits_push(out, nbit(call, 4), 1);
            opennmsmodem_bits_push(out, num(call, 6, 7), 2);
            return OPENNMSMODEM_AX25_OK;
        }
    for (int k = 1; k < 5; k++) {
        const pair_t *p = &PAIRS[k];
        char c[4][16];
        snprintf(c[0], sizeof c[0], "%s1-1", p->name);
        snprintf(c[1], sizeof c[1], "%s1", p->name);
        snprintf(c[2], sizeof c[2], "%s2", p->name);
        snprintf(c[3], sizeof c[3], "%s2-1", p->name);
        for (int i = 0; i < 4; i++)
            if (!strcmp(call, c[i])) {
                opennmsmodem_bits_push(out, sym(p->sym), 6);
                opennmsmodem_bits_push(out, nbit(call, p->ni), 1);
                opennmsmodem_bits_push(out, num(call, p->si, p->si + 1), p->w);
                return OPENNMSMODEM_AX25_OK;
            }
    }
    for (int i = 0; i < 7; i++)
        if (!strcmp(call, FIXED[i].name)) {
            opennmsmodem_bits_push(out, sym(FIXED[i].sym), 6);
            return OPENNMSMODEM_AX25_OK;
        }
    bool dash = strchr(call, '-') != NULL;
    bool plain_ap = starts(call, "AP") && !dash;
    for (int i = 0; i < 3; i++) {
        uint64_t v = num(call, 4, 6);
        if (starts(call, NUMBERED[i].pre) && !dash && v >= NUMBERED[i].lo && v < NUMBERED[i].hi) {
            opennmsmodem_bits_push(out, sym(NUMBERED[i].sym), 6);
            opennmsmodem_bits_push(out, v - NUMBERED[i].lo, NUMBERED[i].w);
            return OPENNMSMODEM_AX25_OK;
        }
    }
    size_t n = strlen(call);
    if (plain_ap) {
        opennmsmodem_bits_push(out, sym(';'), 6);
        for (size_t i = 2; i < n; i++) {
            uint64_t a;
            if (!alpha(call[i], &a))
                return OPENNMSMODEM_AX25_BAD_CALL;
            opennmsmodem_bits_push(out, a, 6);
        }
        if (n < cl)
            opennmsmodem_bits_push(out, 0, 6);
        return OPENNMSMODEM_AX25_OK;
    }
    const char *d = strchr(call, '-');
    size_t bl = d ? (size_t) (d - call) : n;
    for (size_t i = 0; i < bl; i++) {
        uint64_t a;
        if (!alpha((char) toupper((unsigned char) call[i]), &a))
            return OPENNMSMODEM_AX25_BAD_CALL;
        opennmsmodem_bits_push(out, a, 6);
    }
    if (bl < cl)
        opennmsmodem_bits_push(out, 0, 6);
    opennmsmodem_bits_push(out, d ? opennmsmodem_vb_val((const uint8_t *) d + 1, strlen(d + 1)) : 0, 4);
    return OPENNMSMODEM_AX25_OK;
}

static void sappend(char *out, size_t cap, char c) {
    size_t n = strlen(out);
    if (n + 1 < cap) {
        out[n] = c;
        out[n + 1] = 0;
    }
}

bool opennmsmodem_token_decode(opennmsmodem_reader *r, size_t cl, char *out, size_t cap) {
    uint64_t v;
    if (!opennmsmodem_reader_take(r, 6, &v) || v >= 53)
        return false;
    char ch = LONG[v];
    for (int k = 0; k < 5; k++)
        if (PAIRS[k].sym == ch) {
            bool b;
            char t[8];
            if (!opennmsmodem_reader_bit(r, &b) || !opennmsmodem_reader_text(r, PAIRS[k].w, t))
                return false;
            uint64_t nn = opennmsmodem_vb_val((const uint8_t *) t, strlen(t));
            if (nn > 0)
                snprintf(out, cap, "%s%c-%llu", PAIRS[k].name, b ? '2' : '1', (unsigned long long) nn);
            else
                snprintf(out, cap, "%s%c", PAIRS[k].name, b ? '2' : '1');
            return true;
        }
    for (int i = 0; i < 7; i++)
        if (FIXED[i].sym == ch) {
            snprintf(out, cap, "%s", FIXED[i].name);
            return true;
        }
    for (int i = 0; i < 3; i++)
        if (NUMBERED[i].sym == ch) {
            if (!opennmsmodem_reader_take(r, NUMBERED[i].w, &v))
                return false;
            snprintf(out, cap, "%s%02llu", NUMBERED[i].pre, (unsigned long long) (v + NUMBERED[i].lo));
            return true;
        }
    if (ch == ';') {
        snprintf(out, cap, "AP");
        for (size_t i = 2; i < cl; i++) {
            if (!opennmsmodem_reader_take(r, 6, &v) || v >= 37)
                return false;
            char c = OPENNMSMODEM_CALL_ALPHABET[v];
            if (c == ' ')
                break;
            sappend(out, cap, c);
        }
        return true;
    }
    out[0] = 0;
    sappend(out, cap, ch);
    for (size_t i = 1; i < cl; i++) {
        if (!opennmsmodem_reader_take(r, 6, &v))
            return false;
        if (v >= 37)
            continue;
        char c = OPENNMSMODEM_CALL_ALPHABET[v];
        if (c == ' ')
            break;
        sappend(out, cap, c);
    }
    uint64_t ssid;
    if (!opennmsmodem_reader_take(r, 4, &ssid))
        return false;
    if (ssid > 0) {
        size_t m = strlen(out);
        snprintf(out + m, cap - m, "-%llu", (unsigned long long) ssid);
    }
    return true;
}

static bool data_starts(const uint8_t *d, size_t n, size_t i, const char *p) {
    size_t m = strlen(p);
    return i + m <= n && !memcmp(d + i, p, m);
}

static bool rust_ws(uint8_t c) {
    return c == ' ' || (c >= 9 && c <= 13);
}

static bool parse_u64_trim(const uint8_t *s, size_t n, uint64_t *out) {
    size_t a = 0, b = n;
    while (a < b && rust_ws(s[a]))
        a++;
    while (b > a && rust_ws(s[b - 1]))
        b--;
    if (a < b && s[a] == '+')
        a++;
    if (a == b)
        return false;
    uint64_t v = 0;
    for (size_t i = a; i < b; i++) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        if (__builtin_mul_overflow(v, (uint64_t) 10, &v) || __builtin_add_overflow(v, (uint64_t) (s[i] - '0'), &v))
            return false;
    }
    *out = v;
    return true;
}

static opennmsmodem_ax25_err text_encode(const uint8_t *data, size_t n, size_t i, opennmsmodem_aprs_type mode, opennmsmodem_bits *out) {
    while (i < n) {
        int m = -1;
        for (int k = 0; k < 9; k++)
            if (data_starts(data, n, i, DICTIONARY[k])) {
                m = k;
                break;
            }
        if (m < 0) {
            opennmsmodem_bits_push_bfi(out, data[i], 7);
        } else {
            opennmsmodem_bits_push_bfi(out, (uint64_t) m + 1, 7);
            if (m == 0 && i + 8 < n && opennmsmodem_aprs_has_position(mode)) {
                uint64_t alt;
                if (!parse_u64_trim(data + i + 5, 4, &alt))
                    return OPENNMSMODEM_AX25_FORMAT;
                opennmsmodem_bits_push_bfi(out, alt, 14);
                i += 4;
            }
            i += strlen(DICTIONARY[m]) - 1;
        }
        i++;
    }
    return OPENNMSMODEM_AX25_OK;
}

static void text_decode(opennmsmodem_reader *r, opennmsmodem_aprs_type mode, opennmsmodem_bytes *out) {
    uint64_t v;
    while (opennmsmodem_reader_take(r, 7, &v)) {
        if (v == 0)
            continue;
        if (v >= 32) {
            opennmsmodem_vec_push(out, (uint8_t) v);
        } else if (v == 1) {
            opennmsmodem_vec_append(out, DICTIONARY[0], strlen(DICTIONARY[0]));
            if (opennmsmodem_aprs_has_position(mode)) {
                size_t k = OPENNMSMODEM_MIN(opennmsmodem_reader_remaining(r), (size_t) 14);
                uint64_t alt = 0;
                if (!opennmsmodem_reader_take(r, k, &alt))
                    alt = 0;
                r->pos += 14 - k;
                char s[24];
                int m = snprintf(s, sizeof s, "%04llu", (unsigned long long) alt);
                opennmsmodem_vec_append(out, s, (size_t) m);
            }
        } else if (v <= 9) {
            opennmsmodem_vec_append(out, DICTIONARY[v - 1], strlen(DICTIONARY[v - 1]));
        }
    }
}

static bool at(const uint8_t *d, size_t n, size_t i, uint8_t *out) {
    if (i >= n)
        return false;
    *out = d[i];
    return true;
}

// Number of bytes of d[from, to) that lie inside the n bytes of d, at most room.
static size_t span(size_t n, size_t from, size_t to, size_t room) {
    size_t lo = OPENNMSMODEM_MIN(from, n);
    size_t hi = OPENNMSMODEM_MIN(to, n);
    size_t count = hi > lo ? hi - lo : 0;
    return OPENNMSMODEM_MIN(count, room);
}

static uint64_t joined(const uint8_t *d, size_t n, size_t a, size_t b, size_t c, size_t e) {
    uint8_t tmp[64];
    size_t first = span(n, a, b, sizeof tmp);
    size_t second = span(n, c, e, sizeof tmp - first);
    if (first)
        memcpy(tmp, d + OPENNMSMODEM_MIN(a, n), first);
    if (second)
        memcpy(tmp + first, d + OPENNMSMODEM_MIN(c, n), second);
    return opennmsmodem_vb_val(tmp, first + second);
}

static opennmsmodem_ax25_err latlon_encode(const uint8_t *d, size_t n, size_t p, opennmsmodem_aprs_type mode, opennmsmodem_bits *out) {
    uint8_t c;
    opennmsmodem_bits_push_bfi(out, joined(d, n, p, p + 4, p + 5, p + 7), 20);
    if (!at(d, n, p + 7, &c))
        return OPENNMSMODEM_AX25_SHORT;
    if (c == 'N')
        opennmsmodem_bits_bit(out, true);
    else if (c == 'S')
        opennmsmodem_bits_bit(out, false);
    p += 8;
    uint8_t tbl;
    if (!at(d, n, p, &tbl))
        return OPENNMSMODEM_AX25_SHORT;
    if (tbl && strchr(SYMBOL_TABLES_CODED, tbl)) {
        opennmsmodem_bits_bit(out, true);
        opennmsmodem_bits_push(out, (uint64_t) (strchr(SYMBOL_TABLES, tbl) - SYMBOL_TABLES), 3);
    } else {
        opennmsmodem_bits_bit(out, false);
        opennmsmodem_bits_push_bfi(out, tbl, 7);
    }
    p += 1;
    opennmsmodem_bits_push_bfi(out, joined(d, n, p, p + 5, p + 6, p + 8), 21);
    if (!at(d, n, p + 8, &c))
        return OPENNMSMODEM_AX25_SHORT;
    if (c == 'W')
        opennmsmodem_bits_bit(out, true);
    else if (c == 'E')
        opennmsmodem_bits_bit(out, false);
    p += 9;
    if (!at(d, n, p, &c))
        return OPENNMSMODEM_AX25_SHORT;
    opennmsmodem_bits_push_bfi(out, c, 7);
    return text_encode(d, n, p + 1, mode, out);
}

static bool trim_ws(uint8_t c) {
    return (c >= 9 && c <= 13) || (c >= 28 && c <= 32);
}

static void trim_slice(const uint8_t *s, size_t n, size_t *a, size_t *b) {
    size_t x = 0;
    while (x < n && trim_ws(s[x]))
        x++;
    size_t y = n;
    while (y > x && trim_ws(s[y - 1]))
        y--;
    *a = x;
    *b = y;
}

static void upper_str(const uint8_t *s, size_t n, char *out, size_t cap) {
    size_t k = 0;
    for (size_t i = 0; i < n && k + 1 < cap; i++)
        out[k++] = (char) toupper(s[i] < 0x80 ? s[i] : '?');
    out[k] = 0;
}

static opennmsmodem_ax25_err aprs_encode(opennmsmodem_aprs_type mode, const uint8_t *d, size_t n, size_t p, size_t cl, opennmsmodem_bits *out) {
    switch (mode) {
        case OPENNMSMODEM_APRS_TEXT:
            return text_encode(d, n, p, mode, out);
        case OPENNMSMODEM_APRS_POSITION:
            return latlon_encode(d, n, p, mode, out);
        case OPENNMSMODEM_APRS_TS_POSITION: {
            size_t a = OPENNMSMODEM_MIN(p, n), b = OPENNMSMODEM_MIN(p + 6, n);
            opennmsmodem_bits_push_bfi(out, opennmsmodem_vb_val(d + a, b - a), 20);
            return latlon_encode(d, n, p + 7, mode, out);
        }
        default: {
            size_t a0 = OPENNMSMODEM_MIN(p, n), b0 = OPENNMSMODEM_MIN(p + 9, n), a, b;
            trim_slice(d + a0, b0 - a0, &a, &b);
            char addressee[32];
            upper_str(d + a0 + a, b - a, addressee, sizeof addressee);
            opennmsmodem_ax25_err e = opennmsmodem_token_encode(addressee, cl, out);
            if (e != OPENNMSMODEM_AX25_OK)
                return e;
            return text_encode(d, n, p + 10, OPENNMSMODEM_APRS_MESSAGE, out);
        }
    }
}

static bool latlon_decode(opennmsmodem_reader *r, opennmsmodem_aprs_type mode, opennmsmodem_bytes *out) {
    uint64_t v;
    bool b;
    char s[32];
    if (!opennmsmodem_reader_take(r, 20, &v))
        return false;
    int m = snprintf(s, sizeof s, "%06llu", (unsigned long long) v);
    opennmsmodem_vec_append(out, s, 4);
    opennmsmodem_vec_push(out, '.');
    opennmsmodem_vec_append(out, s + 4, (size_t) m - 4);
    if (!opennmsmodem_reader_bit(r, &b))
        return false;
    opennmsmodem_vec_push(out, b ? 'N' : 'S');
    if (!opennmsmodem_reader_bit(r, &b))
        return false;
    if (b) {
        if (!opennmsmodem_reader_take(r, 3, &v))
            return false;
        opennmsmodem_vec_push(out, (uint8_t) SYMBOL_TABLES[v]);
    } else {
        if (!opennmsmodem_reader_take(r, 7, &v))
            return false;
        opennmsmodem_vec_push(out, (uint8_t) v);
    }
    if (!opennmsmodem_reader_take(r, 21, &v))
        return false;
    m = snprintf(s, sizeof s, "%07llu", (unsigned long long) v);
    opennmsmodem_vec_append(out, s, 5);
    opennmsmodem_vec_push(out, '.');
    opennmsmodem_vec_append(out, s + 5, (size_t) m - 5);
    if (!opennmsmodem_reader_bit(r, &b))
        return false;
    opennmsmodem_vec_push(out, b ? 'W' : 'E');
    if (!opennmsmodem_reader_take(r, 7, &v))
        return false;
    opennmsmodem_vec_push(out, (uint8_t) v);
    text_decode(r, mode, out);
    return true;
}

static bool aprs_decode(opennmsmodem_aprs_type mode, opennmsmodem_reader *r, size_t cl, opennmsmodem_bytes *out) {
    switch (mode) {
        case OPENNMSMODEM_APRS_TEXT:
            text_decode(r, mode, out);
            return true;
        case OPENNMSMODEM_APRS_POSITION:
            opennmsmodem_vec_push(out, '!');
            return latlon_decode(r, mode, out);
        case OPENNMSMODEM_APRS_TS_POSITION: {
            uint64_t v;
            if (!opennmsmodem_reader_take(r, 20, &v))
                return false;
            char s[32];
            int m = snprintf(s, sizeof s, "@%06lluh", (unsigned long long) v);
            size_t base = out->n;
            opennmsmodem_vec_append(out, s, (size_t) m);
            if (!latlon_decode(r, mode, out)) {
                out->n = base;
                return false;
            }
            return true;
        }
        default: {
            char a[32];
            if (!opennmsmodem_token_decode(r, cl, a, sizeof a))
                return false;
            char s[48];
            int m = snprintf(s, sizeof s, ":%-9s:", a);
            opennmsmodem_vec_append(out, s, (size_t) m);
            text_decode(r, OPENNMSMODEM_APRS_MESSAGE, out);
            return true;
        }
    }
}

static opennmsmodem_ax25_err addr_call(const uint8_t *f, size_t n, size_t off, size_t l, char *out) {
    if (off + l > n)
        return OPENNMSMODEM_AX25_SHORT;
    uint8_t raw[8];
    for (size_t i = 0; i < l; i++)
        raw[i] = f[off + i] >> 1;
    size_t a, b;
    trim_slice(raw, l, &a, &b);
    size_t k = 0;
    for (size_t i = a; i < b; i++)
        out[k++] = (char) raw[i];
    out[k] = 0;
    uint8_t s;
    if (!at(f, n, off + l, &s))
        return OPENNMSMODEM_AX25_SHORT;
    uint8_t ssid = (s & 0x1E) >> 1;
    if (ssid != 0)
        snprintf(out + k, OPENNMSMODEM_CALL_MAX - k, "-%u", ssid);
    return OPENNMSMODEM_AX25_OK;
}

static void upper_inplace(char *s) {
    for (; *s; s++)
        *s = (char) toupper((unsigned char) *s);
}

static opennmsmodem_aprs_type classify(const uint8_t *f, size_t len, const opennmsmodem_ax25_rec *rec, opennmsmodem_kiss_cmd cmd) {
    size_t n = rec->ndigis;
    size_t i = addr_end(n, rec->call_len) + 2;
    // The body starts after the control and PID bytes only for UI frames with PID F0; any other frame sends them in the
    // body, so a byte above 0x7F among them makes the frame binary.
    bool ui = rec->ctrl == OPENNMSMODEM_UI_CTRL && rec->pid == OPENNMSMODEM_PID_NO_L3;
    for (size_t k = addr_end(n, rec->call_len) + (ui ? 2 : 0); k < len; k++)
        if (f[k] > 0x7F)
            return OPENNMSMODEM_APRS_BINARY;
    if (!starts(rec->dest, "AP") || cmd == OPENNMSMODEM_KISS_AX25_LONG || i >= len)
        return OPENNMSMODEM_APRS_TEXT;
    size_t ub = len - 1;
#define DIG(k) (f[k] >= '0' && f[k] <= '9')
    uint8_t c = f[i];
    if (i + 19 <= ub && (c == '!' || c == '=') && DIG(i + 1) && f[i + 5] == '.' && (f[i + 8] == 'N' || f[i + 8] == 'S') && f[i + 15] == '.' &&
        (f[i + 18] == 'W' || f[i + 18] == 'E'))
        return OPENNMSMODEM_APRS_POSITION;
    if (i + 26 <= ub && (c == '@' || c == '/') && DIG(i + 1) && f[i + 7] == 'h' && f[i + 12] == '.' && (f[i + 15] == 'N' || f[i + 15] == 'S') &&
        f[i + 22] == '.' && (f[i + 25] == 'W' || f[i + 25] == 'E'))
        return OPENNMSMODEM_APRS_TS_POSITION;
#undef DIG
    if (i + 10 <= ub && c == ':' && f[i + 10] == ':')
        return OPENNMSMODEM_APRS_MESSAGE;
    if (i + 20 <= ub && c == '}') {
        int gt = 0, comma = 0;
        for (size_t j = i; j <= ub; j++) {
            if (f[j] == '>') {
                gt++;
            } else if (f[j] == ',') {
                if (comma == 0 && !(j + 7 <= len && !memcmp(f + j + 1, "TCPIP,", 6)))
                    return OPENNMSMODEM_APRS_TEXT;
                comma++;
            } else if (f[j] == '*' && gt == 1 && comma == 2 && j + 1 < len && f[j + 1] == ':') {
                return OPENNMSMODEM_APRS_THIRD_PARTY;
            }
        }
    }
    return OPENNMSMODEM_APRS_TEXT;
}

opennmsmodem_ax25_err opennmsmodem_ax25_parse(const uint8_t *frame, size_t n, opennmsmodem_kiss_cmd cmd, opennmsmodem_ax25_rec *rec) {
    memset(rec, 0, sizeof *rec);
    size_t l = call_len(cmd), a = l + 1;
    rec->call_len = l;
    opennmsmodem_ax25_err e;
    if ((e = addr_call(frame, n, 0, l, rec->dest)) != OPENNMSMODEM_AX25_OK)
        return e;
    upper_inplace(rec->dest);
    if ((e = addr_call(frame, n, a, l, rec->src)) != OPENNMSMODEM_AX25_OK)
        return e;
    upper_inplace(rec->src);
    size_t pos = 2 * a - 1;
    uint8_t b;
    for (;;) {
        if (!at(frame, n, pos, &b))
            return OPENNMSMODEM_AX25_SHORT;
        if ((b & 1) != 0 || rec->ndigis >= 8)
            break;
        if ((e = addr_call(frame, n, pos + 1, l, rec->digis[rec->ndigis])) != OPENNMSMODEM_AX25_OK)
            return e;
        uint8_t hb;
        if (!at(frame, n, pos + a, &hb))
            return OPENNMSMODEM_AX25_SHORT;
        rec->h[rec->ndigis++] = (hb >> 7) == 1;
        pos += a;
    }
    if (!at(frame, n, pos + 1, &rec->ctrl) || !at(frame, n, pos + 2, &rec->pid))
        return OPENNMSMODEM_AX25_SHORT;
    size_t nd = rec->ndigis;
    if (nd > 0)
        for (int k = 0; k < 5; k++) {
            bool all = true;
            for (size_t d = 1; d <= nd && all; d++) {
                char want[OPENNMSMODEM_CALL_MAX];
                snprintf(want, sizeof want, "%s%zu-1", ALIASES[k], d);
                all = !strcmp(rec->digis[d - 1], want);
            }
            if (all) {
                rec->alias = (size_t) k + 1;
                break;
            }
        }
    rec->aprs_type = classify(frame, n, rec, cmd);
    return OPENNMSMODEM_AX25_OK;
}

static opennmsmodem_ax25_err collect(const uint8_t *f, size_t n, size_t i, uint8_t stop, size_t span, char *s, size_t cap, size_t *next) {
    size_t k = 0;
    s[0] = 0;
    for (size_t j = i; j <= i + span; j++) {
        uint8_t c;
        if (!at(f, n, j, &c))
            return OPENNMSMODEM_AX25_SHORT;
        if (c == stop) {
            *next = j + 1;
            return OPENNMSMODEM_AX25_OK;
        }
        if (k + 1 < cap) {
            s[k++] = (char) c;
            s[k] = 0;
        }
    }
    *next = i;
    return OPENNMSMODEM_AX25_OK;
}

static void third_party_call(const char *s, char *out, size_t cap) {
    size_t a, b;
    trim_slice((const uint8_t *) s, strlen(s), &a, &b);
    upper_str((const uint8_t *) s + a, b - a, out, cap);
}

opennmsmodem_ax25_err opennmsmodem_ax25_encode(const uint8_t *frame, size_t fn, opennmsmodem_kiss_cmd cmd, opennmsmodem_bytes *outb,
                                               opennmsmodem_ax25_rec *rec_out) {
    opennmsmodem_ax25_rec rec;
    opennmsmodem_ax25_err e = opennmsmodem_ax25_parse(frame, fn, cmd, &rec);
    if (e != OPENNMSMODEM_AX25_OK)
        return e;
    size_t l = rec.call_len, n = rec.ndigis;
    opennmsmodem_aprs_type typ = rec.aprs_type;
    bool ui = rec.ctrl == OPENNMSMODEM_UI_CTRL && rec.pid == OPENNMSMODEM_PID_NO_L3;
    uint8_t hdr = cmd == OPENNMSMODEM_KISS_AX25_LONG ? 0x10 : 0x00;
    if (ui)
        hdr |= 0x40;
    opennmsmodem_bits b = {0};
    if (n > 0) {
        hdr |= (uint8_t) (0x08 | (n - 1));
        for (size_t i = 0; i < n; i++)
            opennmsmodem_bits_bit(&b, rec.h[i]);
    }
    if ((e = opennmsmodem_token_encode(rec.dest, l, &b)) != OPENNMSMODEM_AX25_OK || (e = opennmsmodem_token_encode(rec.src, l, &b)) != OPENNMSMODEM_AX25_OK)
        goto done;
    bool ap = starts(rec.dest, "AP");
    if (n > 0) {
        if (ap && rec.alias > 0) {
            opennmsmodem_bits_bit(&b, true);
            opennmsmodem_bits_push(&b, rec.alias, 3);
        } else {
            if (ap)
                opennmsmodem_bits_bit(&b, false);
            for (size_t i = 0; i < n; i++)
                if ((e = opennmsmodem_token_encode(rec.digis[i], l, &b)) != OPENNMSMODEM_AX25_OK)
                    goto done;
        }
    }
    opennmsmodem_bits_push(&b, (uint64_t) typ, ap ? 3 : 1);
    switch (typ) {
        case OPENNMSMODEM_APRS_TEXT:
        case OPENNMSMODEM_APRS_BINARY: {
            size_t start = addr_end(n, l) + (ui ? 2 : 0);
            const uint8_t *body = frame + OPENNMSMODEM_MIN(start, fn);
            size_t blen = start < fn ? fn - start : 0;
            if (typ == OPENNMSMODEM_APRS_TEXT) {
                opennmsmodem_bits_push_text7(&b, body, blen);
            } else {
                for (size_t i = 0; i < blen; i++)
                    opennmsmodem_bits_push(&b, body[i], 8);
            }
            break;
        }
        case OPENNMSMODEM_APRS_POSITION:
        case OPENNMSMODEM_APRS_TS_POSITION:
        case OPENNMSMODEM_APRS_MESSAGE:
            e = aprs_encode(typ, frame, fn, addr_end(n, l) + 3, l, &b);
            break;
        case OPENNMSMODEM_APRS_THIRD_PARTY: {
            char s[32], t[32];
            size_t i, j, j2;
            if ((e = collect(frame, fn, addr_end(n, l) + 3, '>', 9, s, sizeof s, &i)) != OPENNMSMODEM_AX25_OK)
                break;
            third_party_call(s, t, sizeof t);
            if ((e = opennmsmodem_token_encode(t, l, &b)) != OPENNMSMODEM_AX25_OK)
                break;
            if ((e = collect(frame, fn, i, ',', 9, s, sizeof s, &i)) != OPENNMSMODEM_AX25_OK)
                break;
            third_party_call(s, t, sizeof t);
            if ((e = opennmsmodem_token_encode(t, l, &b)) != OPENNMSMODEM_AX25_OK)
                break;
            if ((e = collect(frame, fn, i, ',', 13, s, sizeof s, &j)) != OPENNMSMODEM_AX25_OK)
                break;
            if (j == i) {
                e = OPENNMSMODEM_AX25_FORMAT;
                break;
            }
            if ((e = collect(frame, fn, j, '*', 9, s, sizeof s, &j2)) != OPENNMSMODEM_AX25_OK)
                break;
            i = j2 != j ? j2 + 1 : j;
            third_party_call(s, t, sizeof t);
            if ((e = opennmsmodem_token_encode(t, l, &b)) != OPENNMSMODEM_AX25_OK)
                break;
            uint8_t c, c1;
            if (!at(frame, fn, i, &c) || !at(frame, fn, i + 1, &c1)) {
                e = OPENNMSMODEM_AX25_SHORT;
                break;
            }
            bool dig = c1 >= '0' && c1 <= '9';
            uint64_t inner;
            opennmsmodem_aprs_type mode;
            size_t p;
            if ((c == '!' || c == '=') && dig) {
                inner = 0;
                mode = OPENNMSMODEM_APRS_POSITION;
                p = i + 1;
            } else if ((c == '@' || c == '/') && dig) {
                inner = 1;
                mode = OPENNMSMODEM_APRS_TS_POSITION;
                p = i + 1;
            } else if (c == ':') {
                inner = 2;
                mode = OPENNMSMODEM_APRS_MESSAGE;
                p = i + 1;
            } else {
                inner = 3;
                mode = OPENNMSMODEM_APRS_TEXT;
                p = i;
            }
            opennmsmodem_bits_push(&b, inner, 2);
            e = aprs_encode(mode, frame, fn, p, l, &b);
            break;
        }
    }
    if (e == OPENNMSMODEM_AX25_OK) {
        while (b.n % 8 != 0)
            opennmsmodem_bits_bit(&b, false);
        opennmsmodem_vec_push(outb, hdr);
        opennmsmodem_bits_pack(&b, outb);
        if (rec_out)
            *rec_out = rec;
    }
done:
    opennmsmodem_vec_free(&b);
    return e;
}

static void call_bytes(const char *call, size_t l, opennmsmodem_bytes *out) {
    const char *d = strchr(call, '-');
    size_t bl = d ? (size_t) (d - call) : strlen(call);
    uint64_t ss = 0;
    if (d) {
        const char *s = d + 1;
        if (!strcmp(s, "T"))
            ss = 16;
        else if (!strcmp(s, "R"))
            ss = 17;
        else if (!strcmp(s, "X"))
            ss = 18;
        else if (!strcmp(s, "L"))
            ss = 19;
        else
            ss = opennmsmodem_vb_val((const uint8_t *) s, strlen(s));
    }
    for (size_t i = 0; i < l; i++) {
        uint8_t c = i < bl ? (uint8_t) toupper((unsigned char) call[i]) : ' ';
        opennmsmodem_vec_push(out, (uint8_t) (c * 2));
    }
    opennmsmodem_vec_push(out, (uint8_t) (0x60 | (uint8_t) ((uint8_t) ss * 2)));
}

bool opennmsmodem_ax25_decode(const uint8_t *buf, size_t bn, opennmsmodem_kiss_cmd *cmd_out, opennmsmodem_bytes *out) {
    if (bn == 0)
        return false;
    uint8_t hdr = buf[0];
    opennmsmodem_kiss_cmd cmd = (hdr & 0x10) ? OPENNMSMODEM_KISS_AX25_LONG : OPENNMSMODEM_KISS_AX25;
    size_t l = call_len(cmd);
    opennmsmodem_bits bits = {0};
    opennmsmodem_bits_unpack(buf + 1, bn - 1, &bits);
    opennmsmodem_reader r = {bits.v, bits.n, 0};
    size_t n = (hdr & 8) ? (size_t) (hdr & 7) + 1 : 0;
    bool h[8] = {false};
    char dest[OPENNMSMODEM_CALL_MAX], src[OPENNMSMODEM_CALL_MAX], digis[8][OPENNMSMODEM_CALL_MAX];
    bool ok = false;
    size_t base = out->n;
    for (size_t i = 0; i < n; i++)
        if (!opennmsmodem_reader_bit(&r, &h[i]))
            goto done;
    if (!opennmsmodem_token_decode(&r, l, dest, sizeof dest) || !opennmsmodem_token_decode(&r, l, src, sizeof src))
        goto done;
    bool ap = starts(dest, "AP");
    if (n > 0) {
        bool al = false;
        if (ap && !opennmsmodem_reader_bit(&r, &al))
            goto done;
        if (ap && al) {
            uint64_t a;
            if (!opennmsmodem_reader_take(&r, 3, &a) || a == 0 || a > 5)
                goto done;
            for (size_t k = 1; k <= n; k++)
                snprintf(digis[k - 1], OPENNMSMODEM_CALL_MAX, "%s%zu-1", ALIASES[a - 1], k);
        } else {
            for (size_t k = 0; k < n; k++)
                if (!opennmsmodem_token_decode(&r, l, digis[k], OPENNMSMODEM_CALL_MAX))
                    goto done;
        }
    }
    uint64_t tc;
    if (!opennmsmodem_reader_take(&r, ap ? 3 : 1, &tc) || tc == 5 || tc > 6)
        goto done;
    opennmsmodem_aprs_type typ = (opennmsmodem_aprs_type) tc;
    call_bytes(dest, l, out);
    call_bytes(src, l, out);
    for (size_t k = 0; k < n; k++)
        call_bytes(digis[k], l, out);
    out->v[out->n - 1] |= 0x01;
    for (size_t k = 0; k < n; k++)
        if (h[k])
            out->v[base + addr_end(k + 1, l) - 1] |= 0x80;
    if (hdr & 0x40) {
        opennmsmodem_vec_push(out, OPENNMSMODEM_UI_CTRL);
        opennmsmodem_vec_push(out, OPENNMSMODEM_PID_NO_L3);
    }
    switch (typ) {
        case OPENNMSMODEM_APRS_TEXT:
            if (!opennmsmodem_reader_text7(&r, out))
                goto done;
            break;
        case OPENNMSMODEM_APRS_BINARY: {
            uint64_t v;
            while (opennmsmodem_reader_take(&r, 8, &v))
                opennmsmodem_vec_push(out, (uint8_t) v);
            break;
        }
        case OPENNMSMODEM_APRS_POSITION:
        case OPENNMSMODEM_APRS_TS_POSITION:
        case OPENNMSMODEM_APRS_MESSAGE:
            if (!aprs_decode(typ, &r, l, out))
                goto done;
            break;
        case OPENNMSMODEM_APRS_THIRD_PARTY: {
            char s1[OPENNMSMODEM_CALL_MAX], s2[OPENNMSMODEM_CALL_MAX], s3[OPENNMSMODEM_CALL_MAX];
            if (!opennmsmodem_token_decode(&r, l, s1, sizeof s1) || !opennmsmodem_token_decode(&r, l, s2, sizeof s2) ||
                !opennmsmodem_token_decode(&r, l, s3, sizeof s3))
                goto done;
            char s[128];
            int m = snprintf(s, sizeof s, "}%s>%s,TCPIP,%s*:", s1, s2, s3);
            opennmsmodem_vec_append(out, s, (size_t) m);
            static const opennmsmodem_aprs_type modes[4] = {OPENNMSMODEM_APRS_POSITION, OPENNMSMODEM_APRS_TS_POSITION, OPENNMSMODEM_APRS_MESSAGE,
                                                            OPENNMSMODEM_APRS_TEXT};
            uint64_t mi;
            if (!opennmsmodem_reader_take(&r, 2, &mi) || !aprs_decode(modes[mi], &r, l, out))
                goto done;
            break;
        }
    }
    ok = true;
done:
    opennmsmodem_vec_free(&bits);
    if (!ok)
        out->n = base;
    else if (cmd_out)
        *cmd_out = cmd;
    return ok;
}

// KISS.

void opennmsmodem_kiss_generic_encode(const uint8_t *data, size_t n, opennmsmodem_bytes *out) {
    opennmsmodem_bits b = {0};
    bool seven = true;
    for (size_t i = 0; i < n; i++)
        if (data[i] > 0x7F)
            seven = false;
    if (seven) {
        opennmsmodem_bits_push_text7(&b, data, n);
    } else {
        for (size_t i = 0; i < n; i++)
            opennmsmodem_bits_push(&b, data[i], 8);
    }
    opennmsmodem_vec_push(out, (uint8_t) (0x20 | (seven ? 1 : 0)));
    opennmsmodem_bits_pack(&b, out);
    opennmsmodem_vec_free(&b);
}

void opennmsmodem_kiss_generic_decode(const uint8_t *buf, size_t n, opennmsmodem_bytes *out) {
    if (n == 0)
        return;
    if ((buf[0] & 1) == 0) {
        opennmsmodem_vec_append(out, buf + 1, n - 1);
        return;
    }
    opennmsmodem_bits b = {0};
    opennmsmodem_bits_unpack(buf + 1, n - 1, &b);
    opennmsmodem_reader r = {b.v, b.n, 0};
    size_t base = out->n;
    if (!opennmsmodem_reader_text7(&r, out))
        out->n = base;
    opennmsmodem_vec_free(&b);
}

opennmsmodem_ax25_err opennmsmodem_kiss_encode(opennmsmodem_kiss_cmd cmd, const uint8_t *data, size_t n, opennmsmodem_kiss_buffer *out) {
    memset(out, 0, sizeof *out);
    if (cmd == OPENNMSMODEM_KISS_GENERIC) {
        opennmsmodem_kiss_generic_encode(data, n, &out->bytes);
        out->aprs_type = OPENNMSMODEM_APRS_TEXT;
        return OPENNMSMODEM_AX25_OK;
    }
    opennmsmodem_ax25_rec rec;
    opennmsmodem_ax25_err e = opennmsmodem_ax25_encode(data, n, cmd, &out->bytes, &rec);
    if (e == OPENNMSMODEM_AX25_OK)
        out->aprs_type = rec.aprs_type;
    return e;
}

bool opennmsmodem_kiss_decode(const uint8_t *buf, size_t n, opennmsmodem_kiss_cmd *cmd, opennmsmodem_bytes *out) {
    if (n == 0)
        return false;
    switch ((buf[0] >> 4) & 3) {
        case 2:
            *cmd = OPENNMSMODEM_KISS_GENERIC;
            opennmsmodem_kiss_generic_decode(buf, n, out);
            return true;
        case 0:
        case 1:
            return opennmsmodem_ax25_decode(buf, n, cmd, out);
        default:
            return false;
    }
}

size_t opennmsmodem_kiss_frags_needed(size_t total, size_t field) {
    size_t a = total + 1 > field ? total + 1 - field : 0;
    return opennmsmodem_div_ceil(a, field - 1) + 1;
}

size_t opennmsmodem_kiss_count_for_field(size_t total, size_t field) {
    return total <= field ? 1 : opennmsmodem_kiss_frags_needed(total, field);
}

uint8_t opennmsmodem_kiss_crc_bits(const uint8_t *buf, size_t n, uint8_t mask) {
    return (uint8_t) ((uint8_t) (opennmsmodem_crc16_genibus(buf, n) >> 8) & mask);
}

void opennmsmodem_kiss_split(const uint8_t *b, size_t n, size_t count, size_t field, uint8_t crc_mask, opennmsmodem_blocks *out) {
    if (n == 0)
        return;
    uint8_t hdr = b[0];
    const uint8_t *rest = b + 1;
    size_t rn = n - 1;
    size_t start = out->n;
    while (out->n == start || rn > 0) {
        opennmsmodem_bytes f = {0};
        opennmsmodem_vec_push(&f, (uint8_t) (hdr | 0x80));
        if (out->n == start && count > 1)
            opennmsmodem_vec_push(&f, (uint8_t) ((uint8_t) (count - 2) | opennmsmodem_kiss_crc_bits(b, n, crc_mask)));
        if (field < f.n || (field == f.n && rn > 0)) {
            opennmsmodem_vec_free(&f);
            while (out->n > start) {
                opennmsmodem_vec_free(&out->v[out->n - 1]);
                out->n--;
            }
            return;
        }
        size_t room = field - f.n;
        size_t k = OPENNMSMODEM_MIN(rn, room);
        opennmsmodem_vec_append(&f, rest, k);
        rest += k;
        rn -= k;
        if (rn == 0)
            f.v[0] &= 0x7F;
        opennmsmodem_vec_push(out, f);
    }
}

void opennmsmodem_reassembler_init(opennmsmodem_reassembler *r, uint8_t crc_mask) {
    memset(r, 0, sizeof *r);
    r->crc_mask = crc_mask;
}

void opennmsmodem_reassembler_free(opennmsmodem_reassembler *r) {
    opennmsmodem_vec_free(&r->buf);
}

void opennmsmodem_reassembler_reset(opennmsmodem_reassembler *r) {
    r->buf.n = 0;
    r->nfrag = 0;
    r->overflow = false;
}

opennmsmodem_push opennmsmodem_reassembler_join(opennmsmodem_reassembler *r, const uint8_t *f, size_t flen, size_t n, opennmsmodem_bytes *out) {
    if (n == 0 || n > flen)
        return OPENNMSMODEM_PUSH_DROPPED;
    bool more = (f[0] & 0x80) != 0;
    if (r->overflow) {
        r->overflow = more;
        return OPENNMSMODEM_PUSH_DROPPED;
    }
    size_t start = 1;
    if (r->buf.n == 0) {
        if (more) {
            if (flen < 2)
                return OPENNMSMODEM_PUSH_DROPPED;
            start = 2;
            r->count = f[1];
        }
        r->nfrag = 0;
        opennmsmodem_vec_push(&r->buf, f[0]);
    }
    size_t s = OPENNMSMODEM_MIN(start, n);
    size_t tl = n - s;
    if (r->buf.n + tl > OPENNMSMODEM_KISS_RX_BUFFER || r->nfrag >= OPENNMSMODEM_KISS_RX_MAX_FRAGMENTS) {
        opennmsmodem_reassembler_reset(r);
        r->overflow = more;
        return OPENNMSMODEM_PUSH_DROPPED;
    }
    opennmsmodem_vec_append(&r->buf, f + s, tl);
    r->nfrag++;
    if (more)
        return OPENNMSMODEM_PUSH_MORE;
    out->n = 0;
    opennmsmodem_vec_append(out, r->buf.v, r->buf.n);
    r->buf.n = 0;
    out->v[0] = f[0];
    if (r->nfrag >= 2 && opennmsmodem_kiss_crc_bits(out->v, out->n, r->crc_mask) != (r->count & r->crc_mask))
        return OPENNMSMODEM_PUSH_DROPPED;
    return OPENNMSMODEM_PUSH_DONE;
}
