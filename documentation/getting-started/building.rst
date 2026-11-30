.. _readme-5-building:

Building
========

.. _readme-51-requirements:

Requirements
------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Need
      - Notes
   -

      - A C11 compiler
      - GCC or Clang
   -

      - CMake ≥ 3.13
      -
   -

      - zlib
      - Link compression (always required)
   -

      - ALSA development files
      - Optional but on by default (``libasound2-dev`` / ``alsa-lib-devel``)
   -

      - libpulse development files
      - Optional: enables ``--audio pulse`` for PulseAudio **and PipeWire**
   -

      - pthreads and libm
      - Part of any Linux system (on Windows: MinGW-w64 with the ``posix`` thread model, see :ref:`§5.6 <readme-56-building-for-windows>`)

.. code:: sh

   # Debian, Ubuntu, Linux Mint, Raspberry Pi OS
   sudo apt install build-essential cmake pkg-config zlib1g-dev libasound2-dev libpulse-dev

   # Fedora
   sudo dnf install gcc make cmake pkgconf-pkg-config zlib-devel alsa-lib-devel pulseaudio-libs-devel

..

   On Fedora the PipeWire desktop already provides the PulseAudio service that the ``pulse`` backend talks to
   (``pipewire-pulseaudio``).

.. _readme-52-build-and-install:

Build and install
-----------------

.. code:: sh

   cmake -S opennmsmodem -B opennmsmodem/build -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_NATIVE=ON
   cmake --build opennmsmodem/build -j4
   sudo cmake --install opennmsmodem/build

From inside the ``opennmsmodem/`` folder this is simply:

.. code:: sh

   cmake -B build && cmake --build build

The binary is ``build/opennmsmodem``. The default build type is ``Release`` (``-O2``), and the C standard is strict C11 with GNU
extensions switched off.

.. _readme-53-cmake-options:

CMake options
-------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Default
      - Effect
   -

      - ``OPENNMSMODEM_AUDIO_PORT``
      - ``linux``
      - Audio port: the directory ``port/audio/<name>`` that provides the audio drivers (``linux``, ``windows``, ``example``; see :ref:`§9.4 <readme-94-audio-ports-other-platforms-and-hardware>`)
   -

      - ``OPENNMSMODEM_AUDIO_PORT_DIR``
      - empty
      - Directory of an audio port kept outside this tree; it overrides ``OPENNMSMODEM_AUDIO_PORT``
   -

      - ``OPENNMSMODEM_NETWORK_PORT``
      - ``linux``
      - Network port: the directory ``port/network/<name>`` that provides the network of the host servers (``linux``, ``windows``, ``example``; see :ref:`§12.7 <readme-127-network-ports-other-platforms-and-hardware>`)
   -

      - ``OPENNMSMODEM_NETWORK_PORT_DIR``
      - empty
      - Directory of a network port kept outside this tree; it overrides ``OPENNMSMODEM_NETWORK_PORT``
   -

      - ``OPENNMSMODEM_SYSTEM_PORT``
      - ``linux`` (``windows`` on Windows)
      - System port: the directory ``port/system/<name>`` that provides clocks, signals, the PID file, scheduling, private files and the release helper (``linux``, ``windows``, ``example``; see :doc:`port/system </internals/ports/system>`)
   -

      - ``OPENNMSMODEM_SYSTEM_PORT_DIR``
      - empty
      - Directory of a system port kept outside this tree; it overrides ``OPENNMSMODEM_SYSTEM_PORT``
   -

      - ``OPENNMSMODEM_PTT_PORT``
      - ``linux`` (``windows`` on Windows)
      - PTT port: the directory ``port/ptt/<name>`` that provides the drivers that key the transmitter (``linux``, ``windows``, ``example``; see :doc:`port/ptt </internals/ports/ptt>`)
   -

      - ``OPENNMSMODEM_PTT_PORT_DIR``
      - empty
      - Directory of a PTT port kept outside this tree; it overrides ``OPENNMSMODEM_PTT_PORT``
   -

      - ``OPENNMSMODEM_WINDOWS_MIN``
      - ``0x0A00``
      - Windows only: the oldest Windows the program supports, a ``_WIN32_WINNT`` value (``0x0601`` Windows 7, ``0x0A00`` Windows 10)
   -

      - ``OPENNMSMODEM_ALSA``
      - ``ON``
      - Linux port: build the ALSA capture / playback backend (``--audio alsa``)
   -

      - ``OPENNMSMODEM_PULSE``
      - ``AUTO``
      - Linux port: PulseAudio / PipeWire backend: ``AUTO`` builds it when libpulse is found, ``ON`` requires it (error if missing), ``OFF`` leaves it out
   -

      - ``OPENNMSMODEM_TESTS``
      - ``ON``
      - Build the test programs in ``tests/`` and their CTest entries
   -

      - ``OPENNMSMODEM_NATIVE``
      - ``OFF``
      - Tune for the build machine: ``-mcpu=native`` on ARM, ``-march=native`` elsewhere
   -

      - ``OPENNMSMODEM_WERROR``
      - ``OFF``
      - Treat compiler warnings as errors (good for CI)
   -

      - ``OPENNMSMODEM_SANITIZE``
      - *(empty)*
      - Comma-separated: ``address``, ``undefined``, ``thread``, ``leak``. ``thread`` cannot be combined with ``address`` or ``leak`` — use a separate build directory
   -

      - ``OPENNMSMODEM_OPT_LEVEL``
      - ``-O3``
      - Optimisation flags of the Release configuration (empty: only ``CMAKE_C_FLAGS`` applies)
   -

      - ``OPENNMSMODEM_LTO``
      - ``OFF``
      - Link-time optimisation of the Release configuration of a stand-alone build (needs compiler support)
   -

      - ``OPENNMSMODEM_GC_SECTIONS``
      - ``ON``
      - Place functions and data in their own sections and let the linker drop the unused ones (``-ffunction-sections -fdata-sections -Wl,--gc-sections``; not on MSVC or Apple linkers)
   -

      - ``OPENNMSMODEM_TURBO``
      - ``auto``
      - Turbo decoder kernel: ``auto`` (16-bit fixed point on ARM and on x86 with SSE2, double precision elsewhere), ``fixed``, or ``float``
   -

      - ``OPENNMSMODEM_REGISTERED``
      - ``OFF``
      - Enable registered speeds (``--registered``, ``--offer-level``) — see :ref:`§15 <readme-15-registered-speeds-optional-build-feature>`
   -

      - ``OPENNMSMODEM_PROGRAM``
      - ``ON`` stand-alone / ``OFF`` embedded
      - Build the stand-alone ``opennmsmodem`` executable
   -

      - ``OPENNMSMODEM_PEER``, ``OPENNMSMODEM_REF_DUMPS``
      - *(empty)*
      - Peer program / reference transmit dumps for the ``t_interop`` and ``t_tx`` tests (each is added only if its source file exists)

