/**
 * @file opennmsmodem_port_network.h
 * @brief Network porting layer: the contract between the host servers of the modem and the network stack of one platform.
 *
 * The host servers (libmodemnetwork: the VARA command and data ports and the KISS port) need a way to listen for TCP
 * clients, to accept them and to move bytes. This header is the whole contract. It names no operating system, no socket
 * API and no thread library: only C11 and the standard headers <stdbool.h>, <stddef.h> and <stdint.h> are used, so a
 * port can be written for a desktop system, a real-time kernel with a TCP/IP stack (lwIP and the like) or any other
 * transport that behaves like a byte stream.
 *
 * @par Concepts
 * - **Listener.** A bound, listening endpoint (opennmsmodem_net_listener). A port allocates it in
 *   opennmsmodem_port_net_listen() and the program releases it with opennmsmodem_port_net_listener_close().
 * - **Connection.** An accepted client (opennmsmodem_net_conn): an ordered byte stream in both directions.
 * - **Polling, not blocking.** Every function returns at once. There are no callbacks, no threads and no blocking waits
 *   in the contract: the host servers call the port from the one thread that runs the modem, ten times per second or
 *   faster, and a port that wants events (an RTOS stack that fills buffers from an interrupt) keeps them in its own
 *   queues until the next call. A port may use threads of its own internally; the program never calls it from two
 *   threads at once.
 * - **Account.** The "account" is an integer identity of the user that owns a client on the same host (a Unix user id).
 *   A platform without accounts ignores it.
 *
 * @par What a port has to provide
 * A port is a directory `port/network/<name>/` with a CMakeLists.txt that defines the library target
 * `opennmsmodem_port_network` and implements these functions:
 * - opennmsmodem_port_net_init(), opennmsmodem_port_net_clock_ms()
 * - opennmsmodem_port_net_listen(), opennmsmodem_port_net_listener_port(), opennmsmodem_port_net_listener_is_loopback()
 *   and opennmsmodem_port_net_listener_close()
 * - opennmsmodem_port_net_accept()
 * - opennmsmodem_port_net_recv(), opennmsmodem_port_net_send() and opennmsmodem_port_net_close()
 *
 * `port/network/linux` is the complete implementation (BSD sockets, owner lookup through sock_diag).
 * `port/network/example` is a small, fully commented implementation on an in-memory network, to copy when starting a
 * new port; it needs no operating system and doubles as the test double of the host servers.
 *
 * @par What stays in the program
 * Everything that is protocol: the command parser, the one-client-per-port rule, the KISS framing, the output queues and
 * their limit, back-pressure and the session logic live in libmodemnetwork and are the same on every platform.
 *
 * @par Real-time behaviour
 * The functions run in the modem thread, between two audio blocks. They must not block, sleep or wait for the network.
 *
 * @par License
 * Released under the MIT License; the full text is in LICENSE.md.
 *
 * @par Copyright
 * Copyright (c) 2026 opennms_group.
 *
 * @par Origin
 * Based on the code of xara, written by x0rro (2026). The original repository and its author no longer exist; they are
 * credited here out of respect for the original author.
 */

#ifndef OPENNMSMODEM_PORT_NETWORK_H
#define OPENNMSMODEM_PORT_NETWORK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OPENNMSMODEM_NET_TEXT 64 ///< Size of the text buffers of this API (address text of a peer), bytes, terminating NUL included.

/** @brief A bound and listening endpoint. The structure belongs to the port. */
typedef struct opennmsmodem_net_listener opennmsmodem_net_listener;

/** @brief An accepted client connection. The structure belongs to the port. */
typedef struct opennmsmodem_net_conn opennmsmodem_net_conn;

/** @brief Why opennmsmodem_port_net_listen() failed. */
typedef enum {
    OPENNMSMODEM_NET_OK,          ///< No error.
    OPENNMSMODEM_NET_BAD_ADDRESS, ///< The address is empty, malformed or unknown to the platform.
    OPENNMSMODEM_NET_IN_USE,      ///< The port is already bound by another listener.
    OPENNMSMODEM_NET_DENIED,      ///< The platform refuses the bind (a privileged port, a policy).
    OPENNMSMODEM_NET_FAILED       ///< Any other failure (no resources, no network).
} opennmsmodem_net_error;

/** @brief Description of an accepted client, for messages. */
typedef struct {
    char text[OPENNMSMODEM_NET_TEXT]; ///< Address and port of the client as text ("192.0.2.7:50123"), or a short name when the platform has none.
} opennmsmodem_net_peer;

/** @brief Services the program offers to a port. */
typedef struct {
    /**
     * @brief Writes one message to the console and the log file of the program.
     * @param msg Message without a trailing newline.
     */
    void (*log)(const char *msg);
} opennmsmodem_net_host;

