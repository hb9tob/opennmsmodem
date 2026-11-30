/// @file fm_frame.c
/// @brief Byte layout of VARA FM frames: data payload, control byte, trailers, record 0 (connect, autotune, ping) and CRC.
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

#include "fm_frame.h"

#include "crc.h"
#include "fm_level.h"

static size_t overhead(int record, bool vias) {
    switch (record) {
        case OPENNMSMODEM_FMR_CONNECT:
            return 4;
        case OPENNMSMODEM_FMR_BROADCAST:
            return 3;
        case OPENNMSMODEM_FMR_START:
            return 5 + (vias ? 1 : 0);
        default:
            return 4 + (vias ? 1 : 0);
    }
}

bool opennmsmodem_fm_payload_len(int record, size_t frame_len, bool vias, size_t *out) {
    size_t o = overhead(record, vias);
    if (frame_len < o)
        return false;
    *out = frame_len - o;
    return true;
}

static void trailer_from(int record, const uint8_t *t, size_t n, opennmsmodem_fm_trailer *out) {
    memset(out, 0, sizeof *out);
    if (record == OPENNMSMODEM_FMR_BROADCAST)
        return;
    if (record == OPENNMSMODEM_FMR_START) {
        out->lead_report = t[0];
        out->level = t[1];
        if (n > 2) {
            out->has_chain_snr = true;
            out->chain_snr = t[2];
        }
        return;
    }
    out->lead_report = t[0];
    if (n > 1) {
        out->has_chain_snr = true;
        out->chain_snr = t[1];
    }
}

static size_t trailer_write(opennmsmodem_fm_trailer t, int record, uint8_t *out) {
    size_t k = 0;
    if (record != OPENNMSMODEM_FMR_BROADCAST) {
        out[k++] = t.lead_report;
        if (record == OPENNMSMODEM_FMR_START)
            out[k++] = t.level;
        if (t.has_chain_snr)
            out[k++] = t.chain_snr;
    }
    return k;
}

bool opennmsmodem_fm_trailer_read(int record, const uint8_t *frame, size_t n, bool vias, opennmsmodem_fm_trailer *t) {
    size_t p;
    if (!opennmsmodem_fm_payload_len(record, n, vias, &p) || record == OPENNMSMODEM_FMR_CONNECT || n < p + 3)
        return false;
    trailer_from(record, frame + p + 1, n - 2 - (p + 1), t);
    return true;
}

bool opennmsmodem_fm_trailer_restamp(opennmsmodem_fm_trailer t, int record, const uint8_t *frame, size_t n, opennmsmodem_bytes *out) {
    size_t p;
    if (!opennmsmodem_fm_payload_len(record, n, t.has_chain_snr && record != OPENNMSMODEM_FMR_BROADCAST, &p) || p >= n)
        return false;
    opennmsmodem_vec_resize(out, p + 1 + 3 + 2);
    memcpy(out->v, frame, p + 1);
    size_t k = p + 1 + trailer_write(t, record, out->v + p + 1);
    opennmsmodem_crc_seal(out->v, k);
    out->n = k + 2;
    return true;
}

void opennmsmodem_fm_build_data(int record, size_t frame_len, const uint8_t *data, size_t n, bool compressed, uint8_t hint, bool last,
                                opennmsmodem_fm_trailer t, uint8_t *out) {
    bool vias = t.has_chain_snr && record != OPENNMSMODEM_FMR_BROADCAST;
    size_t room = 0;
    opennmsmodem_fm_payload_len(record, frame_len, vias, &room);
    size_t k = OPENNMSMODEM_MIN(n, room);
    bool full = k == room;
    if (k)
        memcpy(out, data, k);
    if (!full) {
        out[k++] = OPENNMSMODEM_TERMINATOR;
        memset(out + k, 0, room - k);
        k = room;
    }
    opennmsmodem_fm_control c = {compressed, hint, last, full};
    out[k++] = opennmsmodem_fm_control_byte(c);
    k += trailer_write(t, record, out + k);
    opennmsmodem_crc_seal(out, k);
}

bool opennmsmodem_fm_parse_data(int record, const uint8_t *frame, size_t n, bool vias, opennmsmodem_fm_data *out) {
    if (record == OPENNMSMODEM_FMR_CONNECT)
        return false;
    size_t p;
    if (!opennmsmodem_fm_payload_len(record, n, vias, &p) || !opennmsmodem_crc_ok(frame, n) || n < p + 3)
        return false;
    opennmsmodem_fm_control c = opennmsmodem_fm_control_from(frame[p]);
    size_t m = p;
    if (!c.full) {
        size_t i = p;
        while (i > 0 && frame[i - 1] != OPENNMSMODEM_TERMINATOR)
            i--;
        if (i == 0)
            return false;
        m = i - 1;
    }
    out->data = frame;
    out->n = m;
    out->control = c;
    trailer_from(record, frame + p + 1, n - 2 - (p + 1), &out->trailer);
    return true;
}

