/// @file ofdm.c
/// @brief OFDM symbol synthesis shared by the HF and FM modes and the cell layout of a frame.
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

#include "ofdm.h"
#include "symbol_bits.h"
#include "fft.h"

double *opennmsmodem_fall(size_t n) {
    double *f = opennmsmodem_malloc((n ? n : 1) * sizeof *f);
    for (size_t k = 1; k <= n; k++)
        f[k - 1] = 0.5 * (1.0 + cos(((double) k - 0.5) * M_PI / (double) n));
    return f;
}

void opennmsmodem_ofdm_synth(size_t first, const cpx *rows, size_t nrows, size_t width, double scale, opennmsmodem_f64v *out) {
    double *fall = opennmsmodem_fall(OPENNMSMODEM_NWIN);
    double saved[OPENNMSMODEM_NWIN] = {0};
    const opennmsmodem_fft *ifft = opennmsmodem_fft_get(OPENNMSMODEM_NFFT, true);
    cpx *buf = opennmsmodem_malloc(OPENNMSMODEM_NFFT * sizeof *buf);
    size_t base = out->n;
    opennmsmodem_vec_reserve(out, base + nrows * (OPENNMSMODEM_NFFT + OPENNMSMODEM_NCP));
    for (size_t r = 0; r < nrows; r++) {
        memset(buf, 0, OPENNMSMODEM_NFFT * sizeof *buf);
        memcpy(buf + first, rows + r * width, width * sizeof *buf);
        opennmsmodem_fft_run(ifft, buf);
        size_t start = out->n;
        for (size_t i = OPENNMSMODEM_NFFT - OPENNMSMODEM_NCP; i < OPENNMSMODEM_NFFT; i++)
            out->v[out->n++] = 2.0 * creal(buf[i]) * scale;
        for (size_t i = 0; i < OPENNMSMODEM_NFFT; i++)
            out->v[out->n++] = 2.0 * creal(buf[i]) * scale;
        for (size_t k = 0; k < OPENNMSMODEM_NWIN; k++)
            out->v[start + k] = fall[OPENNMSMODEM_NWIN - 1 - k] * out->v[start + k] + fall[k] * saved[k];
        memcpy(saved, out->v + start + OPENNMSMODEM_NCP, sizeof saved);
    }
    if (out->n - base >= OPENNMSMODEM_NWIN) {
        size_t tail = out->n - OPENNMSMODEM_NWIN;
        for (size_t k = 0; k < OPENNMSMODEM_NWIN; k++)
            out->v[tail + k] *= fall[k];
    }
    opennmsmodem_free(buf);
    opennmsmodem_free(fall);
}

void opennmsmodem_ofdm_cells(const opennmsmodem_ofdm_layout *l, const size_t *bins, size_t nc, opennmsmodem_pilot_fn pilot, const uint8_t *tx,
                             opennmsmodem_cell_put put, void *ctx) {
    const cpx one = 1.0;
    size_t ptr = 0;
    size_t nsym = l->spf - 1;
    for (size_t bi = 0; bi < nc; bi++) {
        size_t b = bins[bi];
        cpx cell = one;
        for (size_t s = 2; s <= l->spf; s++) {
            bool marker = l->map[bi * nsym + (s - 2)];
            if (l->qam) {
                if (pilot(b, s)) {
                    cell = one;
                } else if (marker) {
                    double nrm = opennmsmodem_norm(cell);
                    cell = nrm > 0.0 ? cell / nrm : one;
                } else {
                    cell = l->cst[opennmsmodem_take_bits(tx, l->n, &ptr, l->bps)];
                }
            } else if (s > 2) {
                if (marker)
                    cell = cell / opennmsmodem_norm(cell);
                else
                    cell = cell * l->cst[opennmsmodem_take_bits(tx, l->n, &ptr, l->bps)];
            }
            put(ctx, bi, b, s - 2, cell);
        }
    }
    if (ptr != l->n) {
        opennmsmodem_fatal("OFDM layout used %zu of %zu bits", ptr, l->n);
    }
}
