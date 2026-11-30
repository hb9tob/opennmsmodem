Speed levels (records)
======================

A *record* (also called a *level*) is one complete transmission format: waveform, number of carriers, bits per symbol,
coding rate, symbols per frame and the SNR it needs. The tables on this page are the real values of
``opennmsmodem`` 0.1.5, printed from the compiled tables (``hf_level.c`` in ``src/libmodemhf`` and
``fm_level.c`` in ``src/libmodemfm``); they are the numbers behind the ``BITRATE (level) … bps`` lines and behind the constellation
captions in the GUI.

How to read the columns
-----------------------

.. list-table::
   :header-rows: 1
   :widths: 24 76

   * - Column
     - Meaning
   * - **Record**
     - Index of the record in its table. For HF: 1…17; for FM: 0 connect, 1…13 data, 14 short, 15 start, 16 broadcast.
   * - **Waveform**
     - HF only. *FSK*: frequency-hopped M-FSK (slowest, most robust). *PSK*: multi-carrier differential PSK with shaped
       pulses. *OFDM*: differential PSK or, from 4 bits per cell, coherent QAM OFDM with pilots.
   * - **Carriers**
     - Number of PSK carriers or OFDM carriers (cells per symbol).
   * - **Bits/symbol**
     - Bits carried by one data symbol; the constellation has 2^bps points (1 = BPSK, 2 = four points, up to 5 = 32
       points on HF and up to 8 = 256 points on FM). For FSK records the number is the bits per tone choice.
   * - **Code-rate index**
     - Index (2…7) selecting the puncturing of the rate-1/3 turbo code (see the table below); a higher index sends fewer
       parity bits per information bit.
   * - **Symbols/frame**
     - Symbols per frame, including the reference/pilot symbol.
   * - **Info bits/frame**
     - Information bits carried by one frame before coding.
   * - **Payload bytes**
     - Net user bytes per HF frame after the frame overhead (see :doc:`framing`).
   * - **SNR threshold (dB)**
     - The SNR the rate adaptation expects for the record. The ARQ climbs when the measured SNR exceeds it with a margin
       and steps down when frames fail.
   * - **PAPR (dB)**
     - Peak-to-average power ratio used to compute the drive back-off, so that every record has the same *peak* level.
   * - **Role**
     - *adaptive*: used by the automatic rate adaptation. *extra*: a record that is not part of the adaptive ladder.

Code-rate indices
-----------------

The code-rate index selects the *puncture period* of the turbo encoder (``opennmsmodem_puncture_period``). The coded
length is ``3k + 12`` bits without puncturing and ``k + ⌈k/p⌉ + p2 + 12`` with period *p* (*p2* is the same count on
the second parity stream), so the code rate approaches 1/(1 + 2/p):

.. csv-table::
   :header: "Index", "Puncture period", "Code rate (approx., long frames)"
   :widths: 10 20 40

   2, 1 (none), 1/3
   3, 2, 1/2
   4, 4, 2/3
   5, 6, 3/4
   6, 8, 4/5
   7, 10, 5/6

Unregistered and registered builds
----------------------------------

An unregistered build limits HF to **level 4** and FM to **level 2** (see :doc:`registered-speeds`); that is why a link
between two unregistered stations shows ``BITRATE (4) 175 bps`` on HF and ``BITRATE (1) 566 bps`` on FM narrow in the
GUI screenshots (:doc:`/gui/hf-session`, :doc:`/gui/fm-session`).

HF records
----------

HF 500 Hz — 13 adaptive levels, 17 records
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. csv-table::
   :header: "Record", "Waveform", "Carriers", "Bits/symbol", "Code-rate index", "Symbols/frame", "Info bits/frame", "Payload bytes", "SNR threshold (dB)", "PAPR (dB)", "Role"
   :widths: 7 9 14 8 8 9 9 8 9 7 9

   1, FSK, M-FSK, 3, 2, 125, 96, 9, -13.6, 3.0, adaptive
   2, FSK, M-FSK, 3, 2, 229, 200, 22, -11.2, 3.0, adaptive
   3, FSK, M-FSK, 3, 3, 227, 297, 34, -10.4, 3.0, adaptive
   4, PSK, 2 carriers, 1, 3, 394, 368, 43, -8.4, 4.4, adaptive
   5, PSK, 2 carriers, 2, 3, 395, 744, 90, -5.4, 4.4, adaptive
   6, PSK, 3 carriers, 2, 3, 376, 1080, 132, -3.8, 7.2, adaptive
   7, OFDM, 11 carriers, 2, 3, 150, 1578, 194, -1.2, 8.3, adaptive
   8, OFDM, 11 carriers, 2, 4, 150, 2104, 260, 0.6, 8.3, adaptive
   9, OFDM, 11 carriers, 2, 6, 150, 2524, 312, 2.6, 8.3, adaptive
   10, OFDM, 11 carriers, 3, 4, 150, 3160, 392, 5.0, 8.2, adaptive
   11, OFDM, 11 carriers, 3, 6, 150, 3792, 471, 6.4, 8.2, adaptive
   12, OFDM, 11 carriers, 4, 7, 155, 4755, 591, 8.0, 8.2, adaptive
   13, OFDM, 11 carriers, 5, 6, 155, 5708, 710, 10.6, 8.2, adaptive
   14, PSK, 2 carriers, 2, 3, 451, 856, 104, -5.4, 4.4, extra (not adaptive)
   15, FSK, M-FSK, 3, 2, 93, 64, 5, -13.6, 3.0, extra (not adaptive)
   16, OFDM, 11 carriers, 5, 6, 51, 1704, 210, 5.4, 8.7, extra (not adaptive)
   17, OFDM, 11 carriers, 5, 6, 51, 1704, 210, 5.4, 8.7, extra (not adaptive)

