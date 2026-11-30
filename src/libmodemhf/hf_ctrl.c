/// @file hf_ctrl.c
/// @brief VARA HF control frames: codes, codebooks, lead-in grids and tone synthesis.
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

#include "hf_ctrl.h"
#include "dsp.h"
#include <assert.h>

#define SEED_OFF 10
#define SEED_OFF_REPLY_2750 300
#define SEED_OFF_LEVEL 1500
#define KISS_L1_SEED 0x02D277B0ULL

static const opennmsmodem_format FORMATS[3] = {
    {32, 1, 40.0, 40.0, 19, -15.5f, 3.0f},
    {16, 1, 80.0, 40.0, 13, -7.5f, 3.0f},
    {8, 2, 160.0, 40.0, 12, -3.5f, 6.0f},
};

static const opennmsmodem_bw BANDS[3] = {OPENNMSMODEM_BW500, OPENNMSMODEM_BW2300, OPENNMSMODEM_BW2750};

const opennmsmodem_format *opennmsmodem_fmt_params(opennmsmodem_fmt f) {
    return &FORMATS[f];
}

double opennmsmodem_fmt_norm(opennmsmodem_fmt f) {
    return FORMATS[f].ntones == 1 ? sqrt(2.0) : 2.0;
}

opennmsmodem_fmt opennmsmodem_fmt_more_robust(opennmsmodem_fmt f) {
    return f == OPENNMSMODEM_FMT2 ? OPENNMSMODEM_FMT1 : OPENNMSMODEM_FMT0;
}

opennmsmodem_fmt opennmsmodem_fmt_from_bits(uint8_t r) {
    return r == 0 ? OPENNMSMODEM_FMT0 : (r == 1 ? OPENNMSMODEM_FMT1 : OPENNMSMODEM_FMT2);
}

static uint32_t book_off(opennmsmodem_role sender) {
    return sender == OPENNMSMODEM_ANSWERER ? 278 : 50;
}

static uint32_t connect_off(opennmsmodem_role sender) {
    return sender == OPENNMSMODEM_ANSWERER ? 1078 : 850;
}

static uint32_t req_seed_off(opennmsmodem_bw bw) {
    return bw == OPENNMSMODEM_BW500 ? 7 : (bw == OPENNMSMODEM_BW2300 ? 0 : 8);
}

uint32_t opennmsmodem_hc_connect_req(opennmsmodem_bw bw, uint32_t alias) {
    uint32_t base = bw == OPENNMSMODEM_BW500 ? OPENNMSMODEM_HC_CONNECT_REQ_500
                                             : (bw == OPENNMSMODEM_BW2300 ? OPENNMSMODEM_HC_CONNECT_REQ_2300 : OPENNMSMODEM_HC_CONNECT_REQ_2750);
    return alias + base;
}

bool opennmsmodem_hc_connect_req_alias(uint32_t code, opennmsmodem_bw *bw, uint32_t *alias) {
    for (int i = 0; i < 3; i++) {
        uint32_t base = opennmsmodem_hc_connect_req(BANDS[i], 0);
        if (code >= base && code - base < OPENNMSMODEM_HC_ALIASES) {
            if (bw)
                *bw = BANDS[i];
            if (alias)
                *alias = code - base;
            return true;
        }
    }
    return false;
}

uint32_t opennmsmodem_hc_connect_reply(opennmsmodem_bw bw, uint32_t q) {
    uint32_t base = bw == OPENNMSMODEM_BW500 ? OPENNMSMODEM_HC_CONNECT_REPLY_500
                                             : (bw == OPENNMSMODEM_BW2300 ? OPENNMSMODEM_HC_CONNECT_REPLY_2300 : OPENNMSMODEM_HC_CONNECT_REPLY_2750);
    return q - 1 + base;
}

