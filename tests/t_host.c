/// @file t_host.c
/// @brief t_host: the command parser, the TCP command port and the KISS port. One client at a time (a second one receives
///        the refusal line and is closed), an over-long line answered as an unknown command, reconnection after the first
///        client leaves, KISS port numbers (the high nibble of the command byte), and on Linux the account check of local
///        clients.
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

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "host.h"
#include "mem.h"

#define WAIT_MS 2000
#define NOBODY_UID 65534

static int failures;

#define CHECK(c)                                                                                                                                               \
    do {                                                                                                                                                       \
        if (!(c)) {                                                                                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                                                                \
            failures++;                                                                                                                                        \
        }                                                                                                                                                      \
    } while (0)

static void sleep_ms(long ms) {
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

// Next input of the given kind within WAIT_MS; other kinds are skipped.
static bool expect(opennmsmodem_host *h, opennmsmodem_input_kind kind, opennmsmodem_host_input *out) {
    for (long t = 0; t < WAIT_MS; t += 5) {
        opennmsmodem_host_input in;
        while (opennmsmodem_host_try_recv(h, &in)) {
            if (in.kind == kind) {
                *out = in;
                return true;
            }
            opennmsmodem_host_input_free(&in);
        }
        sleep_ms(5);
    }
    return false;
}

// Whether no input of the given kind arrives within ms.
static bool quiet(opennmsmodem_host *h, opennmsmodem_input_kind kind, long ms) {
    opennmsmodem_host_input in;
    for (long t = 0; t < ms; t += 5) {
        while (opennmsmodem_host_try_recv(h, &in)) {
            bool hit = in.kind == kind;
            opennmsmodem_host_input_free(&in);
            if (hit)
                return false;
        }
        sleep_ms(5);
    }
    return true;
}

static int dial(uint16_t port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s >= 0 && connect(s, (struct sockaddr *) &a, sizeof a) != 0) {
        close(s);
        return -1;
    }
    struct timeval tv = {WAIT_MS / 1000, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    return s;
}

// Reads until EOF (or the timeout) and returns the bytes received.
static size_t read_all(int s, char *b, size_t cap) {
    size_t n = 0;
    ssize_t r;
    while (n + 1 < cap && (r = recv(s, b + n, cap - 1 - n, 0)) > 0)
        n += (size_t) r;
    b[n] = 0;
    return n;
}

static void parser(void) {
    opennmsmodem_command c;
    CHECK(opennmsmodem_cmd_parse("VERSION", &c) && c.kind == OPENNMSMODEM_CMD_VERSION);
    CHECK(opennmsmodem_cmd_parse("TUNE -10", &c) && c.kind == OPENNMSMODEM_CMD_TUNE && c.drive == OPENNMSMODEM_DRIVE_DB && c.drive_db == -10);
    CHECK(opennmsmodem_cmd_parse("DRIVELEVEL -40", &c) && c.kind == OPENNMSMODEM_CMD_DRIVE_LEVEL && c.drive == OPENNMSMODEM_DRIVE_OUT_OF_RANGE);
    CHECK(opennmsmodem_cmd_parse("RETRIES 256", &c) && c.kind == OPENNMSMODEM_CMD_RETRIES && c.invalid);
    CHECK(opennmsmodem_cmd_parse("CONNECT TEST1 TEST2", &c) && c.kind == OPENNMSMODEM_CMD_CONNECT && !strcmp(c.remote, "TEST2"));
    CHECK(opennmsmodem_cmd_parse("CQFRAME TEST1 \x1b[2J", &c) && c.kind == OPENNMSMODEM_CMD_CQFRAME && c.has_bw && !strcmp(c.bw_word, "?[2J"));
    char shown[160];
    opennmsmodem_cmd_describe(&c, shown, sizeof shown);
    CHECK(!strchr(shown, 0x1B) && strstr(shown, "?[2J") != NULL);
    CHECK(!opennmsmodem_cmd_parse("NO SUCH COMMAND", &c));
    // Command words and keywords are matched byte for byte, as VARA does; call signs are upper-cased.
    CHECK(!opennmsmodem_cmd_parse("connect TEST1 TEST3", &c));
    CHECK(!opennmsmodem_cmd_parse("CONNECT TEST1 TEST3 via RELAY1", &c));
    CHECK(opennmsmodem_cmd_parse("CONNECT TEST1 TEST3 VIA RELAY1", &c) && c.kind == OPENNMSMODEM_CMD_CONNECT_VIA && c.nvias == 1 &&
          !strcmp(c.vias[0], "RELAY1"));
    CHECK(!opennmsmodem_cmd_parse("version", &c));
    CHECK(!opennmsmodem_cmd_parse("LISTEN on", &c));
    CHECK(!opennmsmodem_cmd_parse("bw2300", &c));
    CHECK(opennmsmodem_cmd_parse("MYCALL test1", &c) && c.kind == OPENNMSMODEM_CMD_MYCALL && c.ncalls == 1 && !strcmp(c.calls[0], "TEST1"));
    CHECK(opennmsmodem_cmd_parse("MYCALL TEST1  TEST1-1", &c) && !c.invalid && c.ncalls == 2 && !strcmp(c.calls[1], "TEST1-1"));
    CHECK(opennmsmodem_cmd_parse("MYCALL ", &c) && c.invalid);
    CHECK(opennmsmodem_cmd_parse("MYCALL  TEST1", &c) && c.invalid);
    CHECK(opennmsmodem_cmd_parse("MYCALL A1 A1-1 A1-2 A1-3 A1-4 A1-5", &c) && c.invalid);
    CHECK(opennmsmodem_cmd_parse("TUNE OFF", &c) && c.kind == OPENNMSMODEM_CMD_TUNE_OFF);
    CHECK(opennmsmodem_cmd_parse("TUNE ?", &c) && c.kind == OPENNMSMODEM_CMD_TUNE_QUERY);
    // Only the exact lines TUNE OFF and TUNE ? are a stop and a query: anything else after "TUNE " is a level.
    CHECK(opennmsmodem_cmd_parse("TUNE  ?", &c) && c.kind == OPENNMSMODEM_CMD_TUNE && c.drive == OPENNMSMODEM_DRIVE_NOT_NUMERIC);
    CHECK(opennmsmodem_cmd_parse("TUNE off", &c) && c.kind == OPENNMSMODEM_CMD_TUNE && c.drive == OPENNMSMODEM_DRIVE_NOT_NUMERIC);
    CHECK(opennmsmodem_cmd_parse("CQFRAME TEST1 2300 EXTRA", &c) && c.kind == OPENNMSMODEM_CMD_CQFRAME && c.extra_args && !strcmp(c.remote, "TEST1"));
    CHECK(opennmsmodem_cmd_parse("CQFRAME TEST1 2300", &c) && c.kind == OPENNMSMODEM_CMD_CQFRAME && !c.extra_args);
    // CQFRAME takes every call that MYCALL takes, as VARA does: an SSID of one character, a leading zero, or 10 .. 19. The
    // host's spelling is kept; MYCALL and CONNECT keep it too.
    CHECK(opennmsmodem_cmd_parse("CQFRAME TEST1-T 2300", &c) && c.kind == OPENNMSMODEM_CMD_CQFRAME && !strcmp(c.remote, "TEST1-T"));
    CHECK(opennmsmodem_cmd_parse("CQFRAME TEST1-15 2300", &c) && c.kind == OPENNMSMODEM_CMD_CQFRAME);
    CHECK(opennmsmodem_cmd_parse("CQFRAME TEST1-01 2300", &c) && c.kind == OPENNMSMODEM_CMD_CQFRAME && !strcmp(c.remote, "TEST1-01"));
    CHECK(opennmsmodem_cmd_parse("CQFRAME TEST1-17 2300", &c) && c.kind == OPENNMSMODEM_CMD_CQFRAME && !strcmp(c.remote, "TEST1-17"));
    CHECK(!opennmsmodem_cmd_parse("CQFRAME TEST1-20 2300", &c));
    CHECK(!opennmsmodem_cmd_parse("CQFRAME TEST1-00 2300", &c));
    CHECK(opennmsmodem_cmd_parse("MYCALL TEST1-01 TEST1-16", &c) && !c.invalid && !strcmp(c.calls[0], "TEST1-01") && !strcmp(c.calls[1], "TEST1-16"));
    CHECK(opennmsmodem_cmd_parse("CONNECT TEST1-16 TEST2-01", &c) && !strcmp(c.mycall, "TEST1-T") && !strcmp(c.remote, "TEST2-01"));
    CHECK(opennmsmodem_cmd_parse("CONNECT TEST1 TEST2 VIA RELAY1-01", &c) && c.nvias == 1 && !strcmp(c.vias[0], "RELAY1-1"));
    char alt[OPENNMSMODEM_CALL_MAX];
    CHECK(opennmsmodem_call_same("TEST1-01", "test1-1") && opennmsmodem_call_same("TEST1-16", "TEST1-T") && !opennmsmodem_call_same("TEST1-1", "TEST1-2"));
    CHECK(!opennmsmodem_call_same("", "TEST1"));
    CHECK(opennmsmodem_call_alternate("TEST1-1", alt) && !strcmp(alt, "TEST1-01"));
    CHECK(opennmsmodem_call_alternate("TEST1-01", alt) && !strcmp(alt, "TEST1-1"));
    CHECK(opennmsmodem_call_alternate("TEST1-T", alt) && !strcmp(alt, "TEST1-16"));
    CHECK(opennmsmodem_call_alternate("TEST1-19", alt) && !strcmp(alt, "TEST1-L"));
    CHECK(!opennmsmodem_call_alternate("TEST1-12", alt) && !alt[0]);
    CHECK(!opennmsmodem_call_alternate("TEST1", alt));
#if OPENNMSMODEM_HAVE_GUI
    // The GUI lines are a opennmsmodem extension that a host must ask for.
    CHECK(opennmsmodem_cmd_parse("NMSGUI ON", &c) && c.kind == OPENNMSMODEM_CMD_GUI && c.on);
    CHECK(opennmsmodem_cmd_parse("NMSGUI OFF", &c) && c.kind == OPENNMSMODEM_CMD_GUI && !c.on);
#else
    // A build without GUI support does not know the extension.
    CHECK(!opennmsmodem_cmd_parse("NMSGUI ON", &c));
    CHECK(!opennmsmodem_cmd_parse("NMSGUI OFF", &c));
#endif
    CHECK(!opennmsmodem_cmd_parse("opennmsmodemgui on", &c));
}

static void one_client(void) {
    opennmsmodem_host_set_allowed_uid(-1);
    opennmsmodem_host *h = opennmsmodem_host_bind("127.0.0.1", 0);
    CHECK(h != NULL);
    if (!h)
        return;
    uint16_t port = opennmsmodem_host_cmd_port(h);
    opennmsmodem_host_input in;
    int c1 = dial(port);
    CHECK(c1 >= 0);
    CHECK(expect(h, OPENNMSMODEM_IN_CONNECTED, &in));
    CHECK(send(c1, "VERSION\rFOO BAR\r", 16, 0) == 16);
    CHECK(expect(h, OPENNMSMODEM_IN_COMMAND, &in) && in.cmd.kind == OPENNMSMODEM_CMD_VERSION);
    CHECK(expect(h, OPENNMSMODEM_IN_WRONG, &in));
    opennmsmodem_host_input_free(&in);

    // A line longer than OPENNMSMODEM_HOST_MAX_LINE is answered like an unknown command, keeping its start; the next line parses.
    {
        size_t n = 2 * OPENNMSMODEM_HOST_MAX_LINE;
        char *lng = malloc(n + 9);
        memset(lng, 'X', n);
        memcpy(lng + n, "\rVERSION\r", 9);
        CHECK(send(c1, lng, n + 9, 0) == (ssize_t) (n + 9));
        free(lng);
        CHECK(expect(h, OPENNMSMODEM_IN_WRONG, &in) && in.data.n == OPENNMSMODEM_HOST_MAX_LINE && in.data.v[0] == 'X');
        opennmsmodem_host_input_free(&in);
        CHECK(expect(h, OPENNMSMODEM_IN_COMMAND, &in) && in.cmd.kind == OPENNMSMODEM_CMD_VERSION);
    }
    CHECK(opennmsmodem_host_is_loopback(h));

    // A second client is refused by the TCP stack, as by VARA; the first one stays attached.
    int c2 = dial(port);
    CHECK(c2 < 0);
    if (c2 >= 0)
        close(c2);
    CHECK(quiet(h, OPENNMSMODEM_IN_CONNECTED, 100));
    // A data client is not announced.
    int d1 = dial(opennmsmodem_host_data_port(h));
    CHECK(d1 >= 0);
    CHECK(quiet(h, OPENNMSMODEM_IN_CONNECTED, 100));
    char b[256];
    CHECK(opennmsmodem_host_has_cmd_client(h));
    opennmsmodem_host_line(h, "OK");
    CHECK(recv(c1, b, 3, MSG_WAITALL) == 3 && !memcmp(b, "OK\r", 3));

    // After the first client leaves, the port serves a new one at once.
    close(c1);
    CHECK(expect(h, OPENNMSMODEM_IN_CLOSED, &in));
    int c3 = dial(port);
    CHECK(c3 >= 0);
    CHECK(expect(h, OPENNMSMODEM_IN_CONNECTED, &in));
    close(c3);
    if (d1 >= 0)
        close(d1);
    CHECK(expect(h, OPENNMSMODEM_IN_CLOSED, &in));
    opennmsmodem_host_free(h);
}

#ifdef __linux__
// Only root can run a client under another account.
static void accounts(void) {
    if (geteuid() != 0) {
        printf("skip: account check (needs root)\n");
        return;
    }
    opennmsmodem_host_set_allowed_uid(1);
    opennmsmodem_host *h = opennmsmodem_host_bind("127.0.0.1", 0);
    CHECK(h != NULL);
    if (!h)
        return;
    uint16_t port = opennmsmodem_host_cmd_port(h);
    pid_t p = fork();
    if (p == 0) {
        if (setgid(NOBODY_UID) != 0 || setuid(NOBODY_UID) != 0)
            _exit(2);
        int s = dial(port);
        char b[64];
        _exit(s >= 0 && read_all(s, b, sizeof b) == 0 ? 0 : 1);
    }
    int st = 0;
    waitpid(p, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    CHECK(quiet(h, OPENNMSMODEM_IN_CONNECTED, 200));
    int s = dial(port); // root is always served
    opennmsmodem_host_input in;
    CHECK(s >= 0 && expect(h, OPENNMSMODEM_IN_CONNECTED, &in));
    close(s);
    opennmsmodem_host_free(h);
    opennmsmodem_host_set_allowed_uid(-1);
}
#endif

// Empty and NULL addresses are configuration errors, never the wildcard address.
static void bind_refused(void) {
    errno = 0;
    CHECK(opennmsmodem_host_bind("", 0) == NULL && errno == EINVAL);
    errno = 0;
    CHECK(opennmsmodem_host_bind(NULL, 0) == NULL && errno == EINVAL);
    errno = 0;
    CHECK(opennmsmodem_kiss_server_bind("", 0) == NULL && errno == EINVAL);
}

// KISS data frames: 16 bytes of content (the shortest AX.25 UI frame) are delivered, shorter ones are dropped.
static void kiss_minimum(void) {
    static const size_t lens[4] = {4, 15, 16, 17};
    static const size_t want[4] = {0, 0, 1, 1};
    for (size_t i = 0; i < 4; i++) {
        uint8_t f[64];
        f[0] = OPENNMSMODEM_KISS_FEND;
        f[1] = 0;
        memset(f + 2, 'A', lens[i]);
        f[2 + lens[i]] = OPENNMSMODEM_KISS_FEND;
        opennmsmodem_kiss_deframer d = {{0}, false};
        opennmsmodem_kiss_frames out = {0};
        opennmsmodem_kiss_deframer_feed(&d, f, 3 + lens[i], &out);
        CHECK(out.n == want[i]);
        for (size_t j = 0; j < out.n; j++)
            opennmsmodem_vec_free(&out.v[j].data);
        opennmsmodem_vec_free(&out);
        opennmsmodem_vec_free(&d.acc);
    }
}

// KISS ports: the high nibble of the command byte is the port, the low nibble the command. Frames of commands 0, 1 and 2
// are accepted on every port, and the other commands are refused.
static void kiss_ports(void) {
    static const uint8_t heads[5] = {0x10, 0x22, 0xFF, 0x03, 0x00};
    uint8_t f[128];
    size_t n = 0;
    for (size_t i = 0; i < 5; i++) {
        f[n++] = OPENNMSMODEM_KISS_FEND;
        f[n++] = heads[i];
        memset(f + n, (int) ('A' + i), 16);
        n += 16;
    }
    f[n++] = OPENNMSMODEM_KISS_FEND;
    opennmsmodem_kiss_deframer d = {{0}, false};
    opennmsmodem_kiss_frames out = {0};
    opennmsmodem_kiss_deframer_feed(&d, f, n, &out);
    CHECK(out.n == 3);
    if (out.n == 3) {
        CHECK(out.v[0].cmd == 0 && out.v[0].port == 1 && out.v[0].data.n == 16 && out.v[0].data.v[0] == 'A');
        CHECK(out.v[1].cmd == 2 && out.v[1].port == 2 && out.v[1].data.n == 16 && out.v[1].data.v[0] == 'B');
        CHECK(out.v[2].cmd == 0 && out.v[2].port == 0 && out.v[2].data.n == 16 && out.v[2].data.v[0] == 'E');
    }
    for (size_t j = 0; j < out.n; j++)
        opennmsmodem_vec_free(&out.v[j].data);
    opennmsmodem_vec_free(&out);
    opennmsmodem_vec_free(&d.acc);
}

// A frame of another KISS port sent by a client is discarded: the port-1 frame comes first, and only the port-0 frame
// that follows it is received.
static void kiss_port_discard(void) {
    opennmsmodem_kiss_server *k = opennmsmodem_kiss_server_bind("127.0.0.1", 0);
    CHECK(k != NULL);
    if (!k)
        return;
    int s = dial(opennmsmodem_kiss_server_port(k));
    CHECK(s >= 0);
    char x[16], y[16];
    memset(x, 'X', sizeof x);
    memset(y, 'Y', sizeof y);
    opennmsmodem_bytes w = {0};
    opennmsmodem_kiss_escape(0x10, (const uint8_t *) x, sizeof x, &w);
    opennmsmodem_kiss_escape(0x00, (const uint8_t *) y, sizeof y, &w);
    CHECK(send(s, w.v, w.n, 0) == (ssize_t) w.n);
    opennmsmodem_vec_free(&w);
    opennmsmodem_kiss_frame_in in;
    bool got = false;
    for (long t = 0; t < WAIT_MS && !got; t += 5) {
        got = opennmsmodem_kiss_server_try_recv(k, &in);
        if (!got)
            sleep_ms(5);
    }
    CHECK(got && in.port == 0 && in.cmd == 0 && in.data.n == 16 && in.data.v[0] == 'Y');
    if (got)
        opennmsmodem_vec_free(&in.data);
    sleep_ms(200);
    CHECK(!opennmsmodem_kiss_server_try_recv(k, &in));
    close(s);
    opennmsmodem_kiss_server_free(k);
}

static void quiet_log(const char *line) {
    (void) line;
}

int main(void) {
    mm_mem_install();
    opennmsmodem_host_set_log(quiet_log);
    parser();
    bind_refused();
    kiss_minimum();
    kiss_ports();
    kiss_port_discard();
    one_client();
#ifdef __linux__
    accounts();
#endif
    printf("%s\n", failures ? "FAIL" : "pass");
    return failures ? 1 : 0;
}
