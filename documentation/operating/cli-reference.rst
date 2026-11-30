.. _readme-7-command-line-options-complete-reference:

Command-line options (complete reference)
=========================================

Every option can also be put in the :ref:`configuration file <readme-8-configuration-file>` (without the leading ``--``); the command line
overrides the file.

.. _readme-71-identity-and-mode:

Identity and mode
-----------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Meaning
   -

      - ``--call CALL``
      - **Required.** Your call sign
   -

      - ``--hf 500|2300|2750``
      - HF mode and bandwidth in Hz (default ``2300``; refused when the program has no HF modem)
   -

      - ``--fm narrow|wide``
      - FM mode (refused when the program has no FM modem; the default mode of an FM-only program)
   -

      - ``--features``
      - Print ``features: …``, the modems the program was built with, and ``gui: yes|no``, and exit
   -

      - ``--retries N``
      - Connect attempts, 1–255 (default **15** HF, **10** FM)
   -

      - ``--digi CALL``
      - Act as an FM digipeater for ``CALL`` (default off) — see :ref:`readme-16-fm-digipeater-mode`
   -

      - ``--emulate-version V``
      - Version in the ``VERSION`` answer, written ``A.B.C``: ``4.9.3`` by default with ``--hf`` (any version from ``4.9.0`` on), ``4.4.3`` by default with ``--fm`` (any version from ``4.4.0`` on), so that host programs that require a later VARA version can be served
   -

      - ``--registered``
      - Registered speeds *(only when built with ``OPENNMSMODEM_REGISTERED``)*
   -

      - ``--offer-level N``
      - Offer HF level N (1–17) instead of the adaptive choice *(only with ``OPENNMSMODEM_REGISTERED``)*

.. _readme-72-audio:

Audio
-----

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Meaning
   -

      - ``--iface NAME``
      - Radio interface (default: the first one in the program — ``audio`` in the stand-alone build)
   -

      - ``--audio BACKEND``
      - ``alsa``, ``pulse`` or ``null`` (default ``alsa`` when built in, otherwise ``null``)
   -

      - ``--list-devices``
      - List the capture and playback devices of ``--audio`` and exit
   -

      - ``--capture SOURCE``
      - Audio source: an ALSA PCM name, or a PulseAudio source name (e.g. ``SINK.monitor``)
   -

      - ``--playback SINK``
      - Audio sink: an ALSA PCM name or a PulseAudio sink name. Without ``--radio`` only the ALSA ``null`` PCM is accepted
   -

      - ``--tx-buffer-ms N``
      - Transmit audio queued ahead of the device, 30–500 ms (default **40**)

.. _readme-73-transmitter-and-ptt:

Transmitter and PTT
-------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Meaning
   -

      - ``--radio``
      - Enable *radio mode*: transmit into a real radio. Without it, nothing is ever sent to a real playback device
   -

      - ``--drive-db D``
      - Transmit drive, −30 to 0 dB (default **−5**)
   -

      - ``--ptt vox``
      - Key the radio by VOX (sound-card radios)
   -

      - ``--ptt rts:DEVICE[:inv]``
      - Key by the RTS line of a serial port (``/dev/ttyUSB0``, ``COM3``); DTR is held low. ``:inv`` for an active-low interface
   -

      - ``--ptt dtr:DEVICE[:inv]``
      - Key by the DTR line of a serial port; RTS is held low
   -

      - ``--ptt cm108:DEVICE[:GPIO]``, ``--ptt cm108:VID:PID[:GPIO]``
      - Key by a GPIO pin (1–4, default 3) of a CM108 / CM119 USB sound chip, given by hidraw node (Linux) or by USB id (hexadecimal, both systems)
   -

      - ``--ptt gpio:CHIP:LINE[:inv]``
      - Linux: key by a line of a GPIO chip (``gpio:gpiochip0:17``)
   -

      - ``--ptt rigctld[:HOST:PORT]``
      - Key through Hamlib’s ``rigctld`` over TCP (default ``127.0.0.1:4532``)
   -

      - ``--ptt mock[:FILE]``
      - Mock PTT line: no hardware is driven, every keying and release is logged, or written to FILE (one ``MS KEY`` / ``MS UNKEY`` line per change, MS being milliseconds since start; FILE is created with mode 0600 and a symbolic link is refused). Stands in for a real PTT line in tests
   -

      - ``--ptt-lead-ms N``
      - Key the transmitter N ms before the audio, 0–1000 (default 0)
   -

      - ``--ptt-tail-ms N``
      - Hold the transmitter N ms after the audio, 0–1000 (default 0; VOX ignores it)
   -

      - ``--ptt-max-s N``
      - Release the transmitter after N seconds keyed, 1–120 (default **90** on HF, **30** on FM: above the longest transmission of each mode, a KISS frame of the most fragments, about 79 s on HF and 19 s on FM; a shorter value is accepted with a warning, and cuts such a frame off)

