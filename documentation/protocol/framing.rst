Frames, coding and the physical layer
=====================================

This page describes what happens to the bytes between the data port and the audio, and back. Names in
``code style`` are those of the source files (see :doc:`/internals/source-tree` and the generated
:doc:`/api/generated/common`).

Transmit chain
--------------

.. figure:: /_images/diagram_tx_chain.svg
   :class: diagram
   :width: 100%
   :alt: Transmit chain: host bytes, ARQ frames, CRC-16, whitening, turbo encoder, channel interleaver, mapper, modulator and 48 kHz audio.

   The transmit chain. The numbers match the list below; the grey names are the source files.

1. **Frames** (``hf_frame.c``, ``fm_frame.c``): the ARQ session cuts the queued data into frames sized for the current record
   (:doc:`speed-levels`).
2. **CRC-16/GENIBUS** (``crc.c``) protects every frame, HF and FM.
3. **Whitening** (``seq.c``, ``hf_dat.c``, ``fm_dat.c``, ``fec.c``): a pseudo-random sequence is XORed with the bits so that long runs of equal bits
   never reach the modulator.
4. **Turbo code** (``fec.c``): a rate-1/3 turbo encoder with puncturing; the *code-rate index* of each record chooses the
   puncturing pattern.
5. **Channel interleaver** (tables in ``hf_dat.c`` and ``fm_dat.c``): spreads adjacent coded bits over time and frequency.
6. **Mapping and modulation**: HF uses M-FSK (frequency hopped), multi-carrier differential PSK, or OFDM with differential
   PSK or coherent QAM; FM uses OFDM with pilots up to 256-QAM (``hf_constellation.c``, ``fm_constellation.c``, ``hf_tx.c``, ``fm_tx.c``).
7. **OFDM synthesis** (``ofdm.c``): a 1024-point IFFT at 48 kHz, a 128-sample cyclic prefix and a 32-sample raised-cosine
   overlap, shared by HF and FM.

Receive chain
-------------

.. figure:: /_images/diagram_rx_chain.svg
   :class: diagram
   :width: 100%
   :alt: Receive chain: 48 kHz audio, front end, control-frame detector, frame engine, turbo decoder, CRC check and ARQ session.

   The receive chain.

* The **front end** (``frontend.c``) is a two-stage decimator from 48 kHz audio to a 3 kHz complex baseband centred on
  1500 Hz. The busy detector uses the same baseband (also on FM).
* **Soft decisions** (max-log LLRs, ``demap.c``) come from the demapper; coherent QAM uses a pilot-interpolating
  equaliser.
* The **turbo decoder** (``turbo.c``) stops as soon as the CRC checks, which saves CPU. It has a double-precision kernel
  and a saturating 16-bit fixed-point kernel with SSE2, NEON, ARMv6 SIMD32 and portable variants
  (see :doc:`/getting-started/building`, "Which turbo kernel do I get?").
* **AFC**: the receiver tracks frequency offset; the GUI shows it on the AFC meter.

HF data frame layout
--------------------

An HF data frame of *N* bytes is built like this (``opennmsmodem_build_frame``):

.. figure:: /_images/diagram_hf_frame.svg
   :class: diagram
   :width: 100%
   :alt: Layout of an HF data frame: user data, terminator 0x14, marker, zero padding, optional offer byte, control byte and CRC-16.

   Layout of an HF data frame of *N* bytes.

* A payload that **fills the room** carries no terminator; the *full* flag of the control byte says so.
* A shorter payload is followed by the **terminator 0x14**, then a **marker byte** derived from the caller's call (never
  0x00 and never the terminator) and zero padding.
* The optional **trailing offer byte** carries the offered level of the session header.

HF control byte
~~~~~~~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: 14 86

   * - Bits
     - Field
   * - 7–6
     - **Reply code** (2 bits).
   * - 5
     - **Compressed**: the payload is text-compressed.
   * - 4–2
     - **Queue hint** (3 bits): how much more the sender has queued.
   * - 1
     - **Last**: a trailing offer byte precedes the control byte.
   * - 0
     - **Full**: the payload fills the frame (no terminator).

HF session header
~~~~~~~~~~~~~~~~~

The first frame of a connect exchange carries 8 bytes of payload and the offered level as trailing byte:

.. list-table::
   :header-rows: 1
   :widths: 14 86

   * - Byte
     - Content
   * - 0–5
     - The station call, packed into 6 bytes (``call.c``: 6-bit characters plus SSID code).
   * - 6
     - 0 in VARA HF 4.9.1. A different value (from a later VARA) is read and kept for the log.
   * - 7
     - Flags: bit 7 *valid*; bits 5–4 *encryption key slot* (0 = clear link; 1–3 = a link VARA encrypts with AES, which
       opennmsmodem refuses); bits 2–1 *compression* (0 off, 1 text, 2 files); bit 0 *registered*. Bits 3 and 6 are 0 in
       VARA HF 4.9.1.
   * - trailer
     - *Offered level* (the speed level the sender proposes).

FM frames
---------

FM data frames have a control byte without the reply field (*compressed*, *queue hint*, *last frame of the turn*,
*full*), a trailer with the *lead-in rows heard* of the peer's last control frame, the level (start record only) and,
on a digipeated link, the *chain SNR* byte of the previous hop (this is why frames on digipeated links carry slightly
less payload).

FM **record 0** (connect and ping) is a fixed **39-byte** frame. Its callsign field must be a valid call (1–7 characters
``A-Z0-9``, space-padded, SSID 0–15); a record 0 whose call field is not a callsign is discarded even when its CRC is
correct. Record 0 also carries the **ping** and **autotune** requests (``OPENNMSMODEM_AUTOTUNE_FRAMES`` = 10 frames at
rising drive; the reply carries the best S/N of the burst and the index of the frame it was heard on).

Control frames
--------------

Besides data frames the modems exchange short **control frames** (connect request, acknowledgement, break, idle, QRT,
CQ, …) that are not carried by the turbo coder but by a tone/phasor *codebook*: HF uses three tone formats (``hf_ctrl.c``)
and FM uses codebooks of three-tone symbols plus lead-in rows (``fm_ctrl.c``). The codebooks are keyed by hashes of the
calls, so a station only recognises frames addressed to its own calls. The activity lamps in the GUI (DATA, ACK, IDLE,
NACK, BREAK, REQ, QRT) are lit by these frame kinds.

The FM lead-in length of a control frame follows the lead reports of the peer and can shrink to a single row. When the
same control frame or acknowledgement request has been sent twice in a row without being taken, the third and every
further copy carries the full 28 rows, so a peer that lost the short frame gets the whole lead-in grid to lock on.
After an acknowledgement request or a NACK, the data frames that follow carry the lead-in of a full 28-row control frame
until the peer acknowledges a transmission.
