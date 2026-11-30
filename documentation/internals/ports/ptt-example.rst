.. _internals-ports-ptt-example-example-ptt-port:

Example PTT port
================

The whole contract of ``port/ptt/opennmsmodem_port_ptt.h`` written with the C11 standard library only, with no hardware and no
operating system API. It is the template to copy when starting a port for a new platform, and it builds and runs as it is.

It offers one driver, ``register``: the transmitter is one bit of an 8-bit output register, the way a microcontroller keys it
with a GPIO port. Here the register is a variable, so the example runs anywhere and its effect can be read by a test.

.. code:: sh

   cmake -S . -B build -DOPENNMSMODEM_PTT_PORT=example
   cmake --build build
   build/opennmsmodem --call YOURCALL --audio loop --capture loop --playback loop --radio --ptt register:3

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Argument
      - Meaning
   -

      - ``register:BIT``
      - Key by setting bit ``BIT`` (0 to 7) of the register; the bit is cleared while the transmitter is released
   -

      - ``register:BIT:inv``
      - The line is active low: the bit is cleared while the transmitter is keyed

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Part of ``port_ptt_example.c``
      - What it shows
   -

      - ``output_register``, ``write_pin()``
      - The hardware: the only code that touches it. On a microcontroller, one store to the GPIO register
   -

      - ``register_state``
      - The state of an opened driver, with everything ``set()`` and ``close()`` need
   -

      - ``register_open()``
      - Parsing the argument, refusing a wrong one with a clear message, claiming the hardware, leaving the transmitter released
   -

      - ``register_set()``
      - Keying and releasing; polarity; what to return when the hardware refuses
   -

      - ``register_close()``
      - Releasing the line on its own and giving the hardware back
   -

      - ``drivers[]``
      - The table: name, usage and summary for ``--help``, the three functions
   -

      - ``opennmsmodem_port_ptt_drivers()``
      - The one function the contract asks for

Lines marked ``PORT:`` in the source are the places that talk to the hardware in a real port.
