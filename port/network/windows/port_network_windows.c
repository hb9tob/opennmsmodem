/// @file port_network_windows.c
/// @brief Windows network port: non-blocking Winsock2 sockets, an exclusive bind, the owner lookup of local clients through
///        the TCP connection table and the monotonic clock (the contract is port/network/opennmsmodem_port_network.h).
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

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>

#include <iphlpapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "opennmsmodem_port_network.h"
#include "opennmsmodem_port_system.h"

#ifndef WSA_FLAG_NO_HANDLE_INHERIT
#define WSA_FLAG_NO_HANDLE_INHERIT 0x80
#endif

#define LISTEN_BACKLOG 128
#define MAX_ADDRS 8
#define SID_CAP SECURITY_MAX_SID_SIZE

struct opennmsmodem_net_listener {
    SOCKET s;
    uint16_t port;
    bool loopback;
};

struct opennmsmodem_net_conn {
    SOCKET s;
};

static const opennmsmodem_net_host *host_services;

void opennmsmodem_port_net_init(const opennmsmodem_net_host *host) {
    host_services = host;
}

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
    return (uint64_t) opennmsmodem_system_mono_ns() / 1000000u;
}

// Winsock must be started once before the first socket call; it stays started for the life of the program.
static bool winsock_ready(void) {
    static bool done, ok;
    if (!done) {
        WSADATA d;
        ok = WSAStartup(MAKEWORD(2, 2), &d) == 0;
        done = true;
    }
    return ok;
}

