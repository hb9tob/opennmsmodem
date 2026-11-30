/// @file helper_linux.c
/// @brief Linux release helper: a process forked in advance that runs the release tool once opennmsmodem has ended. When the
///        normal shutdown cannot finish, a signal handler may not create a process safely (fork() there would run the
///        pthread_atfork() handlers while another thread may hold a lock), so the helper waits on a pipe and a request is
///        one async-signal-safe byte written to it; the helper then waits until the program has ended and runs the tool.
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
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "opennmsmodem_port_system.h"

#define RESET_WAIT_STEPS 100    // The helper polls this many times for the end of the program...
#define RESET_WAIT_NS 20000000L // ... at this interval (2 s in all).
#define REAP_STEPS 100          // A helper without a request is collected by polling this many times...
#define REAP_NS 10000000L       // ... at this interval (1 s in all).
#define REQUEST_BYTE 'R'
#define TOOL_CAP 4096

// Write end of the pipe while a helper runs, -1 otherwise. The signal handler reads it, hence sig_atomic_t.
static volatile sig_atomic_t request_fd = -1;

// Process ID of the running helper, -1 when none. Used from normal context only.
static pid_t helper_pid = -1;

// Set once a request has been written for the running helper. The signal handlers write the request, hence sig_atomic_t.
static volatile sig_atomic_t requested;

// Prepared before the helper is forked, so the helper only has to call execv().
static char tool_path[TOOL_CAP];
static char *tool_argv[2];

// PID of the program, the parent of the helper. The helper compares its parent with it to see that the program is gone.
static pid_t owner_pid;

// Runs in the helper process, right after fork(). It makes only async-signal-safe calls and never returns.
static void helper_child(int rfd) {
    request_fd = -1;
    static const int ignored[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGALRM};
    for (size_t i = 0; i < sizeof ignored / sizeof *ignored; i++)
        signal(ignored[i], SIG_IGN);
    for (;;) {
        char c;
        ssize_t r = read(rfd, &c, 1);
        if (r < 0 && errno == EINTR)
            continue;
        if (r > 0)
            break; // A request arrived.
        _exit(0);  // The pipe closed without a request: the program ended normally.
    }
    struct timespec t = {0, RESET_WAIT_NS};
    for (int i = 0; i < RESET_WAIT_STEPS && getppid() == owner_pid; i++)
        nanosleep(&t, NULL);
    // The tool starts with the default dispositions, as it would if the program had run it directly.
    for (size_t i = 0; i < sizeof ignored / sizeof *ignored; i++)
        signal(ignored[i], SIG_DFL);
    execv(tool_argv[0], tool_argv);
    _exit(127);
}

// Collects the ended helper, so it does not stay a zombie. A helper without a request exits as soon as its pipe closes, so
// it is polled for a moment. A helper that has a request waits for the program to end and then runs the tool: it is only
// collected if it has already ended, and is otherwise left to be adopted when the program ends.
static void reap_helper(void) {
    pid_t pid = helper_pid;
    helper_pid = -1;
    if (pid <= 0)
        return;
    int steps = requested ? 1 : REAP_STEPS;
    struct timespec t = {0, REAP_NS};
    for (int i = 0; i < steps; i++) {
        pid_t r = waitpid(pid, NULL, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR))
            return;
        if (i + 1 < steps)
            nanosleep(&t, NULL);
    }
}

void opennmsmodem_system_helper_stop(void) {
    int fd = request_fd;
    request_fd = -1;
    if (fd >= 0)
        close(fd);
    reap_helper();
}

int opennmsmodem_system_helper_start(const char *tool) {
    opennmsmodem_system_helper_stop();
    if (!tool || !*tool)
        return 0;
    // execv() does not search PATH: a relative name would be run from the working directory, so it is refused.
    if (!opennmsmodem_system_path_absolute(tool) || strlen(tool) >= sizeof tool_path) {
        errno = EINVAL;
        return -1;
    }
    memcpy(tool_path, tool, strlen(tool) + 1);
    tool_argv[0] = tool_path;
    tool_argv[1] = NULL;
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0)
        return -1;
    owner_pid = getpid();
    // A request written to a pipe whose reader is gone must fail with EPIPE, not end the program.
    signal(SIGPIPE, SIG_IGN);
    pid_t c = fork();
    if (c < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (c == 0) {
        close(p[1]);
        helper_child(p[0]);
    }
    close(p[0]);
    request_fd = p[1];
    helper_pid = c;
    requested = 0;
    return 0;
}

void opennmsmodem_system_helper_request(void) {
    int fd = request_fd;
    if (fd < 0)
        return;
    int saved = errno;
    char c = REQUEST_BYTE;
    ssize_t r = write(fd, &c, 1);
    (void) r;
    requested = 1;
    errno = saved;
}
