/// @file t_ptt.c
/// @brief t_ptt: the PTT drivers. VOX drives no line; the mock records every
/// keying in order, calls the driver only on a
///        change, releases the line when it is freed and refuses what a --ptt
///        value must not be.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mem.h"
#include "ptt.h"

static int failures;

#define CHECK(c)                                                                                                                                               \
    do {                                                                                                                                                       \
        if (!(c)) {                                                                                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                                                                \
            failures++;                                                                                                                                        \
        }                                                                                                                                                      \
    } while (0)

// Reads the whole record file into b.
static size_t slurp(const char *path, char *b, size_t cap) {
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, b, cap - 1);
    close(fd);
    b[n > 0 ? n : 0] = 0;
    return n > 0 ? (size_t) n : 0;
}

int main(void) {
    mm_mem_install();
    char err[OPENNMSMODEM_PTT_ERR] = "";

    // Values: known drivers only, and only mock and later hardware drivers drive
    // a line.
    CHECK(opennmsmodem_ptt_known("vox", err));
    CHECK(opennmsmodem_ptt_known("mock", err));
    CHECK(opennmsmodem_ptt_known("mock:/tmp/x", err));
    CHECK(!opennmsmodem_ptt_known("serial", err) && strstr(err, "expected vox or mock"));
    CHECK(!opennmsmodem_ptt_known("", err));
    CHECK(!opennmsmodem_ptt_spec_line("vox") && opennmsmodem_ptt_spec_line("mock:f") && !opennmsmodem_ptt_spec_line("nope"));

    // VOX: opens, takes no argument, follows the state without driving anything.
    CHECK(!opennmsmodem_ptt_open("vox:1", err));
    opennmsmodem_ptt *v = opennmsmodem_ptt_open("vox", err);
    CHECK(v != NULL);
    CHECK(opennmsmodem_ptt_set(v, true, err));
    opennmsmodem_ptt_free(v);

    // Mock with a file: one record per change, none for a repeated state, and a
    // release when the line is freed.
    char path[] = "/tmp/t_ptt_XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    char spec[64];
    snprintf(spec, sizeof spec, "mock:%s", path);
    opennmsmodem_ptt *m = opennmsmodem_ptt_open(spec, err);
    CHECK(m != NULL);
    CHECK(opennmsmodem_ptt_set(m, false, err));
    CHECK(opennmsmodem_ptt_set(m, true, err) && opennmsmodem_ptt_set(m, true, err));
    CHECK(opennmsmodem_ptt_set(m, false, err));
    CHECK(opennmsmodem_ptt_set(m, true, err));
    opennmsmodem_ptt_free(m); // still keyed: the free releases it
    char b[512];
    slurp(path, b, sizeof b);
    int lines = 0, keys = 0, unkeys = 0;
    for (const char *p = b; *p; p++)
        lines += *p == '\n';
    for (const char *p = b; (p = strstr(p, "KEY")); p += 3) {
        if (p > b && p[-1] == 'N')
            unkeys++;
        else
            keys++;
    }
    CHECK(lines == 4 && keys == 2 && unkeys == 2);
    const char *last = strrchr(b, '\n');
    CHECK(last && last > b);
    char *second_last = NULL;
    for (char *p = b; p < last; p++)
        if (*p == '\n')
            second_last = p;
    CHECK(second_last && strstr(second_last, "UNKEY"));

    // Mock with a file that cannot be created, and with a symbolic link.
    CHECK(!opennmsmodem_ptt_open("mock:/nonexistent_dir/x", err) && strstr(err, "mock:/nonexistent_dir/x"));
#ifndef OPENNMSMODEM_TEST_SYSTEM_EXAMPLE // The example system port cannot
                                         // refuse a link.
    char link[] = "/tmp/t_ptt_link_XXXXXX";
    int lfd = mkstemp(link);
    close(lfd);
    unlink(link);
    CHECK(symlink(path, link) == 0);
    snprintf(spec, sizeof spec, "mock:%s", link);
    CHECK(!opennmsmodem_ptt_open(spec, err) && strstr(err, "symbolic links"));
    unlink(link);
#endif
    unlink(path);

    // Mock without a file reports through the log: it opens and follows the
    // state.
    opennmsmodem_ptt *n = opennmsmodem_ptt_open("mock", err);
    CHECK(n && opennmsmodem_ptt_set(n, true, err));
    opennmsmodem_ptt_free(n);
    opennmsmodem_ptt_free(NULL);

    printf("t_ptt: %s\n", failures ? "FAIL" : "ok");
    return failures ? 1 : 0;
}
