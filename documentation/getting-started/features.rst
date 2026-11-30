.. _readme-2-feature-overview:

Feature overview
================

.. _readme-protocol-and-modes:

Protocol and modes
------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Area
      - What you get
   -

      - **HF modem**
      - 500 Hz, 2300 Hz and 2750 Hz bandwidth modes, 17-record tables per bandwidth, adaptive speed levels (13 / 16 / 17 depending on bandwidth)
   -

      - **FM modem**
      - Narrow (11 data levels) and Wide (13 data levels) modes, with connect, short, start and broadcast records
   -

      - **Waveforms**
      - Frequency-hopped M-FSK, multi-carrier differential PSK with shaped pulses (raised cosine / root raised cosine), differential PSK and coherent QAM OFDM
   -

      - **Constellations**
      - HF: BPSK up to 32-QAM. FM: BPSK up to 256-QAM
   -

      - **Forward error correction**
      - Rate-1/3 punctured turbo code, max-log-MAP decoder with sliding windows, parallel segments and early stop on CRC
   -

      - **Framing**
      - CRC-16/GENIBUS on every frame, whitening, channel interleavers, 24-bit call-sign hashing
   -

      - **ARQ**
      - Full HF and FM session state machines, turn control, rate adaptation, retries, receive re-ordering, link timers
   -

      - **Compression**
      - Link compression (``TEXT``, ``FILES``, ``OFF``) using zlib, plus a built-in text dictionary
   -

      - **Encryption**
      - VARA’s AES link encryption is not implemented: a link the peer wants encrypted is refused, never carried as ciphertext
   -

      - **FM ping and autotune**
      - Pings and autotune bursts from VARA FM stations are answered with the reply VARA FM sends (S/N, VU level, best drive step)
   -

      - **Unproto (broadcast)**
      - KISS frames sent as compact AX.25 / APRS buffers with fragmentation, p-persistence, DCD-aware sending
   -

      - **CW identification**
      - Morse ID after a disconnect (HF)
   -

      - **Busy-channel detection**
      - Detects other VARA stations by tone peaks and PSK carrier signatures; reports ``BUSY`` to the host
   -

      - **FM digipeater**
      - ``--digi CALL`` turns the FM modem into a digipeater (one or two hops)

.. _readme-host-interface:

Host interface
--------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Port
      - Default
      - Purpose
   -

      - Command
      - ``8300``
      - VARA text commands and status lines (CR terminated)
   -

      - Data
      - ``8301``
      - The payload of the link (raw bytes)
   -

      - KISS
      - ``8100``
      - KISS TCP server, up to ten clients, for APRS / packet / unproto traffic

.. _readme-audio-and-platform:

Audio and platform
------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Area
      - What you get
   -

      - **Audio backends**
      - ALSA, PulseAudio, PipeWire (through ``pipewire-pulse``), and a silent *null* backend for testing
   -

      - **Audio format**
      - 16-bit, mono, 48 kHz, processed in 10 ms blocks (480 samples)
   -

      - **PTT**
      - VOX (sound-card radios), serial RTS / DTR, CM108 USB sound-chip GPIO, GPIO character device (Linux) and Hamlib ``rigctld``, one PTT port per platform, and a mock PTT line that records every keying (see :ref:`readme-10-keying-the-transmitter-ptt`). Lead/tail/limit timers. Stream-keyed interfaces (SDR) are supported by the interface API
   -

      - **Safety nets**
      - Transmit time-out (``--ptt-max-s``), watchdog on a stuck shutdown, release-tool hook on fatal signals, ``--exit-with-parent``
   -

      - **Real-time**
      - ``SCHED_FIFO`` (``--rt-priority``), CPU pinning (``--cpu``), ``mlockall``, bounded thread stacks, a logger thread so the audio loop never blocks on I/O
   -

      - **Reproducibility**
      - Floating-point is evaluated in a fixed order (no fused multiply-add), so results are identical on every platform

.. _readme-engineering:

Engineering
-----------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Area
      - What you get
   -

      - **Build**
      - CMake ≥ 3.13, optional ALSA / PulseAudio, sanitizers (``address``, ``undefined``, ``thread``, ``leak``)
   -

      - **Tests**
      - Unit and integration tests under CTest; a full **interoperability bench** against the original VARA HF / FM under Wine
   -

      - **Modular**
      - Four allocation-free libraries (``libmodemcommon``, ``libmodemhf``, ``libmodemfm``, ``libmodemnetwork``) and the program that uses them (``mainmodem``)
   -

      - **Documented**
      - Every source file has a Doxygen header; every public declaration is documented
