A complete HF session, step by step
===================================

This tutorial follows one session: station **TEST1** (the GUI in the screenshots) calls station **TEST3** in HF 2300 Hz,
exchanges text, and disconnects. The pictures are the console window itself, fed with the lines such a session produces
(``tools/take_screenshots.py``), so the same sequence works on a bench without any radio. (Call signs in this manual are
placeholders; use your own.)

.. note::

   The pictures come from an *unregistered* build of opennmsmodem. Such a build links HF at the low FSK speed levels
   (here level 4, 175 bit/s); the higher PSK/QAM levels need the registered speeds (see
   :doc:`/protocol/registered-speeds`). That is why the constellation is empty in the HF pictures — FSK frames have no
   constellation. The FM pictures show a real constellation (:doc:`fm-session`).

Step 0 · Configure once
-----------------------

Open :menuselection:`Modem --> Settings` and set at least the audio devices and the PTT method (see :doc:`settings`).
For a first test without a radio, leave **Transmit radio** off: the modem is then *receive only* and the GUI can never key
a transmitter by accident. Set **MY CALL** in the main window to your own call sign.

Step 1 · The window before the modem runs
-----------------------------------------

.. figure:: /_images/gui_hf_stopped.png
   :class: screenshot
   :width: 100%
   :alt: Console with the modem stopped.

   Modem stopped. The ENGINE LED shows STOPPED, HOST is offline, the displays are empty and CONNECT, DISCONNECT, TUNE and
   CQ are inactive until the modem answers.

Step 2 · START MODEM
--------------------

Press **START MODEM** (or :menuselection:`Modem --> Start modem`). The GUI

1. checks that the command port, the data port (command port + 1) and the KISS port are free
   (*Port N is already used* otherwise);
2. builds the command line and logs it (``Starting: …``);
3. launches the program, waits for it to open the command port, connects, and runs the **peer check** (``VERSION``);
4. sends your station settings, the same commands a VARA client sends: ``MYCALL``, ``BW2300`` and ``CWID`` (HF only),
   ``RETRIES``, ``COMPRESSION``, ``LISTEN``, ``CHAT``, ``IGNOREKISSDCD``, ``DRIVELEVEL`` and, last, the opennmsmodem
   extension ``NMSGUI ON`` that switches on the lines the meters and displays need.

.. figure:: /_images/gui_hf_idle_running.png
   :class: screenshot
   :width: 100%
   :alt: Console with the modem running and idle.

   Modem running and idle: ENGINE RUNNING, HOST ``127.0.0.1:8300`` with a green LED, LINK DISCONNECTED. The VU meter
   and the spectrum already follow the audio from the sound card, and BUSY switches between CLEAR and BUSY as the
   channel changes.

If the program exits immediately an error dialog appears (see :ref:`gui-first-start` and :ref:`gui-dialogs`) and the
reason is in the **ENGINE LOG**.

Step 3 · Set the transmit level with TUNE
-----------------------------------------

Before the first transmission set the drive so that the radio is not overdriven (:ref:`gui-tuning` explains how). Press
**TUNE**:

.. figure:: /_images/gui_hf_tune.png
   :class: screenshot
   :width: 100%
   :alt: Console while the tuning tone is on.

   The tuning tone is on (the monitor shows the command ``> TUNE -10``): PTT shows **KEYED**, the spectrum title turns
   orange (*TRANSMIT*) and shows one steady line, here at 1500 Hz (``peak 1500 Hz · -13 dB``). The first lines of the
   monitor show the exact command line the GUI used to start the program. Watch your radio's ALC and adjust DRIVE until
   the ALC barely moves. Pressing the **TUNE** button does the same and its label then changes to **STOP TUNE**.

Press **STOP TUNE** when done. The tone also stops by itself after 60 s, when the host connection is lost and when the
modem exits.

Step 4 · CONNECT
----------------

Type the other station in **REMOTE CALL** and press **CONNECT**. The modem keys the transmitter and sends the connect
request; if it hears a signal on the channel it waits for it to go quiet first (at most 8 seconds per attempt).

