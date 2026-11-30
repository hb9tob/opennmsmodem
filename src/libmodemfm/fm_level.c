/// @file fm_level.c
/// @brief VARA FM record tables (connect, data levels, short, start, broadcast) of the narrow and wide modes.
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

#include "fm_level.h"

#define L14(b, sp, mk, kk)                                                                                                                                     \
    { .nc = 14, .first = 10, .step = 4, .bps = b, .spf = sp, .markers = mk, .k = kk }
#define L29(b, sp, mk, kk)                                                                                                                                     \
    { .nc = 29, .first = 10, .step = 2, .bps = b, .spf = sp, .markers = mk, .k = kk }
#define L58(b, sp, mk, kk)                                                                                                                                     \
    { .nc = 58, .first = 10, .step = 1, .bps = b, .spf = sp, .markers = mk, .k = kk }
#define L98(b, sp, mk, kk)                                                                                                                                     \
    { .nc = 98, .first = 6, .step = 1, .bps = b, .spf = sp, .markers = mk, .k = kk }
#define L116(b, sp, mk, kk)                                                                                                                                    \
    { .nc = 116, .first = 6, .step = 1, .bps = b, .spf = sp, .markers = mk, .k = kk }

static const opennmsmodem_fm_layout NARROW_L[OPENNMSMODEM_FM_RECORDS] = {
    L14(2, 29, 4, 316),    L14(2, 200, 4, 2710),  L29(2, 200, 2, 5678),  L58(2, 200, 1, 11420), L58(2, 200, 1, 15226), L58(3, 201, 1, 20408),
    L58(4, 201, 1, 27212), L58(5, 201, 1, 34018), L58(6, 201, 1, 40824), L58(6, 201, 1, 45927), L58(7, 201, 1, 53583), L58(8, 192, 1, 58455),
    L58(2, 50, 1, 2720),   L58(2, 50, 1, 2720),   L14(2, 83, 4, 1072),   L14(2, 18, 6, 134),    L14(2, 69, 4, 876),
};

static const opennmsmodem_fm_layout WIDE_L[OPENNMSMODEM_FM_RECORDS] = {
    L14(2, 29, 4, 316),     L14(2, 200, 4, 2710),  L29(2, 200, 2, 5678),   L58(2, 200, 1, 11420),  L98(2, 200, 1, 19300),  L98(2, 200, 1, 25732),
    L98(3, 201, 1, 34488),  L98(4, 201, 1, 45986), L116(4, 201, 1, 54434), L116(5, 165, 1, 55672), L116(6, 138, 1, 55672), L116(6, 120, 1, 54279),
    L116(7, 102, 1, 53583), L116(8, 93, 1, 55671), L14(2, 83, 4, 1072),    L14(2, 18, 6, 134),     L14(2, 69, 4, 876),
};

typedef struct {
    uint32_t rate;
    float papr_db, amp_norm, thr;
    uint32_t decode_allow;
} extra;

#define C14                                                                                                                                                    \
    { 3, 8.6f, 5.29f, -0.4f, 176 }

static const extra NARROW_X[OPENNMSMODEM_FM_RECORDS] = {
    C14,
    C14,
    {3, 9.3f, 7.62f, 2.8f, 198},
    {3, 10.0f, 10.77f, 5.6f, 224},
    {4, 10.0f, 10.77f, 7.6f, 245},
    {4, 9.9f, 9.4844f, 9.8f, 300},
    {4, 9.9f, 9.05f, 11.8f, 335},
    {4, 9.9f, 10.28f, 15.2f, 393},
    {4, 9.9f, 11.2f, 17.4f, 430},
    {5, 9.9f, 11.2f, 19.0f, 465},
    {5, 9.9f, 11.24f, 21.8f, 540},
    {5, 9.9f, 11.18f, 24.0f, 550},
    {3, 10.0f, 10.77f, 5.6f, 0},
    {3, 10.0f, 10.77f, 5.6f, 0},
    C14,
    C14,
    {3, 8.6f, 5.29f, -0.4f, 0},
};

