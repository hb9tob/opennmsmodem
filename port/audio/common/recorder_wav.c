/// @file recorder_wav.c
/// @brief Capture recorder shared by the audio ports that have a file system: a 3-channel WAV file written by a thread of its own.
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

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_port_common.h"
#include "opennmsmodem_common.h"
#include "opennmsmodem_port_system.h"

// Recorder: the audio thread fills a ring of interleaved blocks, the writer thread appends them to the WAV file.

#define REC_CHANNELS 3
#define REC_BLOCKS (OPENNMSMODEM_AUDIO_RATE / OPENNMSMODEM_AUDIO_BLOCK * 5 / 2)
#define REC_LIMIT (0xFFFFFFFFu - 36u)

typedef struct {
    int16_t pcm[OPENNMSMODEM_AUDIO_BLOCK * REC_CHANNELS];
    size_t n;
} rec_block;

struct opennmsmodem_recorder {
    FILE *f;
    char *path;
    rec_block *ring;
    size_t head, count;
    bool closing, failed;
    int error; // errno of the first write error, 0 when none.
    uint32_t bytes;
    uint64_t samples, dropped;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t thread;
};

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t) v;
    p[1] = (uint8_t) (v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t) (v >> (8 * i));
}

static bool wav_header(FILE *f) {
    uint8_t h[44];
    memcpy(h, "RIFF\xff\xff\xff\xffWAVEfmt \x10\0\0\0\x01\0", 22);
    put16(h + 22, REC_CHANNELS);
    put32(h + 24, OPENNMSMODEM_AUDIO_RATE);
    put32(h + 28, OPENNMSMODEM_AUDIO_RATE * REC_CHANNELS * 2);
    put16(h + 32, REC_CHANNELS * 2);
    put16(h + 34, 16);
    memcpy(h + 36, "data\xff\xff\xff\xff", 8);
    return fwrite(h, 1, sizeof h, f) == sizeof h;
}

static bool wav_finish(opennmsmodem_recorder *r) {
    uint8_t b[4];
    bool ok = fflush(r->f) == 0;
    put32(b, 36u + r->bytes);
    ok = ok && fseek(r->f, 4, SEEK_SET) == 0 && fwrite(b, 1, 4, r->f) == 4;
    put32(b, r->bytes);
    ok = ok && fseek(r->f, 40, SEEK_SET) == 0 && fwrite(b, 1, 4, r->f) == 4;
    return fclose(r->f) == 0 && ok;
}

static void *rec_main(void *arg) {
    opennmsmodem_recorder *r = arg;
    uint8_t le[OPENNMSMODEM_AUDIO_BLOCK * REC_CHANNELS * 2];
    pthread_mutex_lock(&r->mu);
    for (;;) {
        while (!r->count && !r->closing)
            pthread_cond_wait(&r->cv, &r->mu);
        if (!r->count)
            break;
        rec_block b = r->ring[r->head];
        r->head = (r->head + 1) % REC_BLOCKS;
        r->count--;
        bool ok = !r->failed; // read under the lock, like every other access to failed
        pthread_mutex_unlock(&r->mu);
        size_t bytes = b.n * REC_CHANNELS * 2;
        if (ok && (uint64_t) r->bytes + bytes > REC_LIMIT) {
            opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_SAY, "record: %s is full at 4 GB, recording stopped", r->path);
            ok = false;
        }
        if (ok) {
            for (size_t i = 0; i < b.n * REC_CHANNELS; i++)
                put16(le + 2 * i, (uint16_t) b.pcm[i]);
            if (fwrite(le, 1, bytes, r->f) != bytes) {
                int e = errno ? errno : EIO;
                opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_SAY, "record: %s: %s, recording stopped", r->path, strerror(e));
                if (!r->error)
                    r->error = e;
                ok = false;
            } else {
                r->bytes += (uint32_t) bytes;
                r->samples += b.n;
            }
        }
        pthread_mutex_lock(&r->mu);
        r->failed = !ok;
    }
    pthread_mutex_unlock(&r->mu);
    return NULL;
}

