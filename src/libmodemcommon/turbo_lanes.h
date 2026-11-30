/**
 * @file turbo_lanes.h
 * @brief Eight saturating 16-bit lanes used by the fixed-point turbo kernel: a portable implementation and the
 *        native one of the target (SSE2 on x86-64, NEON on AArch64 and ARMv7, SIMD32 on ARMv6).
 *
 * Lane order follows the trellis state numbering; every native operation matches the portable one bit for bit.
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

#ifndef LIBMODEMCOMMON_TURBO_LANES_H
#define LIBMODEMCOMMON_TURBO_LANES_H

#include "opennmsmodem_common.h"

/** @brief Sign of the a term of the branch metric of each lane. */
static const int16_t OPENNMSMODEM_SIGN_A[8] = {1, -1, 0, 0, 0, 0, -1, 1};
/** @brief Sign of the b term of the branch metric of each lane. */
static const int16_t OPENNMSMODEM_SIGN_B[8] = {0, 0, 1, -1, -1, 1, 0, 0};
/** @brief Lanes whose decision is the input bit 1 (before the r0 flip). */
static const bool OPENNMSMODEM_U1[8] = {false, true, false, true, true, false, true, false};

/** @brief Portable lanes. */
typedef struct {
    int16_t v[8]; ///< Lane values.
} opennmsmodem_sl;

/**
 * @brief Saturates a 32-bit value to the signed 16-bit range.
 * @param x Value to saturate.
 * @return x clamped to [-32768, 32767].
 */
static inline int16_t opennmsmodem_sat16(int32_t x) {
    return (int16_t) (x > 32767 ? 32767 : (x < -32768 ? -32768 : x));
}

/**
 * @brief Loads eight lane values from memory (portable implementation).
 * @param v Source of 8 int16_t values (no alignment required).
 * @return Lanes holding v[0] to v[7].
 */
static inline opennmsmodem_sl sl_load(const int16_t *v) {
    opennmsmodem_sl r;
    memcpy(r.v, v, sizeof r.v);
    return r;
}
/**
 * @brief Stores the eight lanes to memory (portable implementation).
 * @param a Lanes to store.
 * @param v Destination of 8 int16_t values (no alignment required).
 */
static inline void sl_store(opennmsmodem_sl a, int16_t *v) {
    memcpy(v, a.v, sizeof a.v);
}
/**
 * @brief Builds the branch metrics OPENNMSMODEM_SIGN_A[i] * a + OPENNMSMODEM_SIGN_B[i] * b of the eight lanes (portable implementation).
 * @param a First metric term (the kernel passes the sum of the systematic and parity inputs).
 * @param b Second metric term (the kernel passes their difference).
 * @return Branch metric of each lane.
 */
static inline opennmsmodem_sl sl_gamma(int16_t a, int16_t b) {
    opennmsmodem_sl r;
    for (int i = 0; i < 8; i++)
        r.v[i] = (int16_t) (OPENNMSMODEM_SIGN_A[i] * a + OPENNMSMODEM_SIGN_B[i] * b);
    return r;
}
/**
 * @brief Lane-wise saturating addition (portable implementation).
 * @param a First operand.
 * @param b Second operand.
 * @return a + b, each lane saturated to 16 bits.
 */
static inline opennmsmodem_sl sl_adds(opennmsmodem_sl a, opennmsmodem_sl b) {
    opennmsmodem_sl r;
    for (int i = 0; i < 8; i++)
        r.v[i] = opennmsmodem_sat16((int32_t) a.v[i] + b.v[i]);
    return r;
}
/**
 * @brief Lane-wise saturating subtraction (portable implementation).
 * @param a Minuend.
 * @param b Subtrahend.
 * @return a - b, each lane saturated to 16 bits.
 */
static inline opennmsmodem_sl sl_subs(opennmsmodem_sl a, opennmsmodem_sl b) {
    opennmsmodem_sl r;
    for (int i = 0; i < 8; i++)
        r.v[i] = opennmsmodem_sat16((int32_t) a.v[i] - b.v[i]);
    return r;
}
/**
 * @brief Lane-wise maximum (portable implementation).
 * @param a First operand.
 * @param b Second operand.
 * @return Maximum of a and b in each lane.
 */
