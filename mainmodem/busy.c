/// @file busy.c
/// @brief Busy-channel detector: tone peaks and PSK carrier signatures on the 3 kHz baseband, used by the HF and FM modems.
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

#include "busy.h"

#include "dsp.h"
#include "fft.h"
#if OPENNMSMODEM_HAVE_HF
#include "hf_level.h"
#endif

#define ROWS 20
#define FULL_SCALE 32767.0
#define CENTER_HZ 1500.0
#define BIN_HZ (48000.0 / 1024.0)

static void tone_band(opennmsmodem_bw bw, size_t *lo, size_t *hi, size_t *rank) {
    static const size_t t[3][3] = {{54, 74, 4}, {21, 107, 14}, {16, 112, 17}};
    *lo = t[bw][0];
    *hi = t[bw][1];
    *rank = t[bw][2];
}

static void signature_band(opennmsmodem_bw bw, size_t *lo, size_t *hi) {
    static const size_t t[3][2] = {{27, 37}, {15, 49}, {10, 54}};
    *lo = t[bw][0];
    *hi = t[bw][1];
}

static double signature_threshold(opennmsmodem_bw bw) {
    return bw == OPENNMSMODEM_BW500 ? 3.1 : 2.0;
}

static size_t bin(double hz) {
    return (size_t) opennmsmodem_round_even(hz / BIN_HZ);
}

void opennmsmodem_busy_signature(const uint32_t *fcu, size_t nc, size_t car[4], size_t gap[3]) {
    double fc[32] = {0};
    for (size_t i = 0; i < nc && i < 32; i++)
        fc[i] = (double) fcu[i];
    memset(car, 0, 4 * sizeof *car);
    memset(gap, 0, 3 * sizeof *gap);
    if (nc % 2 == 0) {
        size_t h = nc / 2;
        gap[0] = bin(CENTER_HZ);
        car[0] = bin(fc[h - 1]);
        car[1] = bin(fc[h]);
        if (nc > 3) {
            car[2] = bin(fc[h - 2]);
            car[3] = bin(fc[h + 1]);
            gap[1] = bin((fc[h - 2] + fc[h - 1]) * 0.5);
            gap[2] = bin((fc[h] + fc[h + 1]) * 0.5);
        }
    } else {
        size_t c = (nc - 1) / 2;
        gap[0] = bin((fc[c - 1] + CENTER_HZ) * 0.5);
        car[0] = bin(CENTER_HZ);
        car[1] = bin(fc[c - 1]);
        if (nc > 2) {
            gap[1] = bin((fc[c + 1] + CENTER_HZ) * 0.5);
            car[2] = bin(fc[c + 1]);
        }
    }
}

#if OPENNMSMODEM_HAVE_HF
// The signatures are derived from the PSK records of the bandwidth.
static void build_sigs(opennmsmodem_busy *b) {
    b->nsigs = 0;
    for (int r = 1; r <= OPENNMSMODEM_HF_RECORDS; r++) {
        const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(b->bw, r);
        if (l->wf != OPENNMSMODEM_WF_PSK || l->ncar < 2)
            continue;
        opennmsmodem_busy_sig *s = &b->sigs[b->nsigs++];
        s->record = r;
        opennmsmodem_busy_signature(l->carriers, l->ncar, s->carriers, s->gaps);
    }
}
#else
// Without the HF modem the detector serves the FM modem, which analyses the 2750 Hz bandwidth: its signatures are built in.
static void build_sigs(opennmsmodem_busy *b) {
    static const opennmsmodem_busy_sig fm_sigs[] = {
        {5, {32, 13, 51, 0}, {22, 42, 0}},   {6, {25, 39, 11, 53}, {32, 18, 46}}, {7, {28, 36, 19, 45}, {32, 23, 41}},
        {8, {29, 35, 22, 42}, {32, 25, 39}}, {9, {29, 35, 24, 40}, {32, 27, 37}}, {10, {32, 28, 36, 0}, {30, 34, 0}},
    };
    b->nsigs = sizeof fm_sigs / sizeof *fm_sigs;
    memcpy(b->sigs, fm_sigs, sizeof fm_sigs);
}
#endif

bool opennmsmodem_busy_detect_tone(const double *power, opennmsmodem_bw bw) {
    size_t lo, hi, rank;
    tone_band(bw, &lo, &hi, &rank);
    size_t n = hi - lo + 1;
    double v[128];
    memcpy(v, power + lo, n * sizeof *v);
    double peak = v[0];
    for (size_t i = 1; i < n; i++)
        peak = fmax(peak, v[i]);
    return peak > OPENNMSMODEM_BUSY_TONE_PEAK_RATIO * opennmsmodem_select(v, n, rank - 1);
}

bool opennmsmodem_busy_detect_signature(const double *power, const opennmsmodem_busy_sig *sig, double threshold) {
    double best = 0.0;
    int shift = 0;
    for (int sh = -1; sh <= 1; sh++) {
        double tot = 0.0;
        for (int i = 0; i < 4; i++)
            if (sig->carriers[i] > 0)
                tot += power[(int64_t) sig->carriers[i] + sh];
        if (best <= tot) {
            best = tot;
            shift = sh;
        }
    }
    double max_gap = 0.0;
    for (int i = 0; i < 3; i++)
        if (sig->gaps[i] > 0)
            max_gap = fmax(max_gap, power[(int64_t) sig->gaps[i] + shift]);
    double min_car = INFINITY;
    for (int i = 0; i < 4; i++)
        if (sig->carriers[i] > 0)
            min_car = fmin(min_car, power[(int64_t) sig->carriers[i] + shift]);
    return max_gap > 0.0 && min_car / max_gap > threshold;
}