// Opens the WAV file for writing through the system port, which refuses a symbolic link in the last path component (errno
// ELOOP) and keeps child processes from inheriting the file. The header is rewritten when the recording ends, so the file is
// not opened for appending.
static FILE *open_wav_file(const char *path) {
    return opennmsmodem_system_fopen_private(path, OPENNMSMODEM_SYSTEM_FILE_SHARED, NULL);
}

opennmsmodem_recorder *opennmsmodem_recorder_open(const char *path, char *err) {
    FILE *f = open_wav_file(path);
    if (!f) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "%s: %s%s", path, strerror(errno), errno == ELOOP ? " (symbolic links are refused)" : "");
        return NULL;
    }
    if (!wav_header(f)) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "%s: %s", path, strerror(errno));
        fclose(f);
        return NULL;
    }
    opennmsmodem_recorder *r = calloc(1, sizeof *r);
    if (!r)
        abort();
    r->f = f;
    r->path = strdup(path);
    r->ring = calloc(REC_BLOCKS, sizeof *r->ring);
    if (!r->path || !r->ring)
        abort();
    opennmsmodem_mutex_init_pi(&r->mu);
    pthread_cond_init(&r->cv, NULL);
    if (opennmsmodem_thread_create(&r->thread, OPENNMSMODEM_THREAD_STACK_SMALL, rec_main, r)) {
        snprintf(err, OPENNMSMODEM_AUDIO_ERR, "%s: cannot start the writer thread", path);
        pthread_mutex_destroy(&r->mu);
        pthread_cond_destroy(&r->cv);
        fclose(f);
        free(r->ring);
        free(r->path);
        free(r);
        return NULL;
    }
    return r;
}

void opennmsmodem_recorder_push(opennmsmodem_recorder *r, const double *rx, const double *tx, size_t n, uint8_t flags) {
    if (n > OPENNMSMODEM_AUDIO_BLOCK)
        n = OPENNMSMODEM_AUDIO_BLOCK;
    // The block is converted before the lock is taken, so the writer thread never waits on the conversion.
    rec_block blk;
    int16_t p = (int16_t) (flags << 8);
    for (size_t i = 0; i < n; i++) {
        blk.pcm[3 * i] = opennmsmodem_audio_quantize(rx[i]);
        blk.pcm[3 * i + 1] = opennmsmodem_audio_quantize(tx[i]);
        blk.pcm[3 * i + 2] = p;
    }
    blk.n = n;
    pthread_mutex_lock(&r->mu);
    if (r->failed) {
        pthread_mutex_unlock(&r->mu);
        return;
    }
    if (r->count == REC_BLOCKS) {
        uint64_t d = ++r->dropped;
        pthread_mutex_unlock(&r->mu);
        if ((d & (d - 1)) == 0)
            opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_SAY, "record: writer is behind, %llu blocks dropped", (unsigned long long) d);
        return;
    }
    rec_block *b = &r->ring[(r->head + r->count) % REC_BLOCKS];
    memcpy(b->pcm, blk.pcm, n * REC_CHANNELS * sizeof *blk.pcm);
    b->n = n;
    r->count++;
    pthread_cond_signal(&r->cv);
    pthread_mutex_unlock(&r->mu);
}

void opennmsmodem_recorder_close(opennmsmodem_recorder *r) {
    if (!r)
        return;
    pthread_mutex_lock(&r->mu);
    r->closing = true;
    pthread_cond_signal(&r->cv);
    pthread_mutex_unlock(&r->mu);
    pthread_join(r->thread, NULL);
    errno = 0;
    bool finished = wav_finish(r);
    int e = errno;
    if (finished && !r->error)
        opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_SAY, "record: %llu samples in %s", (unsigned long long) r->samples, r->path);
    else
        opennmsmodem_audio_port_log(OPENNMSMODEM_AUDIO_LOG_SAY, "record: %s: %s (%llu samples recorded)", r->path,
                                    strerror(r->error ? r->error
                                             : e      ? e
                                                      : EIO),
                                    (unsigned long long) r->samples);
    pthread_mutex_destroy(&r->mu);
    pthread_cond_destroy(&r->cv);
    free(r->ring);
    free(r->path);
    free(r);
}
