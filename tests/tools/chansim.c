// chansim: a channel simulator for audio streams. It reads 16-bit little-endian mono samples on standard input, impairs them the
// way a radio channel and two sound cards would, and writes the result on standard output at the same sample rate.
//
// The impairments, applied in this order:
//   gain, then the channel on the analytic signal (multipath fading with a Gaussian Doppler spectrum and a frequency shift),
//   then the radio passband, impulse noise, tones, clipping and, last, the sample-clock error of the receiving sound card.
// Without any option the program copies its input unchanged. With a fading or frequency-shift option the output is delayed by
// CHANSIM_HILBERT_DELAY samples (the delay of the Hilbert filter that builds the analytic signal).
//
// Usage: chansim [--rate HZ] [--seed N] [--gain DB]
//                [--profile good|moderate|poor|flutter | --paths N --delay-ms MS --doppler-hz HZ]
//                [--freq-offset HZ] [--freq-drift HZ_PER_S] [--clock-ppm PPM]
//                [--impulse BURSTS_PER_S:MS:DBFS] [--tone HZ:DBFS]... [--bandpass LOW:HIGH] [--clip DBFS]
// A clock error of PPM scales every frequency of the signal by 1 + PPM * 1e-6 (the stream gets 1 / (1 + PPM * 1e-6) times as many samples).
// The fading profiles are two equal-power Rayleigh paths: good 0.5 ms / 0.1 Hz, moderate 1 ms / 0.5 Hz, poor 2 ms / 1 Hz and
// flutter 0.5 ms / 10 Hz (delay between the paths / Doppler spread, 2 sigma of the Gaussian Doppler spectrum). The average power
// of the signal is kept.

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHANSIM_PI 3.14159265358979323846
#define CHANSIM_HILBERT_DELAY 511
#define CHANSIM_HILBERT_TAPS (2 * CHANSIM_HILBERT_DELAY + 1)
#define CHANSIM_HISTORY 16384
#define CHANSIM_MAX_PATHS 4
#define CHANSIM_SINES 32
#define CHANSIM_MAX_TONES 8
#define CHANSIM_UPDATE 48

typedef struct {
    uint64_t s;
} rng_t;

static uint64_t rng_next(rng_t *r) {
    uint64_t x = r->s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    r->s = x;
    return x * 2685821657736338717ULL;
}

static double rng_unit(rng_t *r) {
    return ((double) (rng_next(r) >> 11) + 0.5) / 9007199254740992.0;
}

static double rng_gauss(rng_t *r) {
    double u1 = rng_unit(r), u2 = rng_unit(r);
    return sqrt(-2.0 * log(u1)) * cos(2.0 * CHANSIM_PI * u2);
}

typedef struct {
    double freq[CHANSIM_SINES];
    double phase[CHANSIM_SINES];
} fader_t;

typedef struct {
    double b0, b1, b2, a1, a2, z1, z2;
} biquad_t;

typedef struct {
    double rate;
    double gain;
    int paths;
    int delay[CHANSIM_MAX_PATHS];
    double doppler;
    double f0, drift;
    double clock_ppm;
    double imp_rate, imp_sigma;
    int imp_len, imp_left;
    int ntones;
    double tone_hz[CHANSIM_MAX_TONES], tone_amp[CHANSIM_MAX_TONES], tone_ph[CHANSIM_MAX_TONES];
    int bandpass;
    biquad_t bq[4];
    double clip;
    int analytic;
    rng_t rng;
    fader_t fader[CHANSIM_MAX_PATHS];
    double g_now[CHANSIM_MAX_PATHS][2], g_next[CHANSIM_MAX_PATHS][2];
    long update_left;
    double t_update;
    double hil[CHANSIM_HILBERT_DELAY + 1];
    double xh[CHANSIM_HILBERT_TAPS];
    int xh_pos;
    double zr[CHANSIM_HISTORY], zi[CHANSIM_HISTORY];
    long zpos;
    double phi;
    double h[4];
    double frac; // position of the next resampled output between the two middle samples of the history, in input samples
    long n;
} chan_t;

// Biquad (RBJ cookbook), Butterworth Q for a second-order section.
static void biquad_set(biquad_t *b, int highpass, double fc, double rate) {
    double w = 2.0 * CHANSIM_PI * fc / rate, c = cos(w), s = sin(w), alpha = s / (2.0 * 0.70710678118654752);
    double a0 = 1.0 + alpha;
    if (highpass) {
        b->b0 = (1.0 + c) / 2.0 / a0;
        b->b1 = -(1.0 + c) / a0;
        b->b2 = (1.0 + c) / 2.0 / a0;
    } else {
        b->b0 = (1.0 - c) / 2.0 / a0;
        b->b1 = (1.0 - c) / a0;
        b->b2 = (1.0 - c) / 2.0 / a0;
    }
    b->a1 = -2.0 * c / a0;
    b->a2 = (1.0 - alpha) / a0;
    b->z1 = b->z2 = 0.0;
}