bool opennmsmodem_hc_connect_reply_q(uint32_t code, opennmsmodem_bw *bw, uint32_t *q) {
    for (int i = 0; i < 3; i++) {
        uint32_t base = opennmsmodem_hc_connect_reply(BANDS[i], 1);
        if (code >= base && code - base < OPENNMSMODEM_HC_QUALITIES) {
            if (bw)
                *bw = BANDS[i];
            if (q)
                *q = code - base + 1;
            return true;
        }
    }
    return false;
}

uint32_t opennmsmodem_hc_start_level(uint32_t code) {
    if (code < OPENNMSMODEM_HC_START_LEVEL)
        return 0;
    uint32_t n = code - OPENNMSMODEM_HC_START_LEVEL;
    return n >= 1 && n <= OPENNMSMODEM_HC_START_LEVELS ? n : 0;
}

bool opennmsmodem_hc_long_leadin(uint32_t code) {
    return code == OPENNMSMODEM_HC_GO_AHEAD || code == OPENNMSMODEM_HC_NO_TRAFFIC || code == OPENNMSMODEM_HC_BREAK || code == OPENNMSMODEM_HC_IDLE;
}

bool opennmsmodem_hc_is_kiss(uint32_t code) {
    return code == OPENNMSMODEM_HC_KISS_L1 || code == OPENNMSMODEM_HC_KISS_L2 || code == OPENNMSMODEM_HC_KISS_L4;
}

uint32_t opennmsmodem_hc_bw_family(opennmsmodem_bw bw) {
    return bw == OPENNMSMODEM_BW500 ? 1 : (bw == OPENNMSMODEM_BW2300 ? 2 : 3);
}

uint32_t opennmsmodem_hc_family(uint32_t code, opennmsmodem_bw bw) {
    opennmsmodem_bw b;
    if (opennmsmodem_hc_connect_reply_q(code, &b, NULL))
        return opennmsmodem_hc_bw_family(b);
    if (opennmsmodem_hc_connect_req_alias(code, &b, NULL))
        return opennmsmodem_hc_bw_family(b == OPENNMSMODEM_BW2750 ? OPENNMSMODEM_BW2300 : b);
    if (opennmsmodem_hc_is_kiss(code) || code == OPENNMSMODEM_HC_CQ)
        return 1;
    return opennmsmodem_hc_bw_family(bw);
}

void opennmsmodem_hc_family_comb(uint32_t v, uint32_t *n, uint32_t *off) {
    if (v == 1) {
        *n = 1;
        *off = 50;
    } else if (v == 2) {
        *n = 4;
        *off = 29;
    } else {
        *n = 5;
        *off = 22;
    }
}

static bool sym_has(const opennmsmodem_sym *s, uint32_t k) {
    for (uint8_t i = 0; i < s->n; i++)
        if (s->t[i] == k)
            return true;
    return false;
}

// The tone tables below hold at most two tones per symbol.
_Static_assert(sizeof(((opennmsmodem_sym *) 0)->t) / sizeof(uint32_t) == 2, "opennmsmodem_sym holds two tones");

void opennmsmodem_hc_gen_code(opennmsmodem_rnd *r, opennmsmodem_fmt fmt, uint32_t v, opennmsmodem_codeword *out) {
    uint32_t n, off;
    opennmsmodem_hc_family_comb(v, &n, &off);
    const opennmsmodem_format *f = &FORMATS[fmt];
    assert(f->ntones <= 2);
    out->n = 0;
    for (uint32_t s = 2; s <= f->nsym; s++) {
        opennmsmodem_sym bases = {{0, 0}, 0};
        while (bases.n < f->ntones) {
            uint32_t b = opennmsmodem_rnd_int(r, n) * OPENNMSMODEM_HC_COMB + off;
            if (!sym_has(&bases, b))
                bases.t[bases.n++] = b;
        }
        opennmsmodem_sym sym = {{0, 0}, bases.n};
        for (uint8_t i = 0; i < bases.n; i++)
            sym.t[i] = bases.t[i] + (uint32_t) (s % 2 == 0 && v != 1) + 2 * opennmsmodem_rnd_int(r, 6);
        out->s[out->n++] = sym;
    }
}

