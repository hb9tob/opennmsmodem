.. _readme-6-running:

Running
========

.. code:: text

   opennmsmodem [--config FILE] [--iface audio] --call CALL --capture SOURCE --playback SINK [options]
   opennmsmodem [--config FILE] --list-devices [--audio BACKEND]

.. _readme-examples:

Examples
--------

.. code:: sh

   # List ALSA devices
   opennmsmodem --list-devices

   # List PulseAudio / PipeWire sources and sinks
   opennmsmodem --list-devices --audio pulse

   # HF 2300 Hz through a USB sound card, VOX keying
   opennmsmodem --call TEST1 --hf 2300 \
       --capture plughw:CARD=Device,DEV=0 --playback plughw:CARD=Device,DEV=0 \
       --radio --ptt vox

   # FM narrow, receive only (nothing can be transmitted: playback must be the ALSA "null" PCM)
   opennmsmodem --call TEST1 --fm narrow --capture plughw:1,0 --playback null

   # HF 2300 Hz through PulseAudio / PipeWire (names are explicit)
   opennmsmodem --call TEST1 --hf 2300 --audio pulse \
       --capture  alsa_input.usb-Device-00.mono-fallback \
       --playback alsa_output.usb-Device-00.analog-stereo \
       --radio --ptt vox

   # No hardware: silent capture paced by the clock
   opennmsmodem --call TEST1 --hf 500 --audio null

``opennmsmodem --help`` prints every option; ``opennmsmodem --version`` prints the version.

.. _readme-exit-status:

Exit status
-----------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Code
      - Meaning
   -

      - ``0``
      - Normal exit
   -

      - ``1``
      - Runtime error (for example, an audio device that failed)
   -

      - ``2``
      - Invalid options or configuration
   -

      - ``130``
      - Stopped by a signal

.. _readme-start-up-validation-exit-status-2:

Start-up validation (exit status 2)
-----------------------------------

opennmsmodem refuses unsafe or contradictory combinations instead of guessing:

-  ``--capture`` and ``--playback`` are required unless ``--audio null``.
-  ``--radio`` needs ``--ptt vox`` (or a PTT line driver: ``--ptt rts``, ``dtr``, ``cm108``, ``gpio``, ``rigctld`` or ``mock``); ``--ptt`` needs ``--radio``.
-  ``--audio null`` cannot transmit (``--radio`` with the null backend is refused).
-  Without ``--radio``, the only playback accepted is the ALSA ``null`` PCM — **a receive-only setup can never key a radio by
   accident**.
-  ``--drive-db`` below −30 is refused.
-  An empty ``--addr`` is refused. A non-loopback ``--addr`` (anything other than ``127.0.0.1`` or ``::1``) is refused unless ``--allow-remote-unauthenticated`` is given.
-  ``--hf`` and ``--fm`` for a modem the program was built without (see :ref:`readme-53-cmake-options`).
-  An ``--emulate-version`` that is not a version ``A.B.C`` from the earliest one of the mode on (``4.9.0`` on HF, ``4.4.0`` on
   FM) is refused.
-  An unknown ``--iface`` is refused with a message listing the interfaces built in.
