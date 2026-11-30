/// @file hf_level.c
/// @brief VARA HF record tables (speed levels) of the 500, 2300 and 2750 Hz modes.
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

#include "hf_level.h"
#include "turbo.h"

static const float AMP_NORM[3][OPENNMSMODEM_HF_RECORDS] = {
    {1.41f, 1.41f, 1.41f, 0.61f, 0.61f, 1.22f, 4.9678f, 4.9678f, 4.9678f, 4.9678f, 4.9678f, 4.21f, 4.67f, 0.61f, 1.41f, 4.67f, 4.67f},
    {1.41f, 1.41f, 1.41f, 1.41f, 0.75f, 0.86f, 1.73f, 2.0f, 2.23f, 10.44435f, 10.44435f, 10.44435f, 10.44435f, 10.44435f, 8.82035f, 10.01805f, 4.67f},
    {1.41f, 1.41f, 1.41f, 1.41f, 0.75f, 0.86f, 1.73f, 2.0f, 2.23f, 2.5422f, 11.4219f, 11.4219f, 11.4219f, 11.4219f, 11.4219f, 9.6459f, 10.9557f},
};

static const uint32_t C500_2[] = {1350, 1650};
static const uint32_t C500_3[] = {1320, 1500, 1680};
static const uint32_t C2300_3[] = {900, 1500, 2100};
static const uint32_t C2300_4[] = {750, 1250, 1750, 2250};
static const uint32_t C2300_6[] = {700, 1020, 1340, 1660, 1980, 2300};
static const uint32_t C2300_8[] = {702, 930, 1158, 1386, 1614, 1842, 2070, 2298};
static const uint32_t C2300_10[] = {555, 765, 975, 1185, 1395, 1605, 1815, 2025, 2235, 2445};
static const uint32_t C2750_3[] = {600, 1500, 2400};
static const uint32_t C2750_4[] = {510, 1170, 1830, 2490};
static const uint32_t C2750_6[] = {450, 870, 1290, 1710, 2130, 2550};
static const uint32_t C2750_8[] = {380, 700, 1020, 1340, 1660, 1980, 2300, 2620};
static const uint32_t C2750_10[] = {375, 625, 875, 1125, 1375, 1625, 1875, 2125, 2375, 2625};
static const uint32_t C2750_13[] = {240, 450, 660, 870, 1080, 1290, 1500, 1710, 1920, 2130, 2340, 2550, 2760};

#define FSK(sym, b, rt, s, f, l, st, th, sk, kk)                                                                                                               \
    {                                                                                                                                                          \
        .wf = OPENNMSMODEM_WF_FSK, .spf = sym, .sps_fsk = s, .first = f, .last = l, .step = st, .bps = b, .rate = rt, .snr_thr_db = th, .papr_db = 3.0f,       \
        .skip_on_step_down = sk, .k = kk                                                                                                                       \
    }
#define PSK(sp, b, mk, fc, pl, spn, th, pa, sk, kk)                                                                                                            \
    {                                                                                                                                                          \
        .wf = OPENNMSMODEM_WF_PSK, .spf = sp, .markers = mk, .carriers = fc, .ncar = OPENNMSMODEM_LEN(fc), .pulse = pl, .span = spn, .bps = b, .rate = 3,      \
        .snr_thr_db = th, .papr_db = pa, .skip_on_step_down = sk, .k = kk                                                                                      \
    }
#define OFDM(sp, mk, nc, f, b, rt, th, pa, sk, corr, kk)                                                                                                       \
    {                                                                                                                                                          \
        .wf = OPENNMSMODEM_WF_OFDM, .spf = sp, .markers = mk, .nc_ofdm = nc, .first = f, .bps = b, .rate = rt, .snr_thr_db = th, .papr_db = pa,                \
        .skip_on_step_down = sk, .snr_corr_db = corr, .k = kk                                                                                                  \
    }