static double biquad_run(biquad_t *b, double x) {
    double y = b->b0 * x + b->z1;
    b->z1 = b->b1 * x - b->a1 * y + b->z2;
    b->z2 = b->b2 * x - b->a2 * y;
    return y;
}

// Complex gain of one path at time t: a sum of sinusoids whose frequencies follow a Gaussian Doppler spectrum with the given
// spread (2 sigma); the sum is Rayleigh distributed and has unit average power.
static void fader_gain(const fader_t *f, double t, double out[2]) {
    double re = 0.0, im = 0.0;
    for (int i = 0; i < CHANSIM_SINES; i++) {
        double a = 2.0 * CHANSIM_PI * f->freq[i] * t + f->phase[i];
        re += cos(a);
        im += sin(a);
    }
    out[0] = re / sqrt((double) CHANSIM_SINES);
    out[1] = im / sqrt((double) CHANSIM_SINES);
}

static void chan_init_hilbert(chan_t *c) {
    for (int k = 1; k <= CHANSIM_HILBERT_DELAY; k += 2) {
        double w = 0.54 + 0.46 * cos(CHANSIM_PI * (double) k / (double) (CHANSIM_HILBERT_DELAY + 1));
        c->hil[k] = 2.0 / (CHANSIM_PI * (double) k) * w;
    }
}

static void chan_start(chan_t *c) {
    c->analytic = c->paths > 0 || c->f0 != 0.0 || c->drift != 0.0;
    if (c->analytic && c->paths == 0) {
        c->paths = 1;
        c->delay[0] = 0;
        c->doppler = 0.0;
    }
    chan_init_hilbert(c);
    for (int p = 0; p < c->paths; p++) {
        for (int i = 0; i < CHANSIM_SINES; i++) {
            c->fader[p].freq[i] = rng_gauss(&c->rng) * c->doppler / 2.0;
            c->fader[p].phase[i] = 2.0 * CHANSIM_PI * rng_unit(&c->rng);
        }
        if (c->doppler > 0.0) {
            fader_gain(&c->fader[p], 0.0, c->g_next[p]);
        } else {
            c->g_next[p][0] = 1.0;
            c->g_next[p][1] = 0.0;
        }
    }
    c->update_left = 0;
    c->t_update = 0.0;
    c->frac = 1.0;
}

static void chan_next_gains(chan_t *c) {
    for (int p = 0; p < c->paths; p++) {
        c->g_now[p][0] = c->g_next[p][0];
        c->g_now[p][1] = c->g_next[p][1];
        if (c->doppler > 0.0) {
            fader_gain(&c->fader[p], c->t_update + (double) CHANSIM_UPDATE / c->rate, c->g_next[p]);
        }
    }
    c->t_update += (double) CHANSIM_UPDATE / c->rate;
    c->update_left = CHANSIM_UPDATE;
}

// The channel on one sample: the analytic signal, the paths and the frequency shift. Returns the real output.
static double chan_channel(chan_t *c, double x) {
    c->xh[c->xh_pos] = x;
    double hs = 0.0;
    for (int k = 1; k <= CHANSIM_HILBERT_DELAY; k += 2) {
        int a = c->xh_pos - CHANSIM_HILBERT_DELAY + k, b = c->xh_pos - CHANSIM_HILBERT_DELAY - k;
        if (a < 0) {
            a += CHANSIM_HILBERT_TAPS;
        }
        if (b < 0) {
            b += CHANSIM_HILBERT_TAPS;
        }
        hs += c->hil[k] * (c->xh[b] - c->xh[a]);
    }
    int d = c->xh_pos - CHANSIM_HILBERT_DELAY;
    if (d < 0) {
        d += CHANSIM_HILBERT_TAPS;
    }
    double zr = c->xh[d];
    c->xh_pos = (c->xh_pos + 1) % CHANSIM_HILBERT_TAPS;
    c->zr[c->zpos % CHANSIM_HISTORY] = zr;
    c->zi[c->zpos % CHANSIM_HISTORY] = hs;

    if (c->update_left <= 0) {
        chan_next_gains(c);
    }
    double u = 1.0 - (double) c->update_left / (double) CHANSIM_UPDATE;
    double yr = 0.0, yi = 0.0;
    double norm = 1.0 / sqrt((double) c->paths);
    for (int p = 0; p < c->paths; p++) {
        double gr = c->g_now[p][0] + u * (c->g_next[p][0] - c->g_now[p][0]);
        double gi = c->g_now[p][1] + u * (c->g_next[p][1] - c->g_now[p][1]);
        long idx = c->zpos - c->delay[p];
        double sr = idx >= 0 ? c->zr[idx % CHANSIM_HISTORY] : 0.0, si = idx >= 0 ? c->zi[idx % CHANSIM_HISTORY] : 0.0;
        yr += norm * (gr * sr - gi * si);
        yi += norm * (gr * si + gi * sr);
    }
    c->update_left--;
    c->zpos++;
    double f = c->f0 + c->drift * ((double) c->n / c->rate);
    c->phi += 2.0 * CHANSIM_PI * f / c->rate;
    if (c->phi > 2.0 * CHANSIM_PI) {
        c->phi -= 2.0 * CHANSIM_PI;
    } else if (c->phi < -2.0 * CHANSIM_PI) {
        c->phi += 2.0 * CHANSIM_PI;
    }
    return yr * cos(c->phi) - yi * sin(c->phi);
}

