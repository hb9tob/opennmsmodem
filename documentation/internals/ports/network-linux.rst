.. _internals-ports-network-linux-linux-network-port:

Linux network port
==================

The network of the host servers on Linux, written against the contract in
``port/network/opennmsmodem_port_network.h``.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - File
      - Contents
   -

      - ``port_network_linux.c``
      - Listeners and connections on non-blocking BSD sockets (``accept4``, ``MSG_NOSIGNAL``, ``TCP_NODELAY``), the account check, ``CLOCK_MONOTONIC``
   -

      - ``peer_linux.c``
      - Address resolution (IPv4 first) and the owner of a client socket: one exact ``sock_diag`` query, or ``/proc/net/tcp`` and ``/proc/net/tcp6`` when that is not possible
   -

      - ``network_linux.h``
      - Internal header shared by the files above
   -

      - ``CMakeLists.txt``
      - Defines ``opennmsmodem_port_network``

Account check (``--host-uid`` of the program): a client on the same host is served only when its account is root, the account
the program runs as, or the allowed one; a local client whose account cannot be found is refused. Clients on other hosts
are served: the listen address decides whether they can arrive.
