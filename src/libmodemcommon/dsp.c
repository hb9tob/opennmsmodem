/// @file dsp.c
/// @brief Tracks, windows, holds, statistics, filter design, sine tables and the parallel loop.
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

#include "dsp.h"

#include <pthread.h>

#include "opennmsmodem_port_system.h"

void opennmsmodem_track_init(opennmsmodem_track *t, size_t esz, size_t keep) {
    memset(t, 0, sizeof *t);
    t->esz = esz;
    t->keep = keep;
}

void opennmsmodem_track_reserve(opennmsmodem_track *t, size_t n) {
    if (n <= t->cap)
        return;
    t->buf = opennmsmodem_realloc(t->buf, n * t->esz);
    t->cap = n;
}

void opennmsmodem_track_free(opennmsmodem_track *t) {
    opennmsmodem_free(t->buf);
    t->buf = NULL;
    t->n = t->cap = 0;
}

void opennmsmodem_track_restart(opennmsmodem_track *t, int64_t base) {
    t->base = base;
    t->n = 0;
}

void opennmsmodem_track_append(opennmsmodem_track *t, int64_t m0, const void *v, size_t cnt) {
    if (m0 != opennmsmodem_track_end(t))
        opennmsmodem_track_restart(t, m0);
    if (t->n + cnt > t->cap) {
        size_t c = t->cap ? t->cap : 64;
        while (c < t->n + cnt)
            c *= 2;
        // The track is trimmed once it holds more than OPENNMSMODEM_TRACK_LIMIT(keep) elements, so no append ever needs more than that
        // plus cnt.
        if (t->keep && c > OPENNMSMODEM_TRACK_LIMIT(t->keep) + cnt)
            c = OPENNMSMODEM_TRACK_LIMIT(t->keep) + cnt;
        t->buf = opennmsmodem_realloc(t->buf, c * t->esz);
        t->cap = c;
    }
    if (cnt)
        memcpy(t->buf + t->n * t->esz, v, cnt * t->esz);
    t->n += cnt;
    if (t->n > OPENNMSMODEM_TRACK_LIMIT(t->keep)) {
        size_t drop = t->n - t->keep;
        memmove(t->buf, t->buf + drop * t->esz, (t->n - drop) * t->esz);
        t->n -= drop;
        t->base += (int64_t) drop;
    }
}

void opennmsmodem_track_fill(const opennmsmodem_track *t, int64_t a, int64_t b, void *out) {
    if (b <= a)
        return;
    uint8_t *o = out;
    int64_t end = opennmsmodem_track_end(t);
    int64_t lo = a < t->base ? t->base : a;
    int64_t hi = b > end ? end : b;
    if (hi <= lo) {
        memset(o, 0, (size_t) (b - a) * t->esz);
        return;
    }
    if (lo > a)
        memset(o, 0, (size_t) (lo - a) * t->esz);
    memcpy(o + (size_t) (lo - a) * t->esz, t->buf + (size_t) (lo - t->base) * t->esz, (size_t) (hi - lo) * t->esz);
    if (b > hi)
        memset(o + (size_t) (hi - a) * t->esz, 0, (size_t) (b - hi) * t->esz);
}

void opennmsmodem_window_init(opennmsmodem_window *w, size_t n) {
    w->fft = opennmsmodem_fft_get(n, false);
    w->buf = opennmsmodem_malloc(n * sizeof(cpx));
}

void opennmsmodem_window_free(opennmsmodem_window *w) {
    opennmsmodem_free(w->buf);
    w->buf = NULL;
}

const cpx *opennmsmodem_window_at(opennmsmodem_window *w, const opennmsmodem_track *t, int64_t a, size_t len) {
    size_t n = opennmsmodem_fft_len(w->fft);
    opennmsmodem_track_fill(t, a, a + (int64_t) len, w->buf);
    if (len < n)
        memset(w->buf + len, 0, (n - len) * sizeof(cpx));
    opennmsmodem_fft_run(w->fft, w->buf);
    return w->buf;
}

void opennmsmodem_hold_init(opennmsmodem_hold *h, int64_t hold, int64_t dead) {
    memset(h, 0, sizeof *h);
    h->hold = hold;
    h->dead = dead;
    h->block = INT64_MIN / 2;
}

