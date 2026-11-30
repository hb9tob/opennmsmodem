/// @file opennmsmodem_common.c
/// @brief Common helpers: allocation through the installed provider, growable vectors, rounding and small utilities declared in opennmsmodem_common.h.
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

#include "opennmsmodem_common.h"

#include <stdarg.h>

#include "opennmsmodem_port_system.h"

#include "demap.h"
#include "dsp.h"
#include "fft.h"

static opennmsmodem_allocator mem;

void opennmsmodem_fatal(const char *fmt, ...) {
    char msg[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    fprintf(stderr, "opennmsmodem: %s\n", msg);
    abort();
}

// A missing provider or an exhausted one is fatal: the callers never see a NULL block.
static void *checked(void *p) {
    if (!p)
        opennmsmodem_fatal("out of memory");
    return p;
}

void opennmsmodem_allocator_install(const opennmsmodem_allocator *a) {
    mem = *a;
}

void *opennmsmodem_malloc(size_t n) {
    if (!mem.alloc)
        return checked(NULL);
    return checked(mem.alloc(mem.ctx, n ? n : 1));
}

void *opennmsmodem_calloc(size_t count, size_t size) {
    if (!mem.zalloc)
        return checked(NULL);
    return checked(mem.zalloc(mem.ctx, count ? count : 1, size ? size : 1));
}

void *opennmsmodem_realloc(void *p, size_t n) {
    if (!mem.resize)
        return checked(NULL);
    return checked(mem.resize(mem.ctx, p, n ? n : 1));
}

void opennmsmodem_free(void *p) {
    if (p && mem.release)
        mem.release(mem.ctx, p);
}

char *opennmsmodem_strdup(const char *s) {
    if (!s)
        s = "";
    size_t n = strlen(s);
    char *d = opennmsmodem_malloc(n + 1);
    memcpy(d, s, n + 1);
    return d;
}

void *opennmsmodem_memdup(const void *p, size_t n) {
    void *d = opennmsmodem_malloc(n);
    if (n)
        memcpy(d, p, n);
    return d;
}

// Grows *v to hold at least need elements of esz bytes, doubling the capacity. A size that cannot be expressed in bytes
// is an out-of-memory condition, handled like a failed allocation: the program aborts.
void opennmsmodem_vec_grow_(void **v, size_t *cap, size_t esz, size_t need) {
    if (need > SIZE_MAX / esz)
        opennmsmodem_fatal("out of memory");
    size_t c = *cap ? *cap : 8;
    while (c < need)
        c = c > SIZE_MAX / 2 ? need : c * 2;
    if (c > SIZE_MAX / esz)
        c = need;
    *v = opennmsmodem_realloc(*v, c * esz);
    *cap = c;
}

double opennmsmodem_round_even(double x) {
    // Adding and removing 2^52 rounds to the nearest integer with ties to even in the default rounding mode.
    const double ulp_one = 4503599627370496.0;
    double a = fabs(x);
    if (!(a < ulp_one))
        return x;
    double r = (a + ulp_one) - ulp_one;
    return copysign(r, x);
}

static int cores_n = 1;
static pthread_once_t cores_once = PTHREAD_ONCE_INIT;

static void cores_init(void) {
    cores_n = opennmsmodem_system_cores();
}

int opennmsmodem_cores(void) {
    pthread_once(&cores_once, cores_init);
    return cores_n;
}

void opennmsmodem_common_shutdown(void) {
    opennmsmodem_par_stop();
    opennmsmodem_demapper_cache_free();
    opennmsmodem_sine_cache_free();
    opennmsmodem_fft_cache_free();
}

uint64_t opennmsmodem_fnv(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= 0x100000001b3ULL;
    }
    return h;
}
