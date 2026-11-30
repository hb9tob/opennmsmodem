/// @file dat.c
/// @brief Generation helpers of the per-record tables (channel interleaver, turbo interleaver, hop/marker/pilot layout) shared by the HF and
///        FM modes.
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

#include "dat.h"

#include <stdio.h>

uint32_t *opennmsmodem_dat_perm(opennmsmodem_rnd *r, uint32_t n) {
    bool *used = opennmsmodem_calloc(n ? n : 1, sizeof *used);
    uint32_t *out = opennmsmodem_malloc((n ? n : 1) * sizeof *out);
    uint32_t got = 0;
    while (got < n) {
        uint32_t v = opennmsmodem_rnd_draw(r, n);
        if (!used[v]) {
            used[v] = true;
            out[got++] = v;
        }
    }
    opennmsmodem_free(used);
    return out;
}

bool *opennmsmodem_marker_map(const uint16_t *other, size_t nc, size_t markers, size_t nsym) {
    size_t cells = nc * nsym;
    bool *m = opennmsmodem_calloc(cells > 0 ? cells : 1, sizeof *m);
    const uint16_t *p = other + nc * markers;
    for (size_t c = 0; c < nc; c++)
        for (size_t s = 0; s < nsym; s++)
            m[c * nsym + s] = p[c * nsym + s] != 0;
    return m;
}

void opennmsmodem_dat_carrier_other(opennmsmodem_rnd *r, uint32_t nc, uint32_t markers, uint32_t spf, uint32_t gap, opennmsmodem_dat_next_fn next,
                                    const void *ctx, opennmsmodem_rtab *t) {
    uint32_t *rows = opennmsmodem_malloc((size_t) nc * markers * sizeof *rows + 1);
    for (uint32_t c = 0; c < nc; c++) {
        uint32_t *row = rows + (size_t) c * markers;
        uint32_t got = 0;
        while (got < markers) {
            uint32_t v = next(r, ctx, c);
            bool ok = true;
            for (uint32_t j = 0; j < got; j++) {
                uint32_t d = v > row[j] ? v - row[j] : row[j] - v;
                if (!(d > gap)) {
                    ok = false;
                    break;
                }
            }
            if (ok)
                row[got++] = v;
        }
    }
    size_t total = (size_t) nc * markers + (size_t) nc * (spf - 1);
    uint16_t *out = opennmsmodem_calloc(total, sizeof *out);
    for (size_t i = 0; i < (size_t) nc * markers; i++)
        out[i] = (uint16_t) rows[i];
    for (uint32_t c = 0; c < nc; c++) {
        uint16_t *m = out + (size_t) nc * markers + (size_t) c * (spf - 1);
        for (uint32_t j = 0; j < markers; j++)
            m[rows[(size_t) c * markers + j] - 2] = 1;
    }
    opennmsmodem_free(rows);
    t->other = out;
    t->nother = total;
}

void opennmsmodem_dat_free(opennmsmodem_rtab *t, size_t n) {
    if (!t)
        return;
    for (size_t i = 0; i < n; i++) {
        opennmsmodem_free(t[i].chan);
        opennmsmodem_free(t[i].turbo);
        opennmsmodem_free(t[i].other);
    }
    opennmsmodem_free(t);
}