static opennmsmodem_net_error error_of(int e) {
    switch (e) {
        // A bind with SO_EXCLUSIVEADDRUSE that meets a socket of another program that did not ask for exclusive use is
        // reported as an access error: the port is in use all the same.
        case WSAEADDRINUSE:
        case WSAEACCES:
            return OPENNMSMODEM_NET_IN_USE;
        case WSAEADDRNOTAVAIL:
        case WSAEAFNOSUPPORT:
        case WSAEINVAL:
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

static bool is_loopback(const struct sockaddr_storage *a) {
    if (a->ss_family == AF_INET)
        return ((const uint8_t *) &((const struct sockaddr_in *) a)->sin_addr)[0] == 127;
    if (a->ss_family == AF_INET6) {
        const struct in6_addr *v6 = &((const struct sockaddr_in6 *) a)->sin6_addr;
        if (IN6_IS_ADDR_LOOPBACK(v6))
            return true;
        // An IPv4-mapped address counts as the IPv4 one.
        return IN6_IS_ADDR_V4MAPPED(v6) && v6->s6_addr[12] == 127;
    }
    return false;
}

// Resolves a bind address; the IPv4 addresses come first.
static size_t resolve(const char *addr, uint16_t port, struct sockaddr_storage *out, size_t max) {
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

static SOCKET new_socket(int family) {
    // The socket is not inherited by the processes the program starts (the release helper).
    SOCKET s = WSASocketW(family, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    if (s == INVALID_SOCKET)
        s = WSASocketW(family, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_OVERLAPPED);
    if (s == INVALID_SOCKET)
        return s;
    SetHandleInformation((HANDLE) s, HANDLE_FLAG_INHERIT, 0);
    u_long nb = 1;
    if (ioctlsocket(s, FIONBIO, &nb) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

opennmsmodem_net_listener *opennmsmodem_port_net_listen(const char *addr, uint16_t port, opennmsmodem_net_error *error) {
    *error = OPENNMSMODEM_NET_OK;
    if (!addr || !*addr) {
        *error = OPENNMSMODEM_NET_BAD_ADDRESS;
        return NULL;
    }
    if (!winsock_ready()) {
        *error = OPENNMSMODEM_NET_FAILED;
        return NULL;
    }
    struct sockaddr_storage res[MAX_ADDRS];
    size_t nres = resolve(addr, port, res, MAX_ADDRS);
    if (nres == 0) {
        *error = OPENNMSMODEM_NET_BAD_ADDRESS;
        return NULL;
    }
    // VARA listens on IPv4 and host applications connect to 127.0.0.1: when a name resolves to several addresses
    // ("localhost" gives ::1 and 127.0.0.1), the IPv4 ones are tried first.
    SOCKET s = INVALID_SOCKET;
    int last = 0;
    for (int pass = 0; pass < 2 && s == INVALID_SOCKET; pass++)
        for (size_t i = 0; i < nres; i++) {
            const struct sockaddr *sa = (const struct sockaddr *) &res[i];
            if ((sa->sa_family == AF_INET) != (pass == 0))
                continue;
            int sl = sa->sa_family == AF_INET ? (int) sizeof(struct sockaddr_in) : (int) sizeof(struct sockaddr_in6);
            s = new_socket(sa->sa_family);
            if (s == INVALID_SOCKET) {
                last = WSAGetLastError();
                continue;
            }
            // SO_REUSEADDR on Windows lets another program bind the same port and take the connections; the exclusive
            // option refuses that.
            BOOL excl = TRUE;
            setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *) &excl, sizeof excl);
            if (bind(s, sa, sl) == 0 && listen(s, LISTEN_BACKLOG) == 0)
                break;
            last = WSAGetLastError();
            closesocket(s);
            s = INVALID_SOCKET;
        }
    if (s == INVALID_SOCKET) {
        *error = error_of(last);
        return NULL;
    }
    opennmsmodem_net_listener *l = calloc(1, sizeof *l);
    if (!l) {
        closesocket(s);
        *error = OPENNMSMODEM_NET_FAILED;
        return NULL;
    }
    l->s = s;
    struct sockaddr_storage bound;
    int bl = (int) sizeof bound;
    memset(&bound, 0, sizeof bound);
    if (getsockname(s, (struct sockaddr *) &bound, &bl) == 0) {
        l->port = port_of(&bound);
        l->loopback = is_loopback(&bound);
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
    closesocket(l->s);
    free(l);
}

// ---------------------------------------------------------------------------------------------------------------------
// Owner of a local client

// Fetches the TCP connection table of one family into a buffer the caller frees. Returns NULL when it cannot be read.
static void *tcp_table(ULONG family) {
    ULONG size = 0;
    GetExtendedTcpTable(NULL, &size, FALSE, family, TCP_TABLE_OWNER_PID_CONNECTIONS, 0);
    for (int tries = 0; tries < 4; tries++) {
        void *t = malloc(size ? size : 1);
        if (!t)
            return NULL;
        ULONG got = size;
        ULONG r = GetExtendedTcpTable(t, &got, FALSE, family, TCP_TABLE_OWNER_PID_CONNECTIONS, 0);
        if (r == NO_ERROR)
            return t;
        free(t);
        if (r != ERROR_INSUFFICIENT_BUFFER)
            return NULL;
        size = got + got / 8 + 64; // The table grew between the two calls.
    }
    return NULL;
}

// Process that owns the connection whose local end is peer and whose remote end is self: its identifier in *pid and 1, 0
// when no such connection is listed (the client is on another host), -1 when the table cannot be read.
static int owner_pid(const struct sockaddr_storage *peer, const struct sockaddr_storage *self, DWORD *pid) {
    if (peer->ss_family != self->ss_family)
        return -1;
    if (peer->ss_family == AF_INET) {
        const struct sockaddr_in *p = (const struct sockaddr_in *) peer, *q = (const struct sockaddr_in *) self;
        MIB_TCPTABLE_OWNER_PID *t = tcp_table(AF_INET);
        if (!t)
            return -1;
        int r = 0;
        for (DWORD i = 0; i < t->dwNumEntries && !r; i++) {
            const MIB_TCPROW_OWNER_PID *row = &t->table[i];
            if (row->dwLocalAddr == p->sin_addr.s_addr && (u_short) row->dwLocalPort == p->sin_port && row->dwRemoteAddr == q->sin_addr.s_addr &&
                (u_short) row->dwRemotePort == q->sin_port) {
                *pid = row->dwOwningPid;
                r = 1;
            }
        }
        free(t);
        return r;
    }
    if (peer->ss_family == AF_INET6) {
        const struct sockaddr_in6 *p = (const struct sockaddr_in6 *) peer, *q = (const struct sockaddr_in6 *) self;
        MIB_TCP6TABLE_OWNER_PID *t = tcp_table(AF_INET6);
        if (!t)
            return -1;
        int r = 0;
        for (DWORD i = 0; i < t->dwNumEntries && !r; i++) {
            const MIB_TCP6ROW_OWNER_PID *row = &t->table[i];
            if (!memcmp(row->ucLocalAddr, &p->sin6_addr, 16) && (u_short) row->dwLocalPort == p->sin6_port && !memcmp(row->ucRemoteAddr, &q->sin6_addr, 16) &&
                (u_short) row->dwRemotePort == q->sin6_port) {
                *pid = row->dwOwningPid;
                r = 1;
            }
        }
        free(t);
        return r;
    }
    return -1;
}

typedef struct {
    BYTE raw[sizeof(TOKEN_USER) + SID_CAP];
    TOKEN_USER *user;
} token_user;

// The user SID of a token, in u. False when it cannot be read.
static bool user_of_token(HANDLE tok, token_user *u) {
    DWORD n = 0;
    u->user = (TOKEN_USER *) u->raw;
    return GetTokenInformation(tok, TokenUser, u->raw, sizeof u->raw, &n) != 0;
}

// The account of the client in process pid, for a client on this host: 1 when the client may use the port, 0 when not,
// -1 when the process cannot be examined.
static int pid_allowed(DWORD pid, long want, long *rid_out) {
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p)
        return -1;
    HANDLE tok = NULL;
    bool got = OpenProcessToken(p, TOKEN_QUERY, &tok) != 0;
    CloseHandle(p);
    token_user client, self;
    HANDLE own = NULL;
    int r = -1;
    if (got && user_of_token(tok, &client) && OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &own) && user_of_token(own, &self)) {
        DWORD cnt = *GetSidSubAuthorityCount(client.user->User.Sid);
        long rid = cnt ? (long) *GetSidSubAuthority(client.user->User.Sid, cnt - 1) : -1;
        *rid_out = rid;
        // The local system account, the account of this process and the allowed account may use the port.
        r = IsWellKnownSid(client.user->User.Sid, WinLocalSystemSid) || EqualSid(client.user->User.Sid, self.user->User.Sid) || rid == want ? 1 : 0;
    }
    if (tok)
        CloseHandle(tok);
    if (own)
        CloseHandle(own);
    return r;
}

// Whether connection s may use the port: clients on other hosts always (they can only arrive when the listen address is not
// loopback, which opennmsmodem refuses unless --allow-remote-unauthenticated is given), local clients when their account is
// the local system, the account of this process, or the allowed one (the last number of the account SID, see --host-uid).
static bool peer_allowed(SOCKET s, long want, const char *label) {
    if (want < 0)
        return true;
    struct sockaddr_storage pa, la;
    int pl = (int) sizeof pa, ll = (int) sizeof la;
    DWORD pid = 0;
    int r = -1;
    if (getpeername(s, (struct sockaddr *) &pa, &pl) == 0 && getsockname(s, (struct sockaddr *) &la, &ll) == 0) {
        r = owner_pid(&pa, &la, &pid);
        // A loopback client is always local, so a missing entry means that its owner is unknown, not that it is remote.
        if (r == 0 && is_loopback(&pa))
            r = -1;
    }
    if (r == 0)
        return true;
    long rid = -1;
    int ok = r > 0 ? pid_allowed(pid, want, &rid) : -1;
    if (ok > 0)
        return true;
    if (ok == 0)
        say("%s: refusing a client of account %ld (allowed: %ld; see --host-uid)", label, rid, want);
    else
        say("%s: refusing a local client whose account cannot be determined (see --host-uid)", label);
    return false;
}

static void describe(SOCKET s, opennmsmodem_net_peer *peer) {
    struct sockaddr_storage a;
    int al = (int) sizeof a;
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
        SOCKET s = accept(l->s, NULL, NULL);
        if (s == INVALID_SOCKET) {
            int e = WSAGetLastError();
            if (e == WSAEWOULDBLOCK || e == WSAEINTR || e == WSAECONNRESET || e == WSAECONNABORTED)
                return 0;
            return -1;
        }
        SetHandleInformation((HANDLE) s, HANDLE_FLAG_INHERIT, 0);
        u_long nb = 1;
        if (ioctlsocket(s, FIONBIO, &nb) != 0) {
            closesocket(s);
            continue;
        }
        if (!peer_allowed(s, allowed_account, label)) {
            closesocket(s);
            continue;
        }
        BOOL one = TRUE;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *) &one, sizeof one);
        opennmsmodem_net_conn *c = malloc(sizeof *c);
        if (!c) {
            closesocket(s);
            return -1;
        }
        c->s = s;
        describe(s, peer);
        *conn = c;
        return 1;
    }
}

long opennmsmodem_port_net_recv(opennmsmodem_net_conn *c, uint8_t *buf, size_t n) {
    int r = recv(c->s, (char *) buf, (int) (n > 0x7fffffffu ? 0x7fffffffu : n), 0);
    if (r > 0)
        return (long) r;
    if (r == 0)
        return -1;
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINTR ? 0 : -1;
}

long opennmsmodem_port_net_send(opennmsmodem_net_conn *c, const uint8_t *buf, size_t n) {
    int r = send(c->s, (const char *) buf, (int) (n > 0x7fffffffu ? 0x7fffffffu : n), 0);
    if (r > 0)
        return (long) r;
    if (r == SOCKET_ERROR) {
        int e = WSAGetLastError();
        return e == WSAEWOULDBLOCK || e == WSAEINTR ? 0 : -1;
    }
    return -1;
}

void opennmsmodem_port_net_close(opennmsmodem_net_conn *c) {
    if (!c)
        return;
    closesocket(c->s);
    free(c);
}
