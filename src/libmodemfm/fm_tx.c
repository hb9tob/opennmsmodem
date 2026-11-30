/// @file fm_tx.c
/// @brief VARA FM data transmitter: frame cells, lead-in, pre-signal, tuning tone and the OFDM modulator.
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

#include "fm_tx.h"
#include "fm_constellation.h"
#include "symbol_bits.h"
#include "ofdm.h"

typedef struct {
    cpx *rows;
    const cpx *ph;
} put_ctx;

static void put(void *ctx, size_t bi, size_t b, size_t r, cpx cell) {
    (void) bi;
    put_ctx *p = ctx;
    p->rows[r * OPENNMSMODEM_FM_BINS + b] = cell * conj(p->ph[b * OPENNMSMODEM_FM_PHASOR_ROWS + r]);
}

static bool pilot(size_t b, size_t s) {
    return opennmsmodem_fm_qam_pilot(b, s);
}

static void frame_rows(const opennmsmodem_fm_level *l, const uint16_t *other, const opennmsmodem_fm_phasors *p, const uint8_t *tx, cpx *rows) {
    size_t nc = opennmsmodem_fml_nc(l), nsym = opennmsmodem_fml_nsym(l);
    bool *map = opennmsmodem_marker_map(other, nc, l->layout.markers, nsym);
    size_t clen;
    const cpx *cst = opennmsmodem_fm_constellation(l->layout.bps, &clen);
    size_t *bins = opennmsmodem_malloc(nc * sizeof *bins);
    for (size_t c = 0; c < nc; c++)
        bins[c] = opennmsmodem_fml_bin(l, c);
    opennmsmodem_ofdm_layout lay = {opennmsmodem_fml_spf(l), l->layout.bps, opennmsmodem_fml_n(l), opennmsmodem_fml_is_qam(l), cst, map};
    put_ctx pc = {rows, p->p};
    opennmsmodem_ofdm_cells(&lay, bins, nc, pilot, tx, put, &pc);
    opennmsmodem_free(bins);
    opennmsmodem_free(map);
}

void opennmsmodem_fm_transmission(const opennmsmodem_fm_modulator *m, int record, uint32_t key, const uint8_t *const *frames, const size_t *lens,
                                  size_t nframes, size_t lead, opennmsmodem_fm_txopt opt, opennmsmodem_rand_fn rnd, void *ctx, opennmsmodem_f64v *out) {
    opennmsmodem_fm_level l = opennmsmodem_fm_level_get(m->bw, record);
    size_t nsym = opennmsmodem_fml_nsym(&l);
    size_t pre = opt.pre_signal ? OPENNMSMODEM_FM_PRE_SIGNAL_SYMBOLS : 0;
    size_t nrows = pre + lead + nframes * nsym;
    cpx *rows = opennmsmodem_calloc(nrows * OPENNMSMODEM_FM_BINS, sizeof *rows);
    for (size_t r = 0; r < pre; r++)
        rows[r * OPENNMSMODEM_FM_BINS + OPENNMSMODEM_FM_PRE_SIGNAL_BIN] = CMPLX(0.0, -7.2);
    size_t clen;
    const cpx *cst = opennmsmodem_fm_constellation(l.layout.bps, &clen);
    for (size_t c = 0; c < opennmsmodem_fml_nc(&l); c++) {
        size_t b = opennmsmodem_fml_bin(&l, c);
        for (size_t r = 0; r < lead; r++)
            rows[(pre + r) * OPENNMSMODEM_FM_BINS + b] = cst[rnd(ctx, (uint32_t) clen)];
    }
    const opennmsmodem_fm_phasors *p = opennmsmodem_fm_record_phasors(record, key);
    const uint16_t *other = opennmsmodem_fm_tables(m->bw)[record].other;
    for (size_t k = 0; k < nframes; k++) {
        uint8_t *tx = opennmsmodem_fm_encode(m->bw, record, frames[k], lens[k]);
        frame_rows(&l, other, p, tx, rows + (pre + lead + k * nsym) * OPENNMSMODEM_FM_BINS);
        opennmsmodem_free(tx);
    }
    opennmsmodem_fm_phasors_release(p);
    double g = opennmsmodem_fml_gain(&l, opt.drive_db) / (double) l.amp_norm;
    size_t at = out->n;
    opennmsmodem_ofdm_synth(0, rows, nrows, OPENNMSMODEM_FM_BINS, g, out);
    for (size_t i = at; i < out->n; i++)
        out->v[i] = opennmsmodem_clamp(out->v[i], -1.0, 1.0);
    opennmsmodem_free(rows);
}

#if OPENNMSMODEM_HAVE_GUI
void opennmsmodem_fm_tx_symbols(const opennmsmodem_fm_modulator *m, int record, const uint8_t *frame, size_t n, opennmsmodem_cst *out) {
    memset(out, 0, sizeof *out);
    opennmsmodem_fm_level l = opennmsmodem_fm_level_get(m->bw, record);
    uint32_t bps = l.layout.bps;
    if (bps == 0)
        return;
    uint8_t *tx = opennmsmodem_fm_encode(m->bw, record, frame, n);
    size_t clen;
    const cpx *cst = opennmsmodem_fm_constellation(bps, &clen);
    size_t nbits = opennmsmodem_fml_n(&l);
    size_t nsym = nbits / bps;
    cpx *z = opennmsmodem_malloc((nsym ? nsym : 1) * sizeof *z);
    size_t ptr = 0;
    for (size_t i = 0; i < nsym; i++)
        z[i] = cst[opennmsmodem_take_bits(tx, nbits, &ptr, bps)];
    opennmsmodem_cst_fill(out, z, nsym, bps);
    opennmsmodem_free(z);
    opennmsmodem_free(tx);
}
#endif // OPENNMSMODEM_HAVE_GUI

void opennmsmodem_fm_tune_block(double drive_db, opennmsmodem_f64v *out) {
    double a = sqrt(2.0) * opennmsmodem_db_amp(drive_db - OPENNMSMODEM_FM_TUNE_BACKOFF_DB);
    for (size_t n = 0; n < OPENNMSMODEM_NFFT; n++)
        opennmsmodem_vec_push(out, a * cos(2.0 * M_PI * (double) (OPENNMSMODEM_FM_TUNE_BIN * n) / (double) OPENNMSMODEM_NFFT));
}
