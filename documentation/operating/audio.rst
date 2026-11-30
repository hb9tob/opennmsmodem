.. _audio-backends-alsa-pulseaudio--pipewire-null-and-other-ports:

.. _readme-9-audio-backends-alsa-pulseaudio--pipewire-null-and-other-ports:

Audio backends: ALSA, PulseAudio / PipeWire, null (and other ports)
===================================================================

All backends use **16-bit mono at 48 kHz**. The capture source paces the main loop: a sound card delivers a block every
10 ms; the null source sleeps to the wall clock.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Backend
      - Option
      - When to use it
   -

      - **ALSA**
      - ``--audio alsa`` (default if built)
      - Headless boxes, Raspberry Pi, USB sound cards, lowest latency. Names like ``plughw:CARD=Device,DEV=0`` or ``plughw:1,0``
   -

      - **PulseAudio / PipeWire**
      - ``--audio pulse``
      - Desktops where the sound server owns the card. Works with PulseAudio and with PipeWire through ``pipewire-pulse``
   -

      - **null**
      - ``--audio null``
      - No hardware: tests, host-side development. Cannot transmit

.. _readme-91-pulseaudio-and-pipewire-in-detail:

PulseAudio and PipeWire in detail
---------------------------------

``--capture`` names a **source** and ``--playback`` a **sink**, exactly as ``pactl list short sources`` / ``pactl list short sinks``
(or ``opennmsmodem --list-devices --audio pulse``) print them. A sink monitor (``<sink>.monitor``) is a valid source.

The transmit audio never reaches a device nobody named. opennmsmodem is deliberately strict:

-  An **empty name** and the **default-device aliases** (``@DEFAULT_SINK@``, ``@DEFAULT_SOURCE@``, ``@DEFAULT_MONITOR@``) are **refused**.
-  Both streams are opened with ``PA_STREAM_DONT_MOVE``: the server can neither place them on another device nor move them
   later. If the device disappears, the stream ends and opennmsmodem **stops with an error** instead of following the default
   device (so your transmitter audio can never “jump” to your speakers or a different radio).
-  A stream the server placed on a device of another name is refused.
-  Playback needs ``--radio``, as with ALSA.
-  Capture that piled up while opennmsmodem was starting is **dropped** before the first block, so the receive path starts
   with only the server latency.

.. _readme-92-latency-and---tx-buffer-ms:

Latency and ``--tx-buffer-ms``
------------------------------

``--tx-buffer-ms`` is the amount of transmit audio queued ahead of the device (30–500 ms, default 40). A larger value is more
tolerant of a busy system (underruns are less likely); a smaller value reduces turnaround delay. On a lightly loaded
Raspberry Pi 40 ms is fine; on a busy desktop with PulseAudio, try 80–150.

.. _readme-93-recording-audio:

Recording audio
---------------

``--record PATH`` saves receive audio, transmit audio and PTT state to a WAV file — invaluable when you want to ask “what
exactly did the radio hear?”. PATH is created if it does not exist and an existing file is replaced. If PATH is a
symbolic link, opennmsmodem refuses to start (see :ref:`readme-20-logging-and-recording`).

--------------

.. _readme-94-audio-ports-other-platforms-and-hardware:

Audio ports: other platforms and hardware
-----------------------------------------

Everything of the audio that depends on the platform is behind one contract, ``port/audio/opennmsmodem_port_audio.h``: the
program only knows a receive *source*, a transmit *sink*, a list of named *drivers*, a monotonic clock and a capture
recorder. The header uses only C11 and names no operating system, sound API or library, so a port can be written for
Windows, macOS, a real-time kernel or a microcontroller with an ADC and a DAC.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Directory
      - What it is
   -

      - ``port/audio/opennmsmodem_port_audio.h``
      - The contract, with the complete Doxygen documentation
   -

      - ``port/audio/linux/``
      - The port of Linux: the ``alsa`` and ``pulse`` drivers, the clock
   -

      - ``port/audio/windows/``
      - The port of Windows: the ``wasapi`` driver (shared mode, event driven), the clock
   -

      - ``port/audio/common/``
      - The WAV recorder shared by the ports that have files
   -

      - ``port/audio/example/``
      - A complete port without hardware (driver ``loop``): the template to copy for a new platform

Select the port at configure time: ``cmake -DOPENNMSMODEM_AUDIO_PORT=example ..``, or ``-DOPENNMSMODEM_AUDIO_PORT_DIR=/path/to/port``
for a port kept outside this tree. The drivers of the selected port are what ``--audio`` accepts (plus ``null``), and the first
driver of the port is the default. :doc:`port/audio/README.md </internals/ports/audio>` describes the contract and the steps to
write a port.
