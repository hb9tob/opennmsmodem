/// @file peer_linux.c
/// @brief Linux network port: address resolution and the owner of a client socket (sock_diag, /proc/net/tcp).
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

#include "network_linux.h"

#include <arpa/inet.h>
#include <errno.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/sock_diag.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define PROC_LINE 512

// Local peers: on Linux the kernel knows every TCP socket of the host, with its owner. A client on this host is the
// socket whose local end is the peer address of the accepted connection and whose remote end is the server's own
// address; a client on another host has no such socket. The owner is asked of the kernel with one exact sock_diag query,
// which costs the same however many sockets the host has. When that query cannot be made or finds nothing, the socket
// lists /proc/net/tcp and /proc/net/tcp6 are scanned instead.

typedef struct {
    int family; // AF_INET or AF_INET6.
    uint8_t addr[16];
    uint16_t port;
} endpoint;

// Endpoint of a socket address; an IPv4-mapped IPv6 address becomes IPv4, as the kernel lists it.
static bool endpoint_of(const struct sockaddr_storage *a, endpoint *e) {
    memset(e, 0, sizeof *e);
    if (a->ss_family == AF_INET) {
        const struct sockaddr_in *s = (const struct sockaddr_in *) a;
        e->family = AF_INET;
        memcpy(e->addr, &s->sin_addr, 4);
        e->port = ntohs(s->sin_port);
        return true;
    }
    if (a->ss_family == AF_INET6) {
        const struct sockaddr_in6 *s = (const struct sockaddr_in6 *) a;
        e->port = ntohs(s->sin6_port);
        if (IN6_IS_ADDR_V4MAPPED(&s->sin6_addr)) {
            e->family = AF_INET;
            memcpy(e->addr, s->sin6_addr.s6_addr + 12, 4);
        } else {
            e->family = AF_INET6;
            memcpy(e->addr, &s->sin6_addr, 16);
        }
        return true;
    }
    return false;
}

// Parses "ADDR:PORT" of a /proc/net/tcp line. The address is printed as 32-bit words in host order, each one the
// in-memory word of the network-order address, so the words are stored back as they are read.
static bool parse_proc_endpoint(const char *t, int family, endpoint *e) {
    size_t words = family == AF_INET ? 1 : 4;
    const char *colon = strchr(t, ':');
    if (!colon || (size_t) (colon - t) != 8 * words)
        return false;
    memset(e, 0, sizeof *e);
    e->family = family;
    for (size_t i = 0; i < words; i++) {
        char w[9];
        memcpy(w, t + 8 * i, 8);
        w[8] = 0;
        char *end;
        uint32_t v = (uint32_t) strtoul(w, &end, 16);
        if (*end)
            return false;
        memcpy(e->addr + 4 * i, &v, 4);
    }
    char *end;
    unsigned long port = strtoul(colon + 1, &end, 16);
    if (*end || port > 65535)
        return false;
    e->port = (uint16_t) port;
    return true;
}

static bool same_endpoint(const endpoint *a, const endpoint *b) {
    return a->family == b->family && a->port == b->port && !memcmp(a->addr, b->addr, a->family == AF_INET ? 4 : 16);
}