static bool call_field(const char *call, uint8_t f[8]) {
    const char *dash = strchr(call, '-');
    size_t bl = dash ? (size_t) (dash - call) : strlen(call);
    if (bl > 7)
        return false;
    memset(f, ' ', 8);
    for (size_t i = 0; i < bl; i++) {
        unsigned char c = (unsigned char) call[i];
        if (c > 0x7f)
            return false;
        f[i] = (uint8_t) (c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    if (!dash) {
        f[7] = 0;
        return true;
    }
    return opennmsmodem_ssid_code(dash + 1, strlen(dash + 1), &f[7]);
}

static bool call_char(uint8_t c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// Callsign field of a record 0: an empty field (blanks), or 1 to 7 characters A-Z0-9 padded with spaces, with an SSID
// code that a station can send. Any other field is not a callsign, and the record is discarded.
static bool parse_call(const uint8_t *f, char *out) {
    size_t k = 0;
    while (k < 7 && call_char(f[k]))
        k++;
    if (k == 0) {
        for (size_t i = 0; i < 7; i++)
            if (f[i] != ' ' && f[i] != 0)
                return false;
        out[0] = 0;
        return true;
    }
    for (size_t i = k; i < 7; i++)
        if (f[i] != ' ')
            return false;
    uint8_t code = f[7];
    if (code > 0x13)
        return false;
    char base[8];
    memcpy(base, f, k);
    base[k] = 0;
    opennmsmodem_with_ssid(base, code, out);
    return true;
}

uint8_t opennmsmodem_snr_byte(double snr_db) {
    uint8_t b = (uint8_t) opennmsmodem_round_even(opennmsmodem_clamp(snr_db, 0.0, 35.0) * 7.0);
    return b > 1 ? b : 1;
}

void opennmsmodem_record0_connect(opennmsmodem_record0 *r, const char *source, const char *target, const char *via1, const char *via2, bool registered,
                                  bool wide) {
    memset(r, 0, sizeof *r);
    snprintf(r->source, sizeof r->source, "%s", source);
    snprintf(r->target, sizeof r->target, "%s", target);
    snprintf(r->via1, sizeof r->via1, "%s", via1);
    snprintf(r->via2, sizeof r->via2, "%s", via2);
    r->registered = registered;
    r->wide = wide;
    r->control = 0x07;
}

void opennmsmodem_record0_reply(opennmsmodem_record0 *r, const opennmsmodem_record0 *req, bool registered, bool wide, uint8_t info, uint8_t aux) {
    memset(r, 0, sizeof *r);
    r->kind = OPENNMSMODEM_R0_REPLY;
    r->registered = registered;
    r->wide = wide;
    snprintf(r->source, sizeof r->source, "%s", req->target);
    snprintf(r->target, sizeof r->target, "%s", req->source);
    if (req->via2[0]) {
        snprintf(r->via1, sizeof r->via1, "%s", req->via2);
        snprintf(r->via2, sizeof r->via2, "%s", req->via1);
    } else {
        snprintf(r->via1, sizeof r->via1, "%s", req->via1);
    }
    r->info = info;
    r->aux = aux;
}

static uint8_t r0_head(const opennmsmodem_record0 *r) {
    return (uint8_t) (((unsigned) r->kind << 5) | ((r->hop & 3) << 3) | ((r->registered ? 1 : 0) << 2) | ((r->wide ? 1 : 0) << 1));
}

static uint8_t r0_flags(const opennmsmodem_record0 *r, uint8_t comp) {
    return (uint8_t) (((r->aes ? 1 : 0) << 6) | 0x08 | ((comp & 3) << 1));
}

bool opennmsmodem_record0_to_bytes(const opennmsmodem_record0 *r, uint8_t out[OPENNMSMODEM_RECORD0_LEN]) {
    uint8_t comp = r->registered ? r->compression : 0;
    out[0] = r0_head(r);
    const char *calls[4] = {r->source, r->via1, r->via2, r->target};
    for (int i = 0; i < 4; i++)
        if (!call_field(calls[i], out + 1 + 8 * i))
            return false;
    out[33] = r->kind == OPENNMSMODEM_R0_CONNECT ? 0 : r->info;
    out[34] = r->kind == OPENNMSMODEM_R0_CONNECT ? r0_flags(r, comp) : r->aux;
    out[35] = r->control;
    out[36] = r->chain_snr;
    opennmsmodem_crc_seal(out, 37);
    return true;
}

void opennmsmodem_record0_restamp(const opennmsmodem_record0 *r, const uint8_t *raw, uint8_t out[OPENNMSMODEM_RECORD0_LEN]) {
    memcpy(out, raw, OPENNMSMODEM_RECORD0_LEN - 2);
    out[0] = r0_head(r);
    out[34] = (uint8_t) (r0_flags(r, r->compression) | (raw[34] & 0x80));
    out[36] = r->chain_snr;
    opennmsmodem_crc_seal(out, OPENNMSMODEM_RECORD0_LEN - 2);
}

bool opennmsmodem_record0_parse(const uint8_t *f, size_t n, opennmsmodem_record0 *r) {
    if (n != OPENNMSMODEM_RECORD0_LEN || !opennmsmodem_crc_ok(f, n))
        return false;
    memset(r, 0, sizeof *r);
    r->kind = (opennmsmodem_r0_kind) ((f[0] >> 5) & 3);
    r->hop = (f[0] >> 3) & 3;
    r->registered = (f[0] & 4) != 0;
    r->wide = (f[0] & 2) != 0;
    if (!parse_call(f + 1, r->source) || !parse_call(f + 9, r->via1) || !parse_call(f + 17, r->via2) || !parse_call(f + 25, r->target))
        return false;
    r->info = f[33];
    if (r->kind == OPENNMSMODEM_R0_CONNECT) {
        r->aes = (f[34] & 0x40) != 0;
        r->compression = (f[34] >> 1) & 3;
    } else {
        r->aux = f[34];
    }
    r->control = f[35];
    r->chain_snr = f[36];
    return true;
}