#define O500(sp, b, rt, th, pa, sk, corr, kk) OFDM(sp, 4, 11, 27, b, rt, th, pa, sk, corr, kk)
#define O2300(sp, b, rt, th, pa, sk, corr, kk) OFDM(sp, 1, 49, 8, b, rt, th, pa, sk, corr, kk)
#define O2750(sp, b, rt, th, pa, sk, corr, kk) OFDM(sp, 1, 59, 3, b, rt, th, pa, sk, corr, kk)
#define OFDM_500_X                                                                                                                                             \
    {                                                                                                                                                          \
        .wf = OPENNMSMODEM_WF_OFDM, .spf = 51, .markers = 4, .nc_ofdm = 11, .first = 27, .bps = 5, .rate = 6, .snr_thr_db = 5.4f, .papr_db = 8.7f,             \
        .extra = true, .snr_corr_db = -0.4f, .k = 1704                                                                                                         \
    }

static const opennmsmodem_hf_level BW500[OPENNMSMODEM_HF_RECORDS] = {
    FSK(125, 3, 2, 128, 54, 74, 2, -13.6f, false, 96),
    FSK(229, 3, 2, 64, 27, 37, 1, -11.2f, true, 200),
    FSK(227, 3, 3, 64, 27, 37, 1, -10.4f, false, 297),
    PSK(394, 1, 18, C500_2, OPENNMSMODEM_PULSE_RC, 0.5f, -8.4f, 4.4f, false, 368),
    PSK(395, 2, 18, C500_2, OPENNMSMODEM_PULSE_RC, 0.5f, -5.4f, 4.4f, false, 744),
    PSK(376, 2, 12, C500_3, OPENNMSMODEM_PULSE_RRC, 2.0f, -3.8f, 7.2f, false, 1080),
    O500(150, 2, 3, -1.2f, 8.3f, false, 0.0f, 1578),
    O500(150, 2, 4, 0.6f, 8.3f, false, 0.0f, 2104),
    O500(150, 2, 6, 2.6f, 8.3f, false, 0.0f, 2524),
    O500(150, 3, 4, 5.0f, 8.2f, true, 0.0f, 3160),
    O500(150, 3, 6, 6.4f, 8.2f, false, 0.0f, 3792),
    O500(155, 4, 7, 8.0f, 8.2f, false, -1.59f, 4755),
    O500(155, 5, 6, 10.6f, 8.2f, false, -0.4f, 5708),
    {.wf = OPENNMSMODEM_WF_PSK,
     .spf = 451,
     .markers = 18,
     .carriers = C500_2,
     .ncar = 2,
     .pulse = OPENNMSMODEM_PULSE_RC,
     .span = 0.5f,
     .bps = 2,
     .rate = 3,
     .snr_thr_db = -5.4f,
     .papr_db = 4.4f,
     .extra = true,
     .k = 856},
    {.wf = OPENNMSMODEM_WF_FSK,
     .spf = 93,
     .sps_fsk = 128,
     .first = 54,
     .last = 74,
     .step = 2,
     .bps = 3,
     .rate = 2,
     .snr_thr_db = -13.6f,
     .papr_db = 3.0f,
     .extra = true,
     .k = 64},
    OFDM_500_X,
    OFDM_500_X,
};