/**
 * @brief Hands the host services to the port. Called once, before any other function of the port.
 * @param host Services; the table stays valid for the life of the program.
 */
void opennmsmodem_port_net_init(const opennmsmodem_net_host *host);

/**
 * @brief A monotonic clock, used to space the attempts to listen again.
 * @return Milliseconds since an arbitrary start. It never goes backwards.
 */
uint64_t opennmsmodem_port_net_clock_ms(void);

/**
 * @brief Starts listening for TCP clients.
 *
 * Resolves the address (a numeric address or a name; when it gives several addresses the IPv4 ones are tried first, as
 * VARA listens on IPv4 and host programs connect to 127.0.0.1), binds it and starts listening. The listener never blocks
 * and a port may allow the address to be reused at once after a close.
 *
 * @param addr Address to listen on. Not NULL and not empty: the program refuses those before the call, so a platform
 *        never treats them as the wildcard address.
 * @param port TCP port; 0 lets the platform pick a free one (opennmsmodem_port_net_listener_port() tells which).
 * @param error Receives the reason on failure.
 * @return The listener, or NULL on error.
 */
opennmsmodem_net_listener *opennmsmodem_port_net_listen(const char *addr, uint16_t port, opennmsmodem_net_error *error);

/**
 * @brief Port a listener is bound to.
 * @param l Listener.
 * @return The TCP port (the one the platform picked when 0 was requested).
 */
uint16_t opennmsmodem_port_net_listener_port(const opennmsmodem_net_listener *l);

/**
 * @brief Whether a listener can only be reached from the same host.
 * @param l Listener.
 * @return True for a loopback address (127.0.0.0/8, ::1), false for any other address including the wildcard.
 */
bool opennmsmodem_port_net_listener_is_loopback(const opennmsmodem_net_listener *l);

/**
 * @brief Stops listening and releases the listener. A client not yet accepted is refused.
 * @param l Listener, or NULL (nothing happens).
 */
void opennmsmodem_port_net_listener_close(opennmsmodem_net_listener *l);

/**
 * @brief Takes the next waiting client, if any.
 *
 * A client that the account check refuses is closed here, a message is written with the host log (naming @p label) and
 * the function goes on with the next waiting client, so the caller only sees clients that may be served.
 *
 * The port also disables the delay of small packets on the connection (TCP_NODELAY or its equivalent): the protocol is
 * made of short messages that must not wait.
 *
 * @param l Listener.
 * @param allowed_account Account allowed to use the port besides the privileged account and the account the program
 *        runs as, or a negative value for no check at all. Only clients on the same host are checked; clients on other
 *        hosts are always served (the listen address decides whether they can arrive). A local client whose account
 *        cannot be determined is refused when a check is on. A platform without accounts ignores the argument.
 * @param label Name of the port for messages ("host-cmd-accept").
 * @param conn Receives the connection when the result is 1.
 * @param peer Receives the description of the client when the result is 1.
 * @return 1 when a client was accepted, 0 when none is waiting, -1 when the listener has failed (the program tries again
 *         later, and listens anew when it keeps failing).
 */
int opennmsmodem_port_net_accept(opennmsmodem_net_listener *l, long allowed_account, const char *label, opennmsmodem_net_conn **conn,
                                 opennmsmodem_net_peer *peer);

/**
 * @brief Reads from a connection without waiting.
 * @param c Connection.
 * @param buf Receives the bytes.
 * @param n Capacity of @p buf.
 * @return The number of bytes read (at least 1), 0 when nothing has arrived, -1 when the connection has ended or failed
 *         (the peer closed it, the network dropped it); the program closes it then.
 */
long opennmsmodem_port_net_recv(opennmsmodem_net_conn *c, uint8_t *buf, size_t n);

/**
 * @brief Writes to a connection without waiting.
 *
 * It may take fewer bytes than offered; the program keeps the rest and offers it again. A broken connection never
 * raises a signal or an exception of the platform.
 *
 * @param c Connection.
 * @param buf Bytes.
 * @param n Number of bytes.
 * @return The number of bytes taken (at least 1), 0 when the connection cannot take any now, -1 when it has ended or
 *         failed.
 */
long opennmsmodem_port_net_send(opennmsmodem_net_conn *c, const uint8_t *buf, size_t n);

/**
 * @brief Closes a connection and releases it. Bytes already accepted by opennmsmodem_port_net_send() are delivered when
 *        the platform can, and the peer sees the end of the stream.
 * @param c Connection, or NULL (nothing happens).
 */
void opennmsmodem_port_net_close(opennmsmodem_net_conn *c);

#endif // OPENNMSMODEM_PORT_NETWORK_H
