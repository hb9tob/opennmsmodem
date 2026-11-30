/**
 * @file opennmsmodem_common.h
 * @brief Common types, allocation interface, growable vectors and integer helpers shared by every opennmsmodem module.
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

#ifndef LIBMODEMCOMMON_OPENNMSMODEM_COMMON_H
#define LIBMODEMCOMMON_OPENNMSMODEM_COMMON_H

#include <complex.h>
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

#include "opennmsmodem_cmplx.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/**
 * @brief Marks a function as taking a printf-style format string at argument @p fmt, with its arguments from @p args.
 *
 * MinGW needs its own format kind, because its default printf format is the one of the old Microsoft runtime, which does
 * not know %zu or %lld.
 */
#if defined(__MINGW32__) && defined(__MINGW_PRINTF_FORMAT)
#define OPENNMSMODEM_PRINTF(fmt, args) __attribute__((format(__MINGW_PRINTF_FORMAT, fmt, args)))
#elif defined(__GNUC__) || defined(__clang__)
#define OPENNMSMODEM_PRINTF(fmt, args) __attribute__((format(printf, fmt, args)))
#else
#define OPENNMSMODEM_PRINTF(fmt, args)
#endif

#ifndef OPENNMSMODEM_THREAD_STACK_SMALL
#define OPENNMSMODEM_THREAD_STACK_SMALL (256 * 1024) ///< Stack of a helper thread (network, recorder): it only runs shallow code. A build may override it.
#endif
#ifndef OPENNMSMODEM_THREAD_STACK_DRIVER
#define OPENNMSMODEM_THREAD_STACK_DRIVER (1024 * 1024) ///< Stack of a thread that calls into a device driver. A build may override it.
#endif

/**
 * @brief Creates a thread with a bounded stack.
 *
 * With --rt-priority the process runs mlockall(MCL_CURRENT | MCL_FUTURE), which locks the whole stack of every thread
 * created afterwards; the default 8 MB stack per thread is too much on a Raspberry Pi Zero or 1.
 *
 * @param t Receives the thread.
 * @param stack Stack size in bytes.
 * @param fn Thread function.
 * @param arg Argument of fn.
 * @return 0 or an errno value, as pthread_create(). A stack size the system rejects falls back to its default.
 */
static inline int opennmsmodem_thread_create(pthread_t *t, size_t stack, void *(*fn)(void *), void *arg) {
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0)
        return pthread_create(t, NULL, fn, arg);
    if (pthread_attr_setstacksize(&attr, stack) != 0) {
        pthread_attr_destroy(&attr);
        return pthread_create(t, NULL, fn, arg);
    }
    int r = pthread_create(t, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return r;
}

/**
 * @brief Initialises a mutex with priority inheritance.
 *
 * Every mutex shared between the real-time audio loop and a thread of lower priority uses this protocol, so a holder
 * of lower priority is raised while the audio loop waits for it. Systems without the protocol get a default mutex.
 *
 * @param m Mutex.
 */
static inline void opennmsmodem_mutex_init_pi(pthread_mutex_t *m) {
#ifdef PTHREAD_PRIO_INHERIT
    pthread_mutexattr_t attr;
    if (pthread_mutexattr_init(&attr) == 0) {
        bool ok = pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT) == 0 && pthread_mutex_init(m, &attr) == 0;
        pthread_mutexattr_destroy(&attr);
        if (ok)
            return;
    }
#endif
    pthread_mutex_init(m, NULL);
}

/** @brief Complex sample type used by every signal-processing stage (double precision). */
typedef double complex cpx;

/** @brief Single-precision complex type used where memory bandwidth matters. */
typedef float complex cpxf;

#ifndef M_PI
#define M_PI 3.14159265358979323846 ///< Pi, for C libraries that do not define it in <math.h>.
#endif

/**
 * @brief Smaller of two values (each argument evaluated twice).
 * @param a First value.
 * @param b Second value.
 */
