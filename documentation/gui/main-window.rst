The main window
===============

This page walks through every control of the main window. The numbers match the numbered markers of the figure.

.. figure:: /_images/gui_main_annotated.png
   :class: screenshot
   :width: 100%
   :alt: The main window with numbered callouts.

   The main window (HF mode, link connected). Each number is explained below.

Menu bar and top bar
--------------------

.. list-table::
   :header-rows: 1
   :widths: 6 24 70

   * - #
     - Control
     - What it does
   * - 1
     - **Menu bar**
     - *File*, *Modem* and *Commands*. See :ref:`gui-menus`. The menu bar belongs to the operating system's toolkit, so its
       look follows your desktop.
   * - 2
     - **HF / FM** switch
     - Chooses the modem: VARA HF compatible (500, 2300 or 2750 Hz) or VARA FM compatible (narrow or wide). Changing the
       mode while the modem is running asks *Restart opennmsmodem in the new mode now?*. A link must be closed first
       (*Disconnect the link before changing mode*). A mode that the program was not built with is disabled (see
       :ref:`gui-build-features`).
   * - 3
     - **ENGINE / HOST / LINK**
     - Three LEDs. **ENGINE** shows whether the ``opennmsmodem`` process runs (RUNNING / STOPPED). **HOST** shows whether
       the GUI is attached to the command port (it prints the address and port, ``127.0.0.1:8300``); it turns to SILENT
       when the modem has sent nothing for 150 seconds. **LINK** shows DISCONNECTED, PENDING (calling or answering) or
       CONNECTED.
   * - 4
     - **SCALE**
     - Window scale, applied at once. See :doc:`scale-language`.
   * - 5
     - **LANGUAGE**
     - English or Español (more can be added). See :doc:`scale-language`.

Left column: what you set
-------------------------

**6 · STATION**

.. list-table::
   :header-rows: 1
   :widths: 26 74

   * - Field
     - Meaning
   * - **MY CALL**
     - Your call sign, optionally with an SSID (``TEST1`` or ``TEST1-7``). It is sent to the modem with ``MYCALL``. A call
       that is not valid is refused with a dialog (*My call sign is not valid*). The program also refuses ``TEST0``.
   * - **REMOTE CALL**
     - The station you call with CONNECT. Validated like MY CALL.
   * - **VIA (FM digis)**
     - One or two digipeater calls for an FM link. Greyed out in HF (*Digipeaters (VIA) are available in FM mode only*).
       A digipeated FM call needs a registered caller (see :doc:`/protocol/registered-speeds`).
   * - **BANDWIDTH** (HF) / **MODE** (FM)
     - HF: **500**, **2300** or **2750** Hz, sent as ``BW500``/``BW2300``/``BW2750``. FM: the field is labelled **MODE**
       and offers **narrow** or **wide**. The HF bandwidth can only change while the link is idle (*Bandwidth can only
       change while the link is idle*); an FM mode change needs a modem restart (the GUI says so in the monitor).
   * - **RETRIES**
     - Number of connection attempts of the call (1–255, default 15), sent as ``RETRIES``.
   * - **COMPRESSION**
     - ``TEXT``, ``FILES`` or ``OFF`` — the session type of an outgoing call (see :doc:`/protocol/compression`).

**7 · OPERATION**

Four switches. Each one sends the matching VARA command when changed:

