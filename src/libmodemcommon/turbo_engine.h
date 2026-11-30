/// @file turbo_engine.h
/// @brief Turbo decoder engine template, included once per kernel.
///
/// @note This file has no include guard on purpose: it is a template that turbo.c includes once per kernel, each time with
///       a different set of the macros below.
///
/// The including file defines:
///   ENG            name of the generated function
///   KT             kernel parameter struct
///   V              soft value type
///   ST             trellis state struct with a member `V v[8]`
///   CT             per-step cell type saved by the forward pass
///   K_TERM(s)      sets *s to the terminated state
///   K_ZERO(s)      sets *s to the all-zero state
///   K_ADD(a, b)    adds two soft values
///   K_ALPHA(kern, x, p, n, a, cells)             forward pass over n steps, returns the end state
///   K_BETA(kern, x, p, n, b, cells, out, nout)   backward pass, writes nout extrinsics, returns the start state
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

#define ENG_CAT2(a, b) a##b
#define ENG_CAT(a, b) ENG_CAT2(a, b)
#define ENG_CTX ENG_CAT(ENG, _ctx)
#define ENG_WORKER ENG_CAT(ENG, _worker)
#define ENG_SEGMENT ENG_CAT(ENG, _segment)

typedef struct {
    const KT *kern;
    const V *ls[2];
    const V *lp[2];
    const uint32_t *perm;
    const uint32_t *inv;
    size_t k, t_len, nwin, seg, nseg, nthr, iters, min_iters;
    const opennmsmodem_crc_check *early;
    V *ext[2];
    V *le21;
    uint8_t *bits;
    uint8_t *crc_bytes;
    ST *pb[2][2];
    ST *ap[2][2];
    pthread_barrier_t barrier;
    atomic_bool stop;
    atomic_bool diff;
    size_t ran;
    size_t w;
} ENG_CTX;

static ST ENG_SEGMENT(const ENG_CTX *c, size_t s0, size_t s1, const V *x, const V *lp, ST a, const ST *pb_old, ST *pb_new, V *out, size_t outlen, CT *cells) {
    size_t s = s0;
    while (s < s1) {
        size_t e = OPENNMSMODEM_MIN(s + TURBO_LEN, s1);
        size_t n = e - s;
        const V *xw = x + (s - s0);
        const V *pw = lp + (s - s0);
        ST next = K_ALPHA(c->kern, xw, pw, n, a, cells);
        ST b;
        if (e == c->t_len)
            K_TERM(&b);
        else
            b = pb_old[e / TURBO_LEN];
        size_t o = OPENNMSMODEM_MIN(s - s0, outlen);
        size_t ke = OPENNMSMODEM_MIN(c->k, e);
        size_t kk = ke > s ? ke - s : 0;
        pb_new[s / TURBO_LEN] = K_BETA(c->kern, xw, pw, n, b, cells, out + o, kk);
        a = next;
        s = e;
    }
    return a;
}

typedef struct {
    ENG_CTX *c;
    size_t w;
} ENG_CAT(ENG, _arg);

static void *ENG_WORKER(void *arg) {
    ENG_CAT(ENG, _arg) *wa = arg;
    ENG_CTX *c = wa->c;
    size_t w = wa->w;
    V *x = opennmsmodem_calloc(c->seg, sizeof *x);
    CT *cells = opennmsmodem_calloc(TURBO_LEN, sizeof *cells);
    for (size_t it = 1; it <= c->iters; it++) {
        size_t old = (it + 1) % 2, nw = it % 2;
        for (int d = 0; d < 2; d++) {
            for (size_t i = w; i < c->nseg; i += c->nthr) {
                size_t s0 = i * c->seg, s1 = OPENNMSMODEM_MIN((i + 1) * c->seg, c->t_len);
                const V *src = d == 0 ? c->le21 : c->ext[0];
                for (size_t t = s0; t < s1; t++) {
                    V v;
                    if (t >= c->k)
                        v = c->ls[d][t];
                    else if (d == 0)
                        v = K_ADD(c->ls[0][t], src[t]);
                    else
                        v = K_ADD(c->ls[1][t], src[c->perm[t]]);
                    x[t - s0] = v;
                }
                ST a0;
                if (i == 0)
                    K_TERM(&a0);
                else
                    a0 = c->ap[d][old][i];
                size_t lo = OPENNMSMODEM_MIN(s0, c->k), hi = OPENNMSMODEM_MIN(s1, c->k);
                ST a = ENG_SEGMENT(c, s0, s1, x, c->lp[d] + s0, a0, c->pb[d][old], c->pb[d][nw], c->ext[d] + lo, hi - lo, cells);
                if (i + 1 < c->nseg)
                    c->ap[d][nw][i + 1] = a;
            }
            pthread_barrier_wait(&c->barrier);
        }
        size_t r0 = w * c->k / c->nthr, r1 = (w + 1) * c->k / c->nthr;
        bool changed = false;
        const V *e1 = c->ext[0], *e2 = c->ext[1];
        for (size_t j = r0; j < r1; j++) {
            c->le21[j] = e2[c->inv[j]];
            V tot = K_ADD(K_ADD(c->ls[0][j], e1[j]), c->le21[j]);
            uint8_t b = tot < (V) 0;
            changed |= b != c->bits[j];
            c->bits[j] = b;
        }
        if (changed)
            atomic_store(&c->diff, true);
        pthread_barrier_wait(&c->barrier);
        if (w == 0) {
            c->ran = it;
            bool same = !atomic_exchange(&c->diff, false);
            bool done = false;
            if (c->early && it >= c->min_iters && it < c->iters && same) {
                opennmsmodem_crc_check_bytes(c->early, c->bits, c->crc_bytes);
                done = opennmsmodem_crc_ok(c->crc_bytes, c->early->nbytes);
            }
            atomic_store(&c->stop, done);
        }
        pthread_barrier_wait(&c->barrier);
        if (atomic_load(&c->stop))
            break;
    }
    opennmsmodem_free(cells);
    opennmsmodem_free(x);
    return NULL;
}

