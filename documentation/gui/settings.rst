The settings dialog
===================

Open it with :menuselection:`Modem --> Settings…`. It is one scrolling page of fields; **Save** at the bottom checks every
value and writes the settings file, **Cancel** discards the changes. If any value is invalid the dialog shows which one
and **nothing** is saved. The settings of HF and FM that appear in the main window (call sign, bandwidth, switches,
drive) are saved when you change them; the dialog holds the technical settings.

.. figure:: /_images/gui_settings_full.png
   :class: screenshot
   :width: 70%
   :alt: The whole settings dialog.

   The whole settings dialog (default values; the paths are examples). The next sections go through it
   block by block.

Program
-------

.. figure:: /_images/gui_settings_program.png
   :class: screenshot
   :width: 100%
   :alt: Program block of the settings dialog.

.. list-table::
   :header-rows: 1
   :widths: 26 18 56

   * - Field
     - Option
     - Meaning
   * - **opennmsmodem path**
     - —
     - The program to start. **Browse** opens a file chooser. Empty means "search automatically" (``PATH``, then
       ``../build``). The line *Found automatically* shows what the search finds. A path that differs from the one
       confirmed last time asks for confirmation when the modem starts.
   * - **Start modem with GUI**
     - —
     - Starts the modem as soon as the window opens.
   * - **Quiet console**
     - ``--quiet``
     - The modem prints only warnings and errors (the engine log becomes much shorter).
   * - **Real-time priority**
     - ``--rt-priority N``
     - 0 (normal scheduling) to 99: ``SCHED_FIFO`` priority of the audio loop. See :doc:`/operating/realtime`.

Audio and PTT
-------------

.. figure:: /_images/gui_settings_audio_ptt.png
   :class: screenshot
   :width: 100%
   :alt: Audio and PTT block of the settings dialog.

.. list-table::
   :header-rows: 1
   :widths: 26 18 56

   * - Field
     - Option
     - Meaning
   * - **Audio backend**
     - ``--audio``
     - ``alsa``, ``pulse`` (PulseAudio and PipeWire) or ``null``. Only the values of the list are accepted.
   * - **Capture device**
     - ``--capture``
     - The input device (sound-card receive audio). You can pick a scanned device or type a name.
   * - **Playback device**
     - ``--playback``
     - The output device (transmit audio).
   * - **Scan devices**
     - ``--list-devices``
     - Runs ``opennmsmodem --list-devices --audio <backend>`` in the background (at most 20 s) and shows one summary of
       the devices found. The button is disabled while it runs. The same scan runs silently when the dialog opens and when another audio backend is chosen, so the lists always show the existing devices. With ALSA the list holds the devices named by the ALSA configuration and every device of every sound card (``plughw:CARD=...,DEV=...`` and ``hw:CARD=...,DEV=...``).
   * - **Transmit radio**
     - ``--radio``
     - *Radio mode.* **Off** = receive-only: the modem is given the ``null`` playback device and cannot key a
       transmitter even by mistake. **On** = real transmissions through the playback device and the PTT driver. Turning it
       on asks for a one-time confirmation when you save.
   * - **TX buffer (ms)**
     - ``--tx-buffer-ms``
     - 30–500 ms of audio buffered towards the sound card. Larger values survive scheduling jitter; see
       :doc:`/operating/audio`.
   * - **PTT driver**
     - ``--ptt``
     - ``vox`` (the default: the radio keys itself from the audio), ``rts``, ``dtr``, ``cm108``, ``gpio`` or ``rigctld`` (the
       drivers of the PTT port of the program, see :doc:`/operating/ptt`) or ``mock`` (no hardware; every keying is recorded
       for tests). The program refuses a driver it was not built with and the refusal appears in the monitor.
   * - **PTT argument**
     - ``--ptt NAME:ARGUMENT``
     - The text after the colon: ``rts`` / ``dtr``: ``/dev/ttyUSB0`` or ``COM3`` (add ``:inv`` if active low); ``cm108``:
       ``/dev/hidraw2`` or ``0d8c:013c[:GPIO]``; ``gpio``: ``gpiochip0:17``; ``rigctld``: ``HOST:PORT`` (empty:
       ``127.0.0.1:4532``); ``mock``: a record file (empty: the log). VOX takes none.
   * - **PTT lead / tail (ms)**
     - ``--ptt-lead-ms``, ``--ptt-tail-ms``
     - Key the transmitter N ms before the audio and hold it N ms after (0–1000 ms; the VOX driver ignores the tail).
   * - **PTT max (s, 0 = by mode)**
     - ``--ptt-max-s``
     - Longest PTT time (1–120 s). 0 uses the program default of the mode: 90 s on HF, 30 s on FM. A transmitter that
       stays keyed longer is released (see :doc:`/operating/ptt`).

