.. _readme-10-keying-the-transmitter-ptt:

Keying the transmitter (PTT)
============================

``--radio`` needs a way to key the transmitter. The stand-alone build offers these drivers, chosen with
``--ptt NAME[:ARGUMENT]``:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - ``--ptt``
      - Keys the radio by
      - Built on
   -

      - ``vox``
      - Nothing: the radio keys itself when it hears audio (sound-card radios)
      - every system
   -

      - ``rts:DEVICE[:inv]``
      - The RTS line of a serial port; DTR is held low
      - Linux, Windows
   -

      - ``dtr:DEVICE[:inv]``
      - The DTR line of a serial port; RTS is held low
      - Linux, Windows
   -

      - ``cm108:DEVICE[:GPIO]``, ``cm108:VID:PID[:GPIO]``
      - A GPIO pin (1–4, default 3) of a CM108 / CM119 USB sound chip
      - Linux (hidraw node or USB id), Windows (USB id)
   -

      - ``gpio:CHIP:LINE[:inv]``
      - A line of a GPIO chip (a Raspberry Pi pin, for example)
      - Linux
   -

      - ``rigctld[:HOST:PORT]``
      - Hamlib’s ``rigctld`` over TCP, default ``127.0.0.1:4532``
      - Linux, Windows
   -

      - ``mock[:FILE]``
      - Nothing: it records when the transmitter is keyed and released, in the log or in FILE
      - every system

``--ptt vox`` and ``--ptt mock`` belong to the program; the other drivers come from the **PTT port** of the build
(:doc:`port/ptt </internals/ports/ptt>`, selected with ``OPENNMSMODEM_PTT_PORT``) and are listed by ``--help``. The mock line records
the lead, the tail and the release by the watchdog; the transmit audio still goes to the ``--playback`` device.

Examples:

.. code:: sh

   opennmsmodem --radio --ptt rts:/dev/ttyUSB0                     # serial interface keyed by RTS
   opennmsmodem --radio --ptt cm108:0d8c:013c                      # USB sound interface, GPIO 3, found by USB id
   opennmsmodem --radio --ptt gpio:gpiochip0:17                    # Raspberry Pi pin 17
   opennmsmodem --radio --ptt rigctld:127.0.0.1:4532               # radio controlled by rigctld
   opennmsmodem.exe --radio --ptt dtr:COM3 --ptt-lead-ms 50        # Windows

The PTT lines are drivers behind one interface (``mainmodem/ptt.h``): the audio loop gives the module the wanted state of the
transmitter, and the module calls the driver only when that state changes. A driver is a table with an ``open``, a ``set`` and a
``close`` function (the contract is ``port/ptt/opennmsmodem_port_ptt.h``); a new kind of hardware, or a new platform, is one more
entry in the table of a PTT port and needs no change in the audio loop. ``port/ptt/example`` is a commented template. The same
protections apply to every driver:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Setting
      - Purpose
   -

      - ``--drive-db``
      - Audio level sent to the radio. Start low (−10 dB) and raise it until the radio’s ALC just barely moves. Default −5 dB
   -

      - ``TUNE drive`` (host command)
      - Send a steady tone for adjusting levels (stops by itself after **60 s**)
   -

      - ``--ptt-lead-ms``
      - Key N ms early (a radio that is slow to switch needs it)
   -

      - ``--ptt-tail-ms``
      - Hold the transmitter N ms after the audio (ignored with VOX)
   -

      - ``--ptt-max-s``
      - Hard limit on how long the transmitter may stay keyed (default 90 s on HF, 30 s on FM)
   -

      - A minimum gap
      - After anything is heard, the modem waits a minimum gap (4000 samples ≈ 83 ms) before transmitting

.. tip::

   **Setting the drive level.** Send ``TUNE -10`` on the command port, watch your radio’s ALC meter, adjust ``DRIVELEVEL`` until
   the ALC barely moves, then ``TUNE OFF``. A clean, un-clipped signal decodes better than a loud one. Overdriving also
   splatters over adjacent frequencies.

The interface API (see :ref:`readme-22-radio-interfaces-and-how-to-write-your-own`) also supports *stream-keyed* transmitters
(SDR transceivers where the sample stream itself keys the transmitter).

**If the program is killed.** The program releases the transmitter when it stops, also on a signal. A crash cannot run any
driver code: with ``rts`` and ``dtr`` the operating system drops the control lines when the port closes, and with ``gpio`` the
kernel gives the line back (use a pull resistor that holds the transmitter released). With ``cm108`` the chip keeps the last
pin level and with ``rigctld`` the radio keeps the last command, so **the transmitter can stay keyed**: name a release tool in
the radio interface (see :ref:`readme-22-radio-interfaces-and-how-to-write-your-own`) or use a radio with a transmit time-out.
