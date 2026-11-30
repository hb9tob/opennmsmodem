.. _readme-23-embedding-opennmsmodem-in-another-cmake-project:

Embedding opennmsmodem in another CMake project
===============================================

.. code:: cmake

   enable_testing()                                           # so opennmsmodem's tests join your CTest run

   set(OPENNMSMODEM_PROGRAM OFF CACHE BOOL "" FORCE)            # the parent builds its own opennmsmodem
   add_subdirectory(opennmsmodem)

   add_library(my_iface STATIC src/iface_mine.c)
   target_link_libraries(my_iface PUBLIC mainmodem)           # carries modemhf, modemfm, modemnetwork, modemcommon and the flags

   add_executable(opennmsmodem src/main.c)
   target_link_libraries(opennmsmodem PRIVATE mainmodem my_iface)

   opennmsmodem_cli_tests(opennmsmodem ${OPENNMSMODEM_CLI_CASES})   # run opennmsmodem's command-line checks on your binary

When embedded, opennmsmodem:

-  inherits the parent’s ``CMAKE_RUNTIME_OUTPUT_DIRECTORY``;
-  registers its tests with the parent’s CTest (call ``enable_testing()`` in the parent **before** ``add_subdirectory``);
-  returns ``OPENNMSMODEM_CLI_CASES`` to the parent;
-  builds with ``OPENNMSMODEM_PROGRAM=OFF`` by default;
-  never changes the process’s signal dispositions from the host and KISS servers, which send with ``MSG_NOSIGNAL``: the stand-alone program ignores ``SIGPIPE`` itself, and a parent program that needs that must do the same.

.. _readme-library-map:

Library map
-----------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Target (file)
      - Contains
      - Depends on
   -

      - ``opennmsmodem_flags``
      - Build flags (reproducible floating point, warnings, sanitizers) as an ``INTERFACE`` library
      - —
   -

      - ``modemcommon`` (``libmodemcommon.a``)
      - What both modems share: common helpers and the allocation interface (``opennmsmodem_common``), DSP, FFT, CRC, turbo / FEC, constellations and soft demapper, OFDM synthesis, per-record tables, the HF / FM level tables, framing, the ARQ core, link state and AX.25
      - flags, pthreads, libm, zlib
   -

      - ``modemhf`` (``libmodemhf.a``)
      - The VARA HF modem: HF transmitter and receiver (FSK / PSK / OFDM), control codebooks, HF ARQ session, unproto codebooks. Built when ``USE_MODEM_HF`` is ``1``
      - modemcommon
   -

      - ``modemfm`` (``libmodemfm.a``)
      - The VARA FM modem: FM transmitter and receiver (OFDM), FM frame coding, control codes, FM ARQ session. Built when ``USE_MODEM_FM`` is ``1``
      - modemcommon
   -

      - ``modemnetwork`` (``libmodemnetwork.a``)
      - The host interface: command parser, TCP command / data servers, KISS server. It creates no thread and reaches the network only through the network port
      - modemcommon, opennmsmodem_port_network
   -

      - ``opennmsmodem_port_network`` (``libopennmsmodem_port_network.a``)
      - The network port: everything the host servers need from the platform (listening, accepting, reading and writing TCP clients, the account check of local clients, a clock). One directory per platform in ``port/network/``: ``linux`` (BSD sockets), ``windows`` (Winsock2) or ``example`` (in-memory network); selected with ``OPENNMSMODEM_NETWORK_PORT``
      - — (Linux port: the C library and the kernel)
   -

      - ``mainmodem`` (``libmainmodem.a``)
      - The program: memory provider, station, TNC, logging, audio driver selection and the null driver, ``audio`` interface, ``opennmsmodem_app_main()``
      - modemhf, modemfm, modemnetwork, opennmsmodem_port_audio
   -

      - ``opennmsmodem_port_ptt`` (``libopennmsmodem_port_ptt.a``)
      - The PTT port: the drivers that key the transmitter (serial RTS / DTR, CM108 GPIO, GPIO character device, rigctld). One directory per platform in ``port/ptt/``: ``linux``, ``windows`` or ``example``; selected with ``OPENNMSMODEM_PTT_PORT``
      - modemcommon
   -

      - ``opennmsmodem_port_system`` (``libopennmsmodem_port_system.a``)
      - The system port: clocks, time zone, signals and watchdog, the single-instance PID file, parent watch, CPU affinity and real-time priority, private files, the release helper. One directory per platform in ``port/system/``: ``linux``, ``windows`` or ``example``; selected with ``OPENNMSMODEM_SYSTEM_PORT``
      - modemcommon (Linux port: pthreads)
   -

      - ``opennmsmodem_port_audio`` (``libopennmsmodem_port_audio.a``)
      - The audio port: everything of the audio that depends on the platform (sound API, clock, capture file). One directory per platform in ``port/audio/``: ``linux`` (ALSA, PulseAudio / PipeWire), ``windows`` (WASAPI) or ``example``; selected with ``OPENNMSMODEM_AUDIO_PORT``
      - modemcommon (Linux port: ALSA / libpulse when enabled)

