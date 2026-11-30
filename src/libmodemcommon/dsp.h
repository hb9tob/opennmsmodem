/**
 * @file dsp.h
 * @brief Signal-processing building blocks: absolutely indexed sample tracks, FFT windows, peak holds, statistics,
 *        Kaiser low-pass design, cached sine tables and a parallel loop helper.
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

#ifndef LIBMODEMCOMMON_DSP_H
#define LIBMODEMCOMMON_DSP_H

#include "fft.h"
#include "opennmsmodem_common.h"

/** @brief Minimum chi-square style metric for a PSK/OFDM detection. */
#define OPENNMSMODEM_CHI_MIN 20.0

/**
 * @brief Number of elements a track may hold before it is trimmed back to its keep length.
 *
 * A quarter of keep of slack bounds the memory of a track while keeping the trims, which move keep elements, infrequent.
 * @param keep Elements kept after trimming.
 */
#define OPENNMSMODEM_TRACK_LIMIT(keep) ((keep) + (keep) / 4)

/**
 * @brief Sliding buffer of fixed-size elements addressed by an absolute 64-bit index.
 *
 * Elements [base, base + n) are stored; reads outside that range yield zeroed elements. When more than keep + keep / 4
 * elements are held, the oldest are dropped so that keep remain. At least keep elements are therefore available after
 * every append, and no more than keep + keep / 4 are stored between appends.
 */
typedef struct {
    int64_t base; ///< Absolute index of the first stored element.
    uint8_t *buf; ///< Element storage.
    size_t n;     ///< Number of stored elements.
    size_t cap;   ///< Capacity in elements.
    size_t keep;  ///< Elements kept after trimming.
    size_t esz;   ///< Size of one element in bytes.
} opennmsmodem_track;

/**
 * @brief Initialises an empty track.
 * @param t Track.
 * @param esz Element size in bytes.
 * @param keep Number of elements kept after trimming.
 */
void opennmsmodem_track_init(opennmsmodem_track *t, size_t esz, size_t keep);

/**
 * @brief Allocates room for n elements at once, so that a track that is known to grow to that size does not grow by
 *        repeated reallocation (which fragments the heap).
 * @param t Track.
 * @param n Number of elements to hold without growing; the track keeps its contents.
 */
void opennmsmodem_track_reserve(opennmsmodem_track *t, size_t n);

/**
 * @brief Releases the storage of a track.
 * @param t Track.
 */
void opennmsmodem_track_free(opennmsmodem_track *t);

/**
 * @brief Absolute index one past the last stored element.
 * @param t Track.
 * @return base + n.
 */
static inline int64_t opennmsmodem_track_end(const opennmsmodem_track *t) {
    return t->base + (int64_t) t->n;
}

/**
 * @brief Drops every element and moves the base.
 * @param t Track.
 * @param base New base index.
 */
void opennmsmodem_track_restart(opennmsmodem_track *t, int64_t base);

/**
 * @brief Appends elements starting at absolute index m0 (a gap or overlap restarts the track at m0).
 * @param t Track.
 * @param m0 Absolute index of the first new element.
 * @param v Elements to append (may be NULL when cnt is 0).
 * @param cnt Number of elements.
 */
void opennmsmodem_track_append(opennmsmodem_track *t, int64_t m0, const void *v, size_t cnt);

/**
 * @brief Pointer to the stored element at an absolute index (must be inside [base, end)).
 * @param t Track.
 * @param i Absolute index.
 * @return Element pointer.
 */
static inline void *opennmsmodem_track_at(const opennmsmodem_track *t, int64_t i) {
    return t->buf + (size_t) (i - t->base) * t->esz;
}

/**
 * @brief Copies the elements [a, b) to out, writing zeroed elements outside the stored range.
 * @param t Track.
 * @param a First absolute index.
 * @param b One past the last absolute index (b <= a copies nothing).
 * @param out Destination with room for max(0, b - a) elements.
 */
void opennmsmodem_track_fill(const opennmsmodem_track *t, int64_t a, int64_t b, void *out);

/**
 * @brief Complex sample at an absolute index of a complex track (zero outside the stored range).
 * @param t Track of cpx elements.
 * @param i Absolute index.
 * @return Sample at index i, 0 outside the stored range.
 */
static inline cpx opennmsmodem_ctrack_get(const opennmsmodem_track *t, int64_t i) {
    if (i < t->base || i >= opennmsmodem_track_end(t))
        return 0.0;
    return ((const cpx *) t->buf)[i - t->base];
}

/** @brief FFT of a zero-padded segment of a complex track. */
typedef struct {
    const opennmsmodem_fft *fft; ///< Forward plan.
    cpx *buf;                    ///< Work buffer of the plan size.
} opennmsmodem_window;

/**
 * @brief Creates a window for a forward FFT of size n.
 * @param w Window.
 * @param n FFT size (power of two).
 */
void opennmsmodem_window_init(opennmsmodem_window *w, size_t n);

/**
 * @brief Releases a window.
 * @param w Window.
 */
void opennmsmodem_window_free(opennmsmodem_window *w);

/**
 * @brief Transforms the segment [a, a + len) of a complex track, zero padded to the FFT size.
 * @param w Window.
 * @param t Track of cpx elements.
 * @param a First absolute index.
 * @param len Segment length (at most the FFT size).
 * @return Spectrum in the work buffer (valid until the next call).
 */
const cpx *opennmsmodem_window_at(opennmsmodem_window *w, const opennmsmodem_track *t, int64_t a, size_t len);

/** @brief Payload carried by a peak hold candidate. */
typedef struct {
    int64_t a; ///< First integer field.
    int64_t b; ///< Second integer field.
    int64_t c; ///< Third integer field.
    double d;  ///< Floating-point field.
} opennmsmodem_hold_x;

