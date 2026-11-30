/// @file t_ptt_port.c
/// @brief t_ptt_port: the drivers of the PTT port that is built. With the Linux port: the grammar of every driver, the serial
/// driver against a device that is not a serial port, the CM108 driver against a FIFO that stands in for the hidraw node
/// (the bytes of the output report are checked), and the rigctld driver against a small server in this program (the commands,
/// the answers, an error answer and a lost connection). With the example port: the register driver and its polarity.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef OPENNMSMODEM_TEST_PTT_LINUX
#include <arpa/inet.h>
#include <netinet/in.h>
#endif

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

// The contract: every driver of the port has a lower-case name, a usage that starts with it, a summary and the three entries.
static void check_table(void) {
    for (size_t i = 0; i < opennmsmodem_ptt_driver_count(); i++) {
        const opennmsmodem_ptt_driver *d = opennmsmodem_ptt_driver_at(i);
        CHECK(d && d->name && d->usage && d->summary && d->open && d->set && d->close);
        if (!d)
            continue;
        CHECK(!strncmp(d->usage, d->name, strlen(d->name)));
        for (const char *c = d->name; *c; c++)
            CHECK((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9'));
        for (size_t j = 0; j < i; j++)
            CHECK(strcmp(opennmsmodem_ptt_driver_at(j)->name, d->name) != 0);
        CHECK(i < 2 || d->line);
    }
    CHECK(opennmsmodem_ptt_driver_at(opennmsmodem_ptt_driver_count()) == NULL);
}

#ifdef OPENNMSMODEM_TEST_PTT_LINUX

// Reads one five-byte output report from the FIFO; false when none is there.
static bool read_report(int fd, uint8_t r[5]) {
    ssize_t n = read(fd, r, 5);
    return n == 5;
}

static void test_cm108(void) {
    char err[OPENNMSMODEM_PTT_ERR];
    char dir[] = "/tmp/t_ptt_port_XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char fifo[128], spec[192];
    snprintf(fifo, sizeof fifo, "%s/hidraw", dir);
    CHECK(mkfifo(fifo, 0600) == 0);
    // The reader is opened first so that the driver can open the FIFO for writing without waiting.
    int rd = open(fifo, O_RDONLY | O_NONBLOCK);
    CHECK(rd >= 0);
    uint8_t r[5];

    // GPIO 3 is the default: pin bit 0x04. Opening writes the released report.
    snprintf(spec, sizeof spec, "cm108:%s", fifo);
    opennmsmodem_ptt *p = opennmsmodem_ptt_open(spec, err);
    CHECK(p != NULL);
    CHECK(read_report(rd, r) && !memcmp(r, (uint8_t[]){0, 0, 0, 4, 0}, 5));
    CHECK(opennmsmodem_ptt_set(p, true, err) && read_report(rd, r) && !memcmp(r, (uint8_t[]){0, 0, 4, 4, 0}, 5));
    CHECK(opennmsmodem_ptt_set(p, false, err) && read_report(rd, r) && !memcmp(r, (uint8_t[]){0, 0, 0, 4, 0}, 5));
    CHECK(opennmsmodem_ptt_set(p, true, err) && read_report(rd, r));
    opennmsmodem_ptt_free(p); // keyed: the free releases it, and close() releases again on its own
    CHECK(read_report(rd, r) && !memcmp(r, (uint8_t[]){0, 0, 0, 4, 0}, 5));
    CHECK(read_report(rd, r) && !memcmp(r, (uint8_t[]){0, 0, 0, 4, 0}, 5));
    CHECK(!read_report(rd, r));

    // Another pin.
    snprintf(spec, sizeof spec, "cm108:%s:1", fifo);
    p = opennmsmodem_ptt_open(spec, err);
    CHECK(p && read_report(rd, r) && !memcmp(r, (uint8_t[]){0, 0, 0, 1, 0}, 5));
    CHECK(opennmsmodem_ptt_set(p, true, err) && read_report(rd, r) && !memcmp(r, (uint8_t[]){0, 0, 1, 1, 0}, 5));
    opennmsmodem_ptt_free(p);
    while (read_report(rd, r))
        ;

    // Refused: a pin out of range, a regular file, a missing node, text that is neither a path nor a USB id, an unknown USB id.
    snprintf(spec, sizeof spec, "cm108:%s:5", fifo);
    CHECK(!opennmsmodem_ptt_open(spec, err) && strstr(err, "GPIO 1 to 4"));
    snprintf(spec, sizeof spec, "cm108:%s:0", fifo);
    CHECK(!opennmsmodem_ptt_open(spec, err));
    char file[128];
    snprintf(file, sizeof file, "%s/plain", dir);
    int fd = open(file, O_CREAT | O_WRONLY, 0600);
    CHECK(fd >= 0);
    close(fd);
    snprintf(spec, sizeof spec, "cm108:%s", file);
    CHECK(!opennmsmodem_ptt_open(spec, err) && strstr(err, "not a HID device node"));
    CHECK(!opennmsmodem_ptt_open("cm108:/nonexistent/hidraw9", err) && strstr(err, "No such file"));
    CHECK(!opennmsmodem_ptt_open("cm108", err) && strstr(err, "expected cm108:"));
    CHECK(!opennmsmodem_ptt_open("cm108:hello", err) && strstr(err, "expected cm108:"));
    CHECK(!opennmsmodem_ptt_open("cm108:0d8c", err) && strstr(err, "expected cm108:"));
    CHECK(!opennmsmodem_ptt_open("cm108:fffe:fffd", err) && strstr(err, "no HID device with the USB id"));
    CHECK(!opennmsmodem_ptt_open("cm108:fffe:fffd:9", err) && strstr(err, "expected cm108:"));

    close(rd);
    unlink(fifo);
    unlink(file);
    rmdir(dir);
}

static void test_serial(void) {
    char err[OPENNMSMODEM_PTT_ERR];
    // A device that is not a serial port: a pseudo-terminal has no modem control lines.
    int m = posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(m >= 0 && grantpt(m) == 0 && unlockpt(m) == 0);
    char spec[160];
    snprintf(spec, sizeof spec, "rts:%s", ptsname(m));
    CHECK(!opennmsmodem_ptt_open(spec, err) && strstr(err, "not a serial port"));
    snprintf(spec, sizeof spec, "dtr:%s:inv", ptsname(m));
    CHECK(!opennmsmodem_ptt_open(spec, err) && strstr(err, "not a serial port"));
    close(m);
    CHECK(!opennmsmodem_ptt_open("rts:/nonexistent/ttyUSB9", err) && strstr(err, "No such file"));
    CHECK(!opennmsmodem_ptt_open("dtr:/dev/null", err) && strstr(err, "not a serial port"));
    CHECK(!opennmsmodem_ptt_open("rts", err) && strstr(err, "expected rts:DEVICE"));
    CHECK(!opennmsmodem_ptt_open("rts:", err) && strstr(err, "expected rts:DEVICE"));
    CHECK(!opennmsmodem_ptt_open("dtr::inv", err) && strstr(err, "expected dtr:DEVICE"));
}

static void test_gpio(void) {
    char err[OPENNMSMODEM_PTT_ERR];
    if (!opennmsmodem_ptt_known("gpio:x:1", err))
        return;
    CHECK(!opennmsmodem_ptt_open("gpio", err) && strstr(err, "expected gpio:CHIP:LINE"));
    CHECK(!opennmsmodem_ptt_open("gpio:gpiochip0", err) && strstr(err, "expected gpio:CHIP:LINE"));
    CHECK(!opennmsmodem_ptt_open("gpio:gpiochip0:x", err) && strstr(err, "expected gpio:CHIP:LINE"));
    CHECK(!opennmsmodem_ptt_open("gpio:gpiochip0:99999", err) && strstr(err, "expected gpio:CHIP:LINE"));
    CHECK(!opennmsmodem_ptt_open("gpio:/nonexistent/gpiochip9:3", err) && strstr(err, "No such file"));
}

// A rigctld stand-in: one client at a time, one answer per line. `reply` is the answer sent to every command ("RPRT 0" by
// default); `commands` collects what was received.
typedef struct {
    int listen_fd;
    pthread_t thread;
    char commands[256];
    char reply[32];
    volatile int hang_up; // When set, the server closes the connection after the next command.
    volatile int silent;  // When set, the server reads commands and does not answer.
} rig_server;

static void *rig_thread(void *arg) {
    rig_server *s = arg;
    for (;;) {
        int c = accept(s->listen_fd, NULL, NULL);
        if (c < 0)
            return NULL;
        char line[64];
        size_t n = 0;
        for (;;) {
            char ch;
            if (read(c, &ch, 1) != 1)
                break;
            line[n++] = ch;
            if (ch != '\n' && n < sizeof line - 1)
                continue;
            line[n] = 0;
            n = 0;
            strncat(s->commands, line, sizeof s->commands - strlen(s->commands) - 1);
            if (s->silent)
                continue;
            char out[40];
            int len = snprintf(out, sizeof out, "%s\n", s->reply);
            if (write(c, out, (size_t) len) != len)
                break;
            if (s->hang_up)
                break;
        }
        close(c);
    }
}

static unsigned rig_start(rig_server *s) {
    memset(s, 0, sizeof *s);
    snprintf(s->reply, sizeof s->reply, "RPRT 0");
    s->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK), .sin_port = 0};
    CHECK(bind(s->listen_fd, (struct sockaddr *) &a, sizeof a) == 0 && listen(s->listen_fd, 2) == 0);
    socklen_t len = sizeof a;
    getsockname(s->listen_fd, (struct sockaddr *) &a, &len);
    CHECK(pthread_create(&s->thread, NULL, rig_thread, s) == 0);
    return ntohs(a.sin_port);
}