``opennmsmodem_app`` is an alias of ``mainmodem``, for programs written against the former target name.

``modemhf``, ``modemfm`` and ``modemnetwork`` see ``modemcommon`` only: their include paths do not reach each other, so a dependency
between them does not compile.

.. _readme-memory-the-libraries-never-allocate:

Memory: the libraries never allocate
------------------------------------

``modemcommon``, ``modemhf``, ``modemfm`` and ``modemnetwork`` never call ``malloc``, ``calloc``, ``realloc``, ``free`` or ``strdup``. Every block of memory they need
(per-frame buffers, receiver engines, tables, vectors, host queues) is requested through the ``opennmsmodem_allocator`` that **the program
installs** with ``opennmsmodem_allocator_install()`` (declared in ``opennmsmodem_common.h``): the program creates, owns and releases all dynamic memory. A block
that crosses the library boundary is released with ``opennmsmodem_free()``.

``mainmodem`` provides the allocator (``mainmodem/mem.c``, on top of the C library heap) and installs it at the start of
``opennmsmodem_app_main()``. A program that uses the libraries without ``opennmsmodem_app_main()`` (a test, a tool) calls ``mm_mem_install()`` first thing in
``main()``, or installs an allocator of its own, for example one that serves a static pool. The libraries also open no file, resolve no name and create no thread: the host servers of ``libmodemnetwork`` reach the network through the network port (``port/network``, :ref:`readme-127-network-ports-other-platforms-and-hardware`), which resolves the bind addresses, accepts the clients, moves the bytes and finds the owner of a client socket (sock_diag, ``/proc/net/tcp`` on Linux). The CTest entry ``libs_no_alloc``
fails when one of the four libraries references a C library allocation, file or name-resolution function.

An allocation that fails, and every internal inconsistency the libraries detect, end in ``opennmsmodem_fatal()`` (declared in ``opennmsmodem_common.h``). The
function prints the message to the error output and calls ``abort()``.
The zlib streams of the file transfer allocate through the same provider, so the allocator sees every block the libraries own.

The memory footprint can be reduced at build time with these macros (pass them with ``-D``): ``OPENNMSMODEM_HF_BUF_SECONDS``
(default 24) and ``OPENNMSMODEM_FM_BUF_SECONDS`` (default 12) set the seconds of baseband a receiver keeps, ``OPENNMSMODEM_PAR_MAX_WORKERS`` (default 64) bounds the
worker pool, and ``OPENNMSMODEM_THREAD_STACK_SMALL`` / ``OPENNMSMODEM_THREAD_STACK_DRIVER`` set the thread stacks. A receiver buffer shorter than the longest
frame plus the search margin loses frames, so lower it only after testing every record in use.
