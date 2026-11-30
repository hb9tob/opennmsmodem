Indicators, meters and live displays
====================================

Like the VARA HF/FM console, the GUI shows the modem's activity in real time. Every value comes from ``opennmsmodem``;
nothing is simulated. The extra lines are an opennmsmodem extension (the ``NMSGUI`` command, see
:doc:`/operating/host-interface`): they are *off* when a host attaches and switched on by the GUI. They are not echoed
to the engine log and a client that only knows VARA's original responses ignores them.

Lamps, meters and footer
------------------------

.. list-table::
   :header-rows: 1
   :widths: 24 28 48

   * - Element
     - Source
     - Meaning
   * - **DATA, ACK, IDLE, NACK, BREAK, REQ, QRT** lamps
     - ``IND <name>`` line, one for every control or data frame sent or received
     - Lit for 0.8 s after each event. ACK covers acknowledgements *and* connect replies; REQ covers acknowledge and
       connect requests. DATA green; ACK blue; BREAK amber.
   * - **VU · RX LEVEL**
     - ``METER VU <dBFS>``
     - RX audio level since the last report, ten times a second. The bar is yellow at low levels, green in the
       normal working zone and red when the input is overdriven. Aim for the green zone with the signal of the other
       station.
   * - **CPU**
     - ``METER CPU <percent>``
     - CPU load of the ``opennmsmodem`` process over the last second.
   * - **AFC**
     - ``METER AFC <Hz>``
     - HF frequency correction. The needle should stay near the centre; a large steady offset means your radio and the
       other station are off frequency.
   * - **S/N**
     - ``SN <dB>`` and ``METER SN``
     - Signal-to-noise ratio *reported by the peer* during an ARQ session. ``--`` when there is no report or when the
       value is not a finite number.
   * - **Footer**
     - session data
     - Mode and bandwidth, call, engine and host state, link state, RX/TX byte counts.

.. _gui-displays:

The three live displays
-----------------------

The **LINK DISPLAYS** column at the right shows what the modem receives and what it sends. The title of the
constellation and of the spectrum ends with the direction in colour: **RECEIVE** in blue, **TRANSMIT** in dark orange.

Constellation
~~~~~~~~~~~~~

Source: ``CONST <level> <bps> <snr> <n> <i q …>`` (received frame) and ``TXCONST <level> <bps> nan <n> <i q …>`` (frame
sent).

* Shows the equalised symbols of the last received frame on the I/Q axes with the unit circle. From the moment the
  modem sends a frame until PTT drops it shows the symbols of the frame *sent* (orange dots; the caption has no SNR).
* Up to 64 symbols per frame, spread evenly over the frame.
* The colour follows the frame SNR as VARA draws it: green good, white fair, yellow weak, red poor.
* The caption gives the constellation size (for example *16 points, 4 bit/symbol*), the frame SNR and the speed level.
* It clears on DISCONNECTED and when the modem stops. A frame without a constellation (FSK speeds on HF) leaves the
  display empty (*no constellation yet*).

.. figure:: /_images/gui_fm_receiving.png
   :class: screenshot
   :width: 100%
   :alt: A constellation of four points in the FM receive picture.

   A QPSK constellation (four points) received on FM narrow. Tight clusters on the ideal points mean a clean link;
   smeared clusters mean noise, a mistuned frequency or an overdriven audio level.

Spectrum (audio, 0–3 kHz)
~~~~~~~~~~~~~~~~~~~~~~~~~

Source: ``SPECTRUM <n> <dB …>`` ten times a second (blue trace); ``TXSPECTRUM`` replaces it while the transmitter is
keyed (orange trace).

* A Hann-windowed 2048-point FFT of the 48 kHz audio (23.4 Hz per bin), averaged over time, from 0 Hz to 3 kHz, in dB
  relative to full scale: 0 dB at the top, −120 dB at the bottom.
* The caption gives the strongest bin: its frequency and level (``peak 1500 Hz · -19 dB``) or *no signal* when the audio
  is at the floor.
* It follows the audio all the time: it stays live while the link is idle and clears when the modem stops. It is the
  quickest check that audio is arriving from the sound card and that the signal sits inside the audio passband.

Bit rate (real time, bps)
~~~~~~~~~~~~~~~~~~~~~~~~~

Source: ``BITRATE (level) <bps> bps TX`` or ``RX``.

* The net bit rate of each frame sent (blue) or received (green) over the last 120 seconds.
* A step is held until the next frame or for at most 12 seconds, so a pause in the traffic shows as a gap.
* The caption gives the last frame, e.g. ``last frame 175 bps RX · level 4``. Stable levels mean a steady channel;
  steps down mean the ARQ lowered the speed because of errors.

What to look for
----------------

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Symptom
     - Likely cause / action
   * - VU stays at ``--`` and the spectrum says *no signal*
     - No audio reaches the modem: check the capture device and the radio's audio level (:doc:`/operating/audio`).
   * - VU in the red, constellation smeared
     - Receive level too high: lower the radio's output or the sound-card capture gain.
   * - AFC far from the centre
     - The two stations are off frequency; correct the dial (VARA tolerates a few tens of Hz).
   * - Frequent NACK/BREAK lamps, bit rate steps down
     - Poor signal, noise or collisions. Lower the transmit drive if the signal is distorted, or use a narrower
       bandwidth.
   * - PTT KEYED but nothing leaves the radio
     - PTT method (VOX) or radio audio level is wrong: use TUNE (:ref:`gui-tuning`).

.. _gui-tuning:

Setting the transmit level
--------------------------

1. Switch on **Transmit radio** in the settings and start the modem.
2. Press **TUNE**: the modem sends a steady tone at the **DRIVE** level.
3. Watch your radio's ALC. Adjust **DRIVE** (or the sound-card output volume) until the ALC barely moves.
4. Press **STOP TUNE**.

A clean, un-clipped signal decodes better than a loud one. The same procedure on the command port is ``TUNE -10`` …
``TUNE OFF`` (see :doc:`/operating/ptt`).