static void rig_stop(rig_server *s) {
    shutdown(s->listen_fd, SHUT_RDWR);
    close(s->listen_fd);
    pthread_join(s->thread, NULL);
}

static void test_rigctld(void) {
    char err[OPENNMSMODEM_PTT_ERR], spec[64];
    rig_server s;
    unsigned port = rig_start(&s);
    snprintf(spec, sizeof spec, "rigctld:127.0.0.1:%u", port);

    // The grammar.
    CHECK(opennmsmodem_ptt_known("rigctld", err) && opennmsmodem_ptt_known("rigctld:localhost:4532", err));
    CHECK(!opennmsmodem_ptt_open("rigctld:localhost", err) && strstr(err, "expected rigctld[:HOST:PORT]"));
    CHECK(!opennmsmodem_ptt_open("rigctld:host:0", err) && strstr(err, "expected rigctld[:HOST:PORT]"));
    CHECK(!opennmsmodem_ptt_open("rigctld:host:70000", err) && strstr(err, "expected rigctld[:HOST:PORT]"));
    CHECK(!opennmsmodem_ptt_open("rigctld::4532", err) && strstr(err, "expected rigctld[:HOST:PORT]"));
    CHECK(!opennmsmodem_ptt_open("rigctld:[::1", err) && strstr(err, "expected rigctld[:HOST:PORT]"));

    // Open releases, set keys and releases, free releases.
    opennmsmodem_ptt *p = opennmsmodem_ptt_open(spec, err);
    CHECK(p != NULL);
    CHECK(opennmsmodem_ptt_set(p, true, err));
    CHECK(opennmsmodem_ptt_set(p, false, err));
    CHECK(opennmsmodem_ptt_set(p, true, err));
    opennmsmodem_ptt_free(p);
    CHECK(!strcmp(s.commands, "T 0\nT 1\nT 0\nT 1\nT 0\nT 0\n"));

    // A Hamlib error answer fails the command and keeps the previous state.
    s.commands[0] = 0;
    p = opennmsmodem_ptt_open(spec, err);
    CHECK(p != NULL);
    snprintf(s.reply, sizeof s.reply, "RPRT -11");
    CHECK(!opennmsmodem_ptt_set(p, true, err) && strstr(err, "RPRT -11"));
    // The failed command closed the connection; the next attempt waits, then connects again.
    snprintf(s.reply, sizeof s.reply, "RPRT 0");
    CHECK(!opennmsmodem_ptt_set(p, true, err) && strstr(err, "waiting to retry"));
    usleep(1100 * 1000);
    CHECK(opennmsmodem_ptt_set(p, true, err));
    opennmsmodem_ptt_free(p);

    // A server that never answers: the call returns after the answer timeout, with an error.
    p = opennmsmodem_ptt_open(spec, err);
    CHECK(p != NULL);
    s.silent = 1;
    CHECK(!opennmsmodem_ptt_set(p, true, err) && strstr(err, "no answer"));
    s.silent = 0;
    opennmsmodem_ptt_free(p);

    // A server that hangs up after the answer: the next command finds the connection closed and fails.
    p = opennmsmodem_ptt_open(spec, err);
    CHECK(p != NULL);
    s.hang_up = 1;
    CHECK(opennmsmodem_ptt_set(p, true, err));
    CHECK(!opennmsmodem_ptt_set(p, false, err));
    s.hang_up = 0;
    opennmsmodem_ptt_free(p);

    // Nobody listens: the open fails and says why.
    rig_stop(&s);
    CHECK(!opennmsmodem_ptt_open(spec, err) && strstr(err, "cannot connect") && strstr(err, "is rigctld running"));
}