HF 2300 Hz — 16 adaptive levels, 17 records
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. csv-table::
   :header: "Record", "Waveform", "Carriers", "Bits/symbol", "Code-rate index", "Symbols/frame", "Info bits/frame", "Payload bytes", "SNR threshold (dB)", "PAPR (dB)", "Role"
   :widths: 7 9 14 8 8 9 9 8 9 7 9

   1, FSK, M-FSK, 3, 2, 125, 96, 9, -13.6, 3.0, adaptive
   2, FSK, M-FSK, 3, 2, 229, 200, 22, -11.2, 3.0, adaptive
   3, FSK, M-FSK, 4, 3, 229, 402, 47, -9.4, 3.0, adaptive
   4, FSK, M-FSK, 4, 3, 396, 736, 89, -6.6, 3.0, adaptive
   5, PSK, 3 carriers, 2, 3, 376, 1080, 132, -3.6, 6.1, adaptive
   6, PSK, 4 carriers, 2, 3, 365, 1410, 173, -2.4, 7.1, adaptive
   7, PSK, 6 carriers, 2, 3, 355, 2076, 256, -0.6, 8.5, adaptive
   8, PSK, 8 carriers, 2, 3, 352, 2754, 341, 0.4, 8.6, adaptive
   9, PSK, 10 carriers, 2, 3, 349, 3424, 425, 1.3, 8.9, adaptive
   10, OFDM, 49 carriers, 2, 3, 150, 7197, 896, 5.4, 9.4, adaptive
   11, OFDM, 49 carriers, 2, 4, 150, 9596, 1196, 7.2, 9.4, adaptive
   12, OFDM, 49 carriers, 2, 6, 150, 11512, 1436, 8.5, 9.4, adaptive
   13, OFDM, 49 carriers, 3, 4, 150, 14398, 1796, 11.2, 9.4, adaptive
   14, OFDM, 49 carriers, 3, 6, 150, 17276, 2156, 13.2, 9.4, adaptive
   15, OFDM, 49 carriers, 4, 7, 155, 21710, 2710, 14.2, 9.3, adaptive
   16, OFDM, 49 carriers, 5, 6, 155, 26056, 3254, 17.2, 9.3, adaptive
   17, OFDM, 11 carriers, 5, 6, 51, 1704, 210, 5.4, 8.7, extra (not adaptive)

HF 2750 Hz — 17 adaptive levels, 17 records
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. csv-table::
   :header: "Record", "Waveform", "Carriers", "Bits/symbol", "Code-rate index", "Symbols/frame", "Info bits/frame", "Payload bytes", "SNR threshold (dB)", "PAPR (dB)", "Role"
   :widths: 7 9 14 8 8 9 9 8 9 7 9

   1, FSK, M-FSK, 3, 2, 125, 96, 9, -13.6, 3.0, adaptive
   2, FSK, M-FSK, 3, 2, 229, 200, 22, -11.2, 3.0, adaptive
   3, FSK, M-FSK, 4, 3, 229, 402, 47, -9.4, 3.0, adaptive
   4, FSK, M-FSK, 4, 3, 396, 736, 89, -6.6, 3.0, adaptive
   5, PSK, 3 carriers, 2, 3, 376, 1080, 132, -3.6, 6.1, adaptive
   6, PSK, 4 carriers, 2, 3, 365, 1410, 173, -2.4, 7.1, adaptive
   7, PSK, 6 carriers, 2, 3, 355, 2076, 256, -0.6, 8.4, adaptive
   8, PSK, 8 carriers, 2, 3, 352, 2754, 341, 0.4, 8.7, adaptive
   9, PSK, 10 carriers, 2, 3, 349, 3424, 425, 1.3, 8.8, adaptive
   10, PSK, 13 carriers, 2, 3, 349, 4466, 555, 2.3, 8.8, adaptive
   11, OFDM, 59 carriers, 2, 3, 150, 8667, 1080, 6.0, 9.3, adaptive
   12, OFDM, 59 carriers, 2, 4, 150, 11556, 1441, 8.0, 9.3, adaptive
   13, OFDM, 59 carriers, 2, 6, 150, 13864, 1730, 9.3, 9.4, adaptive
   14, OFDM, 59 carriers, 3, 4, 150, 17338, 2164, 11.8, 9.5, adaptive
   15, OFDM, 59 carriers, 3, 6, 150, 20804, 2597, 14.0, 9.5, adaptive
   16, OFDM, 59 carriers, 4, 7, 155, 26145, 3265, 15.0, 9.3, adaptive
   17, OFDM, 59 carriers, 5, 6, 155, 31376, 3919, 18.0, 9.3, adaptive

