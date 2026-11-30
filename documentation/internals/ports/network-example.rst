.. _internals-ports-network-example-example-network-port:

Example network port
====================

A complete port of the contract in ``port/network/opennmsmodem_port_network.h`` that needs no
operating system and no network stack: listeners and connections are entries of static tables and the bytes of a
connection live in two small ring buffers. Nothing is allocated. It is meant to be copied when starting a port for another
architecture, hardware or operating system, and it is the test double of the host servers.

.. code:: sh

   cmake -S . -B build -DOPENNMSMODEM_NETWORK_PORT=example
   cmake --build build
   ctest --test-dir build -R t_net_example

The other end of the network is ``port/network/example/opennmsmodem_example_network.h``: ``connect``, ``write``,
``read``, ``close`` and ``reset`` play the host application. With this port the program runs, but nothing outside the process can
reach it.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Part of ``port_network_example.c``
      - What it shows
   -

      - ``opennmsmodem_port_net_init()``, ``_clock_ms()``
      - Keeping the host table (log) and the clock
   -

      - ``opennmsmodem_port_net_listen()`` and the listener functions
      - Resolving an address, picking a free port for 0, ``IN_USE`` when taken, the loopback flag
   -

      - ``opennmsmodem_port_net_accept()``
      - Taking a waiting client; where the account check goes
   -

      - ``opennmsmodem_port_net_recv()``, ``_send()``
      - Non-blocking transfers, partial writes, the end of the stream (``-1``)
   -

      - ``opennmsmodem_port_net_close()``, ``_listener_close()``
      - Releasing connections; refusing clients that were not accepted

Lines marked ``PORT:`` in the source are the places that talk to a real stack. Mapping to common stacks:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Contract
      - BSD sockets / Winsock
      - lwIP (raw or netconn API)
   -

      - ``listen``
      - ``getaddrinfo``, ``socket``, ``bind``, ``listen``, non-blocking mode
      - ``tcp_new``, ``tcp_bind``, ``tcp_listen``
   -

      - ``accept``
      - ``accept`` (``EWOULDBLOCK`` is “none”)
      - the accept callback queues a new ``pcb``; ``accept`` pops the queue
   -

      - ``recv``
      - ``recv`` (0 bytes is the end of the stream)
      - the receive callback fills a ring; ``recv`` drains it, ``tcp_recved``
   -

      - ``send``
      - ``send`` (``EWOULDBLOCK`` is 0)
      - ``tcp_write`` up to ``tcp_sndbuf``, then ``tcp_output``
   -

      - ``close``
      - ``closesocket`` / ``close``
      - ``tcp_close``