// Cubic (Catmull-Rom) interpolation between p1 and p2 at t in [0, 1).
static double cubic(double p0, double p1, double p2, double p3, double t) {
    return p1 + 0.5 * t * (p2 - p0 + t * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3 + t * (3.0 * (p1 - p2) + p3 - p0)));
}

// One input sample through the whole chain. The sample-clock stage resamples with a step of 1 + ppm * 1e-6 input samples per
// output sample, so it returns no output, one or two outputs (in out[]) for this input.
static int chan_process(chan_t *c, double x, double out[2]) {
    double v = x * c->gain;
    if (c->analytic) {
        v = chan_channel(c, v);
    }
    if (c->bandpass) {
        for (int i = 0; i < 4; i++) {
            v = biquad_run(&c->bq[i], v);
        }
    }
    if (c->imp_rate > 0.0) {
        if (c->imp_left <= 0 && rng_unit(&c->rng) < c->imp_rate / c->rate) {
            c->imp_left = c->imp_len;
        }
        if (c->imp_left > 0) {
            v += c->imp_sigma * rng_gauss(&c->rng);
            c->imp_left--;
        }
    }
    for (int i = 0; i < c->ntones; i++) {
        c->tone_ph[i] += 2.0 * CHANSIM_PI * c->tone_hz[i] / c->rate;
        if (c->tone_ph[i] > 2.0 * CHANSIM_PI) {
            c->tone_ph[i] -= 2.0 * CHANSIM_PI;
        }
        v += c->tone_amp[i] * sin(c->tone_ph[i]);
    }
    if (c->clip > 0.0) {
        v = v > c->clip ? c->clip : (v < -c->clip ? -c->clip : v);
    }
    c->n++;
    if (c->clock_ppm == 0.0) {
        out[0] = v;
        return 1;
    }
    c->h[3] = c->h[2];
    c->h[2] = c->h[1];
    c->h[1] = c->h[0];
    c->h[0] = v;
    double step = 1.0 + c->clock_ppm * 1e-6;
    int count = 0;
    c->frac -= 1.0;
    while (c->frac < 1.0 && count < 2) {
        out[count++] = cubic(c->h[3], c->h[2], c->h[1], c->h[0], c->frac < 0.0 ? 0.0 : c->frac);
        c->frac += step;
    }
    return count;
}

static int parse_pair(const char *s, double *a, double *b) {
    char *end;
    *a = strtod(s, &end);
    if (end == s || *end != ':') {
        return 0;
    }
    const char *q = end + 1;
    *b = strtod(q, &end);
    return end != q && (*end == 0 || *end == ':');
}

static void usage(void) {
    fprintf(stderr, "usage: chansim [--rate HZ] [--seed N] [--gain DB] [--profile good|moderate|poor|flutter]\n"
                    "               [--paths N --delay-ms MS --doppler-hz HZ] [--freq-offset HZ] [--freq-drift HZ_PER_S]\n"
                    "               [--clock-ppm PPM] [--impulse BURSTS_PER_S:MS:DBFS] [--tone HZ:DBFS]... [--bandpass LOW:HIGH]\n"
                    "               [--clip DBFS]\n"
                    "reads s16le mono samples on stdin and writes the impaired samples on stdout\n");
}

static double db_amp(double db) {
    return pow(10.0, db / 20.0);
}