#endif // OPENNMSMODEM_TEST_PTT_LINUX

#ifdef OPENNMSMODEM_TEST_PTT_EXAMPLE

uint8_t opennmsmodem_port_ptt_example_register(void);

static void test_register(void) {
    char err[OPENNMSMODEM_PTT_ERR];
    CHECK(opennmsmodem_port_ptt_example_register() == 0);
    opennmsmodem_ptt *p = opennmsmodem_ptt_open("register:3", err);
    CHECK(p && opennmsmodem_port_ptt_example_register() == 0);
    CHECK(opennmsmodem_ptt_set(p, true, err) && opennmsmodem_port_ptt_example_register() == 0x08);
    CHECK(opennmsmodem_ptt_set(p, false, err) && opennmsmodem_port_ptt_example_register() == 0);
    CHECK(opennmsmodem_ptt_set(p, true, err));
    opennmsmodem_ptt_free(p);
    CHECK(opennmsmodem_port_ptt_example_register() == 0);

    // Active low: the bit is set while released.
    p = opennmsmodem_ptt_open("register:7:inv", err);
    CHECK(p && opennmsmodem_port_ptt_example_register() == 0x80);
    CHECK(opennmsmodem_ptt_set(p, true, err) && opennmsmodem_port_ptt_example_register() == 0);
    opennmsmodem_ptt_free(p);

    // Only one line at a time, and the grammar.
    p = opennmsmodem_ptt_open("register:0", err);
    CHECK(p && !opennmsmodem_ptt_open("register:1", err) && strstr(err, "already open"));
    opennmsmodem_ptt_free(p);
    CHECK(!opennmsmodem_ptt_open("register", err) && strstr(err, "BIT 0 to 7"));
    CHECK(!opennmsmodem_ptt_open("register:8", err) && strstr(err, "BIT 0 to 7"));
    CHECK(!opennmsmodem_ptt_open("register:2:high", err) && strstr(err, ":inv"));
    CHECK(opennmsmodem_ptt_spec_line("register:2"));
}

#endif // OPENNMSMODEM_TEST_PTT_EXAMPLE

int main(void) {
    mm_mem_install();
    char err[OPENNMSMODEM_PTT_ERR];
    check_table();
    CHECK(!opennmsmodem_ptt_known("serial", err) && strstr(err, "expected vox or mock"));
    CHECK(strstr(opennmsmodem_ptt_usage(), "vox or mock[:FILE]") != NULL);
#ifdef OPENNMSMODEM_TEST_PTT_LINUX
    test_cm108();
    test_serial();
    test_gpio();
    test_rigctld();
#endif
#ifdef OPENNMSMODEM_TEST_PTT_EXAMPLE
    test_register();
#endif
    printf("t_ptt_port: %s\n", failures ? "FAIL" : "ok");
    return failures ? 1 : 0;
}
