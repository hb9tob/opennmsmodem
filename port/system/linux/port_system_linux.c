/// @file port_system_linux.c
/// @brief Linux system port: POSIX clocks, scheduling, signals, the PID-file lock and safe file opening (the contract is
///        port/system/opennmsmodem_port_system.h).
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
#ifdef __GLIBC__
#include <execinfo.h>
#endif
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

#include "opennmsmodem_port_system.h"

#define PATH_CAP 4096
#define ALT_STACK_BYTES (64 * 1024)

// ---------------------------------------------------------------------------------------------------------------------
// Clocks and calendar

int64_t opennmsmodem_system_mono_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t) t.tv_sec * 1000000000LL + t.tv_nsec;
}

double opennmsmodem_system_cpu_seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return (double) t.tv_sec + 1e-9 * (double) t.tv_nsec;
}

void opennmsmodem_system_wall(int64_t *sec, int32_t *usec) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    *sec = (int64_t) t.tv_sec;
    *usec = (int32_t) (t.tv_nsec / 1000);
}

bool opennmsmodem_system_gmtime(int64_t sec, struct tm *out) {
    time_t t = (time_t) sec;
    return gmtime_r(&t, out) != NULL;
}

// ---------------------------------------------------------------------------------------------------------------------
// Process information

static pid_t parent_pid;
static bool parent_watched;

void opennmsmodem_system_init(void) {
    static bool done;
    if (done)
        return;
    done = true;
    parent_pid = getppid();
}

int opennmsmodem_system_cores(void) {
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof set, &set) == 0 && CPU_COUNT(&set) > 0)
        return CPU_COUNT(&set);
    long c = sysconf(_SC_NPROCESSORS_ONLN);
    return c > 0 ? (int) c : 1;
}

unsigned long opennmsmodem_system_pid(void) {
    return (unsigned long) getpid();
}

bool opennmsmodem_system_privileged(void) {
    return geteuid() == 0;
}

long opennmsmodem_system_default_host_account(void) {
    const char *s = getenv("SUDO_UID");
    if (geteuid() == 0 && s && *s) {
        char *end;
        errno = 0;
        long v = strtol(s, &end, 10);
        if (!*end && !errno && v >= 0)
            return v;
    }
    return (long) getuid();
}

bool opennmsmodem_system_path_absolute(const char *path) {
    return path && path[0] == '/';
}

// The configuration file of the invoking user (XDG_CONFIG_HOME or HOME), when it exists. Never used as root: HOME and
// XDG_CONFIG_HOME can name a folder that an ordinary user controls.
bool opennmsmodem_system_config_path(char *path, size_t cap) {
    if (geteuid() == 0)
        return false;
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    int n;
    if (x && *x)
        n = snprintf(path, cap, "%s/opennmsmodem/opennmsmodem.conf", x);
    else if (h)
        n = snprintf(path, cap, "%s/.config/opennmsmodem/opennmsmodem.conf", h);
    else
        return false;
    return n > 0 && (size_t) n < cap && access(path, F_OK) == 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Scheduling

static void say_errno(char *err, size_t cap) {
    if (err && cap)
        snprintf(err, cap, "%s", strerror(errno));
}

int opennmsmodem_system_set_cpu(int cpu, char *err, size_t cap) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    if (sched_setaffinity(0, sizeof set, &set)) {
        say_errno(err, cap);
        return -1;
    }
    return 0;
}

int opennmsmodem_system_set_rt_priority(int priority, char *err, size_t cap) {
    struct sched_param p = {.sched_priority = priority};
    if (sched_setscheduler(0, SCHED_FIFO, &p)) {
        say_errno(err, cap);
        return -1;
    }
    return 0;
}

int opennmsmodem_system_thread_rt_priority(pthread_t th, int priority) {
    struct sched_param p = {.sched_priority = priority};
    return pthread_setschedparam(th, priority > 0 ? SCHED_FIFO : SCHED_OTHER, &p) == 0 ? 0 : -1;
}

