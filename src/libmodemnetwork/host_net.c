/// @file host_net.c
/// @brief Host servers: command and data ports with one client each, and the multi-client KISS port. Platform independent:
///        the network is reached through the network port (port/network/opennmsmodem_port_network.h) and every call comes
///        from the one thread that runs the modem.
///
/// The servers poll the port: every call of the API first moves what the network has for the servers (accepts a client,
/// reads what arrived, writes what is queued) and then does what it was asked. Nothing blocks and no thread is created.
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

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "host.h"
#include "opennmsmodem_port_network.h"

#define RETRY_MS 100  // Pause between two attempts to listen again.
#define PUMP_CHUNKS 8 // Reads of one client per call of the API.
#define PUMP_ACCEPTS 4
#define CMD_CHUNK 4096
#define INPUT_QUEUE_SOFT OPENNMSMODEM_HOST_INPUT_QUEUE // Clients are not read while this many inputs wait.

static void default_log(const char *line) {
    fprintf(stderr, "opennmsmodem: %s\n", line);
}

static void (*log_fn)(const char *line) = default_log;

void opennmsmodem_host_set_log(void (*f)(const char *line)) {
    log_fn = f ? f : default_log;
}

static void say(const char *fmt, ...) OPENNMSMODEM_PRINTF(1, 2);

static void say(const char *fmt, ...) {
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    log_fn(b);
}

// The network port writes its messages (refused clients) to the same log.
static void port_log(const char *msg) {
    say("%s", msg);
}

static const opennmsmodem_net_host port_host = {port_log};

static void port_ready(void) {
    static bool ready;
    if (!ready) {
        opennmsmodem_port_net_init(&port_host);
        ready = true;
    }
}

// Account allowed besides the privileged one and the one the program runs as; negative for no check.
static long allowed_uid = -1;

void opennmsmodem_host_set_allowed_uid(long uid) {
    allowed_uid = uid < 0 ? -1 : uid;
}

// The reason of a failed listen as an errno value, for the callers that report it with strerror().
static void set_errno(opennmsmodem_net_error e) {
    switch (e) {
        case OPENNMSMODEM_NET_BAD_ADDRESS:
            errno = EINVAL;
            break;
        case OPENNMSMODEM_NET_IN_USE:
#ifdef EADDRINUSE
            errno = EADDRINUSE;
#else
            errno = EBUSY;
#endif
            break;
        case OPENNMSMODEM_NET_DENIED:
#ifdef EACCES
            errno = EACCES;
#else
            errno = EPERM;
#endif
            break;
        default:
            errno = EIO;
            break;
    }
}

// Listens on addr and port; an empty address is refused: a resolver may treat it like NULL and bind every interface.
static opennmsmodem_net_listener *listen_on(const char *addr, uint16_t port) {
    if (!addr || !*addr) {
        errno = EINVAL;
        return NULL;
    }
    port_ready();
    opennmsmodem_net_error e = OPENNMSMODEM_NET_OK;
    opennmsmodem_net_listener *l = opennmsmodem_port_net_listen(addr, port, &e);
    if (!l)
        set_errno(e == OPENNMSMODEM_NET_OK ? OPENNMSMODEM_NET_FAILED : e);
    return l;
}

// First in, first out list of inputs.

typedef struct fnode {
    struct fnode *next;
    void *item;
} fnode;

typedef struct {
    fnode *head, *tail;
    size_t n;
} fifo;

static void fifo_push(fifo *f, void *item) {
    fnode *x = opennmsmodem_malloc(sizeof *x);
    x->next = NULL;
    x->item = item;
    if (f->tail)
        f->tail->next = x;
    else
        f->head = x;
    f->tail = x;
    f->n++;
}

static void *fifo_pop(fifo *f) {
    fnode *x = f->head;
    if (!x)
        return NULL;
    void *item = x->item;
    f->head = x->next;
    if (!f->head)
        f->tail = NULL;
    f->n--;
    opennmsmodem_free(x);
    return item;
}

// A client: its connection, the bytes not yet taken by the network and the state of its read side.

typedef struct wbuf {
    struct wbuf *next;
    size_t n, off;
    uint8_t b[];
} wbuf;