.. _modems-mainmodemmainmodem_configh:

.. _readme-modems-mainmodemmainmodem_configh:

Modems (``mainmodem/mainmodem_config.h``)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

``mainmodem/mainmodem_config.h`` chooses which modems are compiled. Each of its two macros is ``1`` (built) or ``0`` (left out):

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Macro
      - Built when ``1``
   -

      - ``USE_MODEM_HF``
      - The VARA HF modem
   -

      - ``USE_MODEM_FM``
      - The VARA FM modem
   -

      - ``USE_GUI``
      - The functions that serve an external GUI (default ``1``; see below)

At least one of the two modems must be ``1``. Edit the header, or override a macro for one build without touching it:

.. code:: sh

   cmake -S opennmsmodem -B build-hf -DUSE_MODEM_HF=1 -DUSE_MODEM_FM=0

What is left out is not compiled at all: the sources and tables of the other modem and the library target of an unbuilt modem
(``modemhf`` or ``modemfm``). The program refuses ``--hf`` and ``--fm`` for a modem it was built without, and starts in the only
mode it has when neither is given.

**``USE_GUI``.** With ``USE_GUI=1`` (the default) the program can feed the GUI of ``gui/``: the ``NMSGUI ON|OFF`` command and the
``METER``, ``SPECTRUM``, ``TXSPECTRUM``, ``CONST``, ``TXCONST`` and ``IND`` lines of the command port, with everything behind them
(receive level meter, CPU load, spectrum analysers, received and transmitted constellation symbols, activity indicators).
With ``USE_GUI=0`` none of this is compiled, in the libraries or in the program: the result is a stand-alone service that
speaks only the VARA host protocol, ``NMSGUI`` is an unknown command, and the receiver does not keep constellation points.
The modem, the ARQ, the audio, the PTT and the host and KISS ports are the same in both builds. The GUI and the interop
bench with its GUI windows need a build with ``USE_GUI=1``; the GUI says so in its monitor when it finds a program built
without it. Override it for one build with ``-DUSE_GUI=0``.

The program reports its build in three places: ``opennmsmodem --features`` prints ``features: hf,fm``
(the subset that is built) and a second line ``gui: yes`` or ``gui: no`` (``USE_GUI``), and exits; the start-up log has a ``build:`` line with the same list; and the CMake configure step
prints ``modems built``. The tests print ``built: …`` and run only what the build contains. The GUI asks the
program (``--features``) and offers only the modes it contains.

.. _readme-56-building-for-windows:

Building for Windows
--------------------

The Windows ports are ``port/system/windows``, ``port/audio/windows`` (WASAPI, driver ``wasapi``), ``port/network/windows``
(Winsock2) and ``port/ptt/windows`` (serial lines, CM108, rigctld). They are selected by default when CMake targets Windows. The program is built with MinGW-w64 (the ``posix`` thread
model, which provides pthreads), either on Windows (MSYS2 UCRT64) or cross-compiled:

.. code:: sh

   # Debian / Ubuntu: apt install mingw-w64 libz-mingw-w64-dev cmake
   cmake -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-w64.cmake -DOPENNMSMODEM_ALSA=OFF -DOPENNMSMODEM_PULSE=OFF
   cmake --build build-win -j4

