Behaviour, safety and internals of the GUI
==========================================

This page collects what is useful to know when you rely on the GUI for real operation or when you modify it.

.. _gui-build-features:

Build-aware GUI
---------------

A ``opennmsmodem`` program can be built with only some modems (``mainmodem/mainmodem_config.h``, see
:doc:`/getting-started/building`). The GUI runs ``opennmsmodem --features`` for the program it found (the answer is
cached until the file changes) and offers only what the build has:

* the HF and FM buttons of a missing modem are disabled; a saved mode the build lacks is replaced by the first mode it has;
* *Modem → Settings* shows the result as *Built with* (for example ``HF, FM``) and the monitor
  shows it when the program starts;
* a start with a mode the build lacks is refused with a message that names the build;
* a program that cannot answer ``--features`` is taken as built with everything.

The same answer has a ``gui:`` line. A program built with ``USE_GUI=0`` (a stand-alone service) has no ``NMSGUI`` command
and sends none of the ``METER``, ``IND``, ``CONST``, ``TXCONST``, ``SPECTRUM`` and ``TXSPECTRUM`` lines: the monitor warns
that the displays stay empty, while the call controls, the host data and the VARA lines still work.

Start/stop safety
-----------------

* **Receive only**: with *Transmit radio* off, the modem gets the ALSA ``null`` playback, so the GUI can never key a
  transmitter by accident.
* **STOP** sends SIGINT, which lets ``opennmsmodem`` release the transmitter. If it has not exited 10 seconds later it is
  killed.
* **Closing the window** sends ``TUNE OFF`` and ``ABORT`` when tuning or linked, waits up to 2 seconds for the queued
  commands, stops the modem the same way, and closes. The modem is started with ``--exit-with-parent``, so it also
  releases the transmitter if the GUI is killed.
* The GUI refuses to start the modem when the command port, the data port (command port + 1) or the KISS port (when
  not 0) is already in use.
* **Program confirmation**: the GUI logs the absolute path of the program it starts; a program that differs from the one
  confirmed last time needs a *yes*. A refused program is not started.
* **Command safety**: a command that contains CR, LF or NUL is not sent and an error is written to the monitor, so a stored
  value can never add a second host command.

Connection behaviour
--------------------

* Each socket has a writer thread, so the window never waits for the modem to read. Commands and chat text are queued (at
  most 256 items per socket); when the queue is full the command is not sent and the monitor says so.
* Events from the modem are queued for the window (at most 2048); when the window falls behind, reading pauses and TCP
  flow control holds the modem back, so memory stays bounded.
* Each connection has its own number; events of a closed connection are dropped. Reconnecting starts the UTF-8 decoder
  clean, and the tuning state ends when the host is lost or the modem exits.
* **Modem silent**: ``opennmsmodem`` sends ``IAMALIVE`` every 60 seconds. When the host has sent nothing for 150 seconds the
  HOST LED shows SILENT and the monitor reports it once. The connection is kept; there is no automatic reconnect.
* **Mode changes** while the modem runs ask whether to restart it. The mode and the extras apply at start-up.
* **Bandwidth** (HF) is sent as ``BW500``/``BW2300``/``BW2750`` and only while the link is idle, as VARA requires.

Bounded buffers and robustness
------------------------------

* Each line of modem output is cut at 4096 characters and at most 5000 output items wait for the GUI (the oldest is
  dropped when full). A line from the command port is cut at 4096 bytes. The bit-rate history keeps at most 2000 samples.
* Every host or modem line is handled on its own, so a malformed line cannot stop the console. A failure is written to the
  monitor as a traceback (red), at most once per second.
* ``CONST`` lines with more than 64 symbols, bits per symbol outside 0–8, levels above 999, SNR above 200 dB or
  coordinates above 1000 are ignored; ``BITRATE`` lines above 10 Mbit/s are ignored. A ``CONNECTED`` line with fewer than
  three words is accepted (one callsign is shown as the remote station; none leaves it empty).
* A settings file or a saved monitor that cannot be written is reported in a dialog; the GUI keeps running.

Files of the GUI
----------------

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - File
     - Role
   * - ``opennmsmodem_gui.py``
     - Entry point.
   * - ``main_window.py``
     - Operator console (VARA HF/FM layout, switches, monitor).
   * - ``settings_dialog.py``
     - Modem settings: program, audio, PTT, ports, extras and file locations.
   * - ``nms_host.py``
     - VARA host client (command and data ports).
   * - ``modem_proc.py``
     - Builds the ``opennmsmodem`` command line and runs the process.
   * - ``settings.py``
     - Settings model and JSON storage.
   * - ``ui_toolkit.py``
     - Widget layer (CustomTkinter or tkinter, light palette).
   * - ``displays.py``
     - Constellation, spectrum and bit-rate graph (tkinter canvases).
   * - ``modem_stats.py``
     - Parsing, value limits and history of the ``CONST``, ``TXCONST``, ``SPECTRUM``, ``TXSPECTRUM`` and ``BITRATE`` lines
       (no tkinter).
   * - ``scale.py``
     - Scale selection and DPI handling.
   * - ``orbitron_font.py``
     - Registers the bundled Orbitron fonts for this process.
   * - ``i18n/``
     - Translations: one file per language, the lookup ``t()`` and ``check.py``.
   * - ``fonts/``
     - Orbitron TTF files and the SIL Open Font License (``OFL.txt``).

Dependencies and tests
----------------------

* ``gui/requirements.txt`` pins exact versions with SHA-256 hashes (CustomTkinter 5.2.2 and its two dependencies).
* ``python3 -m unittest discover -s tests`` (in ``gui/``) runs the logic tests and, where a display is available, a window
  smoke test. The GitHub workflow runs them on Python 3.9 and 3.14, checks that the sources need no later version than
  3.9 and checks the translations (see :doc:`/testing/unit-tests`).
* The interoperability bench runs this GUI beside every opennmsmodem station and checks after each case that the window
  handled every line and byte (see :doc:`/testing/interop-bench`).

Fonts and look
--------------

The layout follows the VARA HF/FM console (mode, station, operation and transmit controls, monitor, status LEDs and the
VARA command set). The original program's screenshots were not available when the GUI was written, so the match is not
pixel-identical; colours and positions are adjusted in ``ui_toolkit.py`` and ``main_window.py``. Orbitron is copyright
2018 The Orbitron Project Authors, released under the SIL Open Font License 1.1 (``fonts/OFL.txt``).