typedef struct {
    opennmsmodem_net_conn *conn; // NULL while no client is attached.
    wbuf *head, *tail;
    size_t queued; // Bytes not yet taken by the network.
    bool broken;   // The connection failed or must be closed: the owner closes it.
    char peer[OPENNMSMODEM_NET_TEXT];
} link;

static void link_attach(link *l, opennmsmodem_net_conn *c, const opennmsmodem_net_peer *p) {
    memset(l, 0, sizeof *l);
    l->conn = c;
    snprintf(l->peer, sizeof l->peer, "%s", p->text[0] ? p->text : "client");
}

// Offers the queued bytes to the network until it takes no more.
static void link_flush(link *l) {
    while (l->head && !l->broken) {
        wbuf *b = l->head;
        long r = opennmsmodem_port_net_send(l->conn, b->b + b->off, b->n - b->off);
        if (r < 0) {
            l->broken = true;
            break;
        }
        if (r == 0)
            break;
        b->off += (size_t) r;
        l->queued -= (size_t) r;
        if (b->off == b->n) {
            l->head = b->next;
            if (!l->head)
                l->tail = NULL;
            opennmsmodem_free(b);
        }
    }
}

// Queues bytes for the client and sends what the network takes. A client that lags more than
// OPENNMSMODEM_HOST_QUEUE_BYTES behind is closed.
static void link_send(link *l, const uint8_t *b, size_t n) {
    if (!l->conn || l->broken || n == 0)
        return;
    if (l->queued > 0 && l->queued + n > OPENNMSMODEM_HOST_QUEUE_BYTES) {
        say("%s is %zu bytes behind; closing it", l->peer, l->queued);
        l->broken = true;
        return;
    }
    wbuf *x = opennmsmodem_malloc(sizeof *x + n);
    x->next = NULL;
    x->n = n;
    x->off = 0;
    memcpy(x->b, b, n);
    if (l->tail)
        l->tail->next = x;
    else
        l->head = x;
    l->tail = x;
    l->queued += n;
    link_flush(l);
}

// Sends what is still queued once more, closes the connection and forgets the client.
static void link_close(link *l) {
    if (!l->conn)
        return;
    link_flush(l);
    opennmsmodem_port_net_close(l->conn);
    while (l->head) {
        wbuf *x = l->head;
        l->head = x->next;
        opennmsmodem_free(x);
    }
    memset(l, 0, sizeof *l);
}

// Command and data ports.

enum { PORT_CMD = 0, PORT_DATA = 1 };

struct opennmsmodem_host {
    fifo input;
    opennmsmodem_net_listener *lis[2]; // NULL while a client is attached (or while listening again is being retried).
    link slot[2];
    uint64_t retry_ms[2]; // Earliest time of the next attempt to listen again.
    uint16_t port[2];
    bool hold;
    bool loopback;  // The ports are bound to a loopback address.
    char addr[256]; // Bind address, to listen again when the client leaves.
    uint8_t *dbuf;  // Read buffer of the data port.
    char line[OPENNMSMODEM_HOST_MAX_LINE + 1];
    size_t len; // Bytes of the command line in progress.
    bool lng;   // The command line in progress exceeded the limit.
};

static void push_input(opennmsmodem_host *h, opennmsmodem_input_kind kind, const uint8_t *data, size_t n, const opennmsmodem_command *cmd) {
    opennmsmodem_host_input *in = opennmsmodem_calloc(1, sizeof *in);
    in->kind = kind;
    if (cmd)
        in->cmd = *cmd;
    if (data)
        opennmsmodem_vec_append(&in->data, data, n);
    fifo_push(&h->input, in);
}

void opennmsmodem_host_input_free(opennmsmodem_host_input *in) {
    opennmsmodem_vec_free(&in->data);
}

static const char *const accept_label[2] = {"host-cmd-accept", "host-data-accept"};