.. _readme-74-host-ports:

Host ports
----------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Meaning
   -

      - ``--addr A``
      - Address of the command, data and KISS ports (default ``127.0.0.1``). It must be a loopback address (``127.0.0.1`` or ``::1``) unless ``--allow-remote-unauthenticated`` is given. An empty address is refused. A name that resolves to several addresses (``localhost``) is bound to its IPv4 address when it has one, as VARA listens on IPv4 and host programs connect to ``127.0.0.1``
   -

      - ``--port N``
      - Command port, below 65535 (default **8300**); the data port is ``N + 1``
   -

      - ``--kiss-port N|off``
      - KISS TCP port (default **8100**), or ``off`` for no KISS port
   -

      - ``--persistence P``
      - KISS p-persistence, a value from 0.0 to 1.0 (values outside are clamped)
   -

      - ``--host-uid UID|any``
      - Local account served by the ports besides root and the user opennmsmodem runs as (default: the user who ran ``sudo``, else opennmsmodem’s user; ``any`` = every local account)
   -

      - ``--allow-remote-unauthenticated``
      - Accept a non-loopback ``--addr``. Every host that reaches the ports can then use the modem and transmit, with no authentication or encryption. Use only on a network you trust

.. _readme-75-process-control-logging-and-diagnostics:

Process control, logging and diagnostics
----------------------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Meaning
   -

      - ``--config FILE``
      - Read ``key = value`` options from FILE (default ``~/.config/opennmsmodem/opennmsmodem.conf``, not read when running as root)
   -

      - ``--record PATH``
      - Record receive audio, transmit audio and PTT to a WAV file. A new file is created and an existing one is replaced; a symbolic link at PATH is refused (see :ref:`readme-20-logging-and-recording`)
   -

      - ``--log FILE``
      - Append UTC-time-stamped output to FILE; at its size limit it becomes ``FILE.1``, which keeps the previous 64 MiB. A symbolic link at FILE is refused, and the file is not rotated while FILE or ``FILE.1`` is a symbolic link or cannot be renamed (see :ref:`readme-20-logging-and-recording`). A new FILE is created with mode ``0640``
   -

      - ``--quiet``
      - Print only warnings and errors
   -

      - ``--rt-priority N``
      - ``SCHED_FIFO`` priority of the audio loop, 0–99 (default 0 = normal scheduling)
   -

      - ``--cpu N``
      - Pin the audio loop to CPU N
   -

      - ``--pidfile FILE``
      - Write the process ID to FILE while running. FILE is locked for the whole life of the process, so a second instance with the same FILE refuses to start (exit status 1) and leaves the file of the first one untouched. A file left by an instance that is gone does not block the next one. At exit FILE is removed only if it still holds this process ID. A symbolic link at FILE is refused (see :ref:`readme-20-logging-and-recording`)
   -

      - ``--exit-with-parent``
      - Stop and release the transmitter when the process that started opennmsmodem ends
   -

      - ``--version``, ``-V``
      - Print the version and exit
   -

      - ``--help``, ``-h``
      - Print the help and exit