static inline opennmsmodem_sl sl_max(opennmsmodem_sl a, opennmsmodem_sl b) {
    opennmsmodem_sl r;
    for (int i = 0; i < 8; i++)
        r.v[i] = a.v[i] > b.v[i] ? a.v[i] : b.v[i];
    return r;
}
/**
 * @brief Duplicates lanes 0..3 into pairs: the result is a0 a0 a1 a1 a2 a2 a3 a3 (portable implementation).
 * @param a Source lanes.
 * @return Lanes 0..3 of a, each repeated twice.
 */
static inline opennmsmodem_sl sl_zip_lo(opennmsmodem_sl a) {
    opennmsmodem_sl r;
    for (int i = 0; i < 8; i++)
        r.v[i] = a.v[i / 2];
    return r;
}
/**
 * @brief Duplicates lanes 4..7 into pairs: the result is a4 a4 a5 a5 a6 a6 a7 a7 (portable implementation).
 * @param a Source lanes.
 * @return Lanes 4..7 of a, each repeated twice.
 */
static inline opennmsmodem_sl sl_zip_hi(opennmsmodem_sl a) {
    opennmsmodem_sl r;
    for (int i = 0; i < 8; i++)
        r.v[i] = a.v[4 + i / 2];
    return r;
}
/**
 * @brief Maxima of adjacent lane pairs: lanes 0..3 from the pairs of a, lanes 4..7 from the pairs of b (portable implementation).
 * @param a Lanes whose pairs (0,1), (2,3), (4,5), (6,7) give result lanes 0..3.
 * @param b Lanes whose pairs give result lanes 4..7.
 * @return Pairwise maxima.
 */
static inline opennmsmodem_sl sl_pairmax(opennmsmodem_sl a, opennmsmodem_sl b) {
    opennmsmodem_sl r;
    for (int j = 0; j < 8; j++) {
        int16_t x = j < 4 ? a.v[2 * j] : b.v[2 * j - 8];
        int16_t y = j < 4 ? a.v[2 * j + 1] : b.v[2 * j - 7];
        r.v[j] = x > y ? x : y;
    }
    return r;
}
/**
 * @brief Normalises the state metrics by subtracting lane 0 from every lane (saturating) (portable implementation).
 * @param a State metrics.
 * @return a - a[0] in every lane, so lane 0 becomes zero.
 */
static inline opennmsmodem_sl sl_norm(opennmsmodem_sl a) {
    opennmsmodem_sl r;
    for (int i = 0; i < 8; i++)
        r.v[i] = opennmsmodem_sat16((int32_t) a.v[i] - a.v[0]);
    return r;
}
/**
 * @brief Max-log likelihood ratio of the bit decided by OPENNMSMODEM_U1 (portable implementation).
 * @param v0 Path metrics of the first transition of each lane.
 * @param v1 Path metrics of the second transition of each lane.
 * @return Maximum of the metrics deciding 1 (v1 where OPENNMSMODEM_U1 is set, v0 elsewhere) minus the maximum of the others.
 */
static inline int32_t sl_llr(opennmsmodem_sl v0, opennmsmodem_sl v1) {
    int16_t p = INT16_MIN, q = INT16_MIN;
    for (int i = 0; i < 8; i++) {
        int16_t a = OPENNMSMODEM_U1[i] ? v1.v[i] : v0.v[i];
        int16_t b = OPENNMSMODEM_U1[i] ? v0.v[i] : v1.v[i];
        if (a > p)
            p = a;
        if (b > q)
            q = b;
    }
    return (int32_t) p - (int32_t) q;
}

#if defined(OPENNMSMODEM_FORCE_SCALAR_LANES)
#define OPENNMSMODEM_LANES_SCALAR 1 ///< Native lanes are the portable ones (forced by OPENNMSMODEM_FORCE_SCALAR_LANES).
#elif defined(__SSE2__)
#include <emmintrin.h>
#define OPENNMSMODEM_LANES_SSE2 1 ///< Native lanes use SSE2.
#elif defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define OPENNMSMODEM_LANES_NEON 1 ///< Native lanes use NEON.
#elif defined(__ARM_FEATURE_SIMD32)
#define OPENNMSMODEM_LANES_SIMD32 1 ///< Native lanes use the ARMv6 SIMD32 instructions.
#else
#define OPENNMSMODEM_LANES_SCALAR 1 ///< Native lanes are the portable ones (no SIMD extension available).
#endif