// Owner of the client socket whose local end is peer and whose remote end is self, from one exact sock_diag query. Returns
// 1 with *uid set when the kernel found the socket, 0 when it has none, -1 when the query could not be made.
static int peer_uid_diag(const endpoint *peer, const endpoint *self, long *uid) {
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
    if (fd < 0)
        return -1;
    struct timeval tmo = {1, 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tmo, sizeof tmo);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tmo, sizeof tmo);
    struct {
        struct nlmsghdr nh;
        struct inet_diag_req_v2 req;
    } m;
    memset(&m, 0, sizeof m);
    m.nh.nlmsg_len = sizeof m;
    m.nh.nlmsg_type = SOCK_DIAG_BY_FAMILY;
    m.nh.nlmsg_flags = NLM_F_REQUEST;
    m.req.sdiag_family = (uint8_t) peer->family;
    m.req.sdiag_protocol = IPPROTO_TCP;
    m.req.id.idiag_sport = htons(peer->port);
    m.req.id.idiag_dport = htons(self->port);
    size_t len = peer->family == AF_INET ? 4 : 16;
    memcpy(m.req.id.idiag_src, peer->addr, len);
    memcpy(m.req.id.idiag_dst, self->addr, len);
    m.req.id.idiag_cookie[0] = INET_DIAG_NOCOOKIE;
    m.req.id.idiag_cookie[1] = INET_DIAG_NOCOOKIE;
    int result = -1;
    ssize_t n;
    do
        n = send(fd, &m, sizeof m, 0);
    while (n < 0 && errno == EINTR);
    if (n == (ssize_t) sizeof m) {
        _Alignas(struct nlmsghdr) char buf[1024];
        do
            n = recv(fd, buf, sizeof buf, 0);
        while (n < 0 && errno == EINTR);
        const struct nlmsghdr *h = (const struct nlmsghdr *) buf;
        if (n > 0 && NLMSG_OK(h, (size_t) n)) {
            if (h->nlmsg_type == SOCK_DIAG_BY_FAMILY && h->nlmsg_len >= NLMSG_LENGTH(sizeof(struct inet_diag_msg))) {
                *uid = (long) ((const struct inet_diag_msg *) NLMSG_DATA(h))->idiag_uid;
                result = 1;
            } else if (h->nlmsg_type == NLMSG_ERROR && h->nlmsg_len >= NLMSG_LENGTH(sizeof(struct nlmsgerr)) &&
                       ((const struct nlmsgerr *) NLMSG_DATA(h))->error == -ENOENT) {
                result = 0;
            }
        }
    }
    close(fd);
    return result;
}

// Resolves addr with the numeric port; the IPv4 results come first.
size_t opennmsmodem_linux_resolve(const char *addr, unsigned short port, struct sockaddr_storage *out, size_t max) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE | AI_NUMERICSERV;
    char ps[8];
    snprintf(ps, sizeof ps, "%u", port);
    if (getaddrinfo(addr, ps, &hints, &res) != 0)
        return 0;
    size_t n = 0;
    for (int pass = 0; pass < 2; pass++)
        for (struct addrinfo *a = res; a && n < max; a = a->ai_next) {
            if ((a->ai_family == AF_INET) != (pass == 0) || a->ai_addrlen > sizeof(struct sockaddr_storage))
                continue;
            memset(&out[n], 0, sizeof out[n]);
            memcpy(&out[n], a->ai_addr, a->ai_addrlen);
            n++;
        }
    freeaddrinfo(res);
    return n;
}

// Owner of the client socket whose local end is peer and whose remote end is self: 1 with *uid set, 0 when the socket
// tables list no such socket, -1 when they cannot be read.
int opennmsmodem_linux_peer_owner(const struct sockaddr_storage *pa, const struct sockaddr_storage *la, long *uid) {
    endpoint peer, self;
    if (!endpoint_of(pa, &peer) || !endpoint_of(la, &self))
        return -1;
    if (peer_uid_diag(&peer, &self, uid) == 1)
        return 1;
    FILE *f = fopen(peer.family == AF_INET ? "/proc/net/tcp" : "/proc/net/tcp6", "r");
    if (!f)
        return -1;
    char line[PROC_LINE];
    int found = 0;
    bool header = true;
    while (!found && fgets(line, sizeof line, f)) {
        if (header) {
            header = false;
            continue;
        }
        char local[64], remote[64];
        unsigned long u;
        endpoint l, r;
        if (sscanf(line, "%*s %63s %63s %*s %*s %*s %*s %lu", local, remote, &u) != 3)
            continue;
        if (parse_proc_endpoint(local, peer.family, &l) && parse_proc_endpoint(remote, peer.family, &r) && same_endpoint(&l, &peer) &&
            same_endpoint(&r, &self)) {
            *uid = (long) u;
            found = 1;
        }
    }
    fclose(f);
    return found;
}

bool opennmsmodem_linux_is_loopback(const struct sockaddr_storage *a) {
    endpoint e;
    if (!endpoint_of(a, &e))
        return false;
    if (e.family == AF_INET)
        return e.addr[0] == 127;
    struct in6_addr v6;
    memcpy(&v6, e.addr, 16);
    return IN6_IS_ADDR_LOOPBACK(&v6);
}