opennmsmodem_codebook *opennmsmodem_codebook_new(uint32_t seed_value, const uint32_t mycall_hashes[5], opennmsmodem_role role, opennmsmodem_bw bw) {
    opennmsmodem_codebook *cb = opennmsmodem_calloc(1, sizeof *cb);
    cb->bw = bw;
    uint64_t side_off[2] = {book_off(opennmsmodem_role_peer(role)), book_off(role)};
    uint64_t seed = seed_value;
    opennmsmodem_rnd r = opennmsmodem_rnd_new();
    for (int u = 0; u < 2; u++) {
        for (int fi = 0; fi < 3; fi++) {
            uint64_t fo = (uint64_t) fi + side_off[u];
            opennmsmodem_codeword *book = cb->codes[u][fi];
            book[0].n = 0;
            opennmsmodem_rnd_seed_wide(&r, seed + SEED_OFF + fo);
            for (uint32_t c = 1; c <= OPENNMSMODEM_HC_NUM_CODES; c++) {
                opennmsmodem_bw b;
                uint32_t k;
                if (opennmsmodem_hc_connect_req_alias(c, &b, &k)) {
                    uint32_t peer = (u == 1 && k == 0) ? seed_value : mycall_hashes[k];
                    opennmsmodem_rnd_seed_wide(&r, (uint64_t) peer + fo + req_seed_off(b));
                }
                if (c == OPENNMSMODEM_HC_CONNECT_REPLY_2750)
                    opennmsmodem_rnd_seed_wide(&r, seed + SEED_OFF_REPLY_2750 + fo);
                else if (c == OPENNMSMODEM_HC_KISS_L2)
                    opennmsmodem_rnd_seed_wide(&r, 0xCD80A4ULL + fo);
                else if (c == OPENNMSMODEM_HC_CQ)
                    opennmsmodem_rnd_seed_wide(&r, 0xA3CE37ULL + fo);
                else if (c == OPENNMSMODEM_HC_KISS_L4)
                    opennmsmodem_rnd_seed_wide(&r, 0x49E730ULL + fo);
                else if (c == opennmsmodem_hc_start_level_code(1))
                    opennmsmodem_rnd_seed_wide(&r, seed + SEED_OFF_LEVEL + fo);
                uint32_t v = c == OPENNMSMODEM_HC_KISS_L1 ? opennmsmodem_hc_bw_family(bw) : opennmsmodem_hc_family(c, bw);
                opennmsmodem_hc_gen_code(&r, (opennmsmodem_fmt) fi, v, &book[c]);
            }
            opennmsmodem_rnd_seed_wide(&r, KISS_L1_SEED + fo);
            opennmsmodem_hc_gen_code(&r, (opennmsmodem_fmt) fi, opennmsmodem_hc_family(OPENNMSMODEM_HC_KISS_L1, bw), &book[OPENNMSMODEM_HC_KISS_L1]);
        }
    }
    return cb;
}

opennmsmodem_rnd opennmsmodem_codebook_set_connect(opennmsmodem_codebook *cb, uint32_t seed_value, opennmsmodem_role role) {
    uint64_t side_off[2] = {connect_off(opennmsmodem_role_peer(role)), connect_off(role)};
    opennmsmodem_rnd r = opennmsmodem_rnd_new();
    for (int u = 0; u < 2; u++) {
        for (int fi = 0; fi < 3; fi++) {
            opennmsmodem_rnd_seed_wide(&r, (uint64_t) fi + (uint64_t) seed_value + side_off[u]);
            const uint32_t codes[2] = {OPENNMSMODEM_HC_BREAK, OPENNMSMODEM_HC_IDLE};
            for (int i = 0; i < 2; i++)
                opennmsmodem_hc_gen_code(&r, (opennmsmodem_fmt) fi, opennmsmodem_hc_family(codes[i], cb->bw), &cb->codes[u][fi][codes[i]]);
        }
    }
    return r;
}