#define OPENNMSMODEM_MIN(a, b) ((a) < (b) ? (a) : (b))
/**
 * @brief Larger of two values (each argument evaluated twice).
 * @param a First value.
 * @param b Second value.
 */
#define OPENNMSMODEM_MAX(a, b) ((a) > (b) ? (a) : (b))
/**
 * @brief Number of elements of a fixed-size array.
 * @param a Array (not a pointer), evaluated only by sizeof.
 */
#define OPENNMSMODEM_LEN(a) (sizeof(a) / sizeof((a)[0]))

/**
 * @brief Reports an unrecoverable condition (out of memory, internal inconsistency) and does not return.
 * @param fmt printf-style format of the message.
 */
void opennmsmodem_fatal(const char *fmt, ...) OPENNMSMODEM_PRINTF(1, 2) __attribute__((noreturn));

/**
 * @brief Memory provider of the program that uses the opennmsmodem libraries.
 *
 * The libraries never call the C library allocator. Every block they need is requested through the provider that the
 * program installs with opennmsmodem_allocator_install(), so the program creates, owns and releases all dynamic memory.
 */
typedef struct {
    /** Opaque context passed to every callback. */
    void *ctx;
    /**
     * @brief Allocates a block of uninitialised memory.
     * @param ctx Context of the provider.
     * @param n Size of the block in bytes.
     * @return The block, or NULL when the memory is exhausted.
     */
    void *(*alloc)(void *ctx, size_t n);
    /**
     * @brief Allocates a block of zeroed memory.
     * @param ctx Context of the provider.
     * @param count Number of elements.
     * @param size Size of one element in bytes.
     * @return A block of count * size bytes set to zero, or NULL when the memory is exhausted.
     */
    void *(*zalloc)(void *ctx, size_t count, size_t size);
    /**
     * @brief Resizes a block, keeping its content up to the smaller of the old and the new size.
     * @param ctx Context of the provider.
     * @param p Block returned by alloc, zalloc or resize, or NULL to allocate a new block.
     * @param n New size in bytes.
     * @return The resized block (it may have moved), or NULL when the memory is exhausted; the block p is then left untouched.
     */
    void *(*resize)(void *ctx, void *p, size_t n);
    /**
     * @brief Releases a block.
     * @param ctx Context of the provider.
     * @param p Block returned by alloc, zalloc or resize (NULL is allowed and does nothing).
     */
    void (*release)(void *ctx, void *p);
} opennmsmodem_allocator;

/**
 * @brief Installs the memory provider used by every library function.
 *
 * Call it once, before any other library function and before any thread is created. The provider is copied; its callbacks
 * must be safe to call from several threads at the same time. All blocks that cross the library boundary (returned by
 * opennmsmodem_malloc(), opennmsmodem_calloc(), opennmsmodem_realloc(), opennmsmodem_strdup(), opennmsmodem_memdup() or owned by a vector) are released with
 * opennmsmodem_free().
 *
 * @param a Memory provider (all four callbacks are required).
 */
void opennmsmodem_allocator_install(const opennmsmodem_allocator *a);

/**
 * @brief Allocates memory from the installed provider and aborts the process when the allocation fails.
 * @param n Number of bytes (0 is allowed and returns a unique non-NULL pointer).
 * @return Pointer to uninitialised memory.
 */
void *opennmsmodem_malloc(size_t n);

/**
 * @brief Allocates zeroed memory from the installed provider and aborts the process when the allocation fails.
 * @param count Number of elements.
 * @param size Size of one element in bytes.
 * @return Pointer to zeroed memory.
 */
void *opennmsmodem_calloc(size_t count, size_t size);

/**
 * @brief Resizes a block of the installed provider and aborts the process when the allocation fails.
 * @param p Block to resize (NULL allocates a new block).
 * @param n New size in bytes.
 * @return Pointer to the resized block.
 */
void *opennmsmodem_realloc(void *p, size_t n);

/**
 * @brief Releases a block to the installed provider.
 * @param p Block returned by opennmsmodem_malloc(), opennmsmodem_calloc(), opennmsmodem_realloc(), opennmsmodem_strdup() or opennmsmodem_memdup() (NULL is
 * allowed).
 */