// MCL_FUTURE makes every later allocation count against RLIMIT_MEMLOCK, where it would fail (and abort the modem) once the
// limit is reached: with a finite limit only the current memory is locked.
int opennmsmodem_system_lock_memory(char *note, size_t cap) {
    struct rlimit rl;
    bool unlimited = geteuid() == 0 || (getrlimit(RLIMIT_MEMLOCK, &rl) == 0 && rl.rlim_cur == RLIM_INFINITY);
    int flags = unlimited ? MCL_CURRENT | MCL_FUTURE : MCL_CURRENT;
    if (mlockall(flags)) {
        snprintf(note, cap, "mlockall: %s%s", strerror(errno), unlimited ? "" : " (raise the memlock limit, e.g. in /etc/security/limits.conf)");
        return -1;
    }
    if (!unlimited) {
        snprintf(note, cap, "memlock limit is %llu KiB: only the memory allocated so far is locked", (unsigned long long) (rl.rlim_cur / 1024));
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Interruption

static opennmsmodem_system_handlers handlers;

void opennmsmodem_system_write_stderr(const char *text, size_t len) {
    ssize_t r = write(STDERR_FILENO, text, len);
    (void) r;
}

void opennmsmodem_system_watchdog(unsigned seconds) {
    alarm(seconds);
}

void opennmsmodem_system_request_stop(void) {
    raise(SIGINT);
}

static void on_signal(int sig) {
    if (sig == SIGALRM) {
        if (handlers.watchdog)
            handlers.watchdog();
        _exit(130);
    }
    if (handlers.stop)
        handlers.stop();
}

// Writes the cause and the call chain to stderr: only the async-signal-safe write() and the backtrace functions, whose
// library was loaded by opennmsmodem_system_trap().
static void on_fatal(int sig) {
    const char *name = sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGBUS ? "SIGBUS" : sig == SIGFPE ? "SIGFPE" : "SIGILL";
    if (handlers.fatal)
        handlers.fatal(name);
    static const char head[] = "opennmsmodem: fatal signal ";
    opennmsmodem_system_write_stderr(head, sizeof head - 1);
    opennmsmodem_system_write_stderr(name, strlen(name));
    opennmsmodem_system_write_stderr("\n", 1);
#ifdef __GLIBC__
    void *frames[32];
    int n = backtrace(frames, 32);
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
#endif
    raise(sig);
}

void opennmsmodem_system_trap(const opennmsmodem_system_handlers *h) {
    handlers = *h;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    const int sigs[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGALRM};
    for (size_t i = 0; i < sizeof sigs / sizeof *sigs; i++)
        sigaction(sigs[i], &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
#ifdef __GLIBC__
    // The first backtrace() call loads its helper library, which a signal handler must not do.
    void *warm[1];
    (void) backtrace(warm, 1);
#endif
    // The fatal handler runs on its own stack, so it also works after a stack overflow of the main thread.
    static char alt[ALT_STACK_BYTES];
    stack_t st;
    memset(&st, 0, sizeof st);
    st.ss_sp = alt;
    st.ss_size = sizeof alt;
    bool have_alt = sigaltstack(&st, NULL) == 0;
    struct sigaction fa;
    memset(&fa, 0, sizeof fa);
    fa.sa_handler = on_fatal;
    sigemptyset(&fa.sa_mask);
    fa.sa_flags = SA_RESETHAND | (have_alt ? SA_ONSTACK : 0);
    const int fatal[] = {SIGABRT, SIGSEGV, SIGBUS, SIGFPE, SIGILL};
    for (size_t i = 0; i < sizeof fatal / sizeof *fatal; i++)
        sigaction(fatal[i], &fa, NULL);
}

// ---------------------------------------------------------------------------------------------------------------------
// Single instance and parent watch

// The file stays open with an exclusive flock() for the whole life of the process, so a second instance naming the same
// file cannot take the lock. The lock goes away with the process, even after a crash.
static char pid_path[PATH_CAP];
static volatile int pid_fd = -1; // Descriptor holding the lock, -1 when none.
static char pid_text[32];        // Text written to the file: the process ID and a newline.
static size_t pid_text_len;
static dev_t pid_dev; // Device and inode of the file that was locked.
static ino_t pid_ino;

// Writes all of b at offset 0, retrying after a signal and after a short write.
static bool pid_write_all(int fd, const char *b, size_t n) {
    size_t done = 0;
    while (done < n) {
        ssize_t w = pwrite(fd, b + done, n - done, (off_t) done);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0) {
            if (w == 0)
                errno = EIO;
            return false;
        }
        done += (size_t) w;
    }
    return true;
}

// Opens path without following a symbolic link and locks it. The file may be created by root in a directory that another
// account controls, so only a regular file with a single link is accepted. The lock is taken without waiting; the name
// must still refer to the locked file afterwards, because an instance that is exiting unlinks the file before it drops
// the lock. Returns the descriptor, or -1 with errno set (EWOULDBLOCK when another instance holds the lock).
static int pidfile_lock(const char *path) {
    for (int tries = 0; tries < 5; tries++) {
        int fd = open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (fd < 0)
            return -1;
        struct stat a, b;
        if (fstat(fd, &a) != 0) {
            int e = errno;
            close(fd);
            errno = e;
            return -1;
        }
        if (!S_ISREG(a.st_mode) || a.st_nlink != 1) {
            close(fd);
            errno = EINVAL;
            return -1;
        }
        int r;
        do
            r = flock(fd, LOCK_EX | LOCK_NB);
        while (r != 0 && errno == EINTR);
        if (r != 0) {
            int e = errno;
            close(fd);
            errno = e;
            return -1;
        }
        if (stat(path, &b) == 0 && b.st_dev == a.st_dev && b.st_ino == a.st_ino) {
            pid_dev = a.st_dev;
            pid_ino = a.st_ino;
            return fd;
        }
        close(fd);
    }
    errno = EAGAIN;
    return -1;
}

void opennmsmodem_system_instance_release(void) {
    int fd = pid_fd;
    if (fd < 0)
        return;
    pid_fd = -1;
    char b[sizeof pid_text];
    ssize_t n = pread(fd, b, sizeof b, 0);
    struct stat st;
    if (n == (ssize_t) pid_text_len && !memcmp(b, pid_text, pid_text_len) && stat(pid_path, &st) == 0 && st.st_dev == pid_dev && st.st_ino == pid_ino)
        unlink(pid_path);
    close(fd);
}

static void instance_atexit(void) {
    opennmsmodem_system_instance_release();
}

int opennmsmodem_system_instance_lock(const char *path, char *err, size_t cap) {
    if (strlen(path) >= sizeof pid_path) {
        snprintf(err, cap, "%s", strerror(ENAMETOOLONG));
        return -1;
    }
    int fd = pidfile_lock(path);
    if (fd < 0) {
        if (errno == EWOULDBLOCK)
            return 1;
        say_errno(err, cap);
        return -1;
    }
    int n = snprintf(pid_text, sizeof pid_text, "%ld\n", (long) getpid());
    pid_text_len = (size_t) n;
    if (ftruncate(fd, 0) != 0 || !pid_write_all(fd, pid_text, pid_text_len)) {
        say_errno(err, cap);
        close(fd);
        return -1;
    }
    memcpy(pid_path, path, strlen(path) + 1);
    pid_fd = fd;
    atexit(instance_atexit);
    return 0;
}

// The kernel sends SIGINT when the starting process dies, and opennmsmodem_system_parent_alive() also compares the
// parent's PID, which changes when this process is reparented.
bool opennmsmodem_system_parent_watch(char *warn, size_t cap) {
    parent_watched = true;
    if (cap)
        warn[0] = 0;
#ifdef __linux__
    if (prctl(PR_SET_PDEATHSIG, SIGINT) != 0)
        snprintf(warn, cap, "PR_SET_PDEATHSIG: %s", strerror(errno));
#endif
    // The parent may have ended before the request above took effect.
    return getppid() == parent_pid;
}

bool opennmsmodem_system_parent_alive(void) {
    return !parent_watched || getppid() == parent_pid;
}

// ---------------------------------------------------------------------------------------------------------------------
// Files

// A symbolic link in the last component is refused (open() fails with ELOOP) and the descriptor is not inherited.
FILE *opennmsmodem_system_fopen_private(const char *path, opennmsmodem_system_file_mode mode, long long *size) {
    bool append = mode == OPENNMSMODEM_SYSTEM_FILE_APPEND;
    int flags = O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC | (append ? O_APPEND : O_TRUNC);
    int fd = open(path, flags, append ? 0640 : mode == OPENNMSMODEM_SYSTEM_FILE_SHARED ? 0644 : 0600);
    if (fd < 0)
        return NULL;
    long long len = 0;
    struct stat st;
    if (fstat(fd, &st) == 0 && st.st_size > 0)
        len = st.st_size;
    FILE *f = fdopen(fd, append ? "a" : "w");
    if (!f) {
        int e = errno;
        close(fd);
        errno = e;
        return NULL;
    }
    if (size)
        *size = len;
    return f;
}

bool opennmsmodem_system_is_link(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0)
        return errno != ENOENT;
    return S_ISLNK(st.st_mode);
}

int opennmsmodem_system_replace(const char *from, const char *to) {
    return rename(from, to);
}
