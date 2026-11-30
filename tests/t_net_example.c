/// @file t_net_example.c
/// @brief t_net_example: the host servers (command, data and KISS ports) running on the in-memory network of
///        the example network port. It checks the platform independent half of the network layer without a
///        socket: one client per port, the end of a session, back-pressure, the output queue limit and the
///        KISS clients.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "host.h"
#include "mem.h"
#include "opennmsmodem_example_network.h"

static int failures;

#define CHECK(c)                                                                                                                                               \
    do {                                                                                                                                                       \
        if (!(c)) {                                                                                                                                            \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                                                                \
            failures++;                                                                                                                                        \
        }                                                                                                                                                      \
    } while (0)

// Polls the server until an input of the given kind arrives (the example
// network needs no waiting).
static bool expect(opennmsmodem_host *h, opennmsmodem_input_kind kind, opennmsmodem_host_input *out) {
    opennmsmodem_host_input in;
    for (int i = 0; i < 50; i++) {
        while (opennmsmodem_host_try_recv(h, &in)) {
            if (in.kind == kind) {
                *out = in;
                return true;
            }
            opennmsmodem_host_input_free(&in);
        }
    }
    return false;
}

// Whether no input of the given kind arrives in a few polls.
static bool quiet(opennmsmodem_host *h, opennmsmodem_input_kind kind) {
    opennmsmodem_host_input in;
    for (int i = 0; i < 20; i++)
        while (opennmsmodem_host_try_recv(h, &in)) {
            bool hit = in.kind == kind;
            opennmsmodem_host_input_free(&in);
            if (hit)
                return false;
        }
    return true;
}

static void put(int client, const char *s) {
    CHECK(opennmsmodem_example_net_write(client, (const uint8_t *) s, strlen(s)) == (long) strlen(s));
}

static void bind_errors(void) {
    opennmsmodem_example_net_reset();
    errno = 0;
    CHECK(opennmsmodem_host_bind("", 0) == NULL && errno == EINVAL);
    errno = 0;
    CHECK(opennmsmodem_host_bind(NULL, 0) == NULL && errno == EINVAL);
    errno = 0;
    CHECK(opennmsmodem_kiss_server_bind("", 0) == NULL && errno == EINVAL);
    opennmsmodem_host *a = opennmsmodem_host_bind("127.0.0.1", 6000);
    CHECK(a != NULL);
    errno = 0;
    CHECK(opennmsmodem_host_bind("127.0.0.1", 6000) == NULL && errno == EADDRINUSE);
    errno = 0;
    CHECK(opennmsmodem_host_bind("127.0.0.1", 65535) == NULL && errno == EINVAL);
    opennmsmodem_host_free(a);
    opennmsmodem_host *b = opennmsmodem_host_bind("127.0.0.1", 6000);
    CHECK(b != NULL); // The ports are free again.
    opennmsmodem_host_free(b);
}

