.. _internals-ports-ptt-ptt-port:

PTT port
========

Everything that keys a transmitter is behind one contract, ``port/ptt/opennmsmodem_port_ptt.h``. It uses only C11 and names no
operating system. The program decides **when** the transmitter is keyed (the station, the lead, the tail and the
``--ptt-max-s`` watchdog); a PTT driver only knows **how** to key it.

A driver is a table of three functions:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Entry
      - Called
      - What it does
   -

      - ``open(arg, &state, err)``
      - Once, when the audio loop starts
      - Parses the text after the first ``:`` of ``--ptt``, claims the hardware and leaves the transmitter **released**
   -

      - ``set(state, keyed, err)``
      - Only when the wanted state changes
      - Keys or releases the transmitter; it runs in the audio loop, so it does one short operation and never waits long
   -

      - ``close(state)``
      - Once, at the end
      - Releases the line again, gives the hardware back and frees the state

``--ptt vox`` (the radio keys itself on the audio) and ``--ptt mock[:FILE]`` (a recording stand-in) belong to the program
(``mainmodem/ptt.c``); a port adds the drivers that need the platform. The drivers of the selected port appear in ``--help``
and are what ``--ptt`` accepts.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Directory
      - Drivers
   -

      - ``linux/``
      - ``rts``, ``dtr`` (serial control lines), ``cm108`` (GPIO of a USB sound chip, by hidraw node or USB id), ``gpio`` (GPIO character device), ``rigctld`` (Hamlib over TCP)
   -

      - ``windows/``
      - ``rts``, ``dtr`` (serial control lines), ``cm108`` (GPIO of a USB sound chip, by USB id), ``rigctld`` (Hamlib over TCP)
   -

      - ``example/``
      - ``register``: one bit of an output register. The whole contract on the C11 library alone, the template to copy for a new platform

A port is a directory ``port/ptt/<name>/`` whose ``CMakeLists.txt`` defines the library target ``opennmsmodem_port_ptt``. The port
is selected at configure time with ``-DOPENNMSMODEM_PTT_PORT=<name>`` (default: ``linux``, or ``windows`` when building for
Windows) or ``-DOPENNMSMODEM_PTT_PORT_DIR=/path/to/port`` for a port kept outside this tree.

Rules for a port
----------------

-  ``open()`` leaves the transmitter released and refuses a wrong argument with a message that says what was wrong and what is
   allowed. Nothing stays open or allocated when it fails.
-  ``set()`` is short. A driver that talks to something slow (a network peer) uses timeouts of its own and, after a failure,
   returns false at once until it is time to try again: the program calls ``set()`` again at every audio block while the wanted
   state and the real state differ.
-  ``close()`` releases the line even if ``set(false)`` failed.
-  A driver names itself with lower case letters and digits, and not ``vox`` or ``mock``.
-  Memory is allocated in ``open()`` only, with the allocator of the program (``opennmsmodem_calloc()``, ``opennmsmodem_free()``),
   or taken from static storage.

A transmitter that nobody releases
----------------------------------

A keyed transmitter keeps radiating until somebody releases it. The program releases it when it stops (also on a signal and
when the shutdown watchdog fires), but a crash cannot run any driver code. What happens then depends on the hardware:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Driver
      - After the program ended abnormally
   -

      - ``rts``, ``dtr``
      - The operating system closes the port and normally drops the control lines (on Linux the port is opened with ``HUPCL``), so the transmitter is released
   -

      - ``gpio``
      - The kernel releases the line and the pin returns to its default state (an input); an external pull resistor that holds the transmitter released makes this safe
   -

      - ``cm108``
      - The chip keeps the pin at the last level: **the transmitter stays keyed** until the pin is written again or the USB device is reset
   -

      - ``rigctld``
      - rigctld keeps the last command: **the transmitter stays keyed**

For the last two, name a release tool in the radio interface (see ``opennmsmodem_app_set_release()`` in ``mainmodem/iface.h``)
that sends the release, or add a hardware time-out to the interface.

Writing a new port
------------------

1. Copy ``example/`` to ``port/ptt/<name>/`` and change ``CMakeLists.txt`` if the port needs libraries.
2. Replace the driver of the example (``register``) with the drivers of the platform; every function of the example says what it
   does there and what a real port does (the lines marked ``PORT:``).
3. Build with ``-DOPENNMSMODEM_PTT_PORT=<name>``. ``t_ptt`` and the tests that do not depend on the drivers run as they are;
   ``t_ptt_port`` checks the table of any port against the contract.
