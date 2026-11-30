/// @file ptt_rigctld_windows.c
/// @brief Windows PTT driver "rigctld": the transmitter is keyed with the "T" command of Hamlib's rigctld, over TCP (Winsock).
///
/// Grammar: rigctld or rigctld:HOST:PORT; HOST is a name or an address (an IPv6 address goes in brackets,
/// rigctld:[::1]:4532). The default is 127.0.0.1:4532, the address rigctld listens on without options. The driver sends
/// "T 1" to key and "T 0" to release and waits for the answer "RPRT 0".
///
/// The audio loop must not stall, so every wait is short: the connection is made with a timeout of 500 ms and an answer is
/// waited for 300 ms. When a command fails the connection is closed (a late answer would otherwise be read as the answer of
/// the next command) and the next attempt waits one second before it connects again; in between set() fails at once.
///
/// rigctld keeps the transmitter keyed when this program ends without sending "T 0" (a crash, a power cut of the computer
/// that runs this program). A release tool named by the radio interface covers that case.
///
/// @par License
/// Released under the MIT License; the full text is in LICENSE.md.
///
/// @par Copyright
/// Copyright (c) 2026 opennms_group.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "opennmsmodem_common.h"
#include "ptt_windows.h"

#define RIG_CONNECT_MS 500
#define RIG_ANSWER_MS 300
#define RIG_RETRY_MS 1000

typedef struct {
    char host[128];
    char port[8];
    SOCKET s;          // INVALID_SOCKET while there is no connection.
    uint64_t retry_at; // Tick count (ms) before which no new connection is attempted.
} rig_state;

static uint64_t now_ms(void) {
    return (uint64_t) GetTickCount64();
}

// Waits for an event on s until the deadline; returns the WSAPoll() result (0 on timeout).
static int wait_sock(SOCKET s, short events, uint64_t deadline) {
    uint64_t now = now_ms();
    int left = deadline > now ? (int) (deadline - now) : 0;
    WSAPOLLFD p;
    p.fd = s;
    p.events = events;
    p.revents = 0;
    return WSAPoll(&p, 1, left);
}

// Connects to host:port with a timeout; returns the socket, or INVALID_SOCKET with the reason in why.
static SOCKET connect_to(const rig_state *st, char *why, size_t cap) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    int g = getaddrinfo(st->host, st->port, &hints, &res);
    if (g != 0) {
        snprintf(why, cap, "name lookup failed (error %d)", g);
        return INVALID_SOCKET;
    }
    SOCKET found = INVALID_SOCKET;
    snprintf(why, cap, "no address");
    uint64_t deadline = now_ms() + RIG_CONNECT_MS;
    for (const struct addrinfo *a = res; a && found == INVALID_SOCKET; a = a->ai_next) {
        SOCKET c = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (c == INVALID_SOCKET)
            continue;
        u_long nonblock = 1;
        ioctlsocket(c, FIONBIO, &nonblock);
        int err = 0;
        if (connect(c, a->ai_addr, (int) a->ai_addrlen) != 0) {
            err = WSAGetLastError();
            if (err == WSAEWOULDBLOCK) {
                err = WSAETIMEDOUT;
                if (wait_sock(c, POLLWRNORM, deadline) > 0) {
                    int len = sizeof err;
                    if (getsockopt(c, SOL_SOCKET, SO_ERROR, (char *) &err, &len) != 0)
                        err = WSAGetLastError();
                }
            }
        }
        if (err == 0) {
            int one = 1;
            setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *) &one, sizeof one);
            found = c;
        } else {
            snprintf(why, cap, err == WSAECONNREFUSED ? "connection refused" : err == WSAETIMEDOUT ? "timed out" : "winsock error %d", err);
            closesocket(c);
        }
    }
    freeaddrinfo(res);
    return found;
}