/**
 * @brief Keeps the best candidate seen until no better one arrives for `hold` positions, then blocks new candidates
 *        for `dead` positions after the released one.
 */
typedef struct {
    int64_t hold;          ///< Positions to wait for a better candidate.
    int64_t dead;          ///< Positions blocked after a release.
    bool has;              ///< True while a candidate is held.
    int64_t pos;           ///< Position of the held candidate.
    double metric;         ///< Metric of the held candidate.
    opennmsmodem_hold_x x; ///< Payload of the held candidate.
    int64_t block;         ///< First position accepted again.
} opennmsmodem_hold;

/** @brief Candidate released by a peak hold. */
typedef struct {
    int64_t pos;           ///< Position.
    double metric;         ///< Metric.
    opennmsmodem_hold_x x; ///< Payload.
} opennmsmodem_hold_out;

/**
 * @brief Initialises a peak hold.
 * @param h Hold.
 * @param hold Positions to wait for a better candidate.
 * @param dead Positions blocked after a release.
 */
void opennmsmodem_hold_init(opennmsmodem_hold *h, int64_t hold, int64_t dead);

/**
 * @brief Offers the candidate of one position (or none) and releases the held one when it has aged.
 * @param h Hold.
 * @param pos Position of this step.
 * @param has True when a candidate is offered.
 * @param metric Metric of the candidate.
 * @param x Payload of the candidate.
 * @param out Receives the released candidate.
 * @return True when a candidate was released.
 */
bool opennmsmodem_hold_offer(opennmsmodem_hold *h, int64_t pos, bool has, double metric, opennmsmodem_hold_x x, opennmsmodem_hold_out *out);

/**
 * @brief Selects the k-th smallest value (0-based) in the IEEE total order, reordering the array.
 *
 * Elements left of position k are not greater than the result and elements right of it are not smaller.
 *
 * @param a Values, reordered.
 * @param n Number of values, at least 1.
 * @param k Rank, below n.
 * @return The k-th smallest value.
 */
double opennmsmodem_select(double *a, size_t n, size_t k);

/**
 * @brief Median of an array (the mean of the two middle values for even lengths).
 * @param v Values (not modified).
 * @param n Number of values.
 * @return Median, 0.0 for an empty array.
 */
double opennmsmodem_median(const double *v, size_t n);

/**
 * @brief Index of the first maximum of an array.
 * @param v Values.
 * @param n Number of values.
 * @return Index (0 for an empty array).
 */
size_t opennmsmodem_argmax(const double *v, size_t n);

/**
 * @brief Middle of the plateau around a peak whose values are within rel * (peak - median) of the peak.
 * @param vals Values.
 * @param n Number of values.
 * @param i Index of the peak.
 * @param rel Relative tolerance.
 * @return Index of the middle of the plateau.
 */
size_t opennmsmodem_peak_mid(const double *vals, size_t n, size_t i, double rel);

/**
 * @brief Index of the k-th of max evenly spaced picks from n items (identity when n <= max).
 * @param k Pick number.
 * @param n Number of items.
 * @param max Number of picks.
 * @return Item index.
 */
static inline size_t opennmsmodem_thin_index(size_t k, size_t n, size_t max) {
    return n <= max ? k : k * n / max;
}

/**
 * @brief Kaiser-windowed sinc low-pass filter normalised to unit DC gain.
 * @param n Number of taps.
 * @param cutoff Cut-off frequency in Hz.
 * @param fs Sample rate in Hz.
 * @param beta Kaiser window parameter.
 * @return n taps, released with opennmsmodem_free().
 */
double *opennmsmodem_kaiser_lowpass(size_t n, double cutoff, double fs, double beta);

/**
 * @brief Cached table of sin(2 pi k n / period) for n = 0..period.
 * @param k Frequency index (0..127).
 * @param period 512, 1024 or 2048.
 * @return period + 1 values, valid until opennmsmodem_sine_cache_free().
 */
const double *opennmsmodem_sine(uint32_t k, size_t period);

/**
 * @brief Releases the cached sine tables.
 *
 * Pointers returned earlier by opennmsmodem_sine() become invalid, and no thread may be using one while this runs.
 */
void opennmsmodem_sine_cache_free(void);

/** @brief Work function of opennmsmodem_par_for(). */
typedef void (*opennmsmodem_par_fn)(void *ctx, size_t i);

/**
 * @brief Runs f(ctx, i) for every i in [0, n), split into one contiguous chunk per worker; the calling thread runs the
 *        first chunk.
 *
 * The workers are the persistent threads of opennmsmodem_par_start(); no thread is created here. Without them (not started, or
 * busy with another caller) the items run in the calling thread. Every i is computed independently, so the results do
 * not depend on the split.
 *
 * @param n Number of items.
 * @param f Work function (must be thread-safe across distinct i).
 * @param ctx Context passed to f.
 */
void opennmsmodem_par_for(size_t n, opennmsmodem_par_fn f, void *ctx);

/**
 * @brief Starts the worker threads of opennmsmodem_par_for(): one per CPU of the process's affinity mask, minus the caller.
 *
 * Call it before the real-time loop pins itself to a CPU: the workers keep the affinity they are created with. Calling
 * it again while started does nothing.
 */
void opennmsmodem_par_start(void);

/**
 * @brief Gives the worker threads real-time scheduling at a priority (0 restores normal scheduling).
 * @param priority Real-time priority, as the audio loop (see opennmsmodem_system_set_rt_priority()).
 */
void opennmsmodem_par_set_priority(int priority);

/**
 * @brief Stops and joins the worker threads.
 */
void opennmsmodem_par_stop(void);

#endif // LIBMODEMCOMMON_DSP_H
