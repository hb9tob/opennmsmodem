/**
 * @file demap.h
 * @brief Soft demapping (max-log LLRs) and the pilot-interpolating equaliser of the coherent QAM waveforms.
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

#ifndef LIBMODEMCOMMON_DEMAP_H
#define LIBMODEMCOMMON_DEMAP_H

#include "modem_features.h"
#include "opennmsmodem_common.h"

/** @brief Demapper of one constellation with the four nearest opposite-bit candidates of every point and bit. */
typedef struct opennmsmodem_demapper opennmsmodem_demapper;

/**
 * @brief Cached demapper of a constellation (built on first use, thread-safe).
 *
 * Once the cache is full the demapper is built for this call only. Such a result must be released with
 * opennmsmodem_demapper_put() when the caller is done with it; a cached one may be passed to opennmsmodem_demapper_put() too and is kept.
 *
 * @param cst Constellation (a static table).
 * @param len Number of points (a power of two).
 * @return Demapper, valid until opennmsmodem_demapper_put() for an uncached one, until opennmsmodem_demapper_cache_free() otherwise.
 */
const opennmsmodem_demapper *opennmsmodem_demapper_get(const cpx *cst, size_t len);

/**
 * @brief Releases every cached demapper.
 *
 * Demappers returned earlier by opennmsmodem_demapper_get() become invalid, and no thread may be using one while this runs.
 */
void opennmsmodem_demapper_cache_free(void);

/**
 * @brief Releases a demapper from opennmsmodem_demapper_get() that the cache does not keep. Does nothing for a cached one.
 * @param d Demapper, or NULL.
 */
void opennmsmodem_demapper_put(const opennmsmodem_demapper *d);

/**
 * @brief Nearest constellation point.
 * @param d Demapper.
 * @param z Received value.
 * @param dist Receives the squared distance.
 * @return Index of the point.
 */
size_t opennmsmodem_demapper_nearest(const opennmsmodem_demapper *d, cpx z, double *dist);

/**
 * @brief LLRs of received values with the candidate approximation.
 * @param d Demapper.
 * @param z Received values.
 * @param nz Number of values.
 * @param nvar Noise variance.
 * @param w Per-value weights (NULL for 1).
 * @param out Receives bps LLRs per value (appended); positive favours bit 0.
 */
void opennmsmodem_demapper_soft(const opennmsmodem_demapper *d, const cpx *z, size_t nz, double nvar, const double *w, opennmsmodem_f64v *out);

/**
 * @brief LLRs of received values (exact max-log for up to 8 points, candidates otherwise).
 * @param z Received values.
 * @param nz Number of values.
 * @param cst Constellation.
 * @param len Number of points.
 * @param nvar Noise variance.
 * @param out Receives the LLRs (appended).
 */
void opennmsmodem_soft_bits(const cpx *z, size_t nz, const cpx *cst, size_t len, double nvar, opennmsmodem_f64v *out);

/**
 * @brief LLRs from per-symbol metrics: for each bit, best metric with the bit 0 minus best with the bit 1.
 * @param m Metrics of the 2^bps symbols.
 * @param bps Bits per symbol.
 * @param out Receives bps LLRs (appended).
 */
void opennmsmodem_energy_llrs(const double *m, uint32_t bps, opennmsmodem_f64v *out);

/**
 * @brief Differential products rows: d[r - 1][b] = c[r][b] * conj(c[r - 1][b]) * rot for r = 1..rows - 1.
 * @param c Cells, rows x nb, row-major.
 * @param rows Number of rows.
 * @param nb Cells per row.
 * @param rot Common rotation.
 * @return (rows - 1) x nb products, released with opennmsmodem_free().
 */
cpx *opennmsmodem_eq_diff(const cpx *c, size_t rows, size_t nb, cpx rot);

/**
 * @brief Normalises differential products by their mean magnitude and estimates the noise from the marker cells.
 * @param d Products, modified in place.
 * @param n Number of products.
 * @param stride Row stride of d.
 * @param eps Added to the mean magnitude.
 * @param mi Row index of each marker.
 * @param mj Column index of each marker.
 * @param nm Number of markers.
 * @return Noise variance (at least 1e-3).
 */
double opennmsmodem_dpsk_nvar(cpx *d, size_t n, size_t stride, double eps, const size_t *mi, const size_t *mj, size_t nm);

/**
 * @brief Rotates row r of a cell array by exp(-i thd r).
 * @param c Cells, modified in place.
 * @param rows Number of rows.
 * @param nb Cells per row.
 * @param thd Phase step per row.
 */
void opennmsmodem_eq_derotate(cpx *c, size_t rows, size_t nb, double thd);

/** @brief Equalised values and their channel power weights. */
typedef struct {
    opennmsmodem_cpxv zs; ///< Equalised values.
    opennmsmodem_f64v ws; ///< Channel power of each value.
} opennmsmodem_eq;

/**
 * @brief Equalises one value with the channel linearly interpolated between pilots.
 * @param e Equaliser.
 * @param y Received value.
 * @param x Position of the value.
 * @param xs Pilot positions (ascending).
 * @param ys Pilot values.
 * @param n Number of pilots.
 */
void opennmsmodem_eq_push(opennmsmodem_eq *e, cpx y, double x, const size_t *xs, const cpx *ys, size_t n);

/**
 * @brief LLRs of the equalised values weighted by the relative channel power.
 * @param e Equaliser.
 * @param cst Constellation.
 * @param len Number of points.
 * @param floor Minimum noise variance.
 * @param llr Receives the LLRs (appended).
 * @return Noise variance used.
 */
double opennmsmodem_eq_llrs(const opennmsmodem_eq *e, const cpx *cst, size_t len, double floor, opennmsmodem_f64v *llr);

/**
 * @brief Releases an equaliser.
 * @param e Equaliser whose buffers are released.
 */
void opennmsmodem_eq_free(opennmsmodem_eq *e);

#if OPENNMSMODEM_HAVE_GUI
/** @brief Most constellation points kept for one frame (spread evenly over the frame). */
#define OPENNMSMODEM_CST_MAX 64

/** @brief Received symbols of one frame, for the constellation display of the GUI. */
typedef struct {
    uint32_t bps;                    ///< Bits per symbol of the constellation the symbols belong to (0: none).
    size_t n;                        ///< Points kept (0: no constellation, for example FSK).
    double re[OPENNMSMODEM_CST_MAX]; ///< Real parts, scaled to unit mean power.
    double im[OPENNMSMODEM_CST_MAX]; ///< Imaginary parts, scaled to unit mean power.
} opennmsmodem_cst;

/**
 * @brief Keeps up to OPENNMSMODEM_CST_MAX of the symbols of a frame, spread evenly, scaled to unit mean power.
 * @param out Receives the points (replaces the previous content).
 * @param z Symbols (equalised or differential products).
 * @param n Number of symbols.
 * @param bps Bits per symbol of the constellation.
 */
void opennmsmodem_cst_fill(opennmsmodem_cst *out, const cpx *z, size_t n, uint32_t bps);
#endif // OPENNMSMODEM_HAVE_GUI

#endif // LIBMODEMCOMMON_DEMAP_H
