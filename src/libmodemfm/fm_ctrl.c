/// @file fm_ctrl.c
/// @brief VARA FM control frames: codebooks of three-tone symbols, lead-in rows and tone synthesis.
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

#include "fm_ctrl.h"
#include "fm_level.h"
#include "rnd.h"
#include "fm_dat.h"
#include "seq.h"

#include <pthread.h>

#define TONE_AMP (1.0 / 2.45)
#define PAPR_DB 7.45

static void rows(opennmsmodem_rnd *r, uint32_t nblock, uint32_t block0, opennmsmodem_fc_tones *out, size_t n) {
    for (size_t k = 0; k < n; k++) {
        uint32_t bases[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
        for (int i = 0; i < 3; i++) {
            uint32_t b;
            for (;;) {
                b = opennmsmodem_rnd_int(r, nblock - 1) * OPENNMSMODEM_FC_BLOCK + block0;
                bool seen = false;
                for (int j = 0; j < i; j++)
                    if (bases[j] == b)
                        seen = true;
                if (!seen)
                    break;
            }
            bases[i] = b;
            out[k].t[i] = b + opennmsmodem_rnd_int(r, 6);
        }
    }
}

void opennmsmodem_fc_codebook_init(opennmsmodem_fc_codebook *cb, uint32_t key_d, uint32_t key_u) {
    cb->key_d = key_d;
    cb->key_u = key_u;
    opennmsmodem_rnd r = opennmsmodem_rnd_new();
    opennmsmodem_rnd_seed_wide(&r, (uint64_t) key_d + 10);
    for (int c = 0; c < 22; c++)
        rows(&r, 7, OPENNMSMODEM_FC_CODE_BLOCK0, cb->c[c].r, OPENNMSMODEM_FC_CODE_ROWS);
    opennmsmodem_rnd_seed_wide(&r, (uint64_t) key_u + 199);
    for (int c = 22; c < 24; c++)
        rows(&r, 7, OPENNMSMODEM_FC_CODE_BLOCK0, cb->c[c].r, OPENNMSMODEM_FC_CODE_ROWS);
}

static pthread_once_t lead_once = PTHREAD_ONCE_INIT;
static opennmsmodem_fc_tones lead_rows[OPENNMSMODEM_FC_LEAD_ROWS];
static double sin_table[OPENNMSMODEM_FC_SYMBOL];

static void build_lead(void) {
    opennmsmodem_rnd r = opennmsmodem_rnd_stream(OPENNMSMODEM_FM_SEED);
    for (size_t i = 0; i < OPENNMSMODEM_WHITENING_LEN; i++)
        opennmsmodem_rnd_next(&r);
    rows(&r, 3, OPENNMSMODEM_FC_LEAD_BLOCK0, lead_rows, OPENNMSMODEM_FC_LEAD_ROWS);
    for (size_t n = 0; n < OPENNMSMODEM_FC_SYMBOL; n++)
        sin_table[n] = sin(2.0 * M_PI * (double) n / (double) OPENNMSMODEM_FC_SYMBOL);
}

const opennmsmodem_fc_tones *opennmsmodem_fc_lead_in(void) {
    pthread_once(&lead_once, build_lead);
    return lead_rows;
}

double opennmsmodem_fc_gain(double drive_db) {
    return opennmsmodem_fm_gain(PAPR_DB, drive_db);
}

static void synth_row(const opennmsmodem_fc_tones *t, double g, opennmsmodem_f64v *out) {
    size_t at = out->n;
    opennmsmodem_vec_resize(out, at + OPENNMSMODEM_FC_SYMBOL);
    for (size_t n = 0; n < OPENNMSMODEM_FC_SYMBOL; n++) {
        double s = sin_table[(t->t[0] * n) % OPENNMSMODEM_FC_SYMBOL];
        s += sin_table[(t->t[1] * n) % OPENNMSMODEM_FC_SYMBOL];
        s += sin_table[(t->t[2] * n) % OPENNMSMODEM_FC_SYMBOL];
        out->v[at + n] = opennmsmodem_clamp(s * g, -1.0, 1.0);
    }
}

void opennmsmodem_fc_frame_audio(const opennmsmodem_fc_codebook *cb, uint32_t code, size_t lead, double drive_db, opennmsmodem_f64v *out) {
    const opennmsmodem_fc_tones *li = opennmsmodem_fc_lead_in();
    if (lead > OPENNMSMODEM_FC_LEAD_ROWS)
        lead = OPENNMSMODEM_FC_LEAD_ROWS;
    double g = 2.0 * TONE_AMP * opennmsmodem_fc_gain(drive_db);
    for (size_t i = OPENNMSMODEM_FC_LEAD_ROWS - lead; i < OPENNMSMODEM_FC_LEAD_ROWS; i++)
        synth_row(&li[i], g, out);
    const opennmsmodem_fc_codeword *cw = opennmsmodem_fc_code(cb, code);
    for (size_t i = 0; i < OPENNMSMODEM_FC_CODE_ROWS; i++)
        synth_row(&cw->r[i], g, out);
}

void opennmsmodem_leadin_fm_init(opennmsmodem_leadin_fm *l) {
    l->len = OPENNMSMODEM_FC_LEAD_ROWS;
    l->max_missed = -1;
    l->reports = 0;
}

uint8_t opennmsmodem_leadin_fm_report(opennmsmodem_leadin_fm *l, uint8_t row) {
    int32_t missed = (int32_t) l->len + (int32_t) row - OPENNMSMODEM_FC_NO_LEAD_ROW;
    if (missed < 0)
        missed = 0;
    if (missed > OPENNMSMODEM_FC_LEAD_ROWS)
        missed = OPENNMSMODEM_FC_LEAD_ROWS;
    if (missed > l->max_missed)
        l->max_missed = missed;
    l->reports++;
    if (l->reports > 4)
        return l->len;
    int32_t m = l->max_missed;
    int32_t inc = 1;
    if (l->reports == 1) {
        inc = (int32_t) opennmsmodem_round_even((double) m * 0.5);
        if (inc < 1)
            inc = 1;
    }
    int32_t len = m + inc;
    l->len = (uint8_t) (len < OPENNMSMODEM_FC_LEAD_ROWS ? len : OPENNMSMODEM_FC_LEAD_ROWS);
    return l->len;
}
