/// @file log.c
/// @brief Console and log-file output with UTC time stamps, written by a logger thread so that no caller blocks on
///        stderr or on the file.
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

#include "log.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "host.h"
#include "opennmsmodem_common.h"
#include "opennmsmodem_port_system.h"

#define LOG_RING 256  // Lines queued for the logger thread.
#define LOG_TEXT 1100 // Prefix and message of one line.

typedef struct {
    bool console;
    int64_t sec; // Wall-clock time of the line: seconds since 1970 and microseconds.
    int32_t usec;
    char text[LOG_TEXT];
} entry;

static const char *prog = "opennmsmodem";
static bool quiet_mode;
static atomic_bool file_on;

// Ring and logger thread state, under mu.
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static entry ring[LOG_RING];
static size_t head, count;
static unsigned long long dropped;
static bool running, stopping;
static pthread_t thread;

// Log file, used by the logger thread (or by the caller while no thread runs), under file_mu.
static pthread_mutex_t file_mu = PTHREAD_MUTEX_INITIALIZER;
static FILE *log_file;
static char *log_path;
static long long log_bytes;

static void host_log(const char *line) {
    opennmsmodem_say("%s", line);
}

// Opens the log file for appending (see opennmsmodem_system_fopen_private(): a symbolic link in the last component is
// refused with ELOOP). A missing file is created readable by the owner and the group only, because the log holds the
// addresses of the clients. When size is not NULL it receives the current length of the file. Returns NULL with errno set
// on error.
static FILE *open_log_file(const char *path, long long *size) {
    return opennmsmodem_system_fopen_private(path, OPENNMSMODEM_SYSTEM_FILE_APPEND, size);
}

// Keeps the log file below OPENNMSMODEM_LOG_MAX_BYTES: the full file becomes "<path>.1" (replacing an older one). Neither the log
// file nor "<path>.1" may be a symbolic link: if one is, the file is not renamed and logging to the file stops. Logging
// to the file also stops when the rename fails, so the file never grows past the limit. The new file is opened without
// following a symbolic link, which also covers a link created after the check.
static void rotate(void) {
    if (!log_path || log_bytes < OPENNMSMODEM_LOG_MAX_BYTES)
        return;
    size_t n = strlen(log_path) + 3;
    char *old = malloc(n);
    if (!old)
        return;
    snprintf(old, n, "%s.1", log_path);
    fclose(log_file);
    log_file = NULL;
    log_bytes = 0;
    if (opennmsmodem_system_is_link(log_path) || opennmsmodem_system_is_link(old)) {
        fprintf(stderr, "%s: log file %s or %s is a symbolic link or cannot be examined: not rotated, file logging stopped\n", prog, log_path, old);
    } else if (opennmsmodem_system_replace(log_path, old) != 0) {
        fprintf(stderr, "%s: cannot rename log file %s to %s: %s: not rotated, file logging stopped\n", prog, log_path, old, strerror(errno));
    } else {
        log_file = open_log_file(log_path, &log_bytes);
    }
    free(old);
    if (!log_file)
        atomic_store(&file_on, false);
}

static void emit(const entry *e) {
    if (e->console)
        fprintf(stderr, "%s\n", e->text);
    pthread_mutex_lock(&file_mu);
    if (log_file) {
        struct tm tm;
        opennmsmodem_system_gmtime(e->sec, &tm);
        int w = fprintf(log_file, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ %s\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec,
                        (int) (e->usec / 1000), e->text);
        fflush(log_file);
        if (w > 0)
            log_bytes += w;
        rotate();
    }
    pthread_mutex_unlock(&file_mu);
}