static const opennmsmodem_hf_level BW2300[OPENNMSMODEM_HF_RECORDS] = {
    FSK(125, 3, 2, 128, 33, 96, 2, -13.6f, false, 96),
    FSK(229, 3, 2, 64, 17, 48, 2, -11.2f, false, 200),
    FSK(229, 4, 3, 64, 17, 48, 2, -9.4f, false, 402),
    FSK(396, 4, 3, 32, 9, 24, 1, -6.6f, false, 736),
    PSK(376, 2, 12, C2300_3, OPENNMSMODEM_PULSE_RC, 0.5f, -3.6f, 6.1f, false, 1080),
    PSK(365, 2, 9, C2300_4, OPENNMSMODEM_PULSE_RC, 0.5f, -2.4f, 7.1f, false, 1410),
    PSK(355, 2, 6, C2300_6, OPENNMSMODEM_PULSE_RRC, 2.0f, -0.6f, 8.5f, true, 2076),
    PSK(352, 2, 5, C2300_8, OPENNMSMODEM_PULSE_RRC, 2.0f, 0.4f, 8.6f, true, 2754),
    PSK(349, 2, 4, C2300_10, OPENNMSMODEM_PULSE_RRC, 1.0f, 1.3f, 8.9f, false, 3424),
    O2300(150, 2, 3, 5.4f, 9.4f, false, 0.0f, 7197),
    O2300(150, 2, 4, 7.2f, 9.4f, true, 0.0f, 9596),
    O2300(150, 2, 6, 8.5f, 9.4f, false, 0.0f, 11512),
    O2300(150, 3, 4, 11.2f, 9.4f, false, 0.0f, 14398),
    O2300(150, 3, 6, 13.2f, 9.4f, true, -1.7f, 17276),
    O2300(155, 4, 7, 14.2f, 9.3f, false, -1.59f, 21710),
    O2300(155, 5, 6, 17.2f, 9.3f, false, -0.4f, 26056),
    OFDM_500_X,
};

static const opennmsmodem_hf_level BW2750[OPENNMSMODEM_HF_RECORDS] = {
    FSK(125, 3, 2, 128, 24, 103, 2, -13.6f, false, 96),
    FSK(229, 3, 2, 64, 12, 51, 2, -11.2f, false, 200),
    FSK(229, 4, 3, 64, 12, 51, 2, -9.4f, false, 402),
    FSK(396, 4, 3, 32, 6, 25, 1, -6.6f, false, 736),
    PSK(376, 2, 12, C2750_3, OPENNMSMODEM_PULSE_RC, 0.5f, -3.6f, 6.1f, false, 1080),
    PSK(365, 2, 9, C2750_4, OPENNMSMODEM_PULSE_RC, 0.5f, -2.4f, 7.1f, false, 1410),
    PSK(355, 2, 6, C2750_6, OPENNMSMODEM_PULSE_RRC, 2.0f, -0.6f, 8.4f, true, 2076),
    PSK(352, 2, 5, C2750_8, OPENNMSMODEM_PULSE_RRC, 2.0f, 0.4f, 8.7f, true, 2754),
    PSK(349, 2, 4, C2750_10, OPENNMSMODEM_PULSE_RRC, 1.0f, 1.3f, 8.8f, true, 3424),
    PSK(349, 2, 3, C2750_13, OPENNMSMODEM_PULSE_RRC, 1.0f, 2.3f, 8.8f, false, 4466),
    O2750(150, 2, 3, 6.0f, 9.3f, false, 0.0f, 8667),
    O2750(150, 2, 4, 8.0f, 9.3f, true, 0.0f, 11556),
    O2750(150, 2, 6, 9.3f, 9.4f, false, 0.0f, 13864),
    O2750(150, 3, 4, 11.8f, 9.5f, false, 0.0f, 17338),
    O2750(150, 3, 6, 14.0f, 9.5f, true, -1.7f, 20804),
    O2750(155, 4, 7, 15.0f, 9.3f, false, -1.59f, 26145),
    O2750(155, 5, 6, 18.0f, 9.3f, false, -0.4f, 31376),
};

int opennmsmodem_bw_num_levels(opennmsmodem_bw bw) {
    static const int n[3] = {13, 16, 17};
    return n[bw];
}

// Table index of a record: records outside 1..OPENNMSMODEM_HF_RECORDS (never passed by the modem) read the nearest record
// instead of memory beyond the table.
static size_t hf_index(int record) {
    return record < 1 ? 0 : record > OPENNMSMODEM_HF_RECORDS ? OPENNMSMODEM_HF_RECORDS - 1 : (size_t) (record - 1);
}

