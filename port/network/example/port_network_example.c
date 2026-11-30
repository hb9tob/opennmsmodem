/// @file port_network_example.c
/// @brief Example network port: a complete implementation of the contract in opennmsmodem_port_network.h on an in-memory
///        network, to copy when writing a port for another platform.
///
/// Listeners and connections are entries of static tables and the bytes of a connection are kept in two small ring
/// buffers, one per direction. Nothing is allocated and no operating system function is used (only C11): this is how a
/// port for a small target is written. The other end of the network is in opennmsmodem_example_network.h, so the whole
/// host server of the modem can be exercised without a socket (tests/t_net_example.c does that).
///
/// How to turn this into a port:
///  1. Copy this directory to port/network/<name> and rename the files.
///  2. Replace the tables by the objects of the network stack: a listener is a listening socket or a protocol control
///     block, a connection is a socket or a connection control block.
///  3. Make accept, recv and send non-blocking calls of the stack. A stack that is driven by interrupts or by a task of
///     its own keeps what it receives in buffers; recv drains them and send fills them.
///  4. Report a closed or failed connection from recv and send with -1 and release it in close.
///  5. Implement the account check of accept when the platform has accounts; otherwise ignore the argument.
///  6. Replace the clock.
/// The places where a real port talks to its stack are marked "PORT:".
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

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "opennmsmodem_example_network.h"
#include "opennmsmodem_port_network.h"

#define MAX_LISTENERS 4
#define MAX_CONNS 16
#define MAX_WAITING 4
#define RING_BYTES 8192u
#define FIRST_FREE_PORT 49152u

typedef struct {
    uint8_t b[RING_BYTES];
    size_t head, n;
} ring;

struct opennmsmodem_net_listener {
    bool used;
    uint16_t port;
    bool loopback;
    int waiting[MAX_WAITING]; // Connections made by clients and not yet accepted.
    size_t nwaiting;
};

struct opennmsmodem_net_conn {
    bool used;
    int index;
    ring to_modem, to_client;
    bool modem_closed, client_closed;
};

static opennmsmodem_net_listener listeners[MAX_LISTENERS];
static opennmsmodem_net_conn conns[MAX_CONNS];
static const opennmsmodem_net_host *host_services;

void opennmsmodem_port_net_init(const opennmsmodem_net_host *host) {
    host_services = host;
}

// PORT: a hardware timer, an RTOS tick count or the monotonic clock of the system.
uint64_t opennmsmodem_port_net_clock_ms(void) {
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (uint64_t) t.tv_sec * 1000u + (uint64_t) t.tv_nsec / 1000000u;
}

// Rings.

static size_t ring_put(ring *r, const uint8_t *b, size_t n) {
    size_t room = RING_BYTES - r->n;
    if (n > room)
        n = room;
    for (size_t i = 0; i < n; i++)
        r->b[(r->head + r->n + i) % RING_BYTES] = b[i];
    r->n += n;
    return n;
}

static size_t ring_get(ring *r, uint8_t *b, size_t n) {
    if (n > r->n)
        n = r->n;
    for (size_t i = 0; i < n; i++)
        b[i] = r->b[(r->head + i) % RING_BYTES];
    r->head = (r->head + n) % RING_BYTES;
    r->n -= n;
    return n;
}

// Listeners.

static bool port_in_use(uint16_t port) {
    for (int i = 0; i < MAX_LISTENERS; i++)
        if (listeners[i].used && listeners[i].port == port)
            return true;
    return false;
}

opennmsmodem_net_listener *opennmsmodem_port_net_listen(const char *addr, uint16_t port, opennmsmodem_net_error *error) {
    *error = OPENNMSMODEM_NET_OK;
    // PORT: resolve the address with the stack; refuse a name it does not know.
    if (!addr || !*addr) {
        *error = OPENNMSMODEM_NET_BAD_ADDRESS;
        return NULL;
    }
    if (port == 0)
        for (uint32_t p = FIRST_FREE_PORT; p < 65536u && port == 0; p++)
            if (!port_in_use((uint16_t) p))
                port = (uint16_t) p;
    if (port_in_use(port)) {
        *error = OPENNMSMODEM_NET_IN_USE;
        return NULL;
    }
    for (int i = 0; i < MAX_LISTENERS; i++)
        if (!listeners[i].used) {
            memset(&listeners[i], 0, sizeof listeners[i]);
            listeners[i].used = true;
            listeners[i].port = port;
            listeners[i].loopback = !strcmp(addr, "127.0.0.1") || !strcmp(addr, "::1") || !strcmp(addr, "localhost");
            return &listeners[i];
        }
    *error = OPENNMSMODEM_NET_FAILED;
    return NULL;
}