// Takes a waiting client. Like VARA, the port stops listening while its client is attached: a second client is refused
// by the network stack.
static void host_accept(opennmsmodem_host *h, int which) {
    if (h->slot[which].conn || !h->lis[which])
        return;
    opennmsmodem_net_conn *c = NULL;
    opennmsmodem_net_peer peer;
    memset(&peer, 0, sizeof peer);
    if (opennmsmodem_port_net_accept(h->lis[which], allowed_uid, accept_label[which], &c, &peer) != 1)
        return;
    opennmsmodem_port_net_listener_close(h->lis[which]);
    h->lis[which] = NULL;
    link_attach(&h->slot[which], c, &peer);
    // Only a command client is announced: the modem greets the host on the command port.
    if (which == PORT_CMD) {
        h->len = 0;
        h->lng = false;
        push_input(h, OPENNMSMODEM_IN_CONNECTED, NULL, 0, NULL);
    }
}

// Splits what the command client sent into lines and queues the commands.
static void host_commands(opennmsmodem_host *h, const uint8_t *buf, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint8_t b = buf[i];
        if (b == '\r') {
            h->line[h->len] = 0;
            size_t l = h->len;
            h->len = 0;
            if (h->lng) {
                // A line longer than OPENNMSMODEM_HOST_MAX_LINE is answered like any other unknown command; its start is kept.
                h->lng = false;
                push_input(h, OPENNMSMODEM_IN_WRONG, (const uint8_t *) h->line, l, NULL);
                continue;
            }
            opennmsmodem_command c;
            if (memchr(h->line, 0, l) == NULL && opennmsmodem_cmd_parse(h->line, &c))
                push_input(h, OPENNMSMODEM_IN_COMMAND, NULL, 0, &c);
            else
                push_input(h, OPENNMSMODEM_IN_WRONG, (const uint8_t *) h->line, l, NULL);
        } else if (b == '\n') {
        } else if (h->len >= OPENNMSMODEM_HOST_MAX_LINE) {
            h->lng = true;
        } else if (!h->lng) {
            h->line[h->len++] = (char) b;
        }
    }
}

static void host_read(opennmsmodem_host *h, int which) {
    link *l = &h->slot[which];
    for (int i = 0; i < PUMP_CHUNKS && l->conn && !l->broken && h->input.n < INPUT_QUEUE_SOFT; i++) {
        if (which == PORT_DATA && h->hold)
            return;
        uint8_t small[CMD_CHUNK];
        uint8_t *buf = which == PORT_CMD ? small : h->dbuf;
        long n = opennmsmodem_port_net_recv(l->conn, buf, which == PORT_CMD ? sizeof small : OPENNMSMODEM_HOST_DATA_CHUNK);
        if (n < 0) {
            l->broken = true;
            return;
        }
        if (n == 0)
            return;
        if (which == PORT_CMD)
            host_commands(h, buf, (size_t) n);
        else
            push_input(h, OPENNMSMODEM_IN_DATA, buf, (size_t) n, NULL);
    }
}

// Listens again on the ports that lost their listener, spacing the attempts when the port cannot be bound.
static void host_relisten(opennmsmodem_host *h) {
    uint64_t now = opennmsmodem_port_net_clock_ms();
    for (int k = 0; k < 2; k++) {
        if (h->slot[k].conn || h->lis[k] || now < h->retry_ms[k])
            continue;
        h->lis[k] = listen_on(h->addr, h->port[k]);
        if (!h->lis[k])
            h->retry_ms[k] = now + RETRY_MS;
    }
}

// Does what the network has for the servers; called first by every function of the API.
static void host_pump(opennmsmodem_host *h) {
    for (int k = 0; k < 2; k++)
        host_accept(h, k);
    for (int k = 0; k < 2; k++)
        host_read(h, k);
    for (int k = 0; k < 2; k++)
        if (h->slot[k].conn)
            link_flush(&h->slot[k]);
    // One client leaving ends the session: both ports are closed and listen again.
    bool ended = false;
    for (int k = 0; k < 2; k++)
        ended = ended || h->slot[k].broken;
    if (ended) {
        for (int k = 0; k < 2; k++)
            link_close(&h->slot[k]);
        // The session ends before the ports listen again: the station stops answering calls and drops its link even when
        // a port cannot be bound again at once.
        push_input(h, OPENNMSMODEM_IN_CLOSED, NULL, 0, NULL);
    }
    host_relisten(h);
}

