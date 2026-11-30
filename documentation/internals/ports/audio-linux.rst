.. _internals-ports-audio-linux-linux-audio-port:

Linux audio port
================

The audio drivers of the program on Linux, written against the contract in
``port/audio/opennmsmodem_port_audio.h``.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - File
      - Contents
   -

      - ``port_audio_linux.c``
      - Driver table (ALSA first, then PulseAudio), log hook, ``CLOCK_MONOTONIC`` clock and sleep
   -

      - ``audio_alsa.c``
      - Driver ``alsa``: ALSA capture and playback at 48 kHz mono, xrun recovery, playback queue held at ``--tx-buffer-ms``, device listing (the PCM names of the ALSA configuration plus every device of every sound card)
   -

      - ``audio_pulse.c``
      - Driver ``pulse``: PulseAudio and PipeWire (through ``pipewire-pulse``) with ``PA_STREAM_DONT_MOVE``, device listing
   -

      - ``../common/recorder_wav.c``
      - ``--record``: 3-channel WAV file written by a thread (shared with the other ports; the file is opened through the system port, which refuses links and uses mode 0600)
   -

      - ``audio_linux.h``
      - Internal header shared by the files above
   -

      - ``CMakeLists.txt``
      - Defines ``opennmsmodem_port_audio``; options ``OPENNMSMODEM_ALSA`` and ``OPENNMSMODEM_PULSE``

Safety rules of the port (transmit audio never reaches a device nobody named):

-  ALSA with ``--radio``: the playback name must be a card reached through ALSA plugins; ``default``, sound servers (``pulse``,
   ``pipewire``, ``jack``), ``sysdefault`` and bare ``hw`` / ``plughw`` / ``dmix`` / ``dshare`` without a card are refused.
-  PulseAudio / PipeWire: streams are not moved by the server, the default-device aliases (``@DEFAULT_SINK@`` and the like) and
   an empty name are refused, and playback needs ``--radio``.
-  Without ``--radio`` only the ALSA null PCM is accepted as playback.

Build requirements: ``libasound2-dev`` (ALSA) and ``libpulse-dev`` (PulseAudio / PipeWire, optional).
