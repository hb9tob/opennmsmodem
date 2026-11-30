/// @file fm_dat.c
/// @brief Generation and caching of the per-record tables and of the whitening sequence of the FM modem.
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

#include "fm_dat.h"
#include "fm_code.h"
#include "fm_constellation.h"
#include "rnd.h"
#include "seq.h"

#include <pthread.h>

#define FM_RECORD16_SEED 77.0

static uint32_t fm_next(opennmsmodem_rnd *r, const void *ctx, uint32_t c) {
    const opennmsmodem_fm_layout *f = ctx;
    if (f->bps > 2)
        return 3 + (f->first + f->step * c) % 2 + OPENNMSMODEM_FM_PILOT_PERIOD * opennmsmodem_rnd_draw(r, (f->spf - 3) / OPENNMSMODEM_FM_PILOT_PERIOD);
    return 3 + opennmsmodem_rnd_draw(r, f->spf - 2);
}

static opennmsmodem_rtab *build_fm(opennmsmodem_fmbw bw) {
    opennmsmodem_rtab *t = opennmsmodem_calloc(OPENNMSMODEM_FM_RECORDS, sizeof *t);
    opennmsmodem_rnd r = opennmsmodem_rnd_stream(OPENNMSMODEM_DAT_SEED);
    for (int i = 0; i < OPENNMSMODEM_FM_RECORDS; i++) {
        const opennmsmodem_fm_layout *f = opennmsmodem_fm_layout_get(bw, i);
        if (i == OPENNMSMODEM_FMR_BROADCAST)
            r = opennmsmodem_rnd_stream(FM_RECORD16_SEED);
        uint32_t n = opennmsmodem_fm_layout_n(f);
        t[i].nchan = n;
        t[i].chan = opennmsmodem_dat_perm(&r, n);
        t[i].nturbo = f->k;
        t[i].turbo = opennmsmodem_dat_perm(&r, f->k);
        uint32_t gap = f->spf < 50 ? 0 : 2;
        opennmsmodem_dat_carrier_other(&r, f->nc, f->markers, f->spf, gap, fm_next, f, &t[i]);
    }
    return t;
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static opennmsmodem_rtab *fm_cache[2];
static uint8_t *white_fm;

const opennmsmodem_rtab *opennmsmodem_fm_tables(opennmsmodem_fmbw bw) {
    pthread_mutex_lock(&lock);
    if (!fm_cache[bw])
        fm_cache[bw] = build_fm(bw);
    opennmsmodem_rtab *t = fm_cache[bw];
    pthread_mutex_unlock(&lock);
    return t;
}

const uint8_t *opennmsmodem_fm_whitening(void) {
    pthread_mutex_lock(&lock);
    if (!white_fm)
        white_fm = opennmsmodem_whitening(OPENNMSMODEM_FM_SEED);
    uint8_t *w = white_fm;
    pthread_mutex_unlock(&lock);
    return w;
}

void opennmsmodem_fm_cache_free(void) {
    pthread_mutex_lock(&lock);
    for (size_t b = 0; b < OPENNMSMODEM_LEN(fm_cache); b++) {
        opennmsmodem_dat_free(fm_cache[b], OPENNMSMODEM_FM_RECORDS);
        fm_cache[b] = NULL;
    }
    opennmsmodem_free(white_fm);
    white_fm = NULL;
    pthread_mutex_unlock(&lock);
    opennmsmodem_fm_constellation_cache_free();
    opennmsmodem_fm_phasors_cache_free();
}