void opennmsmodem_busy_init(opennmsmodem_busy *b, opennmsmodem_bw bw) {
    memset(b, 0, sizeof *b);
    b->bw = bw;
    build_sigs(b);
    b->fe = opennmsmodem_frontend_new();
    b->vu = -200.0;
}

void opennmsmodem_busy_init_fm(opennmsmodem_busy *b) {
    opennmsmodem_busy_init(b, OPENNMSMODEM_BW2750);
}

void opennmsmodem_busy_free(opennmsmodem_busy *b) {
    opennmsmodem_frontend_free(b->fe);
    opennmsmodem_vec_free(&b->bb);
    b->fe = NULL;
}

void opennmsmodem_busy_set_bw(opennmsmodem_busy *b, opennmsmodem_bw bw) {
    if (bw != b->bw) {
        b->bw = bw;
        build_sigs(b);
    }
}

static void set(opennmsmodem_busy *b, bool on, bool *edges, size_t *ne) {
    if (b->on != on) {
        b->on = on;
        edges[(*ne)++] = on;
    }
}

static bool tone_hit(opennmsmodem_busy *b) {
    double peak_db = 20.0 * log10(fmax(b->peak, 1e-12));
    b->vu = fmax(peak_db, b->vu - 1.0);
    b->peak = 0.0;
    if (b->vu <= OPENNMSMODEM_BUSY_VU_GATE_DBFS)
        return false;
    opennmsmodem_fft_run(opennmsmodem_fft_get(128, false), b->block);
    double p[128];
    for (int k = 0; k < 128; k++)
        p[k] = opennmsmodem_norm2(b->block[k]);
    return opennmsmodem_busy_detect_tone(p, b->bw);
}

static bool signature_hit(opennmsmodem_busy *b) {
    cpx buf[64];
    for (size_t i = 0; i < 64; i++)
        buf[i] = b->last64[(b->last_head + i) % 64];
    opennmsmodem_fft_run(opennmsmodem_fft_get(64, false), buf);
    double row[64];
    for (int k = 0; k < 64; k++)
        row[k] = opennmsmodem_norm2(buf[k]);
    size_t lo, hi;
    signature_band(b->bw, &lo, &hi);
    double mean = 0.0;
    for (size_t k = lo; k <= hi; k++)
        mean += row[k];
    mean /= (double) (hi - lo + 1);
    if (b->nrows == ROWS) {
        b->rows_head = (b->rows_head + 1) % ROWS;
        b->nrows--;
    }
    memcpy(b->rows[(b->rows_head + b->nrows) % ROWS], row, sizeof row);
    b->nrows++;
    if (mean < OPENNMSMODEM_BUSY_SIG_POWER_GATE || b->nrows < ROWS)
        return false;
    double s[64] = {0};
    for (size_t r = 0; r < b->nrows; r++) {
        const double *rr = b->rows[(b->rows_head + r) % ROWS];
        for (int k = 0; k < 64; k++)
            s[k] += rr[k];
    }
    double thr = signature_threshold(b->bw);
    for (size_t i = 0; i < b->nsigs; i++)
        if (opennmsmodem_busy_detect_signature(s, &b->sigs[i], thr))
            return true;
    return false;
}

size_t opennmsmodem_busy_feed(opennmsmodem_busy *b, const double *x, size_t n, bool forced, bool *edges) {
    size_t ne = 0;
    if (forced) {
        b->hang = OPENNMSMODEM_BUSY_HANG;
        set(b, true, edges, &ne);
    } else if (b->forced) {
        // Our own transmission or link has ended: the state follows the channel again, without a hang time.
        b->hang = 0;
        set(b, false, edges, &ne);
    }
    b->forced = forced;
    for (size_t i = 0; i < n; i++)
        b->peak = fmax(b->peak, fabs(x[i]));
    opennmsmodem_frontend_process(b->fe, x, n, &b->bb);
    for (size_t i = 0; i < b->bb.n; i++) {
        cpx z = b->bb.v[i] * FULL_SCALE;
        if (b->nlast == 64) {
            b->last64[b->last_head] = z;
            b->last_head = (b->last_head + 1) % 64;
        } else {
            b->last64[b->nlast++] = z;
        }
        b->since_signature++;
        if (b->since_signature == 32) {
            b->since_signature = 0;
            bool sig = b->nlast == 64 && signature_hit(b);
            if (sig)
                b->sense = OPENNMSMODEM_BUSY_SENSE_HOLD;
            if (sig && !forced) {
                b->hits[1]++;
                b->hang = OPENNMSMODEM_BUSY_HANG;
                set(b, true, edges, &ne);
            }
        }
        b->block[b->nblock++] = z;
        if (b->nblock == 128) {
            bool hit = tone_hit(b);
            b->nblock = 0;
            if (b->sense > 0)
                b->sense--;
            if (hit)
                b->sense = OPENNMSMODEM_BUSY_SENSE_HOLD;
            if (forced)
                continue;
            if (b->hang > 0) {
                b->hang--;
                if (b->hang == 0)
                    set(b, false, edges, &ne);
            }
            if (hit) {
                b->hits[0]++;
                b->hang = OPENNMSMODEM_BUSY_HANG;
                set(b, true, edges, &ne);
            }
        }
    }
    return ne;
}

bool opennmsmodem_busy_sensing(const opennmsmodem_busy *b) {
    return b->sense > 0;
}