int main(int argc, char **argv) {
    static chan_t c;
    c.rate = 48000.0;
    c.gain = 1.0;
    c.rng.s = 88172645463325252ULL;
    double delay_ms = 0.0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
#define NEED()                                                                                                                                                 \
    if (!v) {                                                                                                                                                  \
        usage();                                                                                                                                               \
        return 2;                                                                                                                                              \
    }                                                                                                                                                          \
    i++
        if (!strcmp(a, "--rate")) {
            NEED();
            c.rate = atof(v);
        } else if (!strcmp(a, "--seed")) {
            NEED();
            c.rng.s = 88172645463325252ULL ^ ((uint64_t) strtoull(v, NULL, 10) * 0x9E3779B97F4A7C15ULL);
            if (c.rng.s == 0) {
                c.rng.s = 1;
            }
        } else if (!strcmp(a, "--gain")) {
            NEED();
            c.gain = db_amp(atof(v));
        } else if (!strcmp(a, "--profile")) {
            NEED();
            c.paths = 2;
            if (!strcmp(v, "good")) {
                delay_ms = 0.5, c.doppler = 0.1;
            } else if (!strcmp(v, "moderate")) {
                delay_ms = 1.0, c.doppler = 0.5;
            } else if (!strcmp(v, "poor")) {
                delay_ms = 2.0, c.doppler = 1.0;
            } else if (!strcmp(v, "flutter")) {
                delay_ms = 0.5, c.doppler = 10.0;
            } else {
                usage();
                return 2;
            }
        } else if (!strcmp(a, "--paths")) {
            NEED();
            c.paths = atoi(v);
        } else if (!strcmp(a, "--delay-ms")) {
            NEED();
            delay_ms = atof(v);
        } else if (!strcmp(a, "--doppler-hz")) {
            NEED();
            c.doppler = atof(v);
        } else if (!strcmp(a, "--freq-offset")) {
            NEED();
            c.f0 = atof(v);
        } else if (!strcmp(a, "--freq-drift")) {
            NEED();
            c.drift = atof(v);
        } else if (!strcmp(a, "--clock-ppm")) {
            NEED();
            c.clock_ppm = atof(v);
        } else if (!strcmp(a, "--impulse")) {
            NEED();
            double r, ms, db;
            char *end;
            r = strtod(v, &end);
            if (*end != ':' || (ms = strtod(end + 1, &end), *end != ':')) {
                usage();
                return 2;
            }
            db = strtod(end + 1, &end);
            c.imp_rate = r;
            c.imp_len = (int) (ms * c.rate / 1000.0);
            c.imp_sigma = db_amp(db);
        } else if (!strcmp(a, "--tone")) {
            NEED();
            double hz, db;
            if (c.ntones >= CHANSIM_MAX_TONES || !parse_pair(v, &hz, &db)) {
                usage();
                return 2;
            }
            c.tone_hz[c.ntones] = hz;
            c.tone_amp[c.ntones++] = db_amp(db) * sqrt(2.0);
        } else if (!strcmp(a, "--bandpass")) {
            NEED();
            double lo, hi;
            if (!parse_pair(v, &lo, &hi) || lo <= 0 || hi <= lo || hi >= c.rate / 2.0) {
                usage();
                return 2;
            }
            c.bandpass = 1;
            biquad_set(&c.bq[0], 1, lo, c.rate);
            biquad_set(&c.bq[1], 1, lo, c.rate);
            biquad_set(&c.bq[2], 0, hi, c.rate);
            biquad_set(&c.bq[3], 0, hi, c.rate);
        } else if (!strcmp(a, "--clip")) {
            NEED();
            c.clip = db_amp(atof(v));
        } else {
            usage();
            return 2;
        }
    }
    if (c.rate < 8000.0 || c.paths < 0 || c.paths > CHANSIM_MAX_PATHS) {
        usage();
        return 2;
    }
    for (int p = 0; p < c.paths; p++) {
        c.delay[p] = (int) (delay_ms * c.rate / 1000.0 * (double) p + 0.5);
        if (c.delay[p] >= CHANSIM_HISTORY) {
            usage();
            return 2;
        }
    }
    chan_start(&c);

    unsigned char in[4096], out[2 * 4096];
    size_t have = 0;
    for (;;) {
        ssize_t n = read(0, in + have, sizeof in - have);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        have += (size_t) n;
        size_t samples = have / 2;
        size_t bytes = 0;
        for (size_t i = 0; i < samples; i++) {
            int16_t s = (int16_t) (in[2 * i] | (in[2 * i + 1] << 8));
            double y[2];
            int ny = chan_process(&c, (double) s / 32768.0, y);
            for (int k = 0; k < ny; k++) {
                double v = y[k] * 32768.0;
                v = v > 32767.0 ? 32767.0 : (v < -32768.0 ? -32768.0 : v);
                int16_t o = (int16_t) lrint(v);
                out[bytes++] = (unsigned char) (o & 0xff);
                out[bytes++] = (unsigned char) ((o >> 8) & 0xff);
            }
        }
        size_t done = 0;
        while (done < bytes) {
            ssize_t w = write(1, out + done, bytes - done);
            if (w < 0 && errno == EINTR) {
                continue;
            }
            if (w <= 0) {
                return 1;
            }
            done += (size_t) w;
        }
        if (have & 1) {
            in[0] = in[have - 1];
            have = 1;
        } else {
            have = 0;
        }
    }
    return 0;
}