opennmsmodem_host *opennmsmodem_host_bind(const char *addr, uint16_t port) {
    opennmsmodem_net_listener *cl = listen_on(addr, port);
    if (!cl)
        return NULL;
    uint16_t dp = 0;
    if (port != 0) {
        if (port == 65535) {
            opennmsmodem_port_net_listener_close(cl);
            errno = EINVAL;
            return NULL;
        }
        dp = (uint16_t) (port + 1);
    }
    opennmsmodem_net_listener *dl = listen_on(addr, dp);
    if (!dl) {
        int e = errno;
        opennmsmodem_port_net_listener_close(cl);
        errno = e;
        return NULL;
    }
    opennmsmodem_host *h = opennmsmodem_calloc(1, sizeof *h);
    h->lis[PORT_CMD] = cl;
    h->lis[PORT_DATA] = dl;
    h->port[PORT_CMD] = opennmsmodem_port_net_listener_port(cl);
    h->port[PORT_DATA] = opennmsmodem_port_net_listener_port(dl);
    snprintf(h->addr, sizeof h->addr, "%s", addr);
    h->loopback = opennmsmodem_port_net_listener_is_loopback(cl);
    h->dbuf = opennmsmodem_malloc(OPENNMSMODEM_HOST_DATA_CHUNK);
    return h;
}

void opennmsmodem_host_free(opennmsmodem_host *h) {
    if (!h)
        return;
    for (int k = 0; k < 2; k++) {
        link_close(&h->slot[k]);
        opennmsmodem_port_net_listener_close(h->lis[k]);
    }
    opennmsmodem_host_input *in;
    while ((in = fifo_pop(&h->input))) {
        opennmsmodem_host_input_free(in);
        opennmsmodem_free(in);
    }
    opennmsmodem_free(h->dbuf);
    opennmsmodem_free(h);
}

bool opennmsmodem_host_try_recv(opennmsmodem_host *h, opennmsmodem_host_input *out) {
    host_pump(h);
    opennmsmodem_host_input *in = fifo_pop(&h->input);
    if (!in)
        return false;
    *out = *in;
    opennmsmodem_free(in);
    return true;
}

void opennmsmodem_host_hold_data(opennmsmodem_host *h, bool on) {
    h->hold = on;
}

void opennmsmodem_host_line(opennmsmodem_host *h, const char *s) {
    host_pump(h);
    size_t n = strlen(s);
    uint8_t *b = opennmsmodem_malloc(n + 1);
    memcpy(b, s, n);
    b[n] = '\r';
    link_send(&h->slot[PORT_CMD], b, n + 1);
    opennmsmodem_free(b);
}

void opennmsmodem_host_data(opennmsmodem_host *h, const uint8_t *b, size_t n) {
    host_pump(h);
    link_send(&h->slot[PORT_DATA], b, n);
}

bool opennmsmodem_host_has_cmd_client(opennmsmodem_host *h) {
    host_pump(h);
    return h->slot[PORT_CMD].conn != NULL;
}

bool opennmsmodem_host_has_data_client(opennmsmodem_host *h) {
    host_pump(h);
    return h->slot[PORT_DATA].conn != NULL;
}

bool opennmsmodem_host_is_loopback(const opennmsmodem_host *h) {
    return h->loopback;
}

uint16_t opennmsmodem_host_cmd_port(const opennmsmodem_host *h) {
    return h->port[PORT_CMD];
}

uint16_t opennmsmodem_host_data_port(const opennmsmodem_host *h) {
    return h->port[PORT_DATA];
}

// KISS.

#define FESC 0xDB
#define TFEND 0xDC
#define TFESC 0xDD
#define MAX_FRAME 5000
// The shortest AX.25 UI frame: two 7-byte addresses, the control field and the PID. Shorter data frames are not frames.
#define MIN_UI_FRAME 16
#define CMD_ANY_LENGTH 2
// KISS command byte: the low nibble is the command, the high nibble the port.
#define KISS_CMD_MASK 0x0F
#define KISS_PORT_SHIFT 4

