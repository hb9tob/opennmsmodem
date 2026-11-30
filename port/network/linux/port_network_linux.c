/// @file port_network_linux.c
/// @brief Linux network port: non-blocking TCP listeners and connections on BSD sockets, the account check of local
///        clients and a monotonic clock.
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
#include <netinet/tcp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "network_linux.h"
#include "opennmsmodem_port_network.h"

#define LISTEN_BACKLOG 128
#define MAX_ADDRS 8

struct opennmsmodem_net_listener {
    int fd;
    uint16_t port;
    bool loopback;
};

struct opennmsmodem_net_conn {
    int fd;
};

static const opennmsmodem_net_host *host_services;

void opennmsmodem_port_net_init(const opennmsmodem_net_host *host) {
    host_services = host;
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void say(const char *fmt, ...) {
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (host_services && host_services->log)
        host_services->log(b);
}

uint64_t opennmsmodem_port_net_clock_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t) t.tv_sec * 1000u + (uint64_t) t.tv_nsec / 1000000u;
}

static opennmsmodem_net_error error_of(int e) {
    switch (e) {
        case EADDRINUSE:
            return OPENNMSMODEM_NET_IN_USE;
        case EACCES:
        case EPERM:
            return OPENNMSMODEM_NET_DENIED;
        case EADDRNOTAVAIL:
        case EAFNOSUPPORT:
            return OPENNMSMODEM_NET_BAD_ADDRESS;
        default:
            return OPENNMSMODEM_NET_FAILED;
    }
}

static uint16_t port_of(const struct sockaddr_storage *a) {
    if (a->ss_family == AF_INET)
        return ntohs(((const struct sockaddr_in *) a)->sin_port);
    return ntohs(((const struct sockaddr_in6 *) a)->sin6_port);
}

opennmsmodem_net_listener *opennmsmodem_port_net_listen(const char *addr, uint16_t port, opennmsmodem_net_error *error) {
    *error = OPENNMSMODEM_NET_OK;
    if (!addr || !*addr) {
        *error = OPENNMSMODEM_NET_BAD_ADDRESS;
        return NULL;
    }
    struct sockaddr_storage res[MAX_ADDRS];
    size_t nres = opennmsmodem_linux_resolve(addr, port, res, MAX_ADDRS);
    if (nres == 0) {
        *error = OPENNMSMODEM_NET_BAD_ADDRESS;
        return NULL;
    }
    // VARA listens on IPv4 and host applications connect to 127.0.0.1: when a name resolves to several addresses
    // ("localhost" gives ::1 and 127.0.0.1), the IPv4 ones are tried first.
    int fd = -1, last = 0;
    struct sockaddr_storage bound;
    memset(&bound, 0, sizeof bound);
    for (int pass = 0; pass < 2 && fd < 0; pass++)
        for (size_t i = 0; i < nres; i++) {
            const struct sockaddr *sa = (const struct sockaddr *) &res[i];
            if ((sa->sa_family == AF_INET) != (pass == 0))
                continue;
            socklen_t sl = sa->sa_family == AF_INET ? sizeof(struct sockaddr_in) : sizeof(struct sockaddr_in6);
            fd = socket(sa->sa_family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP);
            if (fd < 0) {
                last = errno;
                continue;
            }
            int one = 1;
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
            if (bind(fd, sa, sl) == 0 && listen(fd, LISTEN_BACKLOG) == 0)
                break;
            last = errno;
            close(fd);
            fd = -1;
        }
    if (fd < 0) {
        *error = error_of(last);
        return NULL;
    }
    socklen_t bl = sizeof bound;
    opennmsmodem_net_listener *l = calloc(1, sizeof *l);
    if (!l) {
        close(fd);
        *error = OPENNMSMODEM_NET_FAILED;
        return NULL;
    }
    l->fd = fd;
    if (getsockname(fd, (struct sockaddr *) &bound, &bl) == 0) {
        l->port = port_of(&bound);
        l->loopback = opennmsmodem_linux_is_loopback(&bound);
    }
    return l;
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
    close(l->fd);
    free(l);
}