static bool flush_before(opennmsmodem_hold *h, int64_t pos, opennmsmodem_hold_out *out) {
    if (h->has && pos - h->pos > h->hold) {
        h->has = false;
        out->pos = h->pos;
        out->metric = h->metric;
        out->x = h->x;
        return true;
    }
    return false;
}

bool opennmsmodem_hold_offer(opennmsmodem_hold *h, int64_t pos, bool has, double metric, opennmsmodem_hold_x x, opennmsmodem_hold_out *out) {
    bool released = flush_before(h, pos, out);
    if (has && !released && pos >= h->block && (!h->has || metric > h->metric)) {
        h->has = true;
        h->pos = pos;
        h->metric = metric;
        h->x = x;
    }
    if (released)
        h->block = out->pos + h->dead;
    return released;
}

static int64_t total_key(double x) {
    int64_t b;
    memcpy(&b, &x, sizeof b);
    uint64_t u = (uint64_t) b;
    uint64_t sign = (uint64_t) 0 - (u >> 63);
    return (int64_t) (u ^ (sign >> 1));
}

double opennmsmodem_select(double *a, size_t n, size_t k) {
    int64_t lo = 0, hi = (int64_t) n - 1;
    while (lo < hi) {
        // The median of three goes to the first position and is the pivot, which keeps the right part of the partition
        // below non-empty (Hoare scheme on the total order).
        int64_t mid = lo + (hi - lo) / 2;
        int64_t ka = total_key(a[lo]), kb = total_key(a[mid]), kc = total_key(a[hi]);
        int64_t pi = ka < kb ? (kb < kc ? mid : (ka < kc ? hi : lo)) : (ka < kc ? lo : (kb < kc ? hi : mid));
        double t = a[lo];
        a[lo] = a[pi];
        a[pi] = t;
        int64_t pivot = total_key(a[lo]);
        int64_t i = lo - 1, j = hi + 1;
        for (;;) {
            do
                i++;
            while (total_key(a[i]) < pivot);
            do
                j--;
            while (total_key(a[j]) > pivot);
            if (i >= j)
                break;
            t = a[i];
            a[i] = a[j];
            a[j] = t;
        }
        // Now a[lo..j] <= a[j+1..hi] and lo <= j < hi.
        if ((int64_t) k <= j)
            hi = j;
        else
            lo = j + 1;
    }
    return a[k];
}

#define MEDIAN_STACK 256

double opennmsmodem_median(const double *v, size_t n) {
    if (n == 0)
        return 0.0;
    double stack[MEDIAN_STACK];
    double *a = n <= MEDIAN_STACK ? stack : opennmsmodem_malloc(n * sizeof *a);
    memcpy(a, v, n * sizeof *a);
    double m = opennmsmodem_select(a, n, n / 2);
    if (n % 2 == 0) {
        // The lower middle value is the largest of the elements left of position n / 2.
        double lower = a[0];
        for (size_t i = 1; i < n / 2; i++)
            if (total_key(a[i]) > total_key(lower))
                lower = a[i];
        m = 0.5 * (lower + m);
    }
    if (a != stack)
        opennmsmodem_free(a);
    return m;
}

size_t opennmsmodem_argmax(const double *v, size_t n) {
    size_t b = 0;
    for (size_t i = 0; i < n; i++)
        if (v[i] > v[b])
            b = i;
    return b;
}

size_t opennmsmodem_peak_mid(const double *vals, size_t n, size_t i, double rel) {
    double tol = n > 2 ? rel * (vals[i] - opennmsmodem_median(vals, n)) : 0.0;
    size_t j0 = i, j1 = i;
    while (j0 > 0 && vals[j0 - 1] >= vals[i] - tol)
        j0--;
    while (j1 + 1 < n && vals[j1 + 1] >= vals[i] - tol)
        j1++;
    return (j0 + j1) / 2;
}

static double bessel_i0(double x) {
    double sum = 1.0, term = 1.0, k = 1.0;
    while (term > 1e-17 * sum) {
        double q = x / (2.0 * k);
        term *= q * q;
        sum += term;
        k += 1.0;
    }
    return sum;
}

