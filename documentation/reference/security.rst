.. _readme-18-security-model:

Security model
==============

opennmsmodem is designed so that a **stray program on your network cannot key your transmitter**:

-  Ports bind to **``127.0.0.1``** by default.
-  On Linux (the account check belongs to the network port; a platform without accounts has none), a client on the same host is served only if its account is **root**, the account opennmsmodem runs as, the
   user who ran ``sudo``, or the one named by ``--host-uid`` (``--host-uid any`` allows every local account). The owner of a
   connection is asked of the kernel with one exact ``sock_diag`` query, whose cost does not depend on how many sockets the
   host has; when that query is not possible, ``/proc/net/tcp`` and ``/proc/net/tcp6`` are scanned instead. A local client
   whose owner cannot be found is refused.
-  Clients on **other hosts are not checked**, so opennmsmodem refuses to start with a non-loopback ``--addr`` unless you also
   pass ``--allow-remote-unauthenticated``. Use that only on a network you trust (or protect the ports with a firewall or an SSH
   tunnel): the ports have no authentication and no encryption.
-  Only one command client and one data client at a time; extra ones are refused.
-  Without ``--radio``, the playback must be the ALSA ``null`` PCM: **receive-only means receive-only**.
-  On PulseAudio / PipeWire the transmit stream is pinned to the device you named (see :ref:`readme-91-pulseaudio-and-pipewire-in-detail`).
-  Transmit is bounded by ``--ptt-max-s``.
-  ``--log``, ``--record`` and ``--pidfile`` never write through a symbolic link at the file name you give (see :ref:`readme-20-logging-and-recording`).
-  Fixed-size command lines (1024 bytes), bounded output queues (4 MiB), a bounded receive reordering buffer (64 KiB, frames that do not fit are not acknowledged) and bounded text decompression (282344 bytes per frame) protect against misbehaving clients.

Remote access example (keeping the modem bound to loopback):

.. code:: sh

   ssh -L 8300:127.0.0.1:8300 -L 8301:127.0.0.1:8301 USER@HOST