const opennmsmodem_hf_level *opennmsmodem_hf_level_get(opennmsmodem_bw bw, int record) {
    static const opennmsmodem_hf_level *t[3] = {BW500, BW2300, BW2750};
    return &t[bw][hf_index(record)];
}

double opennmsmodem_hf_amp_norm(opennmsmodem_bw bw, int record) {
    return (double) AMP_NORM[bw][hf_index(record)];
}

uint32_t opennmsmodem_hfl_sps(const opennmsmodem_hf_level *l) {
    switch (l->wf) {
        case OPENNMSMODEM_WF_FSK:
            return l->sps_fsk;
        case OPENNMSMODEM_WF_PSK:
            return OPENNMSMODEM_PSK_SPS;
        default:
            return 64;
    }
}

uint32_t opennmsmodem_hfl_nc(const opennmsmodem_hf_level *l) {
    switch (l->wf) {
        case OPENNMSMODEM_WF_FSK:
            return 1;
        case OPENNMSMODEM_WF_PSK:
            return l->ncar;
        default:
            return l->nc_ofdm;
    }
}

uint32_t opennmsmodem_hfl_data_cells(const opennmsmodem_hf_level *l) {
    uint32_t spf = l->spf;
    if (l->wf == OPENNMSMODEM_WF_FSK)
        return spf - 1 - OPENNMSMODEM_FSK_PILOTS;
    if (opennmsmodem_hfl_is_qam(l))
        return opennmsmodem_hfl_nc(l) * (spf - 1 - l->markers - ((spf - 3) / OPENNMSMODEM_HF_PILOT_PERIOD + 1));
    return opennmsmodem_hfl_nc(l) * (spf - 2 - l->markers);
}

uint32_t opennmsmodem_hfl_puncture_period(const opennmsmodem_hf_level *l) {
    return opennmsmodem_puncture_period(l->rate);
}

uint32_t opennmsmodem_hfl_n(const opennmsmodem_hf_level *l) {
    return opennmsmodem_hfl_data_cells(l) * l->bps;
}

double opennmsmodem_hfl_symbol_period(const opennmsmodem_hf_level *l) {
    double ratio = l->wf == OPENNMSMODEM_WF_OFDM ? (1024.0 + 128.0) / 1024.0 : 1.0;
    return (double) opennmsmodem_hfl_sps(l) * ratio / 3000.0;
}

uint32_t opennmsmodem_hfl_lead_in(const opennmsmodem_hf_level *l) {
    double t = l->bps < 4 ? 0.080 : 0.120;
    return (uint32_t) ceil(t / opennmsmodem_hfl_symbol_period(l) - 1e-9);
}

uint32_t opennmsmodem_hfl_flush_symbols(const opennmsmodem_hf_level *l) {
    if (l->wf == OPENNMSMODEM_WF_PSK)
        return (uint32_t) round(2.0 * (double) l->span);
    return 0;
}

double opennmsmodem_hfl_airtime(const opennmsmodem_hf_level *l) {
    return (double) (opennmsmodem_hfl_lead_in(l) + opennmsmodem_hfl_data_symbols(l) + opennmsmodem_hfl_flush_symbols(l)) * opennmsmodem_hfl_symbol_period(l);
}

double opennmsmodem_hfl_net_bps(const opennmsmodem_hf_level *l) {
    return (double) (8 * opennmsmodem_hfl_frame_bytes(l)) / ((double) opennmsmodem_hfl_data_symbols(l) * opennmsmodem_hfl_symbol_period(l));
}

int opennmsmodem_hf_qam_limit(opennmsmodem_bw bw) {
    int m = 1;
    for (int r = 1; r <= OPENNMSMODEM_HF_RECORDS; r++)
        if (!opennmsmodem_hfl_is_qam(opennmsmodem_hf_level_get(bw, r)))
            m = r;
    return m;
}

int opennmsmodem_hf_start_level_max(opennmsmodem_bw bw) {
    (void) bw;
    return 6;
}
