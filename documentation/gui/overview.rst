The operator console
====================

The GUI is a light-theme **operator console** modelled on the layout of the VARA HF and VARA FM windows. One window
works in both **HF** and **FM** mode (a switch at the top selects the modem). It is a *separate program*: it starts the
``opennmsmodem`` program for you (or connects to one that is already running) and talks to it through the same VARA host
protocol that any other application uses — the **command port** (default 8300) and the **data port** (8301).

Everything on the screen is a real value reported by the modem. Nothing is simulated: the constellation, the spectrum,
the bit-rate graph, the VU meter and the activity lamps all come from the ``NMSGUI`` extension lines that
``opennmsmodem`` sends on the command port (see :doc:`/operating/host-interface` and :doc:`displays`).

.. figure:: /_images/gui_hf_connected.png
   :class: screenshot
   :width: 100%
   :alt: The opennmsmodem console during an HF link.

   The console in HF mode with a link established (a session between two stations).

What the GUI is for
-------------------

* Setting up a station without remembering command-line options: call sign, bandwidth, audio devices, PTT, ports.
* Starting and stopping the modem safely (STOP releases the transmitter before the process ends).
* Calling a station, receiving calls, chatting, and watching the link in real time.
* Tuning the transmit level: TUNE tone, drive level, the VU meter and the spectrum.
* Keeping an eye on the radio channel: busy detector, S/N, AFC, speed level, bit rate, constellation.
* Exploring the extra features of opennmsmodem that the original VARA does not have (digipeater, audio recording,
  log file).

What the GUI is *not*
---------------------

* It is not required: ``opennmsmodem`` runs happily without it, and programs such as Pat, Winlink Express or VarAC use the
  host ports directly. You can also run the GUI *beside* such a program (it is just another command-port client, but see
  the note below on one client at a time).
* It does not decode or show messages of a specific application (e-mail, forms). The monitor shows the raw text and the
  count of bytes of binary data.

.. note::

   The command and data ports serve **one client at a time**. While the GUI is attached to the modem, another program
   (Pat, Winlink Express, ...) cannot use the same ports. Run the modem with different ports for each, or close the GUI
   before starting the other program (see :doc:`/operating/applications`).

Requirements
------------

.. list-table::
   :header-rows: 1
   :widths: 28 72

   * - Item
     - Requirement
   * - Python
     - Python 3.9 or later with **tkinter** (``sudo apt install python3-tk`` on Debian, Ubuntu and Raspberry Pi OS).
   * - Optional
     - **CustomTkinter** (``pip install -r gui/requirements.txt``). When it is not installed the plain tkinter widgets are
       used; both paths have the same palette and font. ``OPENNMSMODEM_GUI_NO_CTK=1`` forces plain tkinter.
   * - Font
     - **Orbitron** is bundled in ``gui/fonts/`` and registered for the GUI process only. Nothing is installed
       system-wide.
   * - Modem
     - The ``opennmsmodem`` program (see :doc:`/getting-started/building`). The GUI can also run on Windows or macOS and
       connect to a modem running on another machine (see :ref:`gui-remote`).

Running the GUI
---------------

.. code-block:: sh

   # from the opennmsmodem project folder
   cmake -B build && cmake --build build          # builds ./build/opennmsmodem
   python3 gui/opennmsmodem_gui.py                # optional: pip install -r gui/requirements.txt

The GUI looks for the ``opennmsmodem`` program in this order:

1. the path set in :menuselection:`Modem --> Settings` (*opennmsmodem path*);
2. the ``PATH``;
3. ``../build/opennmsmodem`` relative to the ``gui/`` folder.

The first time a program is found (and every time the path changes to a different program) the GUI asks you to **confirm
it**, because the GUI is going to start that file with the power to key your transmitter. The confirmed absolute path is
saved in the settings.

.. _gui-first-start:

First start: the call sign
--------------------------

The default call sign of a new settings file is the placeholder ``TEST0``. **opennmsmodem refuses ``TEST0``** (it is not
a call sign), so the first START MODEM ends at once with an error dialog that tells you the program exited with code 2:

.. figure:: /_images/gui_dialog_exit_error.png
   :class: screenshot
   :alt: Error dialog: opennmsmodem exited with code 2.

   The dialog shown when the modem exits at start-up. The engine log (bottom of the window) holds the reason, here
   *TEST0 is not a callsign*.

Type your own call sign in **MY CALL**, then press **START MODEM** again. See :ref:`gui-dialogs` for every dialog.

.. _gui-remote:

Using the GUI with a modem on another computer
----------------------------------------------

The modem and the GUI do not have to run on the same machine. A typical case is the modem on a Raspberry Pi next to the
radio and the GUI on your desktop. The host ports of ``opennmsmodem`` listen on the loopback address only (see
:doc:`/reference/security`), so you carry them through an SSH tunnel:

.. code-block:: sh

   ssh -L 8300:127.0.0.1:8300 -L 8301:127.0.0.1:8301 USER@HOST

Then, in the GUI:

1. open :menuselection:`Modem --> Settings` and make sure the **Command port** matches (8300 by default);
2. use :menuselection:`Modem --> Connect to modem host` (do **not** press START MODEM — that would start a second modem
   on your desktop).

The address is not a setting: it stays ``127.0.0.1``, which is where the tunnel opens on your computer. The GUI never
passes ``--allow-remote-unauthenticated`` to the modem, and ``opennmsmodem`` refuses a non-loopback address unless it is
started with that flag.

Peer check
~~~~~~~~~~

After the connection to the host port the GUI sends ``VERSION`` alone and waits 5 seconds for a reply that starts with
``VERSION VARA``. Until then it sends no station state, call sign or chat text. A reply of another kind, or none, closes
the connection. This confirms that the other end speaks the VARA host protocol; it does not authenticate it, so the port
must still be protected by the operating system (the loopback address is the default protection).