#if OPENNMSMODEM_LANES_SSE2
/** @brief Native lanes (SSE2). */
typedef struct {
    __m128i v; ///< Register.
} opennmsmodem_nl;
/**
 * @brief Loads eight lane values from memory (SSE2 implementation of sl_load()).
 * @param v Source of 8 int16_t values (no alignment required).
 * @return Lanes holding v[0] to v[7].
 */
static inline opennmsmodem_nl nl_load(const int16_t *v) {
    opennmsmodem_nl r = {_mm_loadu_si128((const __m128i *) v)};
    return r;
}
/**
 * @brief Stores the eight lanes to memory (SSE2 implementation of sl_store()).
 * @param a Lanes to store.
 * @param v Destination of 8 int16_t values (no alignment required).
 */
static inline void nl_store(opennmsmodem_nl a, int16_t *v) {
    _mm_storeu_si128((__m128i *) v, a.v);
}
/**
 * @brief Builds the branch metrics OPENNMSMODEM_SIGN_A[i] * a + OPENNMSMODEM_SIGN_B[i] * b of the eight lanes (SSE2 implementation of sl_gamma()).
 * @param a First metric term (the kernel passes the sum of the systematic and parity inputs).
 * @param b Second metric term (the kernel passes their difference).
 * @return Branch metric of each lane.
 */
static inline opennmsmodem_nl nl_gamma(int16_t a, int16_t b) {
    __m128i ab = _mm_set1_epi32((int32_t) (((uint32_t) (uint16_t) b << 16) | (uint32_t) (uint16_t) a));
    __m128i v = _mm_shufflehi_epi16(_mm_shufflelo_epi16(ab, 0x50), 0x05);
    opennmsmodem_nl r = {_mm_mullo_epi16(v, _mm_setr_epi16(1, -1, 1, -1, -1, 1, -1, 1))};
    return r;
}
/**
 * @brief Lane-wise saturating addition (SSE2 implementation of sl_adds()).
 * @param a First operand.
 * @param b Second operand.
 * @return a + b, each lane saturated to 16 bits.
 */
static inline opennmsmodem_nl nl_adds(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {_mm_adds_epi16(a.v, b.v)};
    return r;
}
/**
 * @brief Lane-wise saturating subtraction (SSE2 implementation of sl_subs()).
 * @param a Minuend.
 * @param b Subtrahend.
 * @return a - b, each lane saturated to 16 bits.
 */
static inline opennmsmodem_nl nl_subs(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {_mm_subs_epi16(a.v, b.v)};
    return r;
}
/**
 * @brief Lane-wise maximum (SSE2 implementation of sl_max()).
 * @param a First operand.
 * @param b Second operand.
 * @return Maximum of a and b in each lane.
 */
static inline opennmsmodem_nl nl_max(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {_mm_max_epi16(a.v, b.v)};
    return r;
}
/**
 * @brief Duplicates lanes 0..3 into pairs: the result is a0 a0 a1 a1 a2 a2 a3 a3 (SSE2 implementation of sl_zip_lo()).
 * @param a Source lanes.
 * @return Lanes 0..3 of a, each repeated twice.
 */
static inline opennmsmodem_nl nl_zip_lo(opennmsmodem_nl a) {
    opennmsmodem_nl r = {_mm_unpacklo_epi16(a.v, a.v)};
    return r;
}
/**
 * @brief Duplicates lanes 4..7 into pairs: the result is a4 a4 a5 a5 a6 a6 a7 a7 (SSE2 implementation of sl_zip_hi()).
 * @param a Source lanes.
 * @return Lanes 4..7 of a, each repeated twice.
 */
static inline opennmsmodem_nl nl_zip_hi(opennmsmodem_nl a) {
    opennmsmodem_nl r = {_mm_unpackhi_epi16(a.v, a.v)};
    return r;
}
/**
 * @brief Pairwise maximum of the two 16-bit halves of each 32-bit word (SSE2 helper of nl_pairmax()).
 * @param v Four words holding eight lanes.
 * @return Four 32-bit words, each holding the sign-extended maximum of its two halves.
 */
