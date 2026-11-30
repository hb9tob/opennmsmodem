/// @file ptt_rigctld_linux.c
/// @brief Linux PTT driver "rigctld": the transmitter is keyed with the "T" command of Hamlib's rigctld, over TCP.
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

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "opennmsmodem_common.h"
#include "ptt_linux.h"

#define RIG_CONNECT_MS 500
#define RIG_ANSWER_MS 300
#define RIG_RETRY_MS 1000

typedef struct {
    char host[128];
    char port[8];
    int fd;           // -1 while there is no connection.
    int64_t retry_at; // Monotonic ms before which no new connection is attempted.
} rig_state;

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// Waits for an event on fd until the deadline; returns the poll() result (0 on timeout).
static int wait_fd(int fd, short events, int64_t deadline) {
    for (;;) {
        int64_t left = deadline - now_ms();
        if (left < 0)
            left = 0;
        struct pollfd p = {fd, events, 0};
        int r = poll(&p, 1, (int) left);
        if (r < 0 && errno == EINTR)
            continue;
        return r;
    }
}

// Connects to host:port with a timeout; returns the descriptor or -1 with errno-style text in why.
static int connect_to(const rig_state *s, char *why, size_t cap) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    int g = getaddrinfo(s->host, s->port, &hints, &res);
    if (g != 0) {
        snprintf(why, cap, "%s", gai_strerror(g));
        return -1;
    }
    int fd = -1;
    snprintf(why, cap, "no address");
    int64_t deadline = now_ms() + RIG_CONNECT_MS;
    for (const struct addrinfo *a = res; a && fd < 0; a = a->ai_next) {
        int c = socket(a->ai_family, a->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC, a->ai_protocol);
        if (c < 0)
            continue;
        int rc = connect(c, a->ai_addr, a->ai_addrlen);
        int e = rc == 0 ? 0 : errno;
        if (rc != 0 && e == EINPROGRESS) {
            e = ETIMEDOUT;
            if (wait_fd(c, POLLOUT, deadline) > 0) {
                socklen_t len = sizeof e;
                if (getsockopt(c, SOL_SOCKET, SO_ERROR, &e, &len) != 0)
                    e = errno;
            }
        }
        if (e == 0) {
            int one = 1;
            setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
            fd = c;
        } else {
            snprintf(why, cap, "%s", strerror(e));
            close(c);
        }
    }
    freeaddrinfo(res);
    return fd;
}

// Sends one command and reads the answer line; true when the answer is "RPRT 0".
static bool exchange(rig_state *s, const char *cmd, char *err) {
    size_t len = strlen(cmd);
    if (send(s->fd, cmd, len, MSG_NOSIGNAL) != (ssize_t) len) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: cannot send the command: %.80s", s->host, s->port, strerror(errno));
        return false;
    }
    char line[64];
    size_t n = 0;
    int64_t deadline = now_ms() + RIG_ANSWER_MS;
    while (n < sizeof line - 1) {
        if (wait_fd(s->fd, POLLIN, deadline) <= 0) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: no answer within %d ms", s->host, s->port, RIG_ANSWER_MS);
            return false;
        }
        ssize_t r = recv(s->fd, line + n, 1, 0);
        if (r == 0 || (r < 0 && errno != EAGAIN && errno != EINTR)) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: the connection was closed", s->host, s->port);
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
        snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: the command failed (%.60s)", s->host, s->port, line);
        return false;
    }
    return true;
}

static void drop(rig_state *s) {
    if (s->fd >= 0)
        close(s->fd);
    s->fd = -1;
    s->retry_at = now_ms() + RIG_RETRY_MS;
}

bool ptt_linux_rigctld_open(const char *arg, void **state, char *err) {
    rig_state *s = opennmsmodem_calloc(1, sizeof *s);
    s->fd = -1;
    snprintf(s->host, sizeof s->host, "127.0.0.1");
    snprintf(s->port, sizeof s->port, "4532");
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
        if (!colon || hl == 0 || hl >= sizeof s->host || !end || *end || port < 1 || port > 65535) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt rigctld:%.80s: expected rigctld[:HOST:PORT], for example rigctld:127.0.0.1:4532", arg);
            opennmsmodem_free(s);
            return false;
        }
        memcpy(s->host, host, hl);
        s->host[hl] = 0;
        snprintf(s->port, sizeof s->port, "%lu", port);
    }
    char why[96];
    s->fd = connect_to(s, why, sizeof why);
    if (s->fd < 0) {
        snprintf(err, OPENNMSMODEM_PTT_ERR, "--ptt rigctld: cannot connect to %.100s:%.8s: %.90s (is rigctld running?)", s->host, s->port, why);
        opennmsmodem_free(s);
        return false;
    }
    // The transmitter is released first, so that the state of the radio is known.
    if (!exchange(s, "T 0\n", err)) {
        drop(s);
        opennmsmodem_free(s);
        return false;
    }
    *state = s;
    return true;
}

bool ptt_linux_rigctld_set(void *state, bool keyed, char *err) {
    rig_state *s = state;
    if (s->fd < 0) {
        if (now_ms() < s->retry_at) {
            snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld %.100s:%.8s: not connected, waiting to retry", s->host, s->port);
            return false;
        }
        char why[96];
        s->fd = connect_to(s, why, sizeof why);
        if (s->fd < 0) {
            s->retry_at = now_ms() + RIG_RETRY_MS;
            snprintf(err, OPENNMSMODEM_PTT_ERR, "PTT rigctld: cannot connect to %.100s:%.8s: %.90s", s->host, s->port, why);
            return false;
        }
    }
    if (!exchange(s, keyed ? "T 1\n" : "T 0\n", err)) {
        drop(s);
        return false;
    }
    return true;
}

void ptt_linux_rigctld_close(void *state) {
    rig_state *s = state;
    char err[OPENNMSMODEM_PTT_ERR];
    // A last attempt to release the transmitter, whatever the earlier state of the connection.
    if (s->fd >= 0 || now_ms() >= s->retry_at)
        ptt_linux_rigctld_set(s, false, err);
    if (s->fd >= 0)
        close(s->fd);
    opennmsmodem_free(s);
}