static void *logger(void *arg) {
    (void) arg;
    pthread_mutex_lock(&mu);
    for (;;) {
        while (!count && !dropped && !stopping)
            pthread_cond_wait(&cv, &mu);
        if (!count && !dropped)
            break;
        unsigned long long lost = dropped;
        dropped = 0;
        entry e;
        bool have = count > 0;
        if (have) {
            e = ring[head];
            head = (head + 1) % LOG_RING;
            count--;
        }
        pthread_mutex_unlock(&mu);
        if (lost) {
            entry d;
            d.console = true;
            opennmsmodem_system_wall(&d.sec, &d.usec);
            snprintf(d.text, sizeof d.text, "%s: %llu log lines dropped (output was too slow)", prog, lost);
            emit(&d);
        }
        if (have)
            emit(&e);
        pthread_mutex_lock(&mu);
    }
    pthread_mutex_unlock(&mu);
    return NULL;
}

void opennmsmodem_log_init(const char *name, bool quiet) {
    prog = name;
    quiet_mode = quiet;
    opennmsmodem_host_set_log(host_log);
    // Called once by the main thread before any other thread exists: the audio loop logs through this mutex, so it
    // gets priority inheritance.
    if (!running)
        opennmsmodem_mutex_init_pi(&mu);
    pthread_mutex_lock(&mu);
    if (!running) {
        stopping = false;
        running = opennmsmodem_thread_create(&thread, OPENNMSMODEM_THREAD_STACK_SMALL, logger, NULL) == 0;
    }
    pthread_mutex_unlock(&mu);
}

void opennmsmodem_log_close(void) {
    pthread_mutex_lock(&mu);
    bool was = running;
    stopping = true;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mu);
    if (was)
        pthread_join(thread, NULL);
    pthread_mutex_lock(&mu);
    running = false;
    pthread_mutex_unlock(&mu);
    pthread_mutex_lock(&file_mu);
    if (log_file)
        fclose(log_file);
    log_file = NULL;
    free(log_path);
    log_path = NULL;
    atomic_store(&file_on, false);
    pthread_mutex_unlock(&file_mu);
}

bool opennmsmodem_log_open(const char *path) {
    long long size = 0;
    FILE *f = open_log_file(path, &size);
    if (!f)
        return false;
    char *p = strdup(path);
    if (!p) {
        fclose(f);
        errno = ENOMEM;
        return false;
    }
    pthread_mutex_lock(&file_mu);
    if (log_file)
        fclose(log_file);
    free(log_path);
    log_file = f;
    log_path = p;
    log_bytes = size;
    atomic_store(&file_on, true);
    pthread_mutex_unlock(&file_mu);
    return true;
}

bool opennmsmodem_log_to_file(void) {
    return atomic_load(&file_on);
}

static void vline(bool console, const char *prefix, const char *fmt, va_list ap) {
    char msg[1024];
    vsnprintf(msg, sizeof msg, fmt, ap);
    bool file = atomic_load(&file_on);
    if (!console && !file)
        return;
    entry e;
    e.console = console;
    opennmsmodem_system_wall(&e.sec, &e.usec);
    snprintf(e.text, sizeof e.text, "%s%s", prefix, msg);
    pthread_mutex_lock(&mu);
    if (running && !stopping) {
        if (count < LOG_RING) {
            ring[(head + count) % LOG_RING] = e;
            count++;
        } else {
            dropped++;
        }
        pthread_cond_signal(&cv);
        pthread_mutex_unlock(&mu);
        return;
    }
    pthread_mutex_unlock(&mu);
    emit(&e);
}

void opennmsmodem_log_line(bool console, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vline(console, "", fmt, ap);
    va_end(ap);
}

static void prefixed(bool console, const char *fmt, va_list ap) {
    char p[64];
    snprintf(p, sizeof p, "%s: ", prog);
    vline(console, p, fmt, ap);
}

void opennmsmodem_say(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    prefixed(true, fmt, ap);
    va_end(ap);
}

void opennmsmodem_info(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    prefixed(!quiet_mode, fmt, ap);
    va_end(ap);
}

void opennmsmodem_note(const char *fmt, ...) {
    if (!atomic_load(&file_on))
        return;
    va_list ap;
    va_start(ap, fmt);
    prefixed(false, fmt, ap);
    va_end(ap);
}
