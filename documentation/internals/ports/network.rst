.. _internals-ports-network-opennmsmodem-network-ports:

opennmsmodem network ports
==========================

Everything the host servers need from the platform lives here. The servers (``src/libmodemnetwork``: the VARA command and
data ports and the KISS port) know only the contract in ``port/network/opennmsmodem_port_network.h``; a
port implements it for one operating system, TCP/IP stack or piece of hardware.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Directory
      - Port
   -

      - :doc:`linux/ </internals/ports/network-linux>`
      - Linux: non-blocking BSD sockets, account check of local clients (sock_diag, ``/proc/net/tcp``), monotonic clock
   -

      - :doc:`windows/ </internals/ports/network-windows>`
      - Windows: non-blocking Winsock2 sockets with an exclusive bind, account check of local clients (TCP connection table, process token)
   -

      - :doc:`example/ </internals/ports/network-example>`
      - Reference port on an in-memory network, in plain C11: the template for a new port and the test double of the servers

.. _internals-ports-network-what-the-servers-need-from-a-port:

What the servers need from a port
---------------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Need
      - Contract
   -

      - Listening
      - ``opennmsmodem_port_net_listen()`` returns a listener for an address and port (port 0 lets the platform pick one); ``_listener_port()``, ``_listener_is_loopback()`` and ``_listener_close()``
   -

      - Clients
      - ``opennmsmodem_port_net_accept()`` returns the next waiting client, or none; it applies the account check and disables the delay of small packets
   -

      - Bytes
      - ``opennmsmodem_port_net_recv()`` and ``_send()``: non-blocking, partial transfers allowed, ``-1`` when the connection ended; ``_close()``
   -

      - Time
      - ``opennmsmodem_port_net_clock_ms()``: spaces the attempts to listen again
   -

      - Messages
      - ``opennmsmodem_net_host::log``, handed to ``opennmsmodem_port_net_init()``

.. _internals-ports-network-rules-of-the-contract:

Rules of the contract
---------------------

-  **No blocking, no threads.** Every function returns at once. The servers call the port from the one thread that runs the
   modem, between two audio blocks. A port may use threads or interrupts of its own inside, and keeps what the network
   delivers until the next ``recv``; the program never calls the port from two threads at once.
-  **What is a port, what is not.** Command parsing, the rule of one client per port (the port stops listening while its
   client is attached and listens again when it leaves), KISS framing, the output queues and their limit, and back-pressure
   are the same on every platform and live in ``libmodemnetwork``. A port only moves bytes and clients.
-  **Partial writes.** ``send`` may take fewer bytes than offered, or none (``0``); the program keeps the rest and offers it
   again. A closed connection never raises a signal or an exception of the platform.
-  **End of stream.** ``recv`` returns ``-1`` once the peer has closed and everything it sent has been read.
-  **Accounts.** With ``allowed_account >= 0`` a port that has user accounts refuses local clients that are neither the
   privileged account, the account of the program nor the allowed one, and refuses a local client whose account it cannot
   determine, writing the reason with the host log. Clients on other hosts are always served. A port without accounts
   ignores the argument.
-  **Addresses.** An empty address never reaches the port (the program refuses it, so a platform cannot read it as the
   wildcard address). Several results for one name: the IPv4 ones are tried first.
-  **Memory.** A port allocates in ``listen`` and ``accept`` and releases in ``close``; it may use static tables.

.. _internals-ports-network-writing-a-port:

Writing a port
--------------

1. Copy ``example/`` to ``port/network/<name>/``.
2. Replace the tables by the objects of the network stack (sockets or protocol control blocks) and make ``accept``, ``recv``
   and ``send`` non-blocking calls of that stack; keep the places marked ``PORT:`` in mind.
3. Report errors with the codes of the contract: ``OPENNMSMODEM_NET_BAD_ADDRESS``, ``_IN_USE``, ``_DENIED``, ``_FAILED``.
4. Implement the account check when the platform has accounts.
5. Replace the clock.
6. Write ``CMakeLists.txt`` that defines the library target ``opennmsmodem_port_network`` and puts ``port/network`` on its
   public include path.
7. Build with ``cmake -DOPENNMSMODEM_NETWORK_PORT=<name> ..`` (or ``-DOPENNMSMODEM_NETWORK_PORT_DIR=<path>`` for a port kept
   outside the tree) and run ``ctest``.

``tests/t_net_example.c`` shows how to exercise the servers without a socket, against the in-memory network of the example
port; a new port can be checked the same way before it runs against real clients.
