/**
 * @file opennmsmodem_example_network.h
 * @brief The clients of the example network port: how a program or a test talks to the host servers of the modem
 *        without any operating system.
 *
 * The example port (port_network_example.c) implements the contract of opennmsmodem_port_network.h on an in-memory
 * network. The functions here are the other side of that network: they play the host application (a logger, a Winlink
 * client) or a KISS application. They exist only in the example port.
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

#ifndef OPENNMSMODEM_EXAMPLE_NETWORK_H
#define OPENNMSMODEM_EXAMPLE_NETWORK_H

#include <stddef.h>
#include <stdint.h>

/**
 * @brief Connects a client to a listening port of the modem.
 * @param port TCP port of a listener.
 * @return A client handle, or -1 when nothing listens on the port (the connection is refused, as a TCP stack does while
 *         the port serves another client) or the listener has no room for another waiting client.
 */
int opennmsmodem_example_net_connect(uint16_t port);

/**
 * @brief Sends bytes from the client to the modem.
 * @param client Handle of opennmsmodem_example_net_connect().
 * @param buf Bytes.
 * @param n Number of bytes.
 * @return Number of bytes taken (the connection holds at most a few kilobytes), or -1 when the modem closed the connection.
 */
long opennmsmodem_example_net_write(int client, const uint8_t *buf, size_t n);

/**
 * @brief Reads bytes the modem sent to the client.
 * @param client Handle.
 * @param buf Receives the bytes.
 * @param n Capacity of @p buf.
 * @return Number of bytes read, 0 when none are waiting, -1 when the modem closed the connection and nothing is left.
 */
long opennmsmodem_example_net_read(int client, uint8_t *buf, size_t n);

/**
 * @brief Closes the client end of a connection and releases the handle.
 * @param client Handle.
 */
void opennmsmodem_example_net_close(int client);

/**
 * @brief Forgets every listener and connection (between two tests).
 */
void opennmsmodem_example_net_reset(void);

#endif // OPENNMSMODEM_EXAMPLE_NETWORK_H
