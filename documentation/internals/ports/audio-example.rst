.. _internals-ports-audio-example-example-audio-port:

Example audio port
==================

A complete port of the contract in ``port/audio/opennmsmodem_port_audio.h`` that needs no hardware and
no operating system API beyond C11 (``<threads.h>``, ``timespec_get``). It is meant to be copied when starting a port for another
architecture, hardware or operating system, and it builds and runs as it is.

It offers one driver, ``loop``: the transmit samples are stored in a ring buffer and come back as the receive samples.

.. code:: sh

   cmake -S . -B build -DOPENNMSMODEM_AUDIO_PORT=example
   cmake --build build
   build/opennmsmodem --call YOURCALL --audio loop --capture loop --playback loop
   build/opennmsmodem --list-devices --audio loop

Callsigns are passed by the command line; none is stored in the sources.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Part of ``port_audio_example.c``
      - What it shows
   -

      - ``opennmsmodem_port_audio_init()``
      - Keeping the host table (log)
   -

      - ``opennmsmodem_port_audio_clock_ns()``, ``_sleep_until_ns()``
      - The monotonic clock and the sleep; replace with a timer or an RTOS tick
   -

      - ``ring_put()``, ``ring_get()``
      - Static storage and a ring buffer: where a DMA or interrupt handler moves samples
   -

      - ``loop_read()``
      - A source that paces the loop and fills a block; silence when nothing arrived
   -

      - ``loop_write()``
      - A sink that takes a block; the ``keyed`` flag; conversion with ``opennmsmodem_audio_quantize()``
   -

      - ``loop_open()``, ``loop_list()``
      - A driver: name checks, the ``radio`` check, one open instance, listing
   -

      - ``opennmsmodem_recorder_*()``
      - The stub of a platform without a file system

Lines marked ``PORT:`` in the source are the places that talk to the hardware in a real port. See
:doc:`../README.md </internals/ports/audio>` for the list of steps.