void opennmsmodem_free(void *p);

/**
 * @brief Duplicates a NUL-terminated string.
 * @param s String to copy (NULL yields an empty string).
 * @return Newly allocated copy, released with opennmsmodem_free().
 */
char *opennmsmodem_strdup(const char *s);

/**
 * @brief Duplicates a memory block.
 * @param p Source bytes.
 * @param n Number of bytes.
 * @return Newly allocated copy, released with opennmsmodem_free().
 */
void *opennmsmodem_memdup(const void *p, size_t n);

/**
 * @brief Declares an anonymous growable vector of elements of type T.
 *
 * The vector owns `v` (memory of the installed provider), holds `n` elements and has room for `cap` elements.
 * A zero-initialised vector is empty and valid.
 *
 * @param T Element type.
 */
#define OPENNMSMODEM_VEC(T)                                                                                                                                    \
    struct {                                                                                                                                                   \
        T *v;       /**< Elements, in memory of the installed provider (NULL while the vector has never held an element). */                                   \
        size_t n;   /**< Number of elements in use. */                                                                                                         \
        size_t cap; /**< Number of elements the memory pointed to by v has room for (at least n). */                                                           \
    }

/**
 * @brief Grows the storage of a vector so that it can hold at least `need` elements.
 * @param v Pointer to the element pointer of the vector.
 * @param cap Pointer to the capacity of the vector.
 * @param esz Size of one element.
 * @param need Minimum capacity required.
 */
void opennmsmodem_vec_grow_(void **v, size_t *cap, size_t esz, size_t need);

/**
 * @brief Ensures room for `m` elements in vector `a`, growing its storage when needed.
 * @param a Pointer to the vector.
 * @param m Capacity required, in elements.
 */
#define opennmsmodem_vec_reserve(a, m)                                                                                                                         \
    do {                                                                                                                                                       \
        if ((m) > (a)->cap)                                                                                                                                    \
            opennmsmodem_vec_grow_((void **) &(a)->v, &(a)->cap, sizeof(*(a)->v), (m));                                                                        \
    } while (0)

/**
 * @brief Appends element `x` to vector `a`, growing its storage when needed.
 * @param a Pointer to the vector.
 * @param x Element value, copied by assignment.
 */
#define opennmsmodem_vec_push(a, x)                                                                                                                            \
    do {                                                                                                                                                       \
        if ((a)->n == (a)->cap)                                                                                                                                \
            opennmsmodem_vec_grow_((void **) &(a)->v, &(a)->cap, sizeof(*(a)->v), (a)->n + 1);                                                                 \
        (a)->v[(a)->n++] = (x);                                                                                                                                \
    } while (0)

/**
 * @brief Appends `cnt` elements from `src` to vector `a`, growing its storage when needed.
 *
 * A new length that cannot be expressed in a size_t is an out-of-memory condition, handled like a failed allocation: the
 * program prints a message and aborts.
 *
 * @param a Pointer to the vector.
 * @param src Source elements (may be NULL when cnt is 0); must not overlap the vector storage.
 * @param cnt Number of elements to copy.
 */
#define opennmsmodem_vec_append(a, src, cnt)                                                                                                                   \
    do {                                                                                                                                                       \
        size_t opennmsmodem_c_ = (cnt);                                                                                                                        \
        if (opennmsmodem_c_ > SIZE_MAX - (a)->n)                                                                                                               \
            opennmsmodem_fatal("out of memory");                                                                                                               \
        opennmsmodem_vec_reserve((a), (a)->n + opennmsmodem_c_);                                                                                               \
        if (opennmsmodem_c_)                                                                                                                                   \
            memcpy((a)->v + (a)->n, (src), opennmsmodem_c_ * sizeof(*(a)->v));                                                                                 \
        (a)->n += opennmsmodem_c_;                                                                                                                             \
    } while (0)

/**
 * @brief Resizes vector `a` to `m` elements; new elements are zeroed and the storage is never shrunk.
 * @param a Pointer to the vector.
 * @param m New length in elements.
 */
