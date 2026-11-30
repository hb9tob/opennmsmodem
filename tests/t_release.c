/// @file t_release.c
/// @brief t_release: the release helper. A request followed by the end of the program runs the release tool; a normal
///        end, or a stop before the end, does not. A helper started again replaces the previous one, and relative paths
///        are refused.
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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "opennmsmodem_port_system.h"

#define WAIT_MS 5000  // Longest wait for the tool to run.
#define QUIET_MS 1500 // Time given to a tool that must not run.

static int failures;

#define CHECK(c)                                                                                                                                               \
    do {                                                                                                                                                       \
        if (!(c)) {                                                                                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                                                                \
            failures++;                                                                                                                                        \
        }                                                                                                                                                      \
    } while (0)

static char dir[64];
static char tool_a[128], mark_a[128];
static char tool_b[128], mark_b[128];

static void sleep_ms(long ms) {
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

// Writes a tool: a shell script that creates its marker file.
static void write_tool(const char *tool, const char *marker) {
    FILE *f = fopen(tool, "w");
    CHECK(f != NULL);
    if (!f)
        return;
    fprintf(f, "#!/bin/sh\n: > %s\n", marker);
    fclose(f);
    CHECK(chmod(tool, 0755) == 0);
}

static int exists(const char *path) {
    return access(path, F_OK) == 0;
}

// Waits until the marker appears, within WAIT_MS.
static int appears(const char *marker) {
    for (long t = 0; t < WAIT_MS; t += 20) {
        if (exists(marker))
            return 1;
        sleep_ms(20);
    }
    return 0;
}

// Runs a child that plays the program: it starts the helper for tool, then does the action and ends. The action is
// 'R' for a request, 'S' for a stop (after which no child process may be left to collect), or 0 for none.
static void program(const char *tool, char action) {
    pid_t p = fork();
    CHECK(p >= 0);
    if (p == 0) {
        if (opennmsmodem_system_helper_start(tool) != 0)
            _exit(2);
        if (action == 'R')
            opennmsmodem_system_helper_request();
        else if (action == 'S') {
            opennmsmodem_system_helper_stop();
            if (waitpid(-1, NULL, WNOHANG) != -1 || errno != ECHILD)
                _exit(3);
        }
        _exit(0);
    }
    if (p < 0)
        return;
    int st = 0;
    CHECK(waitpid(p, &st, 0) == p);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

// A request and the end of the program run the tool.
static void request_runs_tool(void) {
    unlink(mark_a);
    program(tool_a, 'R');
    CHECK(appears(mark_a));
    unlink(mark_a);
}

// A normal end, with or without a stop before it, does not run the tool.
static void normal_end_does_not(void) {
    unlink(mark_a);
    program(tool_a, 'S');
    sleep_ms(QUIET_MS);
    CHECK(!exists(mark_a));
    program(tool_a, 0);
    sleep_ms(QUIET_MS);
    CHECK(!exists(mark_a));
}

// The helper started last is the one that runs; the earlier one is stopped and runs nothing.
static void newest_helper_runs(void) {
    unlink(mark_a);
    unlink(mark_b);
    pid_t p = fork();
    CHECK(p >= 0);
    if (p == 0) {
        if (opennmsmodem_system_helper_start(tool_a) != 0)
            _exit(2);
        if (opennmsmodem_system_helper_start(tool_b) != 0)
            _exit(2);
        opennmsmodem_system_helper_request();
        _exit(0);
    }
    if (p < 0)
        return;
    int st = 0;
    CHECK(waitpid(p, &st, 0) == p);
    CHECK(appears(mark_b));
    sleep_ms(QUIET_MS);
    CHECK(!exists(mark_a));
    unlink(mark_b);
}

// A relative path is refused and no helper is started; an empty tool starts nothing. A request with no helper is a no-op.
static void refusals(void) {
    errno = 0;
    CHECK(opennmsmodem_system_helper_start("tool.sh") == -1 && errno == EINVAL);
    CHECK(opennmsmodem_system_helper_start(NULL) == 0);
    CHECK(opennmsmodem_system_helper_start("") == 0);
    opennmsmodem_system_helper_request();
    opennmsmodem_system_helper_stop();
}

static void cleanup(void) {
    unlink(tool_a);
    unlink(mark_a);
    unlink(tool_b);
    unlink(mark_b);
    rmdir(dir);
}

int main(void) {
    char tmpl[] = "/tmp/t_releaseXXXXXX";
    if (!mkdtemp(tmpl)) {
        printf("FAIL: mkdtemp: %s\n", strerror(errno));
        return 1;
    }
    strcpy(dir, tmpl);
    snprintf(tool_a, sizeof tool_a, "%s/tool_a.sh", dir);
    snprintf(mark_a, sizeof mark_a, "%s/released_a", dir);
    snprintf(tool_b, sizeof tool_b, "%s/tool_b.sh", dir);
    snprintf(mark_b, sizeof mark_b, "%s/released_b", dir);
    write_tool(tool_a, mark_a);
    write_tool(tool_b, mark_b);
    refusals();
    request_runs_tool();
    normal_end_does_not();
    newest_helper_runs();
    cleanup();
    printf("%s\n", failures ? "FAIL" : "pass");
    return failures ? 1 : 0;
}
