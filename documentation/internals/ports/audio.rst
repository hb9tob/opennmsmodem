.. _internals-ports-audio-opennmsmodem-audio-ports:

opennmsmodem audio ports
========================

Everything of the audio that depends on the platform lives here. The program (``mainmodem/``) knows only the contract in
``port/audio/opennmsmodem_port_audio.h``; a port implements it for one operating system, sound API or
piece of hardware.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Directory
      - Port
   -

      - :doc:`linux/ </internals/ports/audio-linux>`
      - Linux: ALSA (``alsa``) and PulseAudio / PipeWire (``pulse``), POSIX clock
   -

      - :doc:`windows/ </internals/ports/audio-windows>`
      - Windows: WASAPI (``wasapi``), shared mode, event driven; waitable-timer clock
   -

      - ``port/audio/common``
      - ``recorder_wav.c``, the WAV recorder with a writer thread, used by the ports that have a file system (it opens its file through the system port); ``audio_port_common.h`` declares the log function it needs
   -

      - :doc:`example/ </internals/ports/audio-example>`
      - Hardware-free reference port (``loop``), in plain C11: the template for a new port

.. _internals-ports-audio-what-the-program-needs-from-a-port:

What the program needs from a port
----------------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Need
      - Contract
   -

      - Receive audio
      - ``opennmsmodem_source``: ``read()`` returns one block (480 samples, 48 kHz, mono, ``double`` ±1.0) when it is due, so it paces the audio loop; ``backlog()``, ``lag()`` and ``free()``
   -

      - Transmit audio
      - ``opennmsmodem_sink``: ``write()`` takes one block and the keying state; ``latency()`` and ``free()``; optional ``set_drive()`` and ``timing()``
   -

      - Ways to reach the audio
      - ``opennmsmodem_audio_driver`` (``name``, ``list()``, ``open()``), returned by ``opennmsmodem_port_audio_drivers()``. The first one is the default of ``--audio``
   -

      - Time
      - ``opennmsmodem_port_audio_clock_ns()`` and ``opennmsmodem_port_audio_sleep_until_ns()``: a monotonic clock, used by the ``null`` driver
   -

      - Messages
      - ``opennmsmodem_audio_host::log``, handed to ``opennmsmodem_port_audio_init()``
   -

      - Capture file
      - ``opennmsmodem_recorder_open()``, ``_push()`` and ``_close()`` (``--record``); a platform without files returns an error from ``_open()``

The platform independent half is shared by every port (``mainmodem/audio.c``): the ``null`` driver, driver selection for
``--audio``, ``--list-devices`` and the error messages. The sample conversion helpers (``opennmsmodem_audio_quantize()``,
``opennmsmodem_audio_clamp()``) are inline in the header.

.. _internals-ports-audio-rules-of-the-contract:

Rules of the contract
---------------------

-  **Format.** Mono, 48 kHz, ``double`` samples. A port converts to what its hardware needs (16-bit, 24-bit, float, several
   channels, another rate) and reports the delay of that path in ``latency()`` / ``lag()``.
-  **Pacing.** The source is the clock of the loop. ``read()`` blocks until the block has arrived and fails after
   ``OPENNMSMODEM_AUDIO_TIMEOUT_MS`` without audio. A driver without a clock of its own (a loop-back, the ALSA null PCM) paces
   itself with the monotonic clock of the port.
-  **Memory.** Allocate in ``open()`` only (or use static storage); ``read()`` and ``write()`` run in the audio loop and do not
   allocate, wait without limit or write to files.
-  **Threads.** The program calls one source or sink from one thread. A port may start threads of its own; the ``log`` entry of
   the host may be called from any thread.
-  **Fail closed on transmit.** With ``opennmsmodem_audio_params::radio`` set, refuse any playback name that could reach a
   device nobody named (a default device, a sound server alias, a bare device without a card). Without ``radio``, refuse any
   playback device that is not a null device. The Linux port shows how.
-  **Nothing left open.** A failed ``open()`` releases everything it opened. ``free()`` of a sink turns the transmitter off.
-  **No platform headers in the contract.** Everything platform specific stays inside the port directory.

.. _internals-ports-audio-writing-a-port:

Writing a port
--------------

1. Copy ``example/`` to ``port/audio/<name>/``.
2. Rename the driver (``name``, ``summary``) and the file. Names are lower case letters, digits and ``-``; ``null`` is reserved.
3. Replace the clock and sleep functions with those of the platform.
4. Replace the ring buffer of ``loop_read()`` and ``loop_write()`` by the capture and playback of the hardware (a blocking
   read and write of the sound API, or a DMA half-buffer interrupt that fills and drains rings).
5. Fill in ``lag()`` and ``latency()`` and implement ``list()`` when the platform can enumerate its devices.
6. Add the safety checks of the transmit path (see above).
7. Provide the recorder, or keep the stub.
8. Write ``CMakeLists.txt`` that defines the library target ``opennmsmodem_port_audio`` (it must link what it needs and put
   ``port/audio`` on its public include path). It may set ``OPENNMSMODEM_PORT_AUDIO_CLI_CASES`` (command-line checks of the
   drivers, ``name|expected message|arguments``) with ``PARENT_SCOPE``.
9. Build with ``cmake -DOPENNMSMODEM_AUDIO_PORT=<name> ..`` (or ``-DOPENNMSMODEM_AUDIO_PORT_DIR=<path>`` for a port kept
   outside the tree) and run ``ctest``: ``t_audio`` checks the contract against any port.

A port for a target that cannot run the whole program (no sockets, no POSIX threads) can still be developed and tested on a
desktop system with the example port first; the rest of the program is a separate porting step.