#define opennmsmodem_vec_resize(a, m)                                                                                                                          \
    do {                                                                                                                                                       \
        size_t opennmsmodem_m_ = (m);                                                                                                                          \
        opennmsmodem_vec_reserve((a), opennmsmodem_m_);                                                                                                        \
        if (opennmsmodem_m_ > (a)->n)                                                                                                                          \
            memset((a)->v + (a)->n, 0, (opennmsmodem_m_ - (a)->n) * sizeof(*(a)->v));                                                                          \
        (a)->n = opennmsmodem_m_;                                                                                                                              \
    } while (0)

/**
 * @brief Removes the first `k` elements of vector `a` and moves the rest to the front.
 * @param a Pointer to the vector.
 * @param k Number of elements to remove, clamped to the length.
 */
#define opennmsmodem_vec_drain_front(a, k)                                                                                                                     \
    do {                                                                                                                                                       \
        size_t opennmsmodem_k_ = OPENNMSMODEM_MIN((size_t) (k), (a)->n);                                                                                       \
        if (opennmsmodem_k_) {                                                                                                                                 \
            memmove((a)->v, (a)->v + opennmsmodem_k_, ((a)->n - opennmsmodem_k_) * sizeof(*(a)->v));                                                           \
            (a)->n -= opennmsmodem_k_;                                                                                                                         \
        }                                                                                                                                                      \
    } while (0)

/**
 * @brief Releases the storage of vector `a` and leaves it empty and valid.
 * @param a Pointer to the vector.
 */
#define opennmsmodem_vec_free(a)                                                                                                                               \
    do {                                                                                                                                                       \
        opennmsmodem_free((a)->v);                                                                                                                             \
        (a)->v = NULL;                                                                                                                                         \
        (a)->n = (a)->cap = 0;                                                                                                                                 \
    } while (0)

/** @brief Growable byte vector. */
typedef OPENNMSMODEM_VEC(uint8_t) opennmsmodem_bytes;
/** @brief Growable vector of doubles. */
typedef OPENNMSMODEM_VEC(double) opennmsmodem_f64v;
/** @brief Growable vector of complex samples. */
typedef OPENNMSMODEM_VEC(cpx) opennmsmodem_cpxv;
/** @brief Growable vector of 32-bit unsigned integers. */
typedef OPENNMSMODEM_VEC(uint32_t) opennmsmodem_u32v;
/** @brief Growable vector of sizes. */
typedef OPENNMSMODEM_VEC(size_t) opennmsmodem_sizev;

/**
 * @brief Euclidean division of 64-bit integers (the quotient rounds toward minus infinity for positive divisors).
 * @param a Dividend.
 * @param b Divisor (must not be 0).
 * @return Quotient q such that a = q * b + r with 0 <= r < |b|.
 */
static inline int64_t opennmsmodem_div_euclid(int64_t a, int64_t b) {
    int64_t q = a / b;
    if (a % b < 0)
        q = b > 0 ? q - 1 : q + 1;
    return q;
}

/**
 * @brief Euclidean remainder of 64-bit integers.
 * @param a Dividend.
 * @param b Divisor (must not be 0).
 * @return Remainder r with 0 <= r < |b|.
 */
static inline int64_t opennmsmodem_rem_euclid(int64_t a, int64_t b) {
    int64_t r = a % b;
    if (r < 0)
        r += b < 0 ? -b : b;
    return r;
}

/**
 * @brief Ceiling division of sizes.
 * @param a Dividend.
 * @param b Divisor (must not be 0).
 * @return Smallest integer not below a / b.
 */
static inline size_t opennmsmodem_div_ceil(size_t a, size_t b) {
    return (a + b - 1) / b;
}

/**
 * @brief Clamps a double to a range.
 * @param x Value.
 * @param lo Lower bound.
 * @param hi Upper bound.
 * @return x limited to [lo, hi] (NaN is returned unchanged).
 */