Host ports and opennmsmodem extras
----------------------------------

.. figure:: /_images/gui_settings_ports_extras.png
   :class: screenshot
   :width: 100%
   :alt: Host ports and extras blocks of the settings dialog.

.. list-table::
   :header-rows: 1
   :widths: 26 18 56

   * - Field
     - Option
     - Meaning
   * - **Command port**
     - ``--port``
     - 1–65534, default 8300. The data port is always this value + 1. The GUI refuses to start the modem when one of
       the ports is in use.
   * - **KISS port**
     - ``--kiss-port``
     - 0–65535. **0 switches the KISS port off** (the GUI passes ``--kiss-port off``). Default 8100.
   * - **Address**
     - ``--addr``
     - Read-only: ``127.0.0.1 (loopback)``. It is deliberately not a setting; see :ref:`gui-remote`.
   * - **Built with**
     - ``--features``
     - What the program found was built with, for example ``HF, FM`` (see
       :ref:`gui-build-features`).
   * - **FM digipeater**
     - ``--digi CALL``
     - Digipeat FM frames for the call in **Digipeater call**. FM only.
   * - **Recording**
     - ``--record FILE``
     - Record receive audio, transmit audio and PTT to a WAV file (**Recording WAV**). The GUI asks before replacing an existing file and the
       dialog shows the size (*Recording size*).
   * - **Log file**
     - ``--log FILE``
     - Append the modem's log to a file (**Log file path**). The file is appended to; the GUI asks before it starts when
       it is larger than 100 MB. *Log size* shows its size.

Advanced program options
------------------------

.. figure:: /_images/gui_settings_advanced.png
   :class: screenshot
   :width: 100%
   :alt: Advanced program options block of the settings dialog.

An empty field leaves the program's default.

.. list-table::
   :header-rows: 1
   :widths: 26 22 52

   * - Field
     - Option
     - Meaning
   * - **KISS persistence**
     - ``--persistence``
     - 0 to 1: probability of transmitting a KISS frame in a free slot (p-persistence).
   * - **Pin audio loop to CPU**
     - ``--cpu``
     - CPU number for the audio loop; empty means not pinned.
   * - **Host port user**
     - ``--host-uid``
     - A user number or ``any``; empty: the account that runs the modem. Controls which local user may connect to the
       host ports (:doc:`/reference/security`).
   * - **Emulated version**
     - ``--emulate-version``
     - ``A.B.C`` answered to ``VERSION`` (HF from 4.9.0, FM from 4.4.0). Some host programs check the version.
   * - **PID file**
     - ``--pidfile``
     - Writes the process id to a file.
   * - **Registered speeds**
     - ``--registered``, ``--offer-level``
     - Shown only if the program is a *registered build*; otherwise the dialog says *This program was built without
       registered speeds*. ``--offer-level`` is 1–17.

Saving, validation and the settings file
----------------------------------------

Settings are stored in ``~/.config/opennmsmodem_gui/settings.json`` (JSON, ``schema`` 8), written atomically (a
temporary file in the same folder and a rename) with permissions ``0600``; the folder has mode ``0700``.

* A value is accepted only when its type matches exactly (a JSON ``true`` is not a number), enumerated fields hold an
  allowed value, and text has no CR, LF or NUL and at most 4096 characters.
* Numeric fields must be in range: port 1–65534, KISS port 0–65535, retries 1–255, drive −30…0 dB, TX buffer 30–500 ms,
  PTT lead and tail 0–1000 ms, PTT limit 1–120 s, RT priority 0–99.
* Call-sign, digipeater, folder and file fields must not start with ``-``, because the value would be read as an option of
  ``opennmsmodem``.
* An invalid or unknown value in the file is ignored and the default is used; what was reset is written to the monitor at
  start-up.
* Older files are migrated when read (schema 4 stores the PTT timeout as 0 for the program default; 6 added the advanced options; 7 added the PTT driver;
  8 dropped the keys of options the program no longer has).

Spanish interface
-----------------

The same dialog in Spanish (see :doc:`scale-language`):

.. figure:: /_images/gui_settings_es.png
   :class: screenshot
   :width: 60%
   :alt: Settings dialog in Spanish.