The SNR figures are not guarantees: the real threshold depends on fading, noise type and the radio chain.

FM records
----------

FM records use OFDM with pilots at every level. Record 0 is the connect frame, records 1…13 are the data levels (11 in
*narrow*, 13 in *wide*), 14 is the short frame, 15 the start-of-turn frame and 16 the broadcast (unproto) frame used by
KISS and CQ.

FM narrow — 11 data levels, 17 records
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. csv-table::
   :header: "Record", "Role", "Carriers", "Bits/symbol", "Code-rate index", "Symbols/frame", "Info bits/frame", "SNR threshold (dB)", "PAPR (dB)"
   :widths: 7 18 9 8 8 9 10 9 8

   0, connect, 14, 2, 3, 29, 316, -0.4, 8.6
   1, data level 1, 14, 2, 3, 200, 2710, -0.4, 8.6
   2, data level 2, 29, 2, 3, 200, 5678, 2.8, 9.3
   3, data level 3, 58, 2, 3, 200, 11420, 5.6, 10.0
   4, data level 4, 58, 2, 4, 200, 15226, 7.6, 10.0
   5, data level 5, 58, 3, 4, 201, 20408, 9.8, 9.9
   6, data level 6, 58, 4, 4, 201, 27212, 11.8, 9.9
   7, data level 7, 58, 5, 4, 201, 34018, 15.2, 9.9
   8, data level 8, 58, 6, 4, 201, 40824, 17.4, 9.9
   9, data level 9, 58, 6, 5, 201, 45927, 19.0, 9.9
   10, data level 10, 58, 7, 5, 201, 53583, 21.8, 9.9
   11, data level 11, 58, 8, 5, 192, 58455, 24.0, 9.9
   12, not a narrow data level, 58, 2, 3, 50, 2720, 5.6, 10.0
   13, not a narrow data level, 58, 2, 3, 50, 2720, 5.6, 10.0
   14, short, 14, 2, 3, 83, 1072, -0.4, 8.6
   15, start, 14, 2, 3, 18, 134, -0.4, 8.6
   16, broadcast (unproto), 14, 2, 3, 69, 876, -0.4, 8.6

FM wide — 13 data levels, 17 records
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. csv-table::
   :header: "Record", "Role", "Carriers", "Bits/symbol", "Code-rate index", "Symbols/frame", "Info bits/frame", "SNR threshold (dB)", "PAPR (dB)"
   :widths: 7 18 9 8 8 9 10 9 8

   0, connect, 14, 2, 3, 29, 316, -0.4, 8.6
   1, data level 1, 14, 2, 3, 200, 2710, -0.4, 8.6
   2, data level 2, 29, 2, 3, 200, 5678, 2.8, 9.3
   3, data level 3, 58, 2, 3, 200, 11420, 5.6, 10.0
   4, data level 4, 98, 2, 3, 200, 19300, 7.4, 10.3
   5, data level 5, 98, 2, 4, 200, 25732, 9.4, 10.3
   6, data level 6, 98, 3, 4, 201, 34488, 12.0, 10.3
   7, data level 7, 98, 4, 4, 201, 45986, 14.2, 10.2
   8, data level 8, 116, 4, 4, 201, 54434, 15.0, 10.4
   9, data level 9, 116, 5, 4, 165, 55672, 18.2, 10.3
   10, data level 10, 116, 6, 4, 138, 55672, 20.4, 10.3
   11, data level 11, 116, 6, 5, 120, 54279, 22.0, 10.3
   12, data level 12, 116, 7, 5, 102, 53583, 24.8, 10.3
   13, data level 13, 116, 8, 5, 93, 55671, 27.2, 10.3
   14, short, 14, 2, 3, 83, 1072, -0.4, 8.6
   15, start, 14, 2, 3, 18, 134, -0.4, 8.6
   16, broadcast (unproto), 14, 2, 3, 69, 876, -0.4, 8.6

Adaptation
----------

The ARQ session

1. **starts** conservatively (an *HF start level cap* depends on the bandwidth, on compression and on whether a header
   frame was sent);
2. **climbs** when the receiver reports good SNR and frames decode at the first attempt;
3. **steps down** when frames fail or the SNR falls, remembering the margin before the loss;
4. reports the result to the host as ``SN`` and ``BITRATE`` lines (:ref:`readme-125-status-lines-sent-by-opennmsmodem`).

The adaptation state (margin, decay per good frame, run of good frames, failed climbs) is documented in the generated
API reference (:doc:`/api/generated/hf`).