// Sends one command and reads the answer line; true when the answer is "RPRT 0".
static bool exchange(rig_state *st, const char *cmd, char *err) {
    int len = (int) strlen(cmd);
    if (send(st->s, cmd, len, 0) != len) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: cannot send the command (winsock error %d)", st->host, st->port, WSAGetLastError());
        return false;
    }
    char line[64];
    size_t n = 0;
    uint64_t deadline = now_ms() + RIG_ANSWER_MS;
    while (n < sizeof line - 1) {
        if (wait_sock(st->s, POLLRDNORM, deadline) <= 0) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: no answer within %d ms", st->host, st->port, RIG_ANSWER_MS);
            return false;
        }
        int r = recv(st->s, line + n, 1, 0);
        if (r == 0 || (r < 0 && WSAGetLastError() != WSAEWOULDBLOCK)) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: the connection was closed", st->host, st->port);
            return false;
        }
        if (r > 0 && line[n++] == '\n')
            break;
    }
    line[n] = 0;
    // rigctld answers "RPRT 0" for success and "RPRT -N" for a Hamlib error code.
    if (strncmp(line, "RPRT 0", 6) != 0) {
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = 0;
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: the command failed (%.60s)", st->host, st->port, line);
        return false;
    }
    return true;
}

static void drop(rig_state *st) {
    if (st->s != INVALID_SOCKET)
        closesocket(st->s);
    st->s = INVALID_SOCKET;
    st->retry_at = now_ms() + RIG_RETRY_MS;
}

bool ptt_windows_rigctld_open(const char *arg, void **state, char *err) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt rigctld: winsock cannot start");
        return false;
    }
    rig_state *st = opennmsmodem_calloc(1, sizeof *st);
    st->s = INVALID_SOCKET;
    snprintf(st->host, sizeof st->host, "127.0.0.1");
    snprintf(st->port, sizeof st->port, "4532");
    if (arg[0]) {
        // HOST:PORT, with the host in brackets when it is an IPv6 address.
        const char *host = arg, *colon;
        size_t hl;
        if (arg[0] == '[') {
            const char *close_br = strchr(arg, ']');
            host = arg + 1;
            hl = close_br ? (size_t) (close_br - host) : 0;
            colon = close_br && close_br[1] == ':' ? close_br + 1 : NULL;
        } else {
            colon = strrchr(arg, ':');
            hl = colon ? (size_t) (colon - arg) : 0;
        }
        char *end = NULL;
        unsigned long port = colon && colon[1] ? strtoul(colon + 1, &end, 10) : 0;
        if (!colon || hl == 0 || hl >= sizeof st->host || !end || *end || port < 1 || port > 65535) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt rigctld:%.80s: expected rigctld[:HOST:PORT], for example rigctld:127.0.0.1:4532", arg);
            opennmsmodem_free(st);
            WSACleanup();
            return false;
        }
        memcpy(st->host, host, hl);
        st->host[hl] = 0;
        snprintf(st->port, sizeof st->port, "%lu", port);
    }
    char why[96];
    st->s = connect_to(st, why, sizeof why);
    if (st->s == INVALID_SOCKET) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt rigctld: cannot connect to %.100s:%.8s: %.60s (is rigctld running?)", st->host, st->port, why);
        opennmsmodem_free(st);
        WSACleanup();
        return false;
    }
    // The transmitter is released first, so that the state of the radio is known.
    if (!exchange(st, "T 0\n", err)) {
        drop(st);
        opennmsmodem_free(st);
        WSACleanup();
        return false;
    }
    *state = st;
    return true;
}

bool ptt_windows_rigctld_set(void *state, bool keyed, char *err) {
    rig_state *st = state;
    if (st->s == INVALID_SOCKET) {
        if (now_ms() < st->retry_at) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: not connected, waiting to retry", st->host, st->port);
            return false;
        }
        char why[96];
        st->s = connect_to(st, why, sizeof why);
        if (st->s == INVALID_SOCKET) {
            st->retry_at = now_ms() + RIG_RETRY_MS;
            snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld: cannot connect to %.100s:%.8s: %.60s", st->host, st->port, why);
            return false;
        }
    }
    if (!exchange(st, keyed ? "T 1\n" : "T 0\n", err)) {
        drop(st);
        return false;
    }
    return true;
}

void ptt_windows_rigctld_close(void *state) {
    rig_state *st = state;
    char err[OPENNMSMODEM_PTT_ERR];
    // A last attempt to release the transmitter, whatever the earlier state of the connection.
    if (st->s != INVALID_SOCKET || now_ms() >= st->retry_at)
        ptt_windows_rigctld_set(st, false, err);
    if (st->s != INVALID_SOCKET)
        closesocket(st->s);
    opennmsmodem_free(st);
    WSACleanup();
}
