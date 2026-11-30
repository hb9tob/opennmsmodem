/**
 * @file network_linux.h
 * @brief Internal header of the Linux network port: what its source files share.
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

#ifndef OPENNMSMODEM_NETWORK_LINUX_H
#define OPENNMSMODEM_NETWORK_LINUX_H

#include <stdbool.h>
#include <sys/socket.h>

/**
 * @brief Resolves a bind address.
 * @param addr Numeric address or host name (never empty).
 * @param port Port to put in every returned address.
 * @param out Receives the stream socket addresses, the IPv4 ones first.
 * @param max Capacity of @p out.
 * @return Number of addresses written to @p out, 0 when the name cannot be resolved.
 */
size_t opennmsmodem_linux_resolve(const char *addr, unsigned short port, struct sockaddr_storage *out, size_t max);

/**
 * @brief Finds the owner of the client end of an accepted TCP connection.
 *
 * The kernel is asked with one exact sock_diag query; when that cannot be made or finds nothing, /proc/net/tcp and
 * /proc/net/tcp6 are scanned.
 *
 * @param peer Address of the client end of the connection.
 * @param self Address of the server end of the connection.
 * @param uid Receives the owner's account when the result is 1.
 * @return 1 when the client is a socket of this host owned by *uid, 0 when no such socket exists (a client on another
 *         host), -1 when the socket tables cannot be read.
 */
int opennmsmodem_linux_peer_owner(const struct sockaddr_storage *peer, const struct sockaddr_storage *self, long *uid);

/**
 * @brief Whether a socket address is a loopback address (IPv4-mapped IPv6 addresses count as IPv4).
 * @param a Address.
 * @return True for 127.0.0.0/8 and ::1.
 */
bool opennmsmodem_linux_is_loopback(const struct sockaddr_storage *a);

#endif // OPENNMSMODEM_NETWORK_LINUX_H
