/**
 * @file turbo.h
 * @brief Max-log-MAP turbo decoder of the VARA frames (sliding windows, parallel segments, early stop on CRC) with a
 *        double-precision kernel and a saturating 16-bit kernel (SSE2, NEON, ARMv6 SIMD32 or portable).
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

#ifndef LIBMODEMCOMMON_TURBO_H
#define LIBMODEMCOMMON_TURBO_H

#include "dat.h"
#include "modem_features.h"
#include "opennmsmodem_common.h"

#define OPENNMSMODEM_TURBO_ITERATIONS 10    ///< Maximum decoder iterations.
#define OPENNMSMODEM_TURBO_EXTRINSIC 0.7    ///< Extrinsic scaling.
#define OPENNMSMODEM_TURBO_MIN_ITERATIONS 2 ///< Iterations before an early stop is allowed.

/** @brief Arithmetic of the decoder kernel. */
typedef enum {
    OPENNMSMODEM_TURBO_FLOAT, ///< Double precision.
    OPENNMSMODEM_TURBO_FIXED, ///< Saturating 16-bit lanes.
} opennmsmodem_turbo_kind;

/** @brief Soft inputs split by constituent decoder (each k + 3 long). */
typedef struct {
    double *ls;  ///< Systematic LLRs of decoder 1.
    double *lp1; ///< Parity LLRs of decoder 1.
    double *ls2; ///< Interleaved systematic LLRs of decoder 2 (tail: its own systematic bits).
    double *lp2; ///< Parity LLRs of decoder 2.
    size_t k;    ///< Information bits.
} opennmsmodem_turbo_split;

/** @brief Early-stop check: whitened CRC of the hard decisions. */
typedef struct {
    const uint8_t *white; ///< Whitening sequence.
    size_t nbytes;        ///< Frame length in bytes.
} opennmsmodem_crc_check;

/** @brief Decoded frame. */
typedef struct {
    uint8_t *bytes;    ///< Frame bytes (de-whitened), released with opennmsmodem_free().
    size_t n;          ///< Frame length.
    bool ok;           ///< True when the CRC matches.
    size_t iterations; ///< Iterations run.
} opennmsmodem_frame_out;

/**
 * @brief Default kernel of this build (fixed point on ARM, floating point elsewhere, overridable at build time).
 * @return Kernel kind.
 */
opennmsmodem_turbo_kind opennmsmodem_turbo_default(void);

/**
 * @brief Puncturing period of a code rate index.
 * @param rate Code rate index 2..7.
 * @return Puncturing period of the rate.
 */
uint32_t opennmsmodem_puncture_period(uint32_t rate);

/**
 * @brief Splits de-interleaved LLRs into the inputs of the two constituent decoders (non-finite values count as 0).
 * @param llr LLRs in coded order.
 * @param perm Turbo interleaver (k entries).
 * @param k Information bits.
 * @param p Puncturing period.
 * @param out Output split (arrays allocated here, released with opennmsmodem_turbo_split_free()).
 */
void opennmsmodem_turbo_split_make(const double *llr, const uint32_t *perm, size_t k, size_t p, opennmsmodem_turbo_split *out);

/**
 * @brief Releases a split.
 * @param s Split whose buffers are released.
 */
void opennmsmodem_turbo_split_free(opennmsmodem_turbo_split *s);

/**
 * @brief Packs the first nbytes * 8 hard decisions into de-whitened bytes.
 * @param c Check.
 * @param bits Hard decisions.
 * @param out Output of c->nbytes bytes.
 */
void opennmsmodem_crc_check_bytes(const opennmsmodem_crc_check *c, const uint8_t *bits, uint8_t *out);

/**
 * @brief Runs the turbo decoder.
 * @param kind Kernel.
 * @param sp Split inputs.
 * @param perm Turbo interleaver.
 * @param iters Maximum iterations.
 * @param scale Extrinsic scaling.
 * @param early Early-stop check (NULL disables early stopping).
 * @param min_iters Iterations before an early stop.
 * @param bits Output hard decisions (k entries).
 * @return Iterations run.
 */
size_t opennmsmodem_turbo_decode(opennmsmodem_turbo_kind kind, const opennmsmodem_turbo_split *sp, const uint32_t *perm, size_t iters, double scale,
                                 const opennmsmodem_crc_check *early, size_t min_iters, uint8_t *bits);

/**
 * @brief Decodes one frame from its channel LLRs: de-interleave, split, decode, check the CRC.
 * @param kind Kernel.
 * @param t Record tables.
 * @param k Information bits.
 * @param n Coded bits.
 * @param p Puncturing period.
 * @param white Whitening sequence.
 * @param early Enable the early stop.
 * @param llr_tx Channel LLRs (t->nchan values).
 * @param nllr Number of LLRs (must equal t->nchan).
 * @return Decoded frame (bytes released with opennmsmodem_free()).
 */
opennmsmodem_frame_out opennmsmodem_decode_frame(opennmsmodem_turbo_kind kind, const opennmsmodem_rtab *t, size_t k, size_t n, size_t p, const uint8_t *white,
                                                 bool early, const double *llr_tx, size_t nllr);

#endif // LIBMODEMCOMMON_TURBO_H
