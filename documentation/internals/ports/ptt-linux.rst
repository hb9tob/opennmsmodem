.. _internals-ports-ptt-linux-linux-ptt-port:

Linux PTT port
==============

The drivers that key a transmitter on Linux, written against the contract in ``port/ptt/opennmsmodem_port_ptt.h``. They need
only the kernel headers and the C library.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Driver
      - ``--ptt`` value
      - How it keys
   -

      - ``rts``
      - ``rts:DEVICE[:inv]``
      - Raises the RTS line of the serial port (``TIOCMBIS``); DTR is held low
   -

      - ``dtr``
      - ``dtr:DEVICE[:inv]``
      - Raises the DTR line of the serial port; RTS is held low
   -

      - ``cm108``
      - ``cm108:DEVICE[:GPIO]`` or ``cm108:VID:PID[:GPIO]``
      - Writes the HID output report that drives a GPIO pin of a CM108, CM109 or CM119 USB sound chip
   -

      - ``gpio``
      - ``gpio:CHIP:LINE[:inv]``
      - Sets a line of a GPIO chip through the GPIO character device
   -

      - ``rigctld``
      - ``rigctld[:HOST:PORT]``
      - Sends ``T 1`` and ``T 0`` to Hamlib’s ``rigctld`` over TCP (default ``127.0.0.1:4532``)

.. code:: sh

   opennmsmodem ... --radio --ptt rts:/dev/ttyUSB0            # a serial interface keyed by RTS
   opennmsmodem ... --radio --ptt dtr:/dev/serial/by-id/usb-FTDI_FT232R_USB_UART_A1B2C3-if00-port0:inv
   opennmsmodem ... --radio --ptt cm108:0d8c:013c             # a USB sound interface, GPIO 3, found by USB id
   opennmsmodem ... --radio --ptt cm108:/dev/hidraw2:2        # the same by node, GPIO 2
   opennmsmodem ... --radio --ptt gpio:gpiochip0:17           # a Raspberry Pi pin
   opennmsmodem ... --radio --ptt rigctld:127.0.0.1:4532      # a radio controlled by rigctld

Serial lines (``rts``, ``dtr``)
-------------------------------

-  The port is opened 8N1 without flow control (``CRTSCTS`` off) so that the lines belong to the program, and with ``HUPCL``, so
   the kernel drops them when the program ends, also after a crash.
-  The line named by the driver is high while the transmitter is keyed; the other line is held low for the whole time. ``:inv``
   inverts the keyed line (active low). Use a name under ``/dev/serial/by-id/`` so that the setting survives a change of
   ``ttyUSB`` numbers.
-  Opening a serial port raises RTS and DTR for a few milliseconds before the program can lower them: on an interface that keys
   the radio from them, start the program before the radio is connected to the interface, or with the radio in receive.
-  The user must be allowed to open the device (group ``dialout`` on Debian and Ubuntu, ``uucp`` on Arch).

CM108 (``cm108``)
-----------------

-  Many USB radio interfaces use a C-Media chip whose GPIO pins are driven with a five-byte HID output report
   (``00 00 LEVEL DIRECTION 00``). ``GPIO`` is 1 to 4 (default 3); the pin is high while the transmitter is keyed.
-  ``VID:PID`` are the USB ids in hexadecimal (``lsusb`` shows them). The hidraw node is found in ``/sys/class/hidraw``, so the
   setting survives a change of the node number. When several devices have the same id the driver refuses and asks for the node.
-  The node must be writable by the user, with a udev rule such as
   ``SUBSYSTEM=="hidraw", ATTRS{idVendor}=="0d8c", ATTRS{idProduct}=="013c", MODE="0660", GROUP="plugdev"``.
-  The pin keeps its level when the program ends abnormally: see :doc:`PTT port <ptt>`.

GPIO character device (``gpio``)
--------------------------------

-  ``CHIP`` is ``gpiochip0``, ``/dev/gpiochip0`` or the number ``0``; ``LINE`` is the offset inside the chip. On a Raspberry Pi 5
   the pins are on ``gpiochip4``. The line is requested as an output for the life of the program and given back to the kernel
   when it ends.
-  The user must be allowed to open the chip (group ``gpio`` on Raspberry Pi OS).
-  The driver is built when the kernel headers provide ``<linux/gpio.h>``.

rigctld (``rigctld``)
---------------------

-  ``rigctld`` (Hamlib) owns the CAT connection and the radio model: start it as usual (``rigctld -m MODEL -r DEVICE``), then use
   this driver to key the radio through it. The driver sends ``T 1`` to key and ``T 0`` to release and expects ``RPRT 0``.
-  The audio loop never waits long: the connection is made within 500 ms, an answer is waited for 300 ms, and after a failure
   the driver reconnects at most once a second, failing at once in between.
-  rigctld keeps the last command when this program disappears: see :doc:`PTT port <ptt>`.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - File
      - Contents
   -

      - ``port_ptt_linux.c``
      - The table of drivers
   -

      - ``ptt_serial_linux.c``
      - ``rts`` and ``dtr``
   -

      - ``ptt_cm108_linux.c``
      - ``cm108``
   -

      - ``ptt_gpio_linux.c``
      - ``gpio``
   -

      - ``ptt_rigctld_linux.c``
      - ``rigctld``
   -

      - ``ptt_linux.h``
      - The entries of the drivers, shared by the files of the port

``t_ptt_port`` checks the grammar of every driver, the bytes of the CM108 report (against a FIFO), the commands and answers of
``rigctld`` (against a server inside the test) and the refusal of a device that is not a serial port. It cannot drive a real
serial line or a GPIO chip: those need the hardware.
