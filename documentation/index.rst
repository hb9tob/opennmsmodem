.. image:: /_static/logo.svg
   :align: center
   :width: 200px
   :alt: opennmsmodem logo

.. container:: welcome-title

   opennmsmodem

.. container:: welcome-tagline

   An open VARA HF / VARA FM compatible modem in plain C11, with an operator console.

.. container:: welcome-summary

   Independent and interoperable · HF and FM · soundcard modem · host command, data and KISS ports · graphical console · no dynamic memory in the libraries.

Welcome
========

Welcome to the documentation of **opennmsmodem 0.1.5**: an open, independent, VARA HF / VARA FM compatible soundcard modem
in plain C11, with an operator console.

This is the user, operator and developer manual: how to build it, run it, drive it from your programs or from its
graphical console, how the protocol works inside, and how it is tested against the original.

.. warning::

   A modem connected to a transmitter puts a signal on the air. Transmit only on frequencies, power levels and with
   emissions that your amateur-radio (or other) licence allows. You are responsible for every transmission your station
   makes.

.. note::

   opennmsmodem is an **independent, interoperable implementation**. It is not affiliated with, endorsed by, or derived
   from the source code of the VARA software or its author. "VARA" is used only to name the protocol it interoperates
   with.

How this documentation is organised
-----------------------------------

.. list-table::
   :header-rows: 1
   :widths: 24 76

   * - Section
     - What you will find
   * - :doc:`Getting Started <getting-started/what-is>`
     - What the project is, its feature list, how it works, a five-minute quick start and the complete build guide
       (Linux, Raspberry Pi, Windows cross-build, CMake options).
   * - :doc:`The GUI <gui/overview>`
     - The operator console, with annotated screenshots of every window, a step-by-step HF session and FM session,
       every setting, menu, dialog and display, scale, language and safety behaviour.
   * - :doc:`Operating the Modem <operating/running>`
     - Running the program, the full command-line and configuration reference, audio backends, PTT, HF and FM modes,
       the VARA host interface (commands, status lines, KISS), other programs, digipeater, real-time tuning, logging,
       signals and systemd.
   * - :doc:`Protocol and Modes <protocol/speed-levels>`
     - The speed-level tables, frames and coding, ARQ state machines, compression, KISS and AX.25 and registered
       speeds.
   * - :doc:`Internals <internals/source-tree>`
     - Source tree, architecture, radio interfaces and ports (audio, network, system, PTT), embedding in CMake and design
       notes for contributors.
   * - :doc:`Testing <testing/unit-tests>`
     - Unit tests, the interoperability bench against the real VARA, the full test plan, sanitizers.
   * - :doc:`Reference <reference/security>`
     - Security model, troubleshooting and FAQ, glossary, the generated C API reference and legal information.

At a glance
-----------

.. figure:: /_images/gui_hf_receiving.png
   :class: screenshot
   :width: 100%
   :alt: The opennmsmodem console while receiving data.

   The console in HF mode: link connected, data lamp, bit rate, spectrum and the S/N meter.

* **Two modems in one program**: VARA HF compatible (500, 2300 and 2750 Hz) and VARA FM compatible (narrow and wide).
* **VARA host interface**: command port 8300, data port 8301 and KISS port 8100, so Pat, Winlink Express, VarAC and
  APRS programs work unchanged.
* **Portable core**: four libraries that never allocate memory, behind *ports* for audio, network, system and PTT; Linux
  (ALSA, PulseAudio/PipeWire) and Windows (WASAPI) are included.
* **Operator console**: a Python/tkinter GUI with constellation, spectrum and bit-rate displays.
* **Tested against the original**: an interoperability bench drives the real VARA HF and VARA FM under Wine.

.. toctree::
   :caption: Getting Started
   :maxdepth: 1
   :hidden:

   getting-started/what-is
   getting-started/features
   getting-started/how-it-works
   getting-started/quickstart
   getting-started/building

.. toctree::
   :caption: The GUI
   :maxdepth: 1
   :hidden:

   gui/overview
   gui/main-window
   gui/hf-session
   gui/fm-session
   gui/displays
   gui/settings
   gui/menus-dialogs
   gui/scale-language
   gui/notes

.. toctree::
   :caption: Operating the Modem
   :maxdepth: 1
   :hidden:

   operating/running
   operating/cli-reference
   operating/config-file
   operating/audio
   operating/ptt
   operating/modes
   operating/host-interface
   operating/applications
   operating/digipeater
   operating/realtime
   operating/signals
   operating/logging
   operating/service

.. toctree::
   :caption: Protocol and Modes
   :maxdepth: 1
   :hidden:

   protocol/speed-levels
   protocol/framing
   protocol/arq
   protocol/compression
   protocol/unproto
   protocol/registered-speeds

.. toctree::
   :caption: Internals
   :maxdepth: 1
   :hidden:

   internals/source-tree
   internals/radio-interfaces
   internals/embedding
   internals/design-notes
   internals/ports/audio
   internals/ports/audio-linux
   internals/ports/audio-windows
   internals/ports/audio-example
   internals/ports/network
   internals/ports/network-linux
   internals/ports/network-windows
   internals/ports/network-example
   internals/ports/system
   internals/ports/system-linux
   internals/ports/system-windows
   internals/ports/system-example
   internals/ports/ptt
   internals/ports/ptt-linux
   internals/ports/ptt-windows
   internals/ports/ptt-example

.. toctree::
   :caption: Testing
   :maxdepth: 1
   :hidden:

   testing/unit-tests
   testing/interop-bench
   testing/interop-reference
   testing/full-test-plan

.. toctree::
   :caption: Reference
   :maxdepth: 1
   :hidden:

   reference/security
   reference/troubleshooting
   reference/glossary
   reference/specifications
   api/index
   reference/legal