.. figure:: /_images/gui_hf_calling.png
   :class: screenshot
   :width: 100%
   :alt: Console while calling.

   Calling: LINK shows **PENDING**, the monitor shows the command ``> CONNECT TEST1 TEST3`` and the amber line
   ``Channel BUSY`` when the modem heard the other station's reply on the channel.

The call is repeated up to **RETRIES** times. ABORT cancels it at once; DISCONNECT also works while calling.

Step 5 · Connected
------------------

.. figure:: /_images/gui_hf_connected.png
   :class: screenshot
   :width: 100%
   :alt: Console with the link established.

   LINK **CONNECTED**, REMOTE ``TEST3``, monitor line ``CONNECTED TEST1 TEST3 2300`` in green. The modem has reported
   ``BITRATE (4) 175 bps TX`` and ``REGISTERED`` / ``ENCRYPTION DISABLED`` / ``UNENCRYPTED LINK`` (see
   :doc:`/operating/host-interface`).

From now on the data port carries the payload of the link. Everything you type in the chat entry is queued for the link,
and everything the remote station sends is shown in the monitor.

Step 6 · Send and receive
-------------------------

Type a line in the chat entry and press **SEND**. The modem packs the bytes into frames, keys the transmitter at the
right moment (the ARQ decides who sends), and the status lamps and displays follow:

.. figure:: /_images/gui_hf_transmitting.png
   :class: screenshot
   :width: 100%
   :alt: Console while transmitting a data frame.

   Transmitting: PTT is **KEYED** (red dot), the monitor shows ``TX CQ CQ de TEST1 - …`` in blue, the spectrum title
   turns orange (**TRANSMIT**) and shows the spectrum of the audio actually sent, and the engine log shows
   ``PTT ON``. The BITRATE strip says ``175 bps TX``.

When the remote station answers, the receive side takes over:

.. figure:: /_images/gui_hf_receiving.png
   :class: screenshot
   :width: 100%
   :alt: Console while receiving data from the remote station.

   Receiving: the **DATA** lamp (green) and **BREAK** lamp (amber) are lit, **SN 21.4** appears in the status strip and
   in the S/N meter (the peer's measurement of our signal), the spectrum is blue again with its peak at 1453 Hz, the
   bit-rate graph shows the received frame, and the monitor shows the reply text. The small ``CR`` box at the end of the
   received line is the carriage return of the sender, drawn as a control character.

Step 7 · DISCONNECT
-------------------

Press **DISCONNECT**. The modem ends the link in an orderly way (a few frames), the monitor prints ``Link disconnected``
and LINK returns to DISCONNECTED. With **CW identification (CWID)** on, HF stations also send their call sign in Morse
after the disconnect.

.. figure:: /_images/gui_hf_session.png
   :class: screenshot
   :width: 100%
   :alt: Console after the session with the whole conversation in the monitor.

   After the session. The monitor keeps the whole conversation (commands in blue, TX text, received text, the bitrate
   of each frame). The footer counts the bytes: ``RX 96 B · TX 148 B``. The displays clear when the link goes down
   (the constellation) or follow the audio (the spectrum). Use :menuselection:`File --> Save monitor as…` to keep the
   text.

Step 8 · STOP MODEM
-------------------

Press **STOP MODEM** when finished. STOP sends SIGINT so that ``opennmsmodem`` releases the transmitter before it exits.
If the process has not exited 10 seconds later it is killed. Closing the window does the same, after sending
``TUNE OFF`` and ``ABORT`` if tuning or linked.

Receiving calls
---------------

To answer calls from other stations, switch on **Listen for calls (LISTEN)** while the modem runs and the link is idle.
The modem answers a connect request addressed to MY CALL; the monitor shows ``CONNECTED remote mycall bw`` and the
LINK LED turns to CONNECTED. If MY CALL is not valid or the modem is not running the GUI says so in a dialog.

Sending a CQ
------------

**CQ frame** sends one connectionless CQ frame (the call sign plus the bandwidth). Stations that listen may answer with a
connect request. CQ is only possible while the link is idle.