static inline __m128i nl_pm_(__m128i v) {
    return _mm_max_epi16(_mm_srai_epi32(_mm_slli_epi32(v, 16), 16), _mm_srai_epi32(v, 16));
}
/**
 * @brief Maxima of adjacent lane pairs: lanes 0..3 from the pairs of a, lanes 4..7 from the pairs of b (SSE2 implementation of sl_pairmax()).
 * @param a Lanes whose pairs (0,1), (2,3), (4,5), (6,7) give result lanes 0..3.
 * @param b Lanes whose pairs give result lanes 4..7.
 * @return Pairwise maxima.
 */
static inline opennmsmodem_nl nl_pairmax(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {_mm_packs_epi32(nl_pm_(a.v), nl_pm_(b.v))};
    return r;
}
/**
 * @brief Normalises the state metrics by subtracting lane 0 from every lane (saturating) (SSE2 implementation of sl_norm()).
 * @param a State metrics.
 * @return a - a[0] in every lane, so lane 0 becomes zero.
 */
static inline opennmsmodem_nl nl_norm(opennmsmodem_nl a) {
    __m128i z = _mm_shuffle_epi32(_mm_shufflelo_epi16(a.v, 0), 0);
    opennmsmodem_nl r = {_mm_subs_epi16(a.v, z)};
    return r;
}
/**
 * @brief Max-log likelihood ratio of the bit decided by OPENNMSMODEM_U1 (SSE2 implementation of sl_llr()).
 * @param v0 Path metrics of the first transition of each lane.
 * @param v1 Path metrics of the second transition of each lane.
 * @return Maximum of the metrics deciding 1 (v1 where OPENNMSMODEM_U1 is set, v0 elsewhere) minus the maximum of the others.
 */
static inline int32_t nl_llr(opennmsmodem_nl v0, opennmsmodem_nl v1) {
    const __m128i m = _mm_setr_epi16(0, -1, 0, -1, -1, 0, -1, 0);
    __m128i d = _mm_and_si128(_mm_xor_si128(v0.v, v1.v), m);
    __m128i p = _mm_xor_si128(v0.v, d), q = _mm_xor_si128(v1.v, d);
    __m128i h = _mm_max_epi16(_mm_unpacklo_epi64(p, q), _mm_unpackhi_epi64(p, q));
    h = _mm_max_epi16(h, _mm_shuffle_epi32(h, 0xB1));
    h = _mm_max_epi16(h, _mm_srli_epi32(h, 16));
    return (int32_t) (int16_t) _mm_extract_epi16(h, 0) - (int32_t) (int16_t) _mm_extract_epi16(h, 4);
}
#elif OPENNMSMODEM_LANES_NEON
/** @brief Native lanes (NEON). */
typedef struct {
    int16x8_t v; ///< Register.
} opennmsmodem_nl;
/**
 * @brief Loads eight lane values from memory (NEON implementation of sl_load()).
 * @param v Source of 8 int16_t values (no alignment required).
 * @return Lanes holding v[0] to v[7].
 */
static inline opennmsmodem_nl nl_load(const int16_t *v) {
    opennmsmodem_nl r = {vld1q_s16(v)};
    return r;
}
/**
 * @brief Stores the eight lanes to memory (NEON implementation of sl_store()).
 * @param a Lanes to store.
 * @param v Destination of 8 int16_t values (no alignment required).
 */
static inline void nl_store(opennmsmodem_nl a, int16_t *v) {
    vst1q_s16(v, a.v);
}
/**
 * @brief Builds the branch metrics OPENNMSMODEM_SIGN_A[i] * a + OPENNMSMODEM_SIGN_B[i] * b of the eight lanes (NEON implementation of sl_gamma()).
 * @param a First metric term (the kernel passes the sum of the systematic and parity inputs).
 * @param b Second metric term (the kernel passes their difference).
 * @return Branch metric of each lane.
 */
static inline opennmsmodem_nl nl_gamma(int16_t a, int16_t b) {
    opennmsmodem_nl r = {vmlaq_n_s16(vmulq_n_s16(vld1q_s16(OPENNMSMODEM_SIGN_A), a), vld1q_s16(OPENNMSMODEM_SIGN_B), b)};
    return r;
}
/**
 * @brief Lane-wise saturating addition (NEON implementation of sl_adds()).
 * @param a First operand.
 * @param b Second operand.
 * @return a + b, each lane saturated to 16 bits.
 */