static const extra WIDE_X[OPENNMSMODEM_FM_RECORDS] = {
    C14,
    C14,
    {3, 9.3f, 7.62f, 2.8f, 198},
    {3, 10.0f, 10.77f, 5.6f, 236},
    {3, 10.3f, 14.0f, 7.4f, 289},
    {4, 10.3f, 14.0f, 9.4f, 335},
    {4, 10.3f, 12.32448f, 12.0f, 415},
    {4, 10.2f, 11.76f, 14.2f, 463},
    {4, 10.4f, 12.79f, 15.0f, 526},
    {4, 10.3f, 14.53f, 18.2f, 551},
    {4, 10.3f, 15.83f, 20.4f, 526},
    {5, 10.3f, 15.83f, 22.0f, 500},
    {5, 10.3f, 15.9f, 24.8f, 528},
    {5, 10.3f, 15.9f, 27.2f, 520},
    C14,
    C14,
    {3, 8.6f, 5.29f, -0.4f, 0},
};

// Table index of a record: records outside 0..OPENNMSMODEM_FM_RECORDS - 1 (never passed by the modem) read the nearest record
// instead of memory beyond the table.
static size_t fm_index(int record) {
    return record < 0 ? 0 : record >= OPENNMSMODEM_FM_RECORDS ? OPENNMSMODEM_FM_RECORDS - 1 : (size_t) record;
}

const opennmsmodem_fm_layout *opennmsmodem_fm_layout_get(opennmsmodem_fmbw bw, int record) {
    return bw == OPENNMSMODEM_FM_WIDE ? &WIDE_L[fm_index(record)] : &NARROW_L[fm_index(record)];
}

int opennmsmodem_fmbw_num_levels(opennmsmodem_fmbw bw) {
    return bw == OPENNMSMODEM_FM_WIDE ? 13 : 11;
}

opennmsmodem_fm_level opennmsmodem_fm_level_get(opennmsmodem_fmbw bw, int record) {
    const extra *x = bw == OPENNMSMODEM_FM_WIDE ? &WIDE_X[fm_index(record)] : &NARROW_X[fm_index(record)];
    opennmsmodem_fm_level l;
    l.bw = bw;
    l.record = record;
    l.layout = *opennmsmodem_fm_layout_get(bw, record);
    l.rate = x->rate;
    l.papr_db = x->papr_db;
    l.amp_norm = x->amp_norm;
    l.snr_thr_db = x->thr;
    l.decode_allow = x->decode_allow;
    l.wide_penalty_db = (bw == OPENNMSMODEM_FM_WIDE && l.layout.nc == 116) ? 1.7f : 0.0f;
    return l;
}

uint32_t opennmsmodem_fm_layout_n(const opennmsmodem_fm_layout *l) {
    if (l->bps == 2)
        return l->nc * 2 * (l->spf - 2 - l->markers);
    return l->nc * l->bps * (l->spf - 1 - l->markers - ((l->spf - 3) / OPENNMSMODEM_FM_PILOT_PERIOD + 1));
}

double opennmsmodem_fml_net_bps(const opennmsmodem_fm_level *l) {
    if (opennmsmodem_fmr_data_level(l->record) == 0) {
        opennmsmodem_fm_level one = opennmsmodem_fm_level_get(l->bw, 1);
        return opennmsmodem_fml_net_bps(&one);
    }
    double bin_hz = 48000.0 / 1024.0, ratio = (1024.0 + 128.0) / 1024.0;
    double num = opennmsmodem_round_even((double) opennmsmodem_fml_frame_bytes(l) * bin_hz * 8.0);
    return num / (ratio * (double) opennmsmodem_fml_nsym(l));
}

double opennmsmodem_fm_gain(double papr_db, double drive_db) {
    return opennmsmodem_db_amp(-(papr_db + 2.0 + (10.0 - papr_db) / 1000.0 - drive_db));
}

double opennmsmodem_fml_gain(const opennmsmodem_fm_level *l, double drive_db) {
    return opennmsmodem_fm_gain((double) l->papr_db, drive_db);
}
