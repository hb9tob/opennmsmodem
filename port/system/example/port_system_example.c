/// @file port_system_example.c
/// @brief Example system port: the whole contract of port/system/opennmsmodem_port_system.h written with the C11 standard
///        library only. It is a template for a new platform: every function says what it does here and what a real port
///        does there. It builds and runs wherever a hosted C11 library exists, but it has no real-time scheduling, no
///        single-instance lock and no release helper.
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
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "opennmsmodem_port_system.h"

// ---------------------------------------------------------------------------------------------------------------------
// Clocks and calendar

void opennmsmodem_system_init(void) {
    // A real port records here what it needs later (the parent process, the console code page, a timer resolution).
}

// C11 has no monotonic clock. timespec_get() reads the wall clock: it is the only portable source, so a step of the clock
// moves this time. A real port uses the monotonic clock of the system.
int64_t opennmsmodem_system_mono_ns(void) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (int64_t) t.tv_sec * 1000000000LL + t.tv_nsec;
}

double opennmsmodem_system_cpu_seconds(void) {
    return (double) clock() / (double) CLOCKS_PER_SEC;
}

void opennmsmodem_system_wall(int64_t *sec, int32_t *usec) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    *sec = (int64_t) t.tv_sec;
    *usec = (int32_t) (t.tv_nsec / 1000);
}

// gmtime() has a static buffer: a real port uses the thread-safe variant of the system.
bool opennmsmodem_system_gmtime(int64_t sec, struct tm *out) {
    time_t t = (time_t) sec;
    const struct tm *r = gmtime(&t);
    if (r)
        *out = *r;
    return r != NULL;
}

// ---------------------------------------------------------------------------------------------------------------------
// Process information

int opennmsmodem_system_cores(void) {
    return 1;
}

unsigned long opennmsmodem_system_pid(void) {
    return 1;
}

bool opennmsmodem_system_privileged(void) {
    return false;
}

long opennmsmodem_system_default_host_account(void) {
    return 0;
}

bool opennmsmodem_system_path_absolute(const char *path) {
    return path && (path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':'));
}

bool opennmsmodem_system_config_path(char *path, size_t cap) {
    (void) path;
    (void) cap;
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Scheduling: none of it exists in C11, so every request reports that it is not available.

static int unavailable(char *err, size_t cap) {
    if (err && cap)
        snprintf(err, cap, "not available on this system");
    return -1;
}

int opennmsmodem_system_set_cpu(int cpu, char *err, size_t cap) {
    (void) cpu;
    return unavailable(err, cap);
}

int opennmsmodem_system_set_rt_priority(int priority, char *err, size_t cap) {
    (void) priority;
    return unavailable(err, cap);
}

int opennmsmodem_system_thread_rt_priority(pthread_t th, int priority) {
    (void) th;
    (void) priority;
    return -1;
}

int opennmsmodem_system_lock_memory(char *note, size_t cap) {
    return unavailable(note, cap);
}

// ---------------------------------------------------------------------------------------------------------------------
// Interruption

static opennmsmodem_system_handlers handlers;

void opennmsmodem_system_write_stderr(const char *text, size_t len) {
    fwrite(text, 1, len, stderr);
    fflush(stderr);
}

// C11 signal() handlers may only call a restricted set of functions; a real port uses the asynchronous notification of its
// system (a signal with a handler stack, a console-control thread).
static void on_stop_signal(int sig) {
    (void) sig;
    if (handlers.stop)
        handlers.stop();
}

static void on_fatal_signal(int sig) {
    const char *name = sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGFPE ? "SIGFPE" : "SIGILL";
    if (handlers.fatal)
        handlers.fatal(name);
    static const char head[] = "opennmsmodem: fatal signal ";
    opennmsmodem_system_write_stderr(head, sizeof head - 1);
    opennmsmodem_system_write_stderr(name, strlen(name));
    opennmsmodem_system_write_stderr("\n", 1);
    signal(sig, SIG_DFL);
    raise(sig);
}

void opennmsmodem_system_trap(const opennmsmodem_system_handlers *h) {
    handlers = *h;
    signal(SIGINT, on_stop_signal);
    signal(SIGTERM, on_stop_signal);
    const int fatal[] = {SIGABRT, SIGSEGV, SIGFPE, SIGILL};
    for (size_t i = 0; i < sizeof fatal / sizeof *fatal; i++)
        signal(fatal[i], on_fatal_signal);
}

// C11 has no timer that interrupts the program: the watchdog is not available here, so a hung shutdown is not ended. A real
// port arms a timer of the system and, when it expires, calls handlers.watchdog and ends the process with status 130.
void opennmsmodem_system_watchdog(unsigned seconds) {
    (void) seconds;
}

void opennmsmodem_system_request_stop(void) {
    raise(SIGINT);
}

// ---------------------------------------------------------------------------------------------------------------------
// Single instance and parent watch

// No lock: any number of instances may run. A real port holds an exclusive lock of the system on the file.
int opennmsmodem_system_instance_lock(const char *path, char *err, size_t cap) {
    (void) path;
    (void) err;
    (void) cap;
    return 0;
}

void opennmsmodem_system_instance_release(void) {
}

bool opennmsmodem_system_parent_watch(char *warn, size_t cap) {
    if (cap)
        snprintf(warn, cap, "the parent process cannot be watched on this system");
    return true;
}

bool opennmsmodem_system_parent_alive(void) {
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Files

// The standard library cannot refuse a link or keep a child process from inheriting the file; a real port opens the file
// with the flags of the system that do.
FILE *opennmsmodem_system_fopen_private(const char *path, opennmsmodem_system_file_mode mode, long long *size) {
    bool append = mode == OPENNMSMODEM_SYSTEM_FILE_APPEND;
    FILE *f = fopen(path, append ? "ab" : "wb");
    if (!f)
        return NULL;
    long long len = 0;
    if (append && fseek(f, 0, SEEK_END) == 0) {
        long at = ftell(f);
        if (at > 0)
            len = at;
    }
    if (size)
        *size = len;
    return f;
}

bool opennmsmodem_system_is_link(const char *path) {
    (void) path;
    return false;
}

// rename() replaces the target on some systems and fails on others: remove it first so the result is the same everywhere.
int opennmsmodem_system_replace(const char *from, const char *to) {
    remove(to);
    return rename(from, to);
}

// ---------------------------------------------------------------------------------------------------------------------
// Release helper: C11 cannot start another process that outlives this one, so no helper exists and a tool is refused.

int opennmsmodem_system_helper_start(const char *tool) {
    if (!tool || !*tool)
        return 0;
    errno = opennmsmodem_system_path_absolute(tool) ? ENOSYS : EINVAL;
    return -1;
}

void opennmsmodem_system_helper_stop(void) {
}

void opennmsmodem_system_helper_request(void) {
}
