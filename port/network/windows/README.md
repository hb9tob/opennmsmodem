# Windows network port

The network of the host servers on Windows, written against the contract in
[`../opennmsmodem_port_network.h`](../opennmsmodem_port_network.h).

| File | Contents |
|---|---|
| `port_network_windows.c` | Listeners and connections on non-blocking Winsock2 sockets (`WSAStartup`, `FIONBIO`, `TCP_NODELAY`, no handle inheritance), IPv4-first address resolution, the account check of local clients, the monotonic clock of the system port |
| `CMakeLists.txt` | Defines `opennmsmodem_port_network` (links `ws2_32`, `iphlpapi`, `advapi32`) |

- **Exclusive bind.** The listener sets `SO_EXCLUSIVEADDRUSE` and never `SO_REUSEADDR`: on Windows `SO_REUSEADDR` lets another
  program bind the same port and take connections. A bind that meets a socket of another program is reported as `IN_USE`.
- **Account check.** `GetExtendedTcpTable` lists the TCP connections with their owning process; the client end of the accepted
  connection gives the client process, whose token gives the user SID. A local client is served when it is the local system
  account, the account of the program (same SID) or the account whose relative identifier (the last number of the SID) is
  `--host-uid`. A client whose process cannot be examined (a protected or elevated process of another user) is refused.
- **Firewall.** A listener on a loopback address is not reached by the network. For another address, allow the program in the
  Windows firewall.

## Not run here

Compiled with MinGW-w64 on Linux only. Check on Windows that a client of the same user connects and that a client of
another account (`runas`) is refused, with `--host-uid` left at its default.
