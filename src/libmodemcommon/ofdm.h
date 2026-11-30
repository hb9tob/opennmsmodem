/**
 * @file ofdm.h
 * @brief OFDM symbol synthesis shared by the HF and FM modes (1024-point IFFT at 48 kHz, 128-sample cyclic prefix,
 *        32-sample raised-cosine overlap) and the cell layout of a frame.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 *
 * @par Origin
 * Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
 * credited here out of respect for the original author.
 */

#ifndef LIBMODEMCOMMON_OFDM_H
#define LIBMODEMCOMMON_OFDM_H

#include "opennmsmodem_common.h"

#define OPENNMSMODEM_NFFT 1024  ///< OFDM FFT size at 48 kHz.
#define OPENNMSMODEM_NCP 128    ///< Cyclic prefix length.
#define OPENNMSMODEM_NWIN 32    ///< Overlap window length.
#define OPENNMSMODEM_FS 48000.0 ///< Audio sample rate.

/**
 * @brief Raised-cosine fall of n samples: 0.5 (1 + cos((k - 0.5) pi / n)) for k = 1..n.
 * @param n Length.
 * @return n values, released with opennmsmodem_free().
 */
double *opennmsmodem_fall(size_t n);

/**
 * @brief Synthesises OFDM symbols: each row of carriers is placed from bin `first`, inverse transformed, prefixed and
 *        overlapped with the previous symbol; the output is 2 * re * scale.
 * @param first First bin of every row.
 * @param rows Row-major cells, nrows rows of width cells.
 * @param nrows Number of rows.
 * @param width Cells per row.
 * @param scale Output scale.
 * @param out Receives nrows * (OPENNMSMODEM_NFFT + OPENNMSMODEM_NCP) samples (appended).
 */
void opennmsmodem_ofdm_synth(size_t first, const cpx *rows, size_t nrows, size_t width, double scale, opennmsmodem_f64v *out);

/** @brief Sink of opennmsmodem_ofdm_cells(): cell of carrier index bi (bin b) at row r. */
typedef void (*opennmsmodem_cell_put)(void *ctx, size_t bi, size_t b, size_t r, cpx cell);

/**
 * @brief Pilot predicate of opennmsmodem_ofdm_cells().
 * @param b Bin of the cell.
 * @param s Symbol of the cell (2-based).
 * @return True when the cell of bin b at symbol s is a pilot.
 */
typedef bool (*opennmsmodem_pilot_fn)(size_t b, size_t s);

/** @brief Cell layout of an OFDM frame. */
typedef struct {
    size_t spf;      ///< Symbols per frame.
    uint32_t bps;    ///< Bits per data cell.
    size_t n;        ///< Coded bits per frame.
    bool qam;        ///< Coherent QAM (pilots and markers are unit cells) or differential PSK.
    const cpx *cst;  ///< Constellation.
    const bool *map; ///< Marker map, nc rows of spf - 1 flags.
} opennmsmodem_ofdm_layout;

/**
 * @brief Maps the interleaved coded bits of a frame onto cells.
 * @param l Layout.
 * @param bins Bin of each carrier.
 * @param nc Carrier count.
 * @param pilot Pilot predicate (used for QAM layouts).
 * @param tx Coded bits.
 * @param put Cell sink.
 * @param ctx Context of the sink.
 */
void opennmsmodem_ofdm_cells(const opennmsmodem_ofdm_layout *l, const size_t *bins, size_t nc, opennmsmodem_pilot_fn pilot, const uint8_t *tx,
                             opennmsmodem_cell_put put, void *ctx);

#endif // LIBMODEMCOMMON_OFDM_H