void opennmsmodem_kiss_escape(uint8_t cmd, const uint8_t *data, size_t n, opennmsmodem_bytes *out) {
    opennmsmodem_vec_push(out, OPENNMSMODEM_KISS_FEND);
    opennmsmodem_vec_push(out, cmd);
    for (size_t i = 0; i < n; i++) {
        if (data[i] == OPENNMSMODEM_KISS_FEND) {
            opennmsmodem_vec_push(out, FESC);
            opennmsmodem_vec_push(out, TFEND);
        } else if (data[i] == FESC) {
            opennmsmodem_vec_push(out, FESC);
            opennmsmodem_vec_push(out, TFESC);
        } else {
            opennmsmodem_vec_push(out, data[i]);
        }
    }
    opennmsmodem_vec_push(out, OPENNMSMODEM_KISS_FEND);
}

static void unescape(const uint8_t *b, size_t n, opennmsmodem_bytes *out) {
    size_t i = 0;
    while (i < n) {
        if (b[i] == FESC && i + 1 < n && b[i + 1] == TFEND) {
            opennmsmodem_vec_push(out, OPENNMSMODEM_KISS_FEND);
            i += 2;
        } else if (b[i] == FESC && i + 1 < n && b[i + 1] == TFESC) {
            opennmsmodem_vec_push(out, FESC);
            i += 2;
        } else {
            opennmsmodem_vec_push(out, b[i]);
            i++;
        }
    }
}

void opennmsmodem_kiss_deframer_feed(opennmsmodem_kiss_deframer *d, const uint8_t *bytes, size_t n, opennmsmodem_kiss_frames *out) {
    for (size_t i = 0; i < n; i++) {
        uint8_t b = bytes[i];
        if (b != OPENNMSMODEM_KISS_FEND) {
            if (d->acc.n < MAX_FRAME)
                opennmsmodem_vec_push(&d->acc, b);
            else
                d->long_ = true;
            continue;
        }
        bool lng = d->long_;
        d->long_ = false;
        if (d->acc.n > 0) {
            uint8_t cmd = d->acc.v[0] & KISS_CMD_MASK;
            uint8_t port = d->acc.v[0] >> KISS_PORT_SHIFT;
            if (!lng && cmd <= CMD_ANY_LENGTH && (cmd == CMD_ANY_LENGTH || d->acc.n - 1 >= MIN_UI_FRAME)) {
                opennmsmodem_kiss_frame_in f = {cmd, port, {0}};
                unescape(d->acc.v + 1, d->acc.n - 1, &f.data);
                opennmsmodem_vec_push(out, f);
            }
        }
        d->acc.n = 0;
    }
}

typedef struct {
    link l;
    opennmsmodem_kiss_deframer d;
    bool port_logged;
} kclient;

struct opennmsmodem_kiss_server {
    fifo input;
    opennmsmodem_net_listener *lis;
    kclient clients[OPENNMSMODEM_KISS_MAX_CLIENTS];
    uint16_t port;
};

static void kiss_drop(kclient *c) {
    link_close(&c->l);
    opennmsmodem_vec_free(&c->d.acc);
    memset(c, 0, sizeof *c);
}

static void kiss_accept(opennmsmodem_kiss_server *k) {
    for (int n = 0; n < PUMP_ACCEPTS; n++) {
        opennmsmodem_net_conn *conn = NULL;
        opennmsmodem_net_peer peer;
        memset(&peer, 0, sizeof peer);
        if (opennmsmodem_port_net_accept(k->lis, allowed_uid, "kiss-accept", &conn, &peer) != 1)
            return;
        kclient *free_slot = NULL;
        for (int i = 0; i < OPENNMSMODEM_KISS_MAX_CLIENTS && !free_slot; i++)
            if (!k->clients[i].l.conn)
                free_slot = &k->clients[i];
        if (!free_slot) {
            opennmsmodem_port_net_close(conn);
            continue;
        }
        memset(free_slot, 0, sizeof *free_slot);
        link_attach(&free_slot->l, conn, &peer);
    }
}

