Menus and dialogs
=================

.. _gui-menus:

Menus
-----

File
~~~~

.. figure:: /_images/gui_menu_file.png
   :class: screenshot
   :alt: The File menu.

* **Save monitor as…** — saves the text of the monitor to a file (a file chooser drawn with the console's own widgets
  opens; an existing file asks *… already exists. Do you want to replace it?*).
* **Exit** — closes the window safely: sends ``TUNE OFF`` and ``ABORT`` when tuning or linked, waits up to 2 seconds for
  the queued commands, stops ``opennmsmodem`` as STOP MODEM does, and then closes (at the latest 3 seconds after the
  modem process is gone or killed). A second close request is ignored.

Modem
~~~~~

.. figure:: /_images/gui_menu_modem.png
   :class: screenshot
   :alt: The Modem menu.

* **Start modem** / **Stop modem** — same as the START MODEM / STOP MODEM buttons.
* **Connect to modem host** / **Disconnect from modem host** — attach the GUI to (or detach from) the command and data
  ports of a modem that is *already running* (for example one on another computer through an SSH tunnel, or a service
  started by systemd). Disconnecting closes only the GUI's sockets; the modem keeps running.
* **Settings…** — the settings dialog (:doc:`settings`).

Commands
~~~~~~~~

.. figure:: /_images/gui_menu_commands.png
   :class: screenshot
   :alt: The Commands menu.

Shortcuts that send one VARA host command to the modem:

* **VERSION** — asks the modem for its version line (``VERSION VARA HF v4.9.3``).
* **TUNE ? (query drive)** — the modem answers ``TUNE n`` with the current drive in dB.
* **CLEANTXBUFFER** — discards the data that is queued and not yet on the air (on an HF link; see
  :doc:`/operating/host-interface` for what the modem answers in each state).

The answer of each command appears in the monitor.

.. _gui-dialogs:

Dialogs
-------

Messages and questions (errors, warnings, Yes/No) are drawn with the console's own widgets, so they look like the rest
of the window; the file choosers and the menu bar are the system's own. An error from the modem process is shown after
the event loop has run, so the monitor and the status keep updating while the dialog is open.

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - Dialog (title)
     - When and what to do
   * - **opennmsmodem stopped** — *opennmsmodem exited with code N. See the engine log for details.*
     - The modem process ended on its own. Code 2 means a start-up validation failed (call sign, device, option); the
       engine log says which. See :doc:`/operating/running` for the exit codes and :doc:`/reference/troubleshooting`.
   * - **opennmsmodem not found**
     - No program was found (path, ``PATH`` or ``../build``). Build it or set the path in the settings.
   * - **Port in use** — *Port N is already used. Another opennmsmodem may be running.*
     - Another process holds the command, data or KISS port. Stop it or change the port.
   * - **My call** / **Remote call** / **VIA**
     - The call sign is not valid, or VIA is used in HF, or there are more than two digipeaters.
   * - **Not connected**
     - You pressed a button before the modem started or before the GUI attached to a running modem.
   * - **Mode** — *Disconnect the link before changing mode.*
     - HF/FM cannot change while a link exists. (A refused HF bandwidth change — *Bandwidth can only change while the link is
       idle* — is a warning line in the monitor, not a dialog.)
   * - **Restart modem** — *opennmsmodem is running in HF mode. Restart it in FM mode now?*
     - Answer Yes to restart in the new mode, No to keep the running mode.
   * - **Settings**
     - A value of the settings dialog is invalid; nothing was saved.

.. figure:: /_images/gui_dialog_not_connected.png
   :class: screenshot
   :alt: The Not connected dialog.

   *Not connected* — shown when you press a control that needs the modem before the modem has started or before the GUI
   has attached to a running one.

Confirmations
~~~~~~~~~~~~~

Some choices need a one-time yes because they put a signal on the air or change what the modem is:

* **Radio mode** (*Transmit radio*) — the first time you save it.
* **A different program** — when the confirmed ``opennmsmodem`` path changes.
* **Overwrite** — an enabled audio recording replaces the file it finds; a log file larger than 100 MB.
