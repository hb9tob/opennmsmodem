.. _readme-13-using-opennmsmodem-with-other-programs:

Using opennmsmodem with other programs
======================================

Any program that can talk to VARA over TCP can use opennmsmodem. Point it at the VARA host address and ports:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Setting in the application
      - Value
   -

      - VARA host / address
      - ``127.0.0.1`` (or the ``--addr`` you chose)
   -

      - Command port
      - ``8300``
   -

      - Data port
      - ``8301``
   -

      - Modem type
      - VARA HF or VARA FM, to match ``--hf`` / ``--fm``

Typical clients: Winlink-style email clients, packet / P2P chat programs and APRS programs (through the KISS port).
Each application has its own way of choosing the TCP ports; consult its documentation. If the application starts and stops
the modem itself, ``--exit-with-parent`` ensures opennmsmodem (and your transmitter) never outlives it.

.. note::

   Applications that “control” VARA through Wine, a Windows executable path, or the VARA ``.ini`` file are configuring *VARA*,
   not opennmsmodem. With opennmsmodem you configure everything on its command line or in its configuration file.