// Owner of the client end of connection s: 1 with *uid set for a client on this host, 0 for a client on another host,
// -1 when the owner cannot be found.
static int peer_uid(int s, long *uid) {
    struct sockaddr_storage pa, la;
    socklen_t pl = sizeof pa, ll = sizeof la;
    if (getpeername(s, (struct sockaddr *) &pa, &pl) != 0 || getsockname(s, (struct sockaddr *) &la, &ll) != 0)
        return -1;
    int r = opennmsmodem_linux_peer_owner(&pa, &la, uid);
    // A loopback client is always local, so a missing entry means that its owner is unknown, not that it is remote.
    if (r == 0 && opennmsmodem_linux_is_loopback(&pa))
        return -1;
    return r;
}

// Whether connection s may use the port: clients on other hosts always (they can only arrive when the listen address is
// not loopback, which opennmsmodem refuses unless --allow-remote-unauthenticated is given), local clients when their
// account is root, the account of this process, or the allowed one.
static bool peer_allowed(int s, long want, const char *label) {
    if (want < 0)
        return true;
    long uid = -1;
    int r = peer_uid(s, &uid);
    if (r == 0)
        return true;
    if (r > 0 && (uid == 0 || uid == (long) geteuid() || uid == want))
        return true;
    if (r > 0)
        say("%s: refusing a client of uid %ld (allowed: %ld; see --host-uid)", label, uid, want);
    else
        say("%s: refusing a local client whose account cannot be determined (see --host-uid)", label);
    return false;
}

static void describe(int s, opennmsmodem_net_peer *peer) {
    struct sockaddr_storage a;
    memset(&a, 0, sizeof a);
    socklen_t al = sizeof a;
    snprintf(peer->text, sizeof peer->text, "client");
    if (getpeername(s, (struct sockaddr *) &a, &al) != 0 || (a.ss_family != AF_INET && a.ss_family != AF_INET6))
        return;
    char h[INET6_ADDRSTRLEN];
    const void *ip = a.ss_family == AF_INET6 ? (const void *) &((struct sockaddr_in6 *) &a)->sin6_addr : (const void *) &((struct sockaddr_in *) &a)->sin_addr;
    if (inet_ntop(a.ss_family, ip, h, sizeof h))
        snprintf(peer->text, sizeof peer->text, "%s:%u", h, (unsigned) port_of(&a));
}

int opennmsmodem_port_net_accept(opennmsmodem_net_listener *l, long allowed_account, const char *label, opennmsmodem_net_conn **conn,
                                 opennmsmodem_net_peer *peer) {
    for (;;) {
        int s = accept4(l->fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (s < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == ECONNABORTED)
                return 0;
            return -1;
        }
        if (!peer_allowed(s, allowed_account, label)) {
            close(s);
            continue;
        }
        int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        opennmsmodem_net_conn *c = malloc(sizeof *c);
        if (!c) {
            close(s);
            return -1;
        }
        c->fd = s;
        describe(s, peer);
        *conn = c;
        return 1;
    }
}

long opennmsmodem_port_net_recv(opennmsmodem_net_conn *c, uint8_t *buf, size_t n) {
    ssize_t r = recv(c->fd, buf, n, 0);
    if (r > 0)
        return (long) r;
    if (r == 0)
        return -1;
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
}

long opennmsmodem_port_net_send(opennmsmodem_net_conn *c, const uint8_t *buf, size_t n) {
    ssize_t r = send(c->fd, buf, n, MSG_NOSIGNAL);
    if (r > 0)
        return (long) r;
    return r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
}

void opennmsmodem_port_net_close(opennmsmodem_net_conn *c) {
    if (!c)
        return;
    close(c->fd);
    free(c);
}