double *opennmsmodem_kaiser_lowpass(size_t n, double cutoff, double fs, double beta) {
    double fc = cutoff / (fs / 2.0);
    double mid = (double) (n - 1) / 2.0;
    double *h = opennmsmodem_malloc(n * sizeof *h);
    double norm = bessel_i0(beta);
    double s = 0.0;
    for (size_t i = 0; i < n; i++) {
        double m = (double) i - mid;
        double sinc = m == 0.0 ? 1.0 : sin(M_PI * fc * m) / (M_PI * fc * m);
        double r = 2.0 * (double) i / (double) (n - 1) - 1.0;
        double w = 1.0 - r * r;
        h[i] = fc * sinc * bessel_i0(beta * sqrt(w > 0.0 ? w : 0.0)) / norm;
        s += h[i];
    }
    for (size_t i = 0; i < n; i++)
        h[i] /= s;
    return h;
}

static pthread_mutex_t sine_lock = PTHREAD_MUTEX_INITIALIZER;
static double *sine_tables[3][128];

const double *opennmsmodem_sine(uint32_t k, size_t period) {
    int p;
    switch (period) {
        case 512:
            p = 0;
            break;
        case 1024:
            p = 1;
            break;
        case 2048:
            p = 2;
            break;
        default:
            opennmsmodem_fatal("no sine table for period %zu", period);
    }
    if (k >= 128) {
        opennmsmodem_fatal("sine index %u out of range", k);
    }
    pthread_mutex_lock(&sine_lock);
    double *t = sine_tables[p][k];
    if (!t) {
        t = opennmsmodem_malloc((period + 1) * sizeof *t);
        for (size_t n = 0; n <= period; n++)
            t[n] = sin(2.0 * M_PI * (double) k * (double) n / (double) period);
        sine_tables[p][k] = t;
    }
    pthread_mutex_unlock(&sine_lock);
    return t;
}

void opennmsmodem_sine_cache_free(void) {
    pthread_mutex_lock(&sine_lock);
    for (size_t p = 0; p < OPENNMSMODEM_LEN(sine_tables); p++)
        for (size_t k = 0; k < OPENNMSMODEM_LEN(sine_tables[p]); k++) {
            opennmsmodem_free(sine_tables[p][k]);
            sine_tables[p][k] = NULL;
        }
    pthread_mutex_unlock(&sine_lock);
}

// Upper bound of worker threads in the pool (at least 1); a build for a device with few cores or little RAM may define it lower.
#ifndef OPENNMSMODEM_PAR_MAX_WORKERS
#define OPENNMSMODEM_PAR_MAX_WORKERS 64
#endif
#define PAR_MAX_WORKERS OPENNMSMODEM_PAR_MAX_WORKERS

// Worker pool: one job at a time, items split into contiguous chunks; chunk 0 is run by the caller.
typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t go, done;
    pthread_mutex_t busy; // Held by the caller of opennmsmodem_par_for for the whole job.
    pthread_t th[PAR_MAX_WORKERS];
    size_t nworkers;
    bool started, quit;
    uint64_t generation;
    uint64_t start_generation; // Generation at the moment the workers were created; a worker that starts late still runs the pending job.
    opennmsmodem_par_fn f;
    void *ctx;
    size_t n, per, pending;
} par_pool;

static par_pool pool = {.mu = PTHREAD_MUTEX_INITIALIZER, .go = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER, .busy = PTHREAD_MUTEX_INITIALIZER};

static void par_run(opennmsmodem_par_fn f, void *ctx, size_t lo, size_t hi) {
    for (size_t i = lo; i < hi; i++)
        f(ctx, i);
}