uint16_t opennmsmodem_port_net_listener_port(const opennmsmodem_net_listener *l) {
    return l->port;
}

bool opennmsmodem_port_net_listener_is_loopback(const opennmsmodem_net_listener *l) {
    return l->loopback;
}

void opennmsmodem_port_net_listener_close(opennmsmodem_net_listener *l) {
    if (!l)
        return;
    // A client that has not been accepted is refused.
    for (size_t i = 0; i < l->nwaiting; i++) {
        conns[l->waiting[i]].modem_closed = true;
        if (conns[l->waiting[i]].client_closed)
            conns[l->waiting[i]].used = false;
    }
    memset(l, 0, sizeof *l);
}

// Connections.

int opennmsmodem_port_net_accept(opennmsmodem_net_listener *l, long allowed_account, const char *label, opennmsmodem_net_conn **conn,
                                 opennmsmodem_net_peer *peer) {
    // PORT: with accounts, refuse here the local clients that may not use the port (see the contract) and log the refusal
    // with host_services->log; this network has no accounts.
    (void) allowed_account;
    (void) label;
    (void) host_services;
    if (l->nwaiting == 0)
        return 0;
    int idx = l->waiting[0];
    l->nwaiting--;
    memmove(l->waiting, l->waiting + 1, l->nwaiting * sizeof l->waiting[0]);
    *conn = &conns[idx];
    snprintf(peer->text, sizeof peer->text, "virtual:%d", idx);
    return 1;
}

long opennmsmodem_port_net_recv(opennmsmodem_net_conn *c, uint8_t *buf, size_t n) {
    size_t got = ring_get(&c->to_modem, buf, n);
    if (got > 0)
        return (long) got;
    return c->client_closed ? -1 : 0; // Closed and drained: the end of the stream.
}

long opennmsmodem_port_net_send(opennmsmodem_net_conn *c, const uint8_t *buf, size_t n) {
    if (c->client_closed)
        return -1;
    return (long) ring_put(&c->to_client, buf, n); // 0 when the connection is full: the program offers the bytes again.
}

void opennmsmodem_port_net_close(opennmsmodem_net_conn *c) {
    if (!c)
        return;
    c->modem_closed = true;
    if (c->client_closed)
        c->used = false;
}

// The other end of the network.

int opennmsmodem_example_net_connect(uint16_t port) {
    for (int i = 0; i < MAX_LISTENERS; i++) {
        opennmsmodem_net_listener *l = &listeners[i];
        if (!l->used || l->port != port)
            continue;
        if (l->nwaiting == MAX_WAITING)
            return -1;
        for (int k = 0; k < MAX_CONNS; k++)
            if (!conns[k].used) {
                memset(&conns[k], 0, sizeof conns[k]);
                conns[k].used = true;
                conns[k].index = k;
                l->waiting[l->nwaiting++] = k;
                return k;
            }
    }
    return -1;
}

long opennmsmodem_example_net_write(int client, const uint8_t *buf, size_t n) {
    opennmsmodem_net_conn *c = &conns[client];
    if (c->modem_closed)
        return -1;
    return (long) ring_put(&c->to_modem, buf, n);
}

long opennmsmodem_example_net_read(int client, uint8_t *buf, size_t n) {
    opennmsmodem_net_conn *c = &conns[client];
    size_t got = ring_get(&c->to_client, buf, n);
    if (got > 0)
        return (long) got;
    return c->modem_closed ? -1 : 0;
}

void opennmsmodem_example_net_close(int client) {
    opennmsmodem_net_conn *c = &conns[client];
    c->client_closed = true;
    if (c->modem_closed)
        c->used = false;
}

void opennmsmodem_example_net_reset(void) {
    memset(listeners, 0, sizeof listeners);
    memset(conns, 0, sizeof conns);
}