``-DOPENNMSMODEM_MINGW_ARCH=i686`` builds the 32-bit program (the default is ``x86_64``), and ``-DOPENNMSMODEM_WINDOWS_MIN=0x0601`` sets Windows 7 as the oldest
system (the default ``0x0A00`` is Windows 10). The precise system clock of Windows 8 is looked up at run time, so a program built for Windows 7 uses it where the system has it.

**Installer.** ``./make_windows_installer.sh`` builds the 32-bit and the 64-bit program for Windows 7 SP1 or later (statically linked: no
MinGW or zlib DLL), downloads Python 3.8.10 (the last Python that runs on Windows 7) with the CustomTkinter wheels, and compiles with NSIS
one installer, ``dist/opennmsmodem-<version>-setup.exe``, for Windows 7 (32 and 64 bits), 10 and 11 (64 bits). The script detects Fedora,
Debian, Ubuntu and Linux Mint, installs what it needs with ``dnf`` or ``apt-get`` (MinGW-w64 for both architectures with static zlib, NSIS, CMake, make, curl, Python 3 with pip), and checks that the programs import
only system libraries that Windows 7 has. The installer installs, in this order, the requirements (on Windows 7 the Universal C Runtime
update when ``UCRT_MSU_X64`` / ``UCRT_MSU_X86`` gave its file to the script, and Python with Tcl/Tk and pip in the ``python`` folder of the installation),
the modem (``bin\opennmsmodem.exe`` of the architecture of the system), the GUI (``gui\``) and the Start menu shortcuts (with the application icon, also on the optional desktop shortcut), and registers an uninstaller that also
removes the Python it installed. Options: ``--output DIR``, ``--cache DIR``, ``--jobs N``, ``--skip-deps``, ``--no-python``, ``--clean``.

Notes:

-  Use ``--audio wasapi`` (the GUI offers it on Windows). Devices are named by their friendly name or endpoint identifier (``--list-devices``); transmitting needs
   ``--radio`` and an explicit playback device, as on Linux (:doc:`port/audio/windows </internals/ports/audio-windows>`).
-  ``--host-uid`` is the relative identifier (last number of the SID) of the account allowed to connect from this computer
   (:doc:`port/network/windows </internals/ports/network-windows>`).
-  Ctrl+C, Ctrl+Break, closing the console, logoff and shutdown stop the program and release the transmitter; the watchdog ends
   a stuck shutdown after 15 seconds. ``--pidfile`` is locked by sharing mode and removed when the program ends.
-  The POSIX-only tests (``t_link``, ``t_host``, ``t_ptt``, the ``cli_*`` tests) are not built for Windows.
-  The Windows ports have been compiled and linked with MinGW-w64 on Linux only; they have not been run on Windows. Try them
   into a dummy load before using them on the air.

.. _compiler-flags--read-this-before-you-optimize:

.. _readme-57-cross-building-for-the-raspberry-pi:

Cross-building for the Raspberry Pi
-----------------------------------

``rpi-cross.sh`` cross-compiles the modem on a Linux PC and installs it on a running Raspberry Pi over SSH. ``rpi-cross.sh install -m pi4 -b 64 -C . -H USER@HOST.local --ask-pass``
builds and installs the modem (``<prefix>/bin/opennmsmodem``) **and the GUI**: the GUI files go to ``<prefix>/share/opennmsmodem/gui``, the launcher
``<prefix>/bin/opennmsmodem-gui`` and a menu entry with the icon from ``gui/icons`` are created, and ``python3`` with ``python3-tk`` is installed on the Pi
(the GUI uses CustomTkinter when it is installed and plain tkinter otherwise). The default prefix is ``/usr/local`` (``--pi-prefix``). Use ``--no-gui`` to install only the modem.

.. _readme-54-compiler-flags--read-this-before-you-optimize:

Compiler flags — read this before you “optimize”
------------------------------------------------

.. important::

   Floating point is compiled with ``-ffp-contract=off -fcx-limited-range -fno-math-errno``. These flags are carried by the
   ``opennmsmodem_flags`` interface library to **every** target, including those of a parent project.
   **Never add ``-ffast-math``, ``-Ofast`` or ``-ffp-contract=fast``.** Fused multiply-add changes the rounding of the signal
   processing and breaks the reproducible results (and can break on-air compatibility).

Other flags: ``-Wall -Wextra`` always, ``-Werror`` with ``OPENNMSMODEM_WERROR``, and ``_GNU_SOURCE`` defined.

.. _readme-55-which-turbo-kernel-do-i-get:

Which turbo kernel do I get?
----------------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Kernel
      - Used when
      - Instruction set
   -

      - 16-bit fixed point (saturating, 8 lanes)
      - ARM and x86 with SSE2 by default (``auto``) or ``-DOPENNMSMODEM_TURBO=fixed``
      - NEON (AArch64 / ARMv7), SIMD32 (ARMv6), SSE2 (x86-64) or a portable fallback — all bit-identical
   -

      - Double precision
      - x86 by default (``auto``) or ``-DOPENNMSMODEM_TURBO=float``
      - plain C
