.. _readme-28-troubleshooting-and-faq:

Troubleshooting and FAQ
=======================

.. _readme-start-up-errors:

Start-up errors
---------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Message / symptom
      - Cause and fix
   -

      - ``--drive-db must be …``
      - Drive outside −30…0 dB
   -

      - ``--ptt needs --radio`` / ``needs --ptt vox``
      - ``--radio`` and ``--ptt vox`` go together
   -

      - ``--audio null cannot transmit``
      - The null backend can only receive; use ALSA or Pulse for radio mode
   -

      - ``--iface "…": expected audio (…)``
      - You asked for an interface that is not built into this binary
   -

      - ``encrypted link requested by …``
      - The other station wants an AES-encrypted link, which opennmsmodem does not support; its operator has to turn encryption off
   -

      - ``header of CALL carries byte 6 = … and flag bits …``
      - The calling station sent an HF header with values VARA HF 4.9.1 sends as 0, most likely a later VARA version. The link is still set up; report the line with the VARA version of the other station
   -

      - ``refusing PulseAudio playback to '…': without --radio``
      - Pulse playback needs ``--radio``; for receive-only use ALSA ``null`` or ``--audio null``
   -

      - ``refusing PulseAudio playback to '@DEFAULT_SINK@'``
      - Name the real sink explicitly (``pactl list short sinks``)
   -

      - PulseAudio backend missing
      - Install ``libpulse-dev`` / ``pulseaudio-libs-devel``, or build with ``-DOPENNMSMODEM_PULSE=ON`` to get a clear error
   -

      - The host cannot connect to the command port (connection refused) while opennmsmodem runs
      - Another program already holds the command port: as VARA, opennmsmodem does not listen while a host is attached

.. _readme-on-the-air:

On the air
----------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Symptom
      - Things to check
   -

      - Never connects
      - Same bandwidth on both ends? Encryption off at the VARA side? Correct sideband and dial frequency (audio centred around **1500 Hz**)? Drive level reasonable?
   -

      - Connects but is very slow
      - Unregistered stations are limited (HF level 4 maximum, fewer FM levels). Poor SNR also forces low levels
   -

      - Lots of retries
      - Overdriven audio (lower ``--drive-db``), strong ALC action, noise, wrong sample clock on a cheap sound card
   -

      - Transmitter clips the start of frames
      - Increase ``--ptt-lead-ms``, check VOX delay/threshold on the radio
   -

      - Transmitter drops out before frame ends
      - VOX hang time too short on the radio; lengthen it
   -

      - Stuck on ``BUSY``
      - Strong adjacent signals or noise; check receive audio level and filtering
   -

      - Underruns / crackles
      - Raise ``--tx-buffer-ms``, use ``--rt-priority`` and ``--cpu``, use ALSA directly on a Pi

.. _readme-general-questions:

General questions
-----------------

**Does it need a GUI or Wine?** No. opennmsmodem is a native console program (Linux, or Windows through the Windows ports). (Wine is only used by the *interop bench* to run
the original VARA for comparison.)

**Can it run on Windows or macOS?** Windows has ports for the system, the audio (WASAPI), the network (Winsock2) and the PTT (serial lines, CM108, rigctld) and builds with MinGW-w64 (:ref:`readme-56-building-for-windows`); it has been compiled but not yet run on Windows. Every platform dependency is behind a port: audio (:ref:`readme-94-audio-ports-other-platforms-and-hardware`), network (:ref:`readme-127-network-ports-other-platforms-and-hardware`) system (:doc:`port/system </internals/ports/system>`) and PTT (:doc:`port/ptt </internals/ports/ptt>`). A new platform (macOS, an RTOS) adds a directory to each, using the ``example`` ports as templates. The threads still use POSIX threads (winpthreads on Windows).

**Can I use CAT / serial / GPIO PTT?** Yes (:ref:`readme-10-keying-the-transmitter-ptt`): ``--ptt rts:`` and ``--ptt dtr:`` key a serial
port line, ``--ptt cm108:`` a GPIO pin of a USB sound chip, ``--ptt gpio:`` a GPIO line (Linux) and ``--ptt rigctld`` goes through
Hamlib, which covers the CAT commands of the radios Hamlib supports. A new method is one more driver in a PTT port
(:doc:`port/ptt </internals/ports/ptt>`); other keying methods can also belong to a radio interface, see
:ref:`readme-22-radio-interfaces-and-how-to-write-your-own`.

**Which sound card should I use?** A USB sound card (CM108-class or similar) with a stable clock, wired to the radio’s data
or audio jacks with proper isolation. Avoid analog outputs of small boards if you can.

**Why are results “reproducible”?** The signal processing is evaluated in a fixed order with no fused multiply-add, so a decode
on an ARM Pi, an x86 PC and a CI machine gives the same answer.

**How do I know it behaves like VARA?** Run the :ref:`interoperability bench <readme-25-interoperability-bench-against-the-original-vara>`.

**Can I run two modems on one machine?** Yes, with different ``--port`` / ``--kiss-port`` values (the data port is always the command
port + 1) and different audio devices.