.. list-table::
   :header-rows: 1
   :widths: 34 66

   * - Switch
     - Meaning
   * - **Listen for calls (LISTEN)**
     - Answer incoming connection requests addressed to MY CALL. With it off the station never answers.
   * - **Chat mode (CHAT)**
     - ``CHAT ON``: the station takes part in chat (as VARA's chat mode). Switching it on also enables listening.
   * - **CW identification (CWID, HF)**
     - Sends your call sign in Morse after a disconnect (HF only).
   * - **Ignore KISS DCD (IGNOREKISSDCD)**
     - Lets KISS frames go out even when the channel looks busy (see :doc:`/operating/host-interface`).

**8 · TRANSMIT**

.. list-table::
   :header-rows: 1
   :widths: 26 74

   * - Control
     - Meaning
   * - **DRIVE (dB)**
     - Transmit audio level from −30 to 0 dB (``DRIVELEVEL``). The screenshots use −5 dB. See :ref:`gui-tuning`.
   * - **TUNE**
     - Starts a steady tuning tone at the DRIVE level (``TUNE drive``) so that you can set the radio's audio level; the
       button becomes **STOP TUNE** (``TUNE OFF``). The tone stops by itself after 60 seconds.
   * - **CQ frame**
     - Sends one CQ frame (``CQFRAME mycall bandwidth``) with your call sign; the bandwidth word is added in HF mode.
       A CQ is connectionless: it needs no link and the modem must be idle.

Centre: status, buttons, monitor
--------------------------------

**9 · Status strip** — shown as soon as the host is connected:

.. list-table::
   :header-rows: 1
   :widths: 18 82

   * - Field
     - Meaning
   * - **BUSY**
     - The channel busy detector (``BUSY ON`` / ``BUSY OFF``). CLEAR when free; the amber dot and word BUSY when the
       modem hears a signal.
   * - **PTT**
     - RX or KEYED (red dot). KEYED means the modem has put the transmitter on the air.
   * - **BUFFER**
     - Bytes waiting in the transmit buffer (``BUFFER``).
   * - **SN**
     - Signal-to-noise ratio reported by the peer during an ARQ session. ``--`` when there is no valid report.
   * - **BITRATE**
     - The net bit rate and direction of the last frame, e.g. ``175 bps TX``.
   * - **REMOTE**
     - The call sign of the connected station.

**10 · Activity lamps** — DATA, ACK, IDLE, NACK, BREAK, REQ, QRT. A lamp lights for 0.8 s after each frame of that
kind, sent *or* received (ACK also covers connect replies; REQ covers acknowledge and connect requests). Watching them
is the quickest way to see an ARQ conversation: DATA/ACK alternate while data flows, IDLE during a pause, BREAK when the
listener asks for the turn.

**11 · Meters** — VU (RX level in dBFS), CPU load of the modem process, AFC (HF frequency correction, a needle that
should stay near the centre) and S/N. See :doc:`displays`.

**12 · Buttons**

.. list-table::
   :header-rows: 1
   :widths: 26 74

   * - Button
     - Action
   * - **CONNECT**
     - Calls REMOTE CALL from MY CALL (``CONNECT mycall remote``). The call is only sent after the peer check passed.
   * - **DISCONNECT**
     - Ends the link in an orderly way, waiting for the peer.
   * - **ABORT**
     - Drops the link at once without waiting (``ABORT``).
   * - **START MODEM / STOP MODEM**
     - Starts or stops the ``opennmsmodem`` process. STOP sends SIGINT so that the program releases the transmitter; if
       it has not exited after 10 seconds it is killed.

**13 · MONITOR** — the conversation. Colours: black text is a modem status line, **blue** lines starting with ``>``
are commands the GUI sent, **blue** ``TX`` lines are chat text you sent, **green** lines are link events (connected),
**amber** lines are warnings (busy channel), and red is an error or a failure of the console itself. Received data is
shown as text; binary data is summarised (``RX binary data, N B (not shown)``).

**14 · Chat entry** — type text and press SEND (or Enter) to put it on the data port; CLEAR empties the monitor. The
text is queued for transmission and appears in the monitor as ``TX …`` when the modem accepts it. A chat message is at
most 4096 bytes; a command containing CR, LF or NUL is never sent.

**15 · ENGINE LOG** — the raw output of the ``opennmsmodem`` process (receiver and transmitter trace, PTT lines). This
is where start-up errors are explained.

Right column and footer
-----------------------

**16–18 · Live displays**: constellation, spectrum and bit-rate graph (see :doc:`displays`).

**19 · Footer** — mode and bandwidth, my call, engine and host state, link state, and the bytes received (RX) and
transmitted (TX) since the link was made.

.. _gui-fm-layout:

FM layout
---------

The FM window has the same structure. The differences are the **MODE** field (narrow/wide) in place of the HF bandwidth,
the **VIA** field becoming active, the CWID switch greyed out, and the title reading ``OPENNMSMODEM FM``:

.. figure:: /_images/gui_fm_stopped_layout.png
   :class: screenshot
   :width: 100%
   :alt: The console in FM mode, modem stopped.

   FM mode with the modem stopped. VIA is active, the CWID switch is greyed out, MODE offers narrow and wide.
