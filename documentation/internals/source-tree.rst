.. _readme-26-source-tree-walkthrough:

Source tree walkthrough
=======================

.. figure:: /_images/diagram_source_tree.svg
   :class: diagram
   :width: 100%
   :alt: Directory tree of the project with a one-line description of each entry.

   The source tree of the project.

.. _srclibmodemcommon--shared-core:

.. _readme-srclibmodemcommon--shared-core:

``src/libmodemcommon/`` — shared core
-------------------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Files
      - Role
   -

      - ``opennmsmodem_common.[ch]``, ``opennmsmodem_cmplx.h``
      - Common types, the allocation interface (``opennmsmodem_allocator``, ``opennmsmodem_malloc()``, ``opennmsmodem_free()``), growable vectors, integer helpers, bounded-stack threads, complex arithmetic
   -

      - ``bandwidth.h``
      - The HF and FM bandwidth settings (``opennmsmodem_bw``, ``opennmsmodem_fmbw``) that link events and the host interface carry
   -

      - ``turbo.[ch]``, ``turbo_lanes.h``, ``turbo_engine.h``
      - Max-log-MAP turbo decoder: double and saturating 16-bit kernels (SSE2 / NEON / SIMD32 / portable)
   -

      - ``fec.[ch]``
      - Bit expansion, whitening, rate-1/3 punctured turbo encoder, channel interleaver
   -

      - ``demap.[ch]``, ``symbol_bits.[ch]``
      - Soft demapper (max-log LLRs), pilot-interpolating equaliser; reading of the bits of a symbol
   -

      - ``ofdm.[ch]``, ``fft.[ch]``
      - OFDM symbol synthesis (1024-point IFFT, 128-sample cyclic prefix, 32-sample overlap); cached FFT plans
   -

      - ``crc.[ch]``, ``call.[ch]``
      - CRC-16/GENIBUS, 24-bit call hash and 6-byte packed call signs
   -

      - ``dat.[ch]``, ``rnd.[ch]``, ``seq.[ch]``
      - The record table type and the generators of permutations and marker layouts, VB6-compatible 24-bit LCG and the ``opennmsmodem_rand_fn`` callback type, the whitening sequence
   -

      - ``modem_features.h``
      - The build options as ``OPENNMSMODEM_HAVE_*`` macros (from ``mainmodem_config.h``, with the check that one is built)
   -

      - ``frontend.[ch]``
      - The 3 kHz receive front end (decimation, band filter; receivers created together share one front end and decimate each block once), used by the HF receiver and by the busy-channel detector of the program
   -

      - ``rx_common.[ch]``
      - Receiver pieces shared by HF and FM: transmission assembly, frame records
   -

      - ``dsp.[ch]``
      - DSP building blocks: absolutely indexed sample tracks, FFT windows, peak holds, Kaiser low-pass design, parallel-loop helper
   -

      - ``arq_core.[ch]``
      - Time base, bit strings, PRNG, host events, compression, text compression (``textcomp_dict.h``), the CQ record and its host line
   -

      - ``arq_link.[ch]``
      - Link state: timers, compression, receive reordering, queue hints
   -

      - ``ax25.[ch]``
      - VARA compact encoding of AX.25 / APRS frames, KISS fragmentation and reassembly shared by both modems

.. _srclibmodemhf--vara-hf-modem:

.. _readme-srclibmodemhf--vara-hf-modem:

``src/libmodemhf/`` — VARA HF modem
-----------------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Files
      - Role
   -

      - ``hf_level.[ch]``
      - HF speed-level (“record”) tables: waveform, coding, timing, SNR thresholds
   -

      - ``hf_dat.[ch]``, ``hf_constellation.[ch]``
      - HF per-record tables, whitening sequence and pilot phase indices; HF constellations (BPSK–32QAM)
   -

      - ``hf_frame.[ch]``, ``hf_cq.[ch]``, ``hf_kiss.[ch]``
      - HF frame byte layout (control byte, header, terminator), CQ frames, KISS unproto levels, fragments and reassembly
   -

      - ``hf_tx.[ch]``
      - HF transmitter: frame encoding and the FSK, PSK and OFDM modulators
   -

      - ``hf_rx.[ch]``, ``hf_rx_int.h``, ``hf_rx_ctrl.c``, ``hf_rx_engines.c``
      - HF receiver: control-tone detector, frame engines, AFC, transmission assembly (the 3 kHz front end is in ``libmodemcommon``, shared with the busy-channel detector)
   -

      - ``hf_ctrl.[ch]``
      - Control frames: code numbers, tone formats, codebooks, lead-in grids
   -

      - ``hf_unproto.[ch]``
      - Control codes and codebooks of the unproto (KISS) announcements
   -

      - ``hf_arq.[ch]``
      - HF ARQ: rate adaptation, timing, turn control, session state machine, unproto broadcast