static void session(void) {
    opennmsmodem_example_net_reset();
    opennmsmodem_host *h = opennmsmodem_host_bind("127.0.0.1", 0);
    CHECK(h != NULL);
    if (!h)
        return;
    CHECK(opennmsmodem_host_is_loopback(h));
    CHECK(opennmsmodem_host_data_port(h) == opennmsmodem_host_cmd_port(h) + 1);
    uint16_t cp = opennmsmodem_host_cmd_port(h), dp = opennmsmodem_host_data_port(h);
    opennmsmodem_host_input in;
    uint8_t b[256];

    int c1 = opennmsmodem_example_net_connect(cp);
    CHECK(c1 >= 0);
    CHECK(expect(h, OPENNMSMODEM_IN_CONNECTED, &in));
    CHECK(opennmsmodem_host_has_cmd_client(h));
    put(c1, "VERSION\rFOO BAR\r");
    CHECK(expect(h, OPENNMSMODEM_IN_COMMAND, &in) && in.cmd.kind == OPENNMSMODEM_CMD_VERSION);
    CHECK(expect(h, OPENNMSMODEM_IN_WRONG, &in));
    opennmsmodem_host_input_free(&in);

    // A line longer than the limit is answered like an unknown command and keeps
    // its start; the next line parses.
    {
        char lng[OPENNMSMODEM_HOST_MAX_LINE + 64];
        memset(lng, 'X', sizeof lng);
        CHECK(opennmsmodem_example_net_write(c1, (uint8_t *) lng, sizeof lng) == (long) sizeof lng);
        put(c1, "\rVERSION\r");
        CHECK(expect(h, OPENNMSMODEM_IN_WRONG, &in) && in.data.n == OPENNMSMODEM_HOST_MAX_LINE && in.data.v[0] == 'X');
        opennmsmodem_host_input_free(&in);
        CHECK(expect(h, OPENNMSMODEM_IN_COMMAND, &in) && in.cmd.kind == OPENNMSMODEM_CMD_VERSION);
    }

    // The port stops listening while its client is attached: a second client is
    // refused.
    CHECK(opennmsmodem_example_net_connect(cp) < 0);
    CHECK(quiet(h, OPENNMSMODEM_IN_CONNECTED));

    // A data client is not announced.
    int d1 = opennmsmodem_example_net_connect(dp);
    CHECK(d1 >= 0);
    CHECK(quiet(h, OPENNMSMODEM_IN_CONNECTED));
    CHECK(opennmsmodem_host_has_data_client(h));

    // Responses and data reach the right client.
    opennmsmodem_host_line(h, "OK");
    CHECK(opennmsmodem_example_net_read(c1, b, sizeof b) == 3 && !memcmp(b, "OK\r", 3));
    opennmsmodem_host_data(h, (const uint8_t *) "hello", 5);
    CHECK(opennmsmodem_example_net_read(d1, b, sizeof b) == 5 && !memcmp(b, "hello", 5));
    put(d1, "payload");
    CHECK(expect(h, OPENNMSMODEM_IN_DATA, &in) && in.data.n == 7 && !memcmp(in.data.v, "payload", 7));
    opennmsmodem_host_input_free(&in);

    // While the data port is held its bytes stay in the connection.
    opennmsmodem_host_hold_data(h, true);
    put(d1, "later");
    CHECK(quiet(h, OPENNMSMODEM_IN_DATA));
    opennmsmodem_host_hold_data(h, false);
    CHECK(expect(h, OPENNMSMODEM_IN_DATA, &in) && in.data.n == 5);
    opennmsmodem_host_input_free(&in);

    // A client that cannot take what is sent has it queued, in order.
    {
        uint8_t big[20000];
        for (size_t i = 0; i < sizeof big; i++)
            big[i] = (uint8_t) i;
        opennmsmodem_host_data(h, big, sizeof big);
        size_t got = 0;
        bool ok = true;
        for (int i = 0; i < 100 && got < sizeof big; i++) {
            opennmsmodem_host_input skip;
            while (opennmsmodem_host_try_recv(h, &skip))
                opennmsmodem_host_input_free(&skip);
            uint8_t part[4096];
            long n = opennmsmodem_example_net_read(d1, part, sizeof part);
            for (long j = 0; j < n; j++)
                ok = ok && part[j] == (uint8_t) (got + (size_t) j);
            if (n > 0)
                got += (size_t) n;
        }
        CHECK(ok && got == sizeof big);
    }

    // The first client leaves: the session ends, the data client is closed too
    // and both ports listen again.
    opennmsmodem_example_net_close(c1);
    CHECK(expect(h, OPENNMSMODEM_IN_CLOSED, &in));
    CHECK(opennmsmodem_example_net_read(d1, b, sizeof b) < 0);
    opennmsmodem_example_net_close(d1);
    int c2 = opennmsmodem_example_net_connect(cp);
    CHECK(c2 >= 0);
    CHECK(expect(h, OPENNMSMODEM_IN_CONNECTED, &in));
    CHECK(!opennmsmodem_host_has_data_client(h));

    // A data client that leaves ends the session as well.
    int d2 = opennmsmodem_example_net_connect(dp);
    CHECK(d2 >= 0);
    CHECK(quiet(h, OPENNMSMODEM_IN_CLOSED));
    opennmsmodem_example_net_close(d2);
    CHECK(expect(h, OPENNMSMODEM_IN_CLOSED, &in));
    CHECK(opennmsmodem_example_net_read(c2, b, sizeof b) < 0);
    opennmsmodem_example_net_close(c2);
    opennmsmodem_host_free(h);
}

