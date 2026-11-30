Glossary
========

.. glossary::

   ABORT
      Host command that drops the link at once without a disconnect exchange.

   AFC
      Automatic frequency control: the receiver's tracking of the offset between the two stations' frequencies. Shown on
      the GUI's AFC meter.

   ARQ
      Automatic repeat request: the link protocol that acknowledges good frames and repeats lost ones
      (:doc:`/protocol/arq`).

   Bandwidth
      HF: the occupied bandwidth of the link — 500, 2300 or 2750 Hz. FM: *narrow* or *wide*.

   BUSY
      State of the busy-channel detector; reported to the host as ``BUSY ON`` / ``BUSY OFF``.

   Command port
      TCP port 8300 (default) on which the host sends commands and receives status lines.

   Constellation
      The set of points, in the I/Q plane, of a modulation (BPSK, QPSK, 16-QAM …). The GUI draws the received or sent
      symbols of a frame.

   CWID
      CW identification: the call sign sent in Morse after a disconnect (HF only).

   Data port
      TCP port 8301 (command port + 1): the payload of the link, raw bytes both ways.

   DCD
      Data carrier detect: the channel-busy test that unproto (KISS) frames wait for.

   Drive level
      Transmit audio level, −30 to 0 dB (``DRIVELEVEL``, ``--drive-db``).

   FEC
      Forward error correction: here the rate-1/3 punctured turbo code.

   KISS
      Framing protocol for AX.25 frames over a serial or TCP link; port 8100 by default.

   Level / record
      One transmission format of the speed ladder (:doc:`/protocol/speed-levels`).

   LLR
      Log-likelihood ratio: the soft decision of the demapper handed to the turbo decoder.

   MIT License
      The licence of opennmsmodem; the full text is in ``LICENSE.md``.

   OFDM
      Orthogonal frequency-division multiplexing: many carriers in one symbol, used by the higher HF records and by all FM
      records.

   PAPR
      Peak-to-average power ratio of a waveform; it decides the drive back-off of a record.

   Peer check
      The GUI's ``VERSION`` exchange that verifies that the other end speaks the VARA host protocol.

   Port (software)
      A directory that implements the audio, network or system contract for one platform (:doc:`/internals/ports/audio`).

   PTT
      Push to talk: the line (or VOX) that keys the transmitter.

   Radio interface
      The path between the modem and the radio, selected with ``--iface`` (:doc:`/internals/radio-interfaces`).

   Registered speeds
      The higher speed levels that VARA reserves for registered stations (:doc:`/protocol/registered-speeds`).

   SNR / S/N
      Signal-to-noise ratio, here as reported by the peer during a link.

   Turbo code
      The channel code of the data frames, decoded iteratively (max-log-MAP) with early stop on CRC.

   Unproto
      Connectionless ("unnumbered") frames: CQ and KISS/APRS traffic (:doc:`/protocol/unproto`).

   VOX
      Voice-operated transmit: the radio keys itself from the audio it receives.