.. _srclibmodemfm--vara-fm-modem:

.. _readme-srclibmodemfm--vara-fm-modem:

``src/libmodemfm/`` — VARA FM modem
-----------------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Files
      - Role
   -

      - ``fm_level.[ch]``
      - FM speed-level (“record”) tables and carrier layouts
   -

      - ``fm_dat.[ch]``, ``fm_constellation.[ch]``
      - FM per-record tables and whitening sequence; FM constellations (BPSK–256QAM)
   -

      - ``fm_frame.[ch]``, ``fm_kiss.h``
      - FM frame byte layout (data payload, control byte, trailers, record 0: connect, autotune, ping); KISS unproto limits
   -

      - ``fm_tx.[ch]``
      - FM transmitter: frame encoding and the OFDM modulator
   -

      - ``fm_rx.[ch]``
      - FM receiver: control detector, frame engine, AFC, transmission assembly
   -

      - ``fm_ctrl.[ch]``
      - Control frames: code numbers, codebooks, lead-in grids
   -

      - ``fm_code.[ch]``
      - FM frame coding: tables, whitening, keyed pilot phasors
   -

      - ``fm_arq.[ch]``
      - FM ARQ: the same as HF for FM, including digipeated links

The ARQ sessions are **pure state machines**: the station feeds them control detections, decoded transmissions, host
commands, transmit completions and the current time; they return transmissions, receiver configurations and host events.
That makes them easy to test without audio.

.. _srclibmodemnetwork--host-interface:

.. _readme-srclibmodemnetwork--host-interface:

``src/libmodemnetwork/`` — host interface
-----------------------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Files
      - Role
   -

      - ``host.h``
      - Public API: command kinds, constants, server functions
   -

      - ``host_cmd.c``
      - The VARA command parser, call validation, responses
   -

      - ``host_net.c``
      - Command / data servers and the KISS server on top of the network port: one client per port, KISS clients, per-client output queues, back-pressure; no thread and no socket of its own

.. _mainmodem--the-program:

.. _readme-mainmodem--the-program:

``mainmodem/`` — the program
----------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Files
      - Role
   -

      - ``app.c``
      - ``opennmsmodem_app_main()``: options, config file, interface selection, and the main loop; signals, PID file, parent watch and real-time setup go through the system port
   -

      - ``main.c``
      - ``main()`` of the stand-alone program
   -

      - ``mem.[ch]``
      - Memory provider: the allocator the libraries use, installed by ``mm_mem_install()``
   -

      - ``iface.h``, ``iface_audio.c``
      - Radio-interface API and the built-in ``audio`` interface
   -

      - ``audio.[ch]``
      - Platform independent audio: driver selection for ``--audio``, device listing, the null driver. The platform side is the audio port
   -

      - ``ptt.[ch]``
      - PTT module: the ``vox`` and ``mock`` drivers, the merge with the drivers of the PTT port, the parsing of ``--ptt`` and the change detection
   -

      - ``station.[ch]``
      - Station: modem + ARQ session + transmit scheduler + busy detector + reports
   -

      - ``tnc.[ch]``
      - TNC glue between the station and the host / KISS ports
   -

      - ``busy.[ch]``
      - Busy-channel detector (tone peaks + PSK signatures, with hang time) on top of the shared 3 kHz front end
   -

      - ``cwid.[ch]``
      - Morse identification
   -

      - ``features.c``
      - ``opennmsmodem_features()`` and the text of ``--features``
   -

      - ``runtime.[ch]``
      - The 16-bit sample grid of the sound card and the per-run seed
   -

      - ``log.[ch]``
      - Asynchronous console / file logger