static inline opennmsmodem_nl nl_adds(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {vqaddq_s16(a.v, b.v)};
    return r;
}
/**
 * @brief Lane-wise saturating subtraction (NEON implementation of sl_subs()).
 * @param a Minuend.
 * @param b Subtrahend.
 * @return a - b, each lane saturated to 16 bits.
 */
static inline opennmsmodem_nl nl_subs(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {vqsubq_s16(a.v, b.v)};
    return r;
}
/**
 * @brief Lane-wise maximum (NEON implementation of sl_max()).
 * @param a First operand.
 * @param b Second operand.
 * @return Maximum of a and b in each lane.
 */
static inline opennmsmodem_nl nl_max(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {vmaxq_s16(a.v, b.v)};
    return r;
}
#if defined(__aarch64__)
/**
 * @brief Duplicates lanes 0..3 into pairs: the result is a0 a0 a1 a1 a2 a2 a3 a3 (NEON implementation of sl_zip_lo()).
 * @param a Source lanes.
 * @return Lanes 0..3 of a, each repeated twice.
 */
static inline opennmsmodem_nl nl_zip_lo(opennmsmodem_nl a) {
    opennmsmodem_nl r = {vzip1q_s16(a.v, a.v)};
    return r;
}
/**
 * @brief Duplicates lanes 4..7 into pairs: the result is a4 a4 a5 a5 a6 a6 a7 a7 (NEON implementation of sl_zip_hi()).
 * @param a Source lanes.
 * @return Lanes 4..7 of a, each repeated twice.
 */
static inline opennmsmodem_nl nl_zip_hi(opennmsmodem_nl a) {
    opennmsmodem_nl r = {vzip2q_s16(a.v, a.v)};
    return r;
}
/**
 * @brief Maxima of adjacent lane pairs: lanes 0..3 from the pairs of a, lanes 4..7 from the pairs of b (NEON implementation of sl_pairmax()).
 * @param a Lanes whose pairs (0,1), (2,3), (4,5), (6,7) give result lanes 0..3.
 * @param b Lanes whose pairs give result lanes 4..7.
 * @return Pairwise maxima.
 */
static inline opennmsmodem_nl nl_pairmax(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {vpmaxq_s16(a.v, b.v)};
    return r;
}
/**
 * @brief Normalises the state metrics by subtracting lane 0 from every lane (saturating) (NEON implementation of sl_norm()).
 * @param a State metrics.
 * @return a - a[0] in every lane, so lane 0 becomes zero.
 */
static inline opennmsmodem_nl nl_norm(opennmsmodem_nl a) {
    opennmsmodem_nl r = {vqsubq_s16(a.v, vdupq_laneq_s16(a.v, 0))};
    return r;
}
/**
 * @brief Horizontal maximum of the eight lanes (NEON helper of nl_llr()).
 * @param v Lanes.
 * @return Largest lane value.
 */
static inline int16_t nl_hmax_(int16x8_t v) {
    return vmaxvq_s16(v);
}
#else
/**
 * @brief Duplicates lanes 0..3 into pairs: the result is a0 a0 a1 a1 a2 a2 a3 a3 (NEON implementation of sl_zip_lo()).
 * @param a Source lanes.
 * @return Lanes 0..3 of a, each repeated twice.
 */
static inline opennmsmodem_nl nl_zip_lo(opennmsmodem_nl a) {
    int16x4x2_t z = vzip_s16(vget_low_s16(a.v), vget_low_s16(a.v));
    opennmsmodem_nl r = {vcombine_s16(z.val[0], z.val[1])};
    return r;
}
/**
 * @brief Duplicates lanes 4..7 into pairs: the result is a4 a4 a5 a5 a6 a6 a7 a7 (NEON implementation of sl_zip_hi()).
 * @param a Source lanes.
 * @return Lanes 4..7 of a, each repeated twice.
 */
static inline opennmsmodem_nl nl_zip_hi(opennmsmodem_nl a) {
    int16x4x2_t z = vzip_s16(vget_high_s16(a.v), vget_high_s16(a.v));
    opennmsmodem_nl r = {vcombine_s16(z.val[0], z.val[1])};
    return r;
}
/**
 * @brief Maxima of adjacent lane pairs: lanes 0..3 from the pairs of a, lanes 4..7 from the pairs of b (NEON implementation of sl_pairmax()).
 * @param a Lanes whose pairs (0,1), (2,3), (4,5), (6,7) give result lanes 0..3.
 * @param b Lanes whose pairs give result lanes 4..7.
 * @return Pairwise maxima.
 */