static void kiss_read(opennmsmodem_kiss_server *k, kclient *c) {
    uint8_t buf[CMD_CHUNK];
    for (int i = 0; i < PUMP_CHUNKS && c->l.conn && !c->l.broken && k->input.n < INPUT_QUEUE_SOFT; i++) {
        long n = opennmsmodem_port_net_recv(c->l.conn, buf, sizeof buf);
        if (n < 0) {
            c->l.broken = true;
            return;
        }
        if (n == 0)
            return;
        opennmsmodem_kiss_frames fr = {0};
        opennmsmodem_kiss_deframer_feed(&c->d, buf, (size_t) n, &fr);
        for (size_t j = 0; j < fr.n; j++) {
            opennmsmodem_kiss_frame_in *f = opennmsmodem_malloc(sizeof *f);
            *f = fr.v[j];
            if (f->port != 0) {
                // The modem has one radio, so only port 0 is served. The frame is discarded; the client is told once.
                if (!c->port_logged) {
                    say("KISS client sent a frame for port %u; only port 0 is served, other ports are discarded", (unsigned) f->port);
                    c->port_logged = true;
                }
                opennmsmodem_vec_free(&f->data);
                opennmsmodem_free(f);
                continue;
            }
            fifo_push(&k->input, f);
        }
        opennmsmodem_vec_free(&fr);
    }
}

static void kiss_pump(opennmsmodem_kiss_server *k) {
    kiss_accept(k);
    for (int i = 0; i < OPENNMSMODEM_KISS_MAX_CLIENTS; i++) {
        kclient *c = &k->clients[i];
        if (!c->l.conn)
            continue;
        kiss_read(k, c);
        link_flush(&c->l);
        if (c->l.broken)
            kiss_drop(c);
    }
}

opennmsmodem_kiss_server *opennmsmodem_kiss_server_bind(const char *addr, uint16_t port) {
    opennmsmodem_net_listener *l = listen_on(addr, port);
    if (!l)
        return NULL;
    opennmsmodem_kiss_server *k = opennmsmodem_calloc(1, sizeof *k);
    k->lis = l;
    k->port = opennmsmodem_port_net_listener_port(l);
    return k;
}

static void kiss_free_frame(opennmsmodem_kiss_frame_in *f) {
    opennmsmodem_vec_free(&f->data);
    opennmsmodem_free(f);
}

void opennmsmodem_kiss_server_free(opennmsmodem_kiss_server *k) {
    if (!k)
        return;
    for (int i = 0; i < OPENNMSMODEM_KISS_MAX_CLIENTS; i++)
        kiss_drop(&k->clients[i]);
    opennmsmodem_port_net_listener_close(k->lis);
    opennmsmodem_kiss_frame_in *f;
    while ((f = fifo_pop(&k->input)))
        kiss_free_frame(f);
    opennmsmodem_free(k);
}

bool opennmsmodem_kiss_server_has_clients(opennmsmodem_kiss_server *k) {
    kiss_pump(k);
    for (int i = 0; i < OPENNMSMODEM_KISS_MAX_CLIENTS; i++)
        if (k->clients[i].l.conn)
            return true;
    return false;
}

void opennmsmodem_kiss_server_send(opennmsmodem_kiss_server *k, uint8_t cmd, const uint8_t *data, size_t n) {
    kiss_pump(k);
    opennmsmodem_bytes f = {0};
    opennmsmodem_kiss_escape(cmd, data, n, &f);
    for (int i = 0; i < OPENNMSMODEM_KISS_MAX_CLIENTS; i++)
        if (k->clients[i].l.conn)
            link_send(&k->clients[i].l, f.v, f.n);
    opennmsmodem_vec_free(&f);
}

bool opennmsmodem_kiss_server_try_recv(opennmsmodem_kiss_server *k, opennmsmodem_kiss_frame_in *out) {
    kiss_pump(k);
    opennmsmodem_kiss_frame_in *f = fifo_pop(&k->input);
    if (!f)
        return false;
    *out = *f;
    opennmsmodem_free(f);
    return true;
}

uint16_t opennmsmodem_kiss_server_port(const opennmsmodem_kiss_server *k) {
    return k->port;
}