static size_t ENG(const KT *kern, const V *ls0, const V *ls1, const V *lp0, const V *lp1, const uint32_t *perm, size_t k, size_t iters,
                  const opennmsmodem_crc_check *early, size_t min_iters, uint8_t *bits) {
    ENG_CTX c;
    memset(&c, 0, sizeof c);
    c.kern = kern;
    c.ls[0] = ls0;
    c.ls[1] = ls1;
    c.lp[0] = lp0;
    c.lp[1] = lp1;
    c.perm = perm;
    c.k = k;
    c.t_len = k + 3;
    c.iters = iters;
    c.early = early;
    c.min_iters = min_iters;
    c.nwin = opennmsmodem_div_ceil(c.t_len, TURBO_LEN);
    c.seg = opennmsmodem_div_ceil(c.nwin, TURBO_SEGMENTS) * TURBO_LEN;
    c.nseg = opennmsmodem_div_ceil(c.t_len, c.seg);
    c.nthr = OPENNMSMODEM_MIN(c.nseg, (size_t) opennmsmodem_turbo_threads());
    if (c.nthr == 0 || k < OPENNMSMODEM_TURBO_MT_MIN_K)
        c.nthr = 1;
    uint32_t *inv = opennmsmodem_malloc((k ? k : 1) * sizeof *inv);
    for (size_t i = 0; i < k; i++)
        inv[perm[i]] = (uint32_t) i;
    c.inv = inv;
    c.ext[0] = opennmsmodem_calloc(k ? k : 1, sizeof(V));
    c.ext[1] = opennmsmodem_calloc(k ? k : 1, sizeof(V));
    c.le21 = opennmsmodem_calloc(k ? k : 1, sizeof(V));
    c.bits = bits;
    c.crc_bytes = early ? opennmsmodem_malloc(early->nbytes ? early->nbytes : 1) : NULL;
    memset(bits, 0, k);
    for (int d = 0; d < 2; d++)
        for (int q = 0; q < 2; q++) {
            c.pb[d][q] = opennmsmodem_malloc((c.nwin + 1) * sizeof(ST));
            c.ap[d][q] = opennmsmodem_malloc((c.nseg + 1) * sizeof(ST));
            for (size_t i = 0; i <= c.nwin; i++)
                K_ZERO(&c.pb[d][q][i]);
            for (size_t i = 0; i <= c.nseg; i++)
                K_ZERO(&c.ap[d][q][i]);
        }
    atomic_init(&c.stop, false);
    atomic_init(&c.diff, false);
    pthread_barrier_init(&c.barrier, NULL, (unsigned) c.nthr);
    pthread_t *th = opennmsmodem_malloc(c.nthr * sizeof *th);
    ENG_CAT(ENG, _arg) *args = opennmsmodem_malloc(c.nthr * sizeof *args);
    for (size_t w = 0; w < c.nthr; w++) {
        args[w].c = &c;
        args[w].w = w;
    }
    size_t spawned = 1;
    for (size_t w = 1; w < c.nthr; w++) {
        if (pthread_create(&th[w], NULL, ENG_WORKER, &args[w]) != 0)
            opennmsmodem_fatal("turbo decoder thread failed to start");
        spawned++;
    }
    ENG_WORKER(&args[0]);
    for (size_t w = 1; w < spawned; w++)
        pthread_join(th[w], NULL);
    pthread_barrier_destroy(&c.barrier);
    opennmsmodem_free(args);
    opennmsmodem_free(th);
    for (int d = 0; d < 2; d++)
        for (int q = 0; q < 2; q++) {
            opennmsmodem_free(c.pb[d][q]);
            opennmsmodem_free(c.ap[d][q]);
        }
    opennmsmodem_free(c.crc_bytes);
    opennmsmodem_free(c.le21);
    opennmsmodem_free(c.ext[1]);
    opennmsmodem_free(c.ext[0]);
    opennmsmodem_free(inv);
    return c.ran;
}

#undef ENG_CTX
#undef ENG_WORKER
#undef ENG_SEGMENT
#undef ENG_CAT
#undef ENG_CAT2