static inline opennmsmodem_nl nl_pairmax(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {vcombine_s16(vpmax_s16(vget_low_s16(a.v), vget_high_s16(a.v)), vpmax_s16(vget_low_s16(b.v), vget_high_s16(b.v)))};
    return r;
}
/**
 * @brief Normalises the state metrics by subtracting lane 0 from every lane (saturating) (NEON implementation of sl_norm()).
 * @param a State metrics.
 * @return a - a[0] in every lane, so lane 0 becomes zero.
 */
static inline opennmsmodem_nl nl_norm(opennmsmodem_nl a) {
    opennmsmodem_nl r = {vqsubq_s16(a.v, vdupq_lane_s16(vget_low_s16(a.v), 0))};
    return r;
}
/**
 * @brief Horizontal maximum of the eight lanes (NEON helper of nl_llr()).
 * @param v Lanes.
 * @return Largest lane value.
 */
static inline int16_t nl_hmax_(int16x8_t v) {
    int16x4_t m = vpmax_s16(vget_low_s16(v), vget_high_s16(v));
    m = vpmax_s16(m, m);
    m = vpmax_s16(m, m);
    return vget_lane_s16(m, 0);
}
#endif
/**
 * @brief Max-log likelihood ratio of the bit decided by OPENNMSMODEM_U1 (NEON implementation of sl_llr()).
 * @param v0 Path metrics of the first transition of each lane.
 * @param v1 Path metrics of the second transition of each lane.
 * @return Maximum of the metrics deciding 1 (v1 where OPENNMSMODEM_U1 is set, v0 elsewhere) minus the maximum of the others.
 */
static inline int32_t nl_llr(opennmsmodem_nl v0, opennmsmodem_nl v1) {
    static const uint16_t mask[8] = {0, 0xffff, 0, 0xffff, 0xffff, 0, 0xffff, 0};
    uint16x8_t m = vld1q_u16(mask);
    int16x8_t p = vbslq_s16(m, v1.v, v0.v), q = vbslq_s16(m, v0.v, v1.v);
    return (int32_t) nl_hmax_(p) - (int32_t) nl_hmax_(q);
}
#elif OPENNMSMODEM_LANES_SIMD32
/** @brief Native lanes (ARMv6 SIMD32: two lanes per word). */
typedef struct {
    uint32_t w[4]; ///< Packed lane pairs.
} opennmsmodem_nl;
/**
 * @brief Saturating addition of the two signed 16-bit halves of two words (QADD16).
 * @param a First packed operand.
 * @param b Second packed operand.
 * @return Packed saturated sums.
 */
