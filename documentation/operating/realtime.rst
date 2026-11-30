.. _readme-17-real-time-tuning-for-the-raspberry-pi:

Real-time tuning for the Raspberry Pi
=====================================

The modem’s audio loop works in 10 ms blocks. If it misses its deadline, audio underruns cause dropped frames. On a Pi:

.. code:: sh

   # Build for the machine you run on
   cmake -S opennmsmodem -B opennmsmodem/build -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_NATIVE=ON
   cmake --build opennmsmodem/build -j1        # j1 on a Pi Zero / Pi 1 to avoid running out of RAM

   # Run with real-time priority on a dedicated core
   sudo opennmsmodem --call TEST1 --hf 2300 --capture plughw:1,0 --playback plughw:1,0 \
                   --radio --ptt vox --rt-priority 50 --cpu 3

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Technique
      - What it does
   -

      - ``--rt-priority N``
      - Runs the audio loop as ``SCHED_FIFO`` (needs root or the right rlimits). Also activates ``mlockall()``
   -

      - ``--cpu N``
      - Pins the audio loop to one CPU, so the scheduler never moves it
   -

      - Fixed-point turbo kernel
      - 16-bit saturating lanes with NEON / SIMD32 — the heart of the decode speed
   -

      - Bounded thread stacks
      - Because ``mlockall`` locks the whole stack of every thread, opennmsmodem creates threads with small, explicit stacks (the 8 MB default is too much on a Pi Zero or Pi 1)
   -

      - Asynchronous logger
      - Log lines go to a queue and a logger thread; the audio loop never waits on a terminal, pipe or disk. If the queue is full, lines are dropped and the drop count is reported later
   -

      - Worker pool
      - The DSP can use a worker pool for parallel decode (tested with and without threads)

Tips:

-  Use a **USB sound card** with a good clock rather than the Pi’s analog output.
-  Use **ALSA** (``plughw:``) directly on a headless Pi.
-  Stop unrelated services (desktop, indexers) on a Pi Zero.
-  Keep the SD card healthy and log to a size-limited file (``--log``).