static void *par_worker(void *arg) {
    size_t id = (size_t) (uintptr_t) arg;
    pthread_mutex_lock(&pool.mu);
    uint64_t seen = pool.start_generation;
    for (;;) {
        while (!pool.quit && pool.generation == seen)
            pthread_cond_wait(&pool.go, &pool.mu);
        if (pool.quit)
            break;
        seen = pool.generation;
        opennmsmodem_par_fn f = pool.f;
        void *ctx = pool.ctx;
        size_t lo = (id + 1) * pool.per, hi = OPENNMSMODEM_MIN(pool.n, lo + pool.per);
        pthread_mutex_unlock(&pool.mu);
        if (lo < hi)
            par_run(f, ctx, lo, hi);
        pthread_mutex_lock(&pool.mu);
        if (--pool.pending == 0)
            pthread_cond_signal(&pool.done);
    }
    pthread_mutex_unlock(&pool.mu);
    return NULL;
}

// The audio loop waits on these mutexes while the workers hold them: they get priority inheritance. They are
// re-initialised before the first start, while no other thread uses the pool.
static void pool_init_pi(void) {
    opennmsmodem_mutex_init_pi(&pool.mu);
    opennmsmodem_mutex_init_pi(&pool.busy);
}

static pthread_once_t pool_once = PTHREAD_ONCE_INIT;

void opennmsmodem_par_start(void) {
    pthread_once(&pool_once, pool_init_pi);
    pthread_mutex_lock(&pool.mu);
    if (pool.started) {
        pthread_mutex_unlock(&pool.mu);
        return;
    }
    pool.quit = false;
    size_t want = (size_t) opennmsmodem_cores();
    want = want > 1 ? want - 1 : 0;
    if (want > PAR_MAX_WORKERS)
        want = PAR_MAX_WORKERS;
    pool.nworkers = 0;
    pool.start_generation = pool.generation;
    for (size_t k = 0; k < want; k++) {
        if (opennmsmodem_thread_create(&pool.th[k], OPENNMSMODEM_THREAD_STACK_DRIVER, par_worker, (void *) (uintptr_t) k) != 0)
            break;
        pool.nworkers++;
    }
    pool.started = pool.nworkers > 0;
    pthread_mutex_unlock(&pool.mu);
}

void opennmsmodem_par_set_priority(int priority) {
    pthread_mutex_lock(&pool.mu);
    for (size_t k = 0; k < pool.nworkers; k++)
        opennmsmodem_system_thread_rt_priority(pool.th[k], priority);
    pthread_mutex_unlock(&pool.mu);
}

void opennmsmodem_par_stop(void) {
    pthread_mutex_lock(&pool.busy);
    pthread_mutex_lock(&pool.mu);
    size_t n = pool.started ? pool.nworkers : 0;
    pool.quit = true;
    pthread_cond_broadcast(&pool.go);
    pthread_mutex_unlock(&pool.mu);
    for (size_t k = 0; k < n; k++)
        pthread_join(pool.th[k], NULL);
    pthread_mutex_lock(&pool.mu);
    pool.started = false;
    pool.nworkers = 0;
    pthread_mutex_unlock(&pool.mu);
    pthread_mutex_unlock(&pool.busy);
}

void opennmsmodem_par_for(size_t n, opennmsmodem_par_fn f, void *ctx) {
    if (n == 0)
        return;
    if (n == 1 || pthread_mutex_trylock(&pool.busy) != 0) {
        par_run(f, ctx, 0, n);
        return;
    }
    pthread_mutex_lock(&pool.mu);
    if (!pool.started || pool.quit) {
        pthread_mutex_unlock(&pool.mu);
        pthread_mutex_unlock(&pool.busy);
        par_run(f, ctx, 0, n);
        return;
    }
    size_t chunks = OPENNMSMODEM_MIN(n, pool.nworkers + 1);
    pool.f = f;
    pool.ctx = ctx;
    pool.n = n;
    pool.per = opennmsmodem_div_ceil(n, chunks);
    pool.pending = pool.nworkers;
    pool.generation++;
    pthread_cond_broadcast(&pool.go);
    size_t per = pool.per;
    pthread_mutex_unlock(&pool.mu);
    par_run(f, ctx, 0, OPENNMSMODEM_MIN(n, per));
    pthread_mutex_lock(&pool.mu);
    while (pool.pending > 0)
        pthread_cond_wait(&pool.done, &pool.mu);
    pthread_mutex_unlock(&pool.mu);
    pthread_mutex_unlock(&pool.busy);
}