static inline double opennmsmodem_clamp(double x, double lo, double hi) {
    if (x < lo)
        return lo;
    if (x > hi)
        return hi;
    return x;
}

/**
 * @brief Clamps a 64-bit integer to a range.
 * @param x Value.
 * @param lo Lower bound.
 * @param hi Upper bound.
 * @return x limited to [lo, hi].
 */
static inline int64_t opennmsmodem_clamp_i64(int64_t x, int64_t lo, int64_t hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

/**
 * @brief Builds a complex number from polar coordinates.
 * @param r Magnitude.
 * @param th Angle in radians.
 * @return r * (cos th + i sin th).
 */
static inline cpx opennmsmodem_polar(double r, double th) {
    return CMPLX(r * cos(th), r * sin(th));
}

/**
 * @brief Squared magnitude of a complex number.
 * @param z Value.
 * @return re^2 + im^2.
 */
static inline double opennmsmodem_norm2(cpx z) {
    double a = creal(z), b = cimag(z);
    return a * a + b * b;
}

/**
 * @brief Magnitude of a complex number (computed with hypot).
 * @param z Value.
 * @return Magnitude |z|.
 */
static inline double opennmsmodem_norm(cpx z) {
    return hypot(creal(z), cimag(z));
}

/**
 * @brief Unit vector in the direction of a complex number.
 * @param z Value.
 * @return z / (|z| + 1e-30).
 */
static inline cpx opennmsmodem_unit(cpx z) {
    double n = opennmsmodem_norm(z) + 1e-30;
    return CMPLX(creal(z) / n, cimag(z) / n);
}

/**
 * @brief Integer power of a complex number by repeated squaring.
 * @param z Base.
 * @param e Non-negative exponent.
 * @return z^e (1 for e == 0).
 */
static inline cpx opennmsmodem_powi(cpx z, int e) {
    cpx base = z, acc = 1.0;
    while (e > 0) {
        if (e & 1)
            acc *= base;
        e >>= 1;
        if (e)
            base *= base;
    }
    return acc;
}

/**
 * @brief Integer power of a single-precision complex number by repeated squaring.
 * @param z Base.
 * @param e Non-negative exponent.
 * @return z raised to the power e.
 */
static inline cpxf opennmsmodem_powif(cpxf z, int e) {
    cpxf base = z, acc = 1.0f;
    while (e > 0) {
        if (e & 1)
            acc *= base;
        e >>= 1;
        if (e)
            base *= base;
    }
    return acc;
}

/**
 * @brief Rounds half to even (IEEE default rounding) without depending on the floating-point environment.
 * @param x Value.
 * @return Nearest integer, ties to even, as a double.
 */
double opennmsmodem_round_even(double x);

/**
 * @brief Converts a level in decibels to an amplitude ratio.
 * @param db Level in dB.
 * @return 10^(db / 20).
 */
static inline double opennmsmodem_db_amp(double db) {
    return pow(10.0, db / 20.0);
}

/**
 * @brief Number of logical CPUs the process may run on (its affinity mask at the first call, cached).
 * @return Count of at least 1.
 */
int opennmsmodem_cores(void);

/**
 * @brief Stops the worker pool and releases every table the library built on demand.
 *
 * Releases the constellations, demappers, sine tables, FFT plans, record tables, and whitening sequences, so that a leak checker
 * reports no memory still reachable from them. Everything is built again on the next use. Call it when no modem object, demapper or
 * table pointer is in use and no other thread is running library code. The tables of the HF and FM libraries are released by
 * opennmsmodem_hf_cache_free() and opennmsmodem_fm_cache_free().
 */
void opennmsmodem_common_shutdown(void);

/**
 * @brief FNV-1a 64-bit hash continued over a block of bytes.
 * @param h Running hash (start with 0xcbf29ce484222325).
 * @param p Bytes.
 * @param n Number of bytes.
 * @return Updated hash.
 */
uint64_t opennmsmodem_fnv(uint64_t h, const void *p, size_t n);

#endif // LIBMODEMCOMMON_OPENNMSMODEM_COMMON_H
