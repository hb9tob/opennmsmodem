/// @file frontend.c
/// @brief Baseband front end: 1500 Hz mix, 33-tap stage to 12 kHz, 273-tap stage to 3 kHz.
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

#include "frontend.h"
#include "dsp.h"
#include "ofdm.h"

#define N1 33
#define N2 273
#define D1 ((N1 - 1) / 2)
#define D2 ((N2 - 1) / 2)

struct opennmsmodem_frontend {
    double *h1, *h2;
    int64_t n_in;
    opennmsmodem_track z;
    int64_t stage1_next;
    opennmsmodem_track u;
    int64_t out_next;
    cpx mix[32];
    opennmsmodem_cpxv tmp;
    size_t refs;
    uint64_t memo_serial;
    int64_t memo_m0;
    opennmsmodem_cpxv memo;
};

opennmsmodem_frontend *opennmsmodem_frontend_new(void) {
    opennmsmodem_frontend *fe = opennmsmodem_calloc(1, sizeof *fe);
    fe->refs = 1;
    fe->h1 = opennmsmodem_kaiser_lowpass(N1, 6000.0, OPENNMSMODEM_FS, 5.65);
    fe->h2 = opennmsmodem_kaiser_lowpass(N2, 1520.0, OPENNMSMODEM_FS / 4.0, 5.65);
    opennmsmodem_track_init(&fe->z, sizeof(cpx), 8192);
    opennmsmodem_track_init(&fe->u, sizeof(cpx), 8192);
    for (int n = 0; n < 32; n++)
        fe->mix[n] = opennmsmodem_polar(1.0, -M_PI * (double) n / 16.0);
    return fe;
}

void opennmsmodem_frontend_free(opennmsmodem_frontend *fe) {
    if (!fe || --fe->refs > 0)
        return;
    opennmsmodem_free(fe->h1);
    opennmsmodem_free(fe->h2);
    opennmsmodem_track_free(&fe->z);
    opennmsmodem_track_free(&fe->u);
    opennmsmodem_vec_free(&fe->tmp);
    opennmsmodem_vec_free(&fe->memo);
    opennmsmodem_free(fe);
}

opennmsmodem_frontend *opennmsmodem_frontend_retain(opennmsmodem_frontend *fe) {
    fe->refs++;
    return fe;
}

bool opennmsmodem_frontend_pristine(const opennmsmodem_frontend *fe) {
    return fe->n_in == 0;
}

// Lowpass filter of nh taps (odd, symmetric) at position start. The samples before the start of the track are zero.
static cpx fir(const opennmsmodem_track *t, const double *h, size_t nh, int64_t start) {
    const cpx *buf = (const cpx *) t->buf;
    if (start >= t->base) {
        // All samples exist: the symmetric taps are applied to the sum of the two samples they weigh, in four independent
        // sums so that the additions do not wait for each other.
        const cpx *v = buf + (start - t->base);
        size_t half = nh / 2;
        double re[4] = {0.0, 0.0, 0.0, 0.0}, im[4] = {0.0, 0.0, 0.0, 0.0};
        size_t i = 0;
        for (; i + 4 <= half; i += 4)
            for (size_t u = 0; u < 4; u++) {
                cpx a = v[i + u], b = v[nh - 1 - i - u];
                re[u] += (creal(a) + creal(b)) * h[i + u];
                im[u] += (cimag(a) + cimag(b)) * h[i + u];
            }
        for (; i < half; i++) {
            cpx a = v[i], b = v[nh - 1 - i];
            re[0] += (creal(a) + creal(b)) * h[i];
            im[0] += (cimag(a) + cimag(b)) * h[i];
        }
        re[1] += creal(v[half]) * h[half];
        im[1] += cimag(v[half]) * h[half];
        return CMPLX((re[0] + re[1]) + (re[2] + re[3]), (im[0] + im[1]) + (im[2] + im[3]));
    }
    size_t i0 = (size_t) (t->base - start);
    double re = 0.0, im = 0.0;
    for (size_t i = i0; i < nh; i++) {
        cpx v = buf[start + (int64_t) i - t->base];
        re += creal(v) * h[i];
        im += cimag(v) * h[i];
    }
    return CMPLX(re, im);
}

int64_t opennmsmodem_frontend_process(opennmsmodem_frontend *fe, const double *x, size_t n, opennmsmodem_cpxv *out) {
    out->n = 0;
    int64_t n0 = fe->n_in;
    fe->n_in += (int64_t) n;
    opennmsmodem_vec_resize(&fe->tmp, n);
    for (size_t i = 0; i < n; i++)
        fe->tmp.v[i] = fe->mix[(n0 + (int64_t) i) % 32] * x[i];
    opennmsmodem_track_append(&fe->z, opennmsmodem_track_end(&fe->z), fe->tmp.v, n);
    int64_t k_hi = opennmsmodem_div_euclid(fe->n_in - 1 - D1, 4);
    if (k_hi >= fe->stage1_next) {
        size_t cnt = (size_t) (k_hi - fe->stage1_next + 1);
        opennmsmodem_vec_resize(&fe->tmp, cnt);
        for (size_t i = 0; i < cnt; i++)
            fe->tmp.v[i] = fir(&fe->z, fe->h1, N1, 4 * (fe->stage1_next + (int64_t) i) - D1);
        opennmsmodem_track_append(&fe->u, fe->stage1_next, fe->tmp.v, cnt);
        fe->stage1_next = k_hi + 1;
    }
    int64_t m_hi = opennmsmodem_div_euclid(fe->stage1_next - 1 - D2, 4);
    int64_t m0 = fe->out_next;
    if (m_hi < m0)
        return m0;
    size_t cnt = (size_t) (m_hi - m0 + 1);
    opennmsmodem_vec_resize(out, cnt);
    for (size_t i = 0; i < cnt; i++) {
        int64_t m = m0 + (int64_t) i;
        out->v[i] = fir(&fe->u, fe->h2, N2, 4 * m - D2) * (opennmsmodem_rem_euclid(m, 2) == 1 ? -2.0 : 2.0);
    }
    fe->out_next = m_hi + 1;
    return m0;
}

int64_t opennmsmodem_frontend_process_shared(opennmsmodem_frontend *fe, uint64_t serial, const double *x, size_t n, opennmsmodem_cpxv *out) {
    if (serial == 0 || fe->refs < 2)
        return opennmsmodem_frontend_process(fe, x, n, out);
    if (fe->memo_serial == serial) {
        opennmsmodem_vec_resize(out, fe->memo.n);
        if (fe->memo.n > 0)
            memcpy(out->v, fe->memo.v, fe->memo.n * sizeof *out->v);
        return fe->memo_m0;
    }
    int64_t m0 = opennmsmodem_frontend_process(fe, x, n, out);
    opennmsmodem_vec_resize(&fe->memo, out->n);
    if (out->n > 0)
        memcpy(fe->memo.v, out->v, out->n * sizeof *out->v);
    fe->memo_serial = serial;
    fe->memo_m0 = m0;
    return m0;
}