void opennmsmodem_leadin_grids(opennmsmodem_leadin *g) {
    opennmsmodem_rnd r = opennmsmodem_rnd_new();
    for (int fi = 0; fi < 3; fi++) {
        for (int i = 0; i < 100; i++) {
            opennmsmodem_sym ts = {{0, 0}, 0};
            while (ts.n < FORMATS[fi].ntones) {
                uint32_t x = opennmsmodem_rnd_int(&r, 34) + 50;
                if (!sym_has(&ts, x))
                    ts.t[ts.n++] = x;
            }
            g->s[fi][i] = ts;
        }
    }
}

uint32_t opennmsmodem_leadin_symbols(opennmsmodem_fmt f, uint32_t code, uint32_t extra) {
    const opennmsmodem_format *p = &FORMATS[f];
    double ms = opennmsmodem_hc_long_leadin(code) ? p->lead_long_ms : p->lead_short_ms;
    return (uint32_t) ceil(ms / ((double) OPENNMSMODEM_HC_SYMBOL_SAMPLES / 48.0)) + extra;
}

static void synth_sym(const opennmsmodem_sym *s, opennmsmodem_f64v *out) {
    const double *rows[2];
    for (uint8_t i = 0; i < s->n; i++)
        rows[i] = opennmsmodem_sine(s->t[i], OPENNMSMODEM_HC_SYMBOL_SAMPLES);
    size_t at = out->n;
    opennmsmodem_vec_resize(out, at + OPENNMSMODEM_HC_SYMBOL_SAMPLES);
    double nt = (double) s->n;
    for (size_t n = 0; n < OPENNMSMODEM_HC_SYMBOL_SAMPLES; n++) {
        double acc = rows[0][n];
        for (uint8_t i = 1; i < s->n; i++)
            acc += rows[i][n];
        out->v[at + n] = acc / nt;
    }
}

void opennmsmodem_hc_synth(const opennmsmodem_sym *lead, size_t nlead, const opennmsmodem_codeword *cw, opennmsmodem_f64v *out) {
    for (size_t i = 0; i < nlead; i++)
        synth_sym(&lead[i], out);
    if (cw)
        for (uint8_t i = 0; i < cw->n; i++)
            synth_sym(&cw->s[i], out);
}

double opennmsmodem_hc_gain(opennmsmodem_fmt f, double drive_db) {
    return opennmsmodem_hf_gain((double) FORMATS[f].k_db, drive_db);
}

void opennmsmodem_hc_frame_audio(const opennmsmodem_leadin *g, const opennmsmodem_codebook *cb, opennmsmodem_fmt f, uint32_t code, uint32_t extra,
                                 opennmsmodem_f64v *out) {
    double scale = 2.0 * (double) FORMATS[f].ntones / opennmsmodem_fmt_norm(f);
    size_t at = out->n;
    uint32_t nl = opennmsmodem_leadin_symbols(f, code, extra);
    if (nl > 100)
        nl = 100;
    opennmsmodem_hc_synth(g->s[f], nl, opennmsmodem_codebook_tx(cb, f, code), out);
    for (size_t i = at; i < out->n; i++)
        out->v[i] *= scale;
}

void opennmsmodem_hf_tune_symbol(double drive_db, opennmsmodem_f64v *out) {
    double a = sqrt(2.0) * opennmsmodem_db_amp(drive_db - OPENNMSMODEM_TUNE_BACKOFF_DB);
    size_t n = OPENNMSMODEM_HC_SYMBOL_SAMPLES;
    for (size_t i = 0; i < n; i++)
        opennmsmodem_vec_push(out, a * sin(2.0 * M_PI * (double) OPENNMSMODEM_HC_TONE_BIN * (double) i / (double) n));
}