// A client that never reads is closed once more than
// OPENNMSMODEM_HOST_QUEUE_BYTES wait for it.
static void overflow(void) {
    opennmsmodem_example_net_reset();
    opennmsmodem_host *h = opennmsmodem_host_bind("127.0.0.1", 0);
    CHECK(h != NULL);
    if (!h)
        return;
    opennmsmodem_host_input in;
    int d = opennmsmodem_example_net_connect(opennmsmodem_host_data_port(h));
    CHECK(d >= 0);
    CHECK(quiet(h, OPENNMSMODEM_IN_CLOSED));
    static uint8_t chunk[65536];
    for (int i = 0; i < 80; i++)
        opennmsmodem_host_data(h, chunk, sizeof chunk);
    CHECK(expect(h, OPENNMSMODEM_IN_CLOSED, &in));
    opennmsmodem_example_net_close(d);
    opennmsmodem_host_free(h);
}

static bool kiss_wait(opennmsmodem_kiss_server *k, opennmsmodem_kiss_frame_in *f) {
    for (int i = 0; i < 50; i++)
        if (opennmsmodem_kiss_server_try_recv(k, f))
            return true;
    return false;
}

static void kiss(void) {
    opennmsmodem_example_net_reset();
    opennmsmodem_kiss_server *k = opennmsmodem_kiss_server_bind("127.0.0.1", 0);
    CHECK(k != NULL);
    if (!k)
        return;
    uint16_t port = opennmsmodem_kiss_server_port(k);
    CHECK(!opennmsmodem_kiss_server_has_clients(k));
    int c = opennmsmodem_example_net_connect(port);
    CHECK(c >= 0);
    CHECK(opennmsmodem_kiss_server_has_clients(k));

    // A frame to the clients is escaped.
    const uint8_t payload[3] = {1, OPENNMSMODEM_KISS_FEND, 2};
    opennmsmodem_kiss_server_send(k, 0, payload, sizeof payload);
    uint8_t b[32];
    long n = opennmsmodem_example_net_read(c, b, sizeof b);
    static const uint8_t want[] = {0xC0, 0x00, 0x01, 0xDB, 0xDC, 0x02, 0xC0};
    CHECK(n == (long) sizeof want && !memcmp(b, want, sizeof want));

    // Frames of port 0 arrive, the others are discarded, a short data frame is
    // dropped.
    uint8_t f[64];
    size_t len = 0;
    f[len++] = OPENNMSMODEM_KISS_FEND;
    f[len++] = 0x10; // KISS port 1
    memset(f + len, 'B', 16);
    len += 16;
    f[len++] = OPENNMSMODEM_KISS_FEND;
    f[len++] = 0x00;
    memset(f + len, 'A', 16);
    len += 16;
    f[len++] = OPENNMSMODEM_KISS_FEND;
    CHECK(opennmsmodem_example_net_write(c, f, len) == (long) len);
    opennmsmodem_kiss_frame_in in;
    CHECK(kiss_wait(k, &in) && in.port == 0 && in.cmd == 0 && in.data.n == 16 && in.data.v[0] == 'A');
    opennmsmodem_vec_free(&in.data);
    CHECK(!kiss_wait(k, &in));

    // At most OPENNMSMODEM_KISS_MAX_CLIENTS clients are served; a further one is
    // closed.
    int clients[OPENNMSMODEM_KISS_MAX_CLIENTS + 1];
    clients[0] = c;
    int extra = -1;
    for (int i = 1; i < OPENNMSMODEM_KISS_MAX_CLIENTS + 1; i++) {
        clients[i] = opennmsmodem_example_net_connect(port);
        CHECK(clients[i] >= 0);
        CHECK(opennmsmodem_kiss_server_has_clients(k));
        if (i == OPENNMSMODEM_KISS_MAX_CLIENTS)
            extra = clients[i];
    }
    CHECK(extra >= 0 && opennmsmodem_example_net_read(extra, b, sizeof b) < 0);

    // A client that leaves is forgotten.
    for (int i = 0; i < OPENNMSMODEM_KISS_MAX_CLIENTS + 1; i++)
        opennmsmodem_example_net_close(clients[i]);
    CHECK(!opennmsmodem_kiss_server_has_clients(k));
    opennmsmodem_kiss_server_free(k);
}

static void quiet_log(const char *line) {
    (void) line;
}

int main(void) {
    mm_mem_install();
    opennmsmodem_host_set_log(quiet_log);
    bind_errors();
    session();
    overflow();
    kiss();
    printf("%s\n", failures ? "FAIL" : "pass");
    return failures ? 1 : 0;
}
