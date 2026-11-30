.. _readme-11-hf-and-fm-modes-explained:

HF and FM modes explained
=========================

.. _readme-111-hf-vara-hf-compatible:

HF (VARA HF compatible)
-----------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Item
      - Value
   -

      - Bandwidths
      - 500 Hz, 2300 Hz, 2750 Hz (``--hf``)
   -

      - Records per bandwidth table
      - 17 (the number of *adaptive* levels is 13, 16 or 17 depending on bandwidth)
   -

      - Baseband
      - 48 kHz audio → 3 kHz complex baseband centred on 1500 Hz
   -

      - Modulation families
      - M-FSK (slowest, most robust), multi-carrier differential PSK, differential PSK / coherent QAM OFDM
   -

      - Constellations
      - BPSK … 32-QAM
   -

      - OFDM
      - 1024-point IFFT at 48 kHz, 128-sample cyclic prefix, 32-sample raised-cosine overlap
   -

      - Coding
      - Rate-1/3 punctured turbo code + CRC-16
   -

      - Adaptation
      - Automatic level up/down from measured SNR; each level has an SNR threshold and a PAPR-based drive back-off
   -

      - Extras
      - Busy detector, CWID after disconnect, AFC

**Choosing the bandwidth.** Use the widest your radio’s filter and the band conditions allow:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Bandwidth
      - Typical use
   -

      - 500 Hz
      - Weak signals, narrow CW filter, crowded bands — slowest
   -

      - 2300 Hz
      - The standard SSB-filter mode — best all-round choice
   -

      - 2750 Hz
      - Wide, good conditions, a radio with a generous filter — fastest

The bandwidth is decided at connect time (see ``BW500`` / ``BW2300`` / ``BW2750`` in
:ref:`readme-12-the-host-interface-vara-command-data-and-kiss-ports`). A 2300 or 2750 Hz station hears the connect requests of
every bandwidth: a 500 Hz caller links with it at 500 Hz, and the station goes back to its own bandwidth when the link
ends; a 2300 Hz and a 2750 Hz station link at 2300 Hz. A 500 Hz station hears only 500 Hz callers: a 2300 or 2750 Hz
station calling it gets no answer, as with VARA HF.

.. _readme-112-fm-vara-fm-compatible:

FM (VARA FM compatible)
-----------------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Item
      - Value
   -

      - Modes
      - ``narrow`` (11 data levels), ``wide`` (13 data levels)
   -

      - Records
      - ``0`` connect · ``1``–``13`` data levels · ``14`` short · ``15`` start · ``16`` broadcast (unproto)
   -

      - Baseband
      - 48 kHz audio → 6 kHz complex baseband
   -

      - Modulation
      - OFDM with pilots, up to 256-QAM
   -

      - Digipeating
      - One or two hops (``CONNECT … VIA d1 [d2]``)
   -

      - Extras
      - Keyed pilot phasors derived from the link hash, adaptive lead-in length

.. _readme-113-speed-levels-and-adaptation:

Speed levels and adaptation
---------------------------

Each level (“record”) defines carriers, bits per symbol, code rate, symbols per frame, the SNR it needs, and its
peak-to-average power ratio. The ARQ session:

1. **Starts** conservatively (an *HF start level cap* depends on bandwidth, compression and whether a header was sent).
2. **Climbs** when the receiver reports good SNR and frames decode first time.
3. **Steps down** when frames fail or SNR drops.
4. Reports the result to the host as ``SN``, ``BITRATE`` lines (see :ref:`readme-125-status-lines-sent-by-opennmsmodem`).
