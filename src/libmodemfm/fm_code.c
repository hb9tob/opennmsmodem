/// @file fm_code.c
/// @brief VARA FM frame codec, record tables and the cache of keyed pilot phasors.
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

#include "fm_code.h"
#include "fec.h"
#include "rnd.h"
#include "seq.h"
#include "turbo.h"

#include <pthread.h>

uint8_t *opennmsmodem_fm_phase_indices(bool keyed, uint32_t key) {
    opennmsmodem_rnd r;
    if (!keyed) {
        r = opennmsmodem_rnd_stream(OPENNMSMODEM_FM_SEED);
    } else {
        r = opennmsmodem_rnd_new();
        opennmsmodem_rnd_seed_wide(&r, key);
    }
    uint8_t *idx = opennmsmodem_malloc(OPENNMSMODEM_FM_BINS * OPENNMSMODEM_FM_PHASOR_ROWS);
    for (size_t b = 0; b < OPENNMSMODEM_FM_BINS; b++)
        for (size_t s = 0; s < OPENNMSMODEM_FM_PHASOR_ROWS; s++)
            idx[b * OPENNMSMODEM_FM_PHASOR_ROWS + s] = (uint8_t) opennmsmodem_rnd_int(&r, 32);
    return idx;
}

#define CACHE 8

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static opennmsmodem_fm_phasors *cache[CACHE];
static size_t ncache;

static void unref_locked(opennmsmodem_fm_phasors *p) {
    if (--p->refs == 0) {
        opennmsmodem_free(p->p);
        opennmsmodem_free(p);
    }
}

// The entry for (keyed, key), or NULL. The caller holds the lock.
static opennmsmodem_fm_phasors *find_locked(bool keyed, uint32_t key) {
    for (size_t i = 0; i < ncache; i++)
        if (cache[i]->keyed == keyed && (!keyed || cache[i]->key == key))
            return cache[i];
    return NULL;
}

const opennmsmodem_fm_phasors *opennmsmodem_fm_phasors_get(bool keyed, uint32_t key) {
    pthread_mutex_lock(&lock);
    opennmsmodem_fm_phasors *hit = find_locked(keyed, key);
    if (hit) {
        hit->refs++;
        pthread_mutex_unlock(&lock);
        return hit;
    }
    pthread_mutex_unlock(&lock);
    opennmsmodem_fm_phasors *p = opennmsmodem_calloc(1, sizeof *p);
    p->keyed = keyed;
    p->key = keyed ? key : 0;
    uint8_t *idx = opennmsmodem_fm_phase_indices(keyed, key);
    p->p = opennmsmodem_malloc(OPENNMSMODEM_FM_BINS * OPENNMSMODEM_FM_PHASOR_ROWS * sizeof *p->p);
    for (size_t i = 0; i < OPENNMSMODEM_FM_BINS * OPENNMSMODEM_FM_PHASOR_ROWS; i++)
        p->p[i] = opennmsmodem_polar(1.0, M_PI * (double) idx[i] / 15.0);
    opennmsmodem_free(idx);
    p->refs = 2;
    pthread_mutex_lock(&lock);
    // Another thread may have built the same table while this one was building: keep its entry, drop ours.
    hit = find_locked(keyed, key);
    if (hit) {
        hit->refs++;
        pthread_mutex_unlock(&lock);
        opennmsmodem_free(p->p);
        opennmsmodem_free(p);
        return hit;
    }
    if (ncache == CACHE) {
        unref_locked(cache[0]);
        memmove(cache, cache + 1, (CACHE - 1) * sizeof *cache);
        ncache--;
    }
    cache[ncache++] = p;
    pthread_mutex_unlock(&lock);
    return p;
}

void opennmsmodem_fm_phasors_cache_free(void) {
    pthread_mutex_lock(&lock);
    for (size_t i = 0; i < ncache; i++) {
        unref_locked(cache[i]);
        cache[i] = NULL;
    }
    ncache = 0;
    pthread_mutex_unlock(&lock);
}

void opennmsmodem_fm_phasors_release(const opennmsmodem_fm_phasors *p) {
    if (!p)
        return;
    pthread_mutex_lock(&lock);
    unref_locked((opennmsmodem_fm_phasors *) p);
    pthread_mutex_unlock(&lock);
}

const opennmsmodem_fm_phasors *opennmsmodem_fm_record_phasors(int record, uint32_t key) {
    return opennmsmodem_fmr_keyed(record) ? opennmsmodem_fm_phasors_get(true, key) : opennmsmodem_fm_phasors_get(false, 0);
}

void opennmsmodem_fm_warm_bw(opennmsmodem_fmbw bw) {
    opennmsmodem_fm_tables(bw);
    opennmsmodem_fm_whitening();
}

uint8_t *opennmsmodem_fm_encode(opennmsmodem_fmbw bw, int record, const uint8_t *frame, size_t n) {
    opennmsmodem_fm_level l = opennmsmodem_fm_level_get(bw, record);
    const opennmsmodem_rtab *t = &opennmsmodem_fm_tables(bw)[record];
    uint8_t *info = opennmsmodem_frame_bits(frame, n, l.layout.k);
    opennmsmodem_whiten(info, l.layout.k, opennmsmodem_fm_whitening());
    size_t nb = opennmsmodem_fml_n(&l);
    uint8_t *coded = opennmsmodem_turbo_encode(info, l.layout.k, t->turbo, opennmsmodem_puncture_period(l.rate), nb);
    uint8_t *tx = opennmsmodem_interleave(coded, t->chan, nb);
    opennmsmodem_free(coded);
    opennmsmodem_free(info);
    return tx;
}
