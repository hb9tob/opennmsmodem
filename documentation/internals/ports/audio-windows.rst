.. _internals-ports-audio-windows-windows-audio-port:

Windows audio port
==================

The audio of Windows, written against the contract in ``port/audio/opennmsmodem_port_audio.h``.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - File
      - Contents
   -

      - ``audio_wasapi.c``
      - The ``wasapi`` driver: WASAPI in shared mode, event driven, in the format of the program (48 kHz, mono, 32-bit float; the audio engine converts with ``AUTOCONVERTPCM``), endpoint listing and lookup
   -

      - ``port_audio_windows.c``
      - The driver table, the log hook, the clock (the monotonic clock of the system port) and ``sleep_until_ns`` with a high-resolution waitable timer
   -

      - ``audio_windows.h``
      - Internal declarations
   -

      - ``../common/recorder_wav.c``
      - The WAV recorder (shared with the other ports that have files)
   -

      - ``CMakeLists.txt``
      - Defines ``opennmsmodem_port_audio`` (links ``ole32``, ``uuid``)

.. _internals-ports-audio-windows-devices:

Devices
-------

``--audio wasapi --list-devices`` prints the active capture and playback endpoints. The name to pass to ``--capture`` and
``--playback`` is the friendly name shown there (“Microphone (USB Audio CODEC)”), or the endpoint identifier when two
endpoints have the same friendly name. Matching ignores case.

Safety rules, as on the other ports:

-  Playback needs ``--radio``. Without it ``--playback null`` discards the transmit audio (the program opens no playback stream).
-  Playback never goes to the default endpoint: an empty name, ``default`` and names that start with ``@`` are refused, and a name
   must match exactly one active endpoint.
-  Capture may use the default endpoint (no ``--capture``, or ``--capture default``) because receiving cannot transmit.
-  A removed or reconfigured device ends the stream: the next read or write fails and the program stops, so the transmit audio
   never moves to another device.

.. _internals-ports-audio-windows-behaviour:

Behaviour
---------

-  The playback queue is kept at ``--tx-buffer-ms``: silence is not queued beyond that length, bursts always are (the capture and
   playback clocks differ, and the queue absorbs the difference).
-  A dropped capture packet (``AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY``) is reported as an overrun; the stream goes on.
-  The first read waits up to 5 s for the device to start; later reads and writes wait ``OPENNMSMODEM_AUDIO_TIMEOUT_MS``.
-  Shared mode adds the latency of the Windows audio engine (typically 10 to 30 ms); the capture lag and the playback latency
   the program reports include it.
