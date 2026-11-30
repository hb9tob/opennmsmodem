/// @file hf_dat.c
/// @brief Generation and caching of the per-record tables, the whitening sequence and the pilot phase indices of the HF modem.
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

#include "hf_dat.h"
#include "hf_constellation.h"
#include "hf_tx.h"
#include "rnd.h"
#include "seq.h"

#include <pthread.h>

static void fsk_other(opennmsmodem_rnd *r, const opennmsmodem_hf_level *l, opennmsmodem_rtab *t) {
    uint32_t s = l->spf, first = l->first, last = l->last, step = l->step;
    uint32_t nb = last - first + 1;
    uint32_t m = step > 1 ? nb / step + 1 : nb;
    size_t total = 3 * (size_t) (s - 1) + OPENNMSMODEM_FSK_PILOTS;
    uint16_t *out = opennmsmodem_malloc(total * sizeof *out);
    size_t k = 0;
    for (uint32_t i = 0; i < s - 1; i++)
        out[k++] = (uint16_t) (first + (uint32_t) (step > 1 && i % 2 == 0) + step * opennmsmodem_rnd_draw(r, m));
    float inc = (float) (s - 2) / (float) OPENNMSMODEM_FSK_PILOTS;
    float acc = 1.0f;
    uint32_t rows[OPENNMSMODEM_FSK_PILOTS];
    for (int i = 0; i < OPENNMSMODEM_FSK_PILOTS; i++) {
        acc += inc;
        rows[i] = (uint32_t) acc;
        out[k++] = (uint16_t) rows[i];
    }
    uint32_t scale = (1u << l->bps) / 8;
    int32_t *pilot = opennmsmodem_malloc((s - 1) * sizeof *pilot);
    for (uint32_t i = 0; i < s - 1; i++)
        pilot[i] = -1;
    for (int i = 0; i < OPENNMSMODEM_FSK_PILOTS; i++)
        pilot[rows[i] - 2] = (int32_t) (scale * opennmsmodem_rnd_draw(r, 8));
    for (uint32_t i = 0; i < s - 1; i++) {
        if (pilot[i] >= 0) {
            out[k++] = 1;
            out[k++] = (uint16_t) pilot[i];
        } else {
            out[k++] = 0;
            out[k++] = 0;
        }
    }
    opennmsmodem_free(pilot);
    t->other = out;
    t->nother = total;
}

typedef struct {
    bool qam;
    uint32_t first, spf;
} psk_ctx;

static uint32_t psk_next(opennmsmodem_rnd *r, const void *ctx, uint32_t c) {
    const psk_ctx *p = ctx;
    if (p->qam)
        return 3 + (p->first + c) % 2 + OPENNMSMODEM_HF_PILOT_PERIOD * opennmsmodem_rnd_draw(r, (p->spf - 3) / OPENNMSMODEM_HF_PILOT_PERIOD);
    return 5 + opennmsmodem_rnd_draw(r, p->spf - 8);
}

static void psk_other(opennmsmodem_rnd *r, const opennmsmodem_hf_level *l, opennmsmodem_rtab *t) {
    psk_ctx p = {opennmsmodem_hfl_is_qam(l), l->wf == OPENNMSMODEM_WF_OFDM ? l->first : 0, l->spf};
    opennmsmodem_dat_carrier_other(r, opennmsmodem_hfl_nc(l), l->markers, l->spf, 0, psk_next, &p, t);
}

static opennmsmodem_rtab *build_hf(opennmsmodem_bw bw) {
    opennmsmodem_rtab *t = opennmsmodem_calloc(OPENNMSMODEM_HF_RECORDS, sizeof *t);
    opennmsmodem_rnd r = opennmsmodem_rnd_stream(OPENNMSMODEM_DAT_SEED);
    for (int i = 0; i < OPENNMSMODEM_HF_RECORDS; i++) {
        const opennmsmodem_hf_level *l = opennmsmodem_hf_level_get(bw, i + 1);
        t[i].nchan = opennmsmodem_hfl_n(l);
        t[i].chan = opennmsmodem_dat_perm(&r, opennmsmodem_hfl_n(l));
        t[i].nturbo = l->k;
        t[i].turbo = opennmsmodem_dat_perm(&r, l->k);
        if (opennmsmodem_hfl_is_fsk(l))
            fsk_other(&r, l, &t[i]);
        else
            psk_other(&r, l, &t[i]);
    }
    return t;
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static opennmsmodem_rtab *hf_cache[3];
static uint8_t *white_hf;

const opennmsmodem_rtab *opennmsmodem_hf_tables(opennmsmodem_bw bw) {
    pthread_mutex_lock(&lock);
    if (!hf_cache[bw])
        hf_cache[bw] = build_hf(bw);
    opennmsmodem_rtab *t = hf_cache[bw];
    pthread_mutex_unlock(&lock);
    return t;
}

const uint8_t *opennmsmodem_hf_whitening(void) {
    pthread_mutex_lock(&lock);
    if (!white_hf)
        white_hf = opennmsmodem_whitening(OPENNMSMODEM_HF_SEED);
    uint8_t *w = white_hf;
    pthread_mutex_unlock(&lock);
    return w;
}

// Draws a phase index of the Randomize(OPENNMSMODEM_HF_SEED) stream: Int(Rnd * 129).
uint8_t *opennmsmodem_psk_phasor_index(void) {
    opennmsmodem_rnd r = opennmsmodem_rnd_stream(OPENNMSMODEM_HF_SEED);
    uint8_t *d = opennmsmodem_calloc(OPENNMSMODEM_PSK_CARRIERS * OPENNMSMODEM_PSK_SYMBOLS, 1);
    const size_t bounds[3] = {0, 411, OPENNMSMODEM_PSK_SYMBOLS};
    for (int part = 0; part < 2; part++)
        for (size_t row = 0; row < OPENNMSMODEM_PSK_CARRIERS; row++)
            for (size_t k = bounds[part]; k < bounds[part + 1]; k++)
                d[row * OPENNMSMODEM_PSK_SYMBOLS + k] = (uint8_t) opennmsmodem_rnd_int(&r, 128);
    return d;
}

uint8_t *opennmsmodem_ofdm_phasor_index(void) {
    opennmsmodem_rnd r = opennmsmodem_rnd_stream(OPENNMSMODEM_HF_SEED);
    uint8_t *out = opennmsmodem_calloc(OPENNMSMODEM_OFDM_BINS * OPENNMSMODEM_OFDM_SYMBOLS, 1);
    const size_t bounds[3] = {0, 409, OPENNMSMODEM_OFDM_SYMBOLS};
    for (int part = 0; part < 2; part++)
        for (size_t row = 0; row < OPENNMSMODEM_OFDM_BINS; row++)
            for (size_t m = bounds[part]; m < bounds[part + 1]; m++)
                out[row * OPENNMSMODEM_OFDM_SYMBOLS + m] = (uint8_t) opennmsmodem_rnd_int(&r, 128);
    return out;
}

void opennmsmodem_hf_cache_free(void) {
    pthread_mutex_lock(&lock);
    for (size_t b = 0; b < OPENNMSMODEM_LEN(hf_cache); b++) {
        opennmsmodem_dat_free(hf_cache[b], OPENNMSMODEM_HF_RECORDS);
        hf_cache[b] = NULL;
    }
    opennmsmodem_free(white_hf);
    white_hf = NULL;
    pthread_mutex_unlock(&lock);
    opennmsmodem_hf_constellation_cache_free();
    opennmsmodem_hf_phasors_cache_free();
}