static inline uint32_t s32_qadd16(uint32_t a, uint32_t b) {
    uint32_t r;
    __asm__("qadd16 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
/**
 * @brief Saturating subtraction of the two signed 16-bit halves of two words (QSUB16).
 * @param a Packed minuend.
 * @param b Packed subtrahend.
 * @return Packed saturated differences.
 */
static inline uint32_t s32_qsub16(uint32_t a, uint32_t b) {
    uint32_t r;
    __asm__("qsub16 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
/**
 * @brief Maximum of the two signed 16-bit halves of two words (SSUB16 sets the GE flags, SEL picks the larger halves).
 * @param a First packed operand.
 * @param b Second packed operand.
 * @return Packed maxima.
 */
static inline uint32_t s32_max16(uint32_t a, uint32_t b) {
    uint32_t r, t;
    __asm__("ssub16 %1, %2, %3\n\tsel %0, %2, %3" : "=&r"(r), "=&r"(t) : "r"(a), "r"(b) : "cc");
    return r;
}
/**
 * @brief Copies the low half of a word into both halves.
 * @param w Packed lane pair.
 * @return Word holding the low lane twice.
 */
static inline uint32_t s32_dup_lo(uint32_t w) {
    return (w & 0xffff) | (w << 16);
}
/**
 * @brief Copies the high half of a word into both halves.
 * @param w Packed lane pair.
 * @return Word holding the high lane twice.
 */
static inline uint32_t s32_dup_hi(uint32_t w) {
    return (w >> 16) | (w & 0xffff0000u);
}
/**
 * @brief Pairwise maxima of two words: the low half is max of the halves of x, the high half max of the halves of y.
 * @param x Packed pair giving the low half of the result.
 * @param y Packed pair giving the high half of the result.
 * @return Packed maxima.
 */
static inline uint32_t s32_pmax(uint32_t x, uint32_t y) {
    return s32_max16((x & 0xffff) | (y << 16), (x >> 16) | (y & 0xffff0000u));
}
/**
 * @brief Larger of the two signed 16-bit halves of a word.
 * @param w Packed lane pair.
 * @return Larger lane value.
 */
static inline int16_t s32_hmax(uint32_t w) {
    int16_t a = (int16_t) w, b = (int16_t) (w >> 16);
    return a > b ? a : b;
}
/**
 * @brief Loads eight lane values from memory (ARMv6 SIMD32 implementation of sl_load()).
 * @param v Source of 8 int16_t values (no alignment required).
 * @return Lanes holding v[0] to v[7].
 */
static inline opennmsmodem_nl nl_load(const int16_t *v) {
    opennmsmodem_nl r;
    for (int i = 0; i < 4; i++)
        r.w[i] = (uint32_t) (uint16_t) v[2 * i] | ((uint32_t) (uint16_t) v[2 * i + 1] << 16);
    return r;
}
/**
 * @brief Stores the eight lanes to memory (ARMv6 SIMD32 implementation of sl_store()).
 * @param a Lanes to store.
 * @param v Destination of 8 int16_t values (no alignment required).
 */
static inline void nl_store(opennmsmodem_nl a, int16_t *v) {
    for (int i = 0; i < 8; i++)
        v[i] = (int16_t) (a.w[i / 2] >> (16 * (i % 2)));
}
/**
 * @brief Builds the branch metrics OPENNMSMODEM_SIGN_A[i] * a + OPENNMSMODEM_SIGN_B[i] * b of the eight lanes (ARMv6 SIMD32 implementation of sl_gamma()).
 * @param a First metric term (the kernel passes the sum of the systematic and parity inputs).
 * @param b Second metric term (the kernel passes their difference).
 * @return Branch metric of each lane.
 */
static inline opennmsmodem_nl nl_gamma(int16_t a, int16_t b) {
    int16_t t[8];
    for (int i = 0; i < 8; i++)
        t[i] = (int16_t) (OPENNMSMODEM_SIGN_A[i] * a + OPENNMSMODEM_SIGN_B[i] * b);
    return nl_load(t);
}
/**
 * @brief Lane-wise saturating addition (ARMv6 SIMD32 implementation of sl_adds()).
 * @param a First operand.
 * @param b Second operand.
 * @return a + b, each lane saturated to 16 bits.
 */
static inline opennmsmodem_nl nl_adds(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r;
    for (int i = 0; i < 4; i++)
        r.w[i] = s32_qadd16(a.w[i], b.w[i]);
    return r;
}
/**
 * @brief Lane-wise saturating subtraction (ARMv6 SIMD32 implementation of sl_subs()).
 * @param a Minuend.
 * @param b Subtrahend.
 * @return a - b, each lane saturated to 16 bits.
 */
static inline opennmsmodem_nl nl_subs(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r;
    for (int i = 0; i < 4; i++)
        r.w[i] = s32_qsub16(a.w[i], b.w[i]);
    return r;
}
/**
 * @brief Lane-wise maximum (ARMv6 SIMD32 implementation of sl_max()).
 * @param a First operand.
 * @param b Second operand.
 * @return Maximum of a and b in each lane.
 */
static inline opennmsmodem_nl nl_max(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r;
    for (int i = 0; i < 4; i++)
        r.w[i] = s32_max16(a.w[i], b.w[i]);
    return r;
}
/**
 * @brief Duplicates lanes 0..3 into pairs: the result is a0 a0 a1 a1 a2 a2 a3 a3 (ARMv6 SIMD32 implementation of sl_zip_lo()).
 * @param a Source lanes.
 * @return Lanes 0..3 of a, each repeated twice.
 */
static inline opennmsmodem_nl nl_zip_lo(opennmsmodem_nl a) {
    opennmsmodem_nl r = {{s32_dup_lo(a.w[0]), s32_dup_hi(a.w[0]), s32_dup_lo(a.w[1]), s32_dup_hi(a.w[1])}};
    return r;
}
/**
 * @brief Duplicates lanes 4..7 into pairs: the result is a4 a4 a5 a5 a6 a6 a7 a7 (ARMv6 SIMD32 implementation of sl_zip_hi()).
 * @param a Source lanes.
 * @return Lanes 4..7 of a, each repeated twice.
 */
static inline opennmsmodem_nl nl_zip_hi(opennmsmodem_nl a) {
    opennmsmodem_nl r = {{s32_dup_lo(a.w[2]), s32_dup_hi(a.w[2]), s32_dup_lo(a.w[3]), s32_dup_hi(a.w[3])}};
    return r;
}
/**
 * @brief Maxima of adjacent lane pairs: lanes 0..3 from the pairs of a, lanes 4..7 from the pairs of b (ARMv6 SIMD32 implementation of sl_pairmax()).
 * @param a Lanes whose pairs (0,1), (2,3), (4,5), (6,7) give result lanes 0..3.
 * @param b Lanes whose pairs give result lanes 4..7.
 * @return Pairwise maxima.
 */
static inline opennmsmodem_nl nl_pairmax(opennmsmodem_nl a, opennmsmodem_nl b) {
    opennmsmodem_nl r = {{s32_pmax(a.w[0], a.w[1]), s32_pmax(a.w[2], a.w[3]), s32_pmax(b.w[0], b.w[1]), s32_pmax(b.w[2], b.w[3])}};
    return r;
}
/**
 * @brief Normalises the state metrics by subtracting lane 0 from every lane (saturating) (ARMv6 SIMD32 implementation of sl_norm()).
 * @param a State metrics.
 * @return a - a[0] in every lane, so lane 0 becomes zero.
 */
static inline opennmsmodem_nl nl_norm(opennmsmodem_nl a) {
    uint32_t z = s32_dup_lo(a.w[0]);
    opennmsmodem_nl r;
    for (int i = 0; i < 4; i++)
        r.w[i] = s32_qsub16(a.w[i], z);
    return r;
}
/**
 * @brief Max-log likelihood ratio of the bit decided by OPENNMSMODEM_U1 (ARMv6 SIMD32 implementation of sl_llr()).
 * @param v0 Path metrics of the first transition of each lane.
 * @param v1 Path metrics of the second transition of each lane.
 * @return Maximum of the metrics deciding 1 (v1 where OPENNMSMODEM_U1 is set, v0 elsewhere) minus the maximum of the others.
 */
static inline int32_t nl_llr(opennmsmodem_nl v0, opennmsmodem_nl v1) {
    static const uint32_t mask[4] = {0xffff0000u, 0xffff0000u, 0x0000ffffu, 0x0000ffffu};
    uint32_t p[4], q[4];
    for (int i = 0; i < 4; i++) {
        p[i] = (v0.w[i] & ~mask[i]) | (v1.w[i] & mask[i]);
        q[i] = (v1.w[i] & ~mask[i]) | (v0.w[i] & mask[i]);
    }
    int16_t mp = s32_hmax(s32_max16(s32_max16(p[0], p[1]), s32_max16(p[2], p[3])));
    int16_t mq = s32_hmax(s32_max16(s32_max16(q[0], q[1]), s32_max16(q[2], q[3])));
    return (int32_t) mp - (int32_t) mq;
}
#else
/** @brief Native lanes (portable fallback). */
typedef opennmsmodem_sl opennmsmodem_nl;
#define nl_load sl_load       ///< Portable lane load.
#define nl_store sl_store     ///< Portable lane store.
#define nl_gamma sl_gamma     ///< Portable branch metrics.
#define nl_adds sl_adds       ///< Portable saturating addition.
#define nl_subs sl_subs       ///< Portable saturating subtraction.
#define nl_max sl_max         ///< Portable lane-wise maximum.
#define nl_zip_lo sl_zip_lo   ///< Portable duplication of lanes 0..3.
#define nl_zip_hi sl_zip_hi   ///< Portable duplication of lanes 4..7.
#define nl_pairmax sl_pairmax ///< Portable pairwise maxima.
#define nl_norm sl_norm       ///< Portable normalisation.
#define nl_llr sl_llr         ///< Portable max-log likelihood ratio.
#endif

#endif // LIBMODEMCOMMON_TURBO_LANES_H
