KISS, AX.25 and connectionless frames
=====================================

Besides links, opennmsmodem sends and receives **connectionless** traffic:

* **CQ frames** — sent with the ``CQFRAME`` host command (or the GUI's *CQ frame* button); a received CQ is reported to
  the host;
* **KISS frames** (AX.25 UI frames, typically APRS) on the KISS TCP port (8100), carried as *unproto* records.

None of this uses the ARQ: a frame is sent once, with no acknowledgement.

KISS port
---------

The KISS port carries unproto / broadcast traffic. It accepts up to **ten clients**, with standard FEND/FESC escaping
(``0xC0``). The modem

* reads the KISS port from the high nibble of the command byte and serves **port 0 only** (one radio): a frame for
  another port is discarded, and the log says so once per client;
* discards data frames (command 0 or 1) with fewer than 16 bytes of content (the shortest AX.25 UI frame has two 7-byte
  addresses, a control field and a PID);
* supports KISS command 1 (7-character calls) and command 2 (VARA generic data);
* honours **DCD**: a KISS frame queued while the channel is busy waits until it clears, or is sent at once with
  ``IGNOREKISSDCD ON``;
* uses **p-persistence** (``--persistence P``): on FM a frame waits until the channel has been clear for 200 ms and then
  takes each 200 ms slot with probability P; on HF the broadcast scheduler does the same.

.. note::

   Known limitation: the FM busy detector is the HF one (tone peaks and PSK signatures in the 2750 Hz band), so a VARA
   FM transmission is not always seen as busy. The bench case ``FMNARROW-K-DCD`` measures it.

Compact AX.25 encoding
----------------------

VARA does not send an AX.25 frame as it is. ``ax25.c`` implements VARA's compact encoding, exactly like VARA:

* AX.25 **addresses** become 6-bit tokens, with shortcuts for common aliases and APRS destinations (the command/response
  bits of the addresses are not carried; they decode as 0);
* **APRS** positions and messages are packed field by field;
* free text uses 7-bit characters;
* the buffer is then split into **fragments** that fit the payload of the unproto records (HF: ``hf_unproto.c``; FM: record
  16, *broadcast*), and the receiver reassembles them.

A frame re-encoded with the same addresses, PID and info is delivered unchanged in meaning; the interoperability bench
checks this against VARA frame by frame (``K-X2V-*`` and ``K-V2X-*`` cases: APRS kinds, paths, PID, 7-character calls,
binary, generic data of every length, bursts and control frames).

.. note::

   The generic frames of 1 to 3 bytes that opennmsmodem sends are byte for byte the frames VARA sends for the same
   payloads, yet VARA's own receiver delivers nothing on HF and a text padded with extra characters on FM. The bench reports
   those cases as a warning that names this limit of VARA's receiver.

Channel access and the busy detector
------------------------------------

The busy detector (``mainmodem/busy.c``) looks for VARA tone peaks (control frames, tuning) and for the spectral signature of a
multi-carrier PSK record on the 3 kHz baseband, and holds BUSY for a hang time after the last hit. A busy state forced
by the station's own transmission or link ends as soon as the cause ends, as VARA reports ``BUSY OFF`` together with its
own ``PTT OFF`` or ``DISCONNECTED``. The GUI shows it in the **BUSY** field.

CQ frames
---------

``CQFRAME call [bw]`` sends a CQ frame while the station is idle (HF needs the bandwidth word; FM takes it optionally).
The call may be any call that ``MYCALL`` accepts (see :ref:`readme-123-call-sign-rules`). The SSID field of a CQ frame holds 0–15, so a call
with a letter suffix (``-T``, ``-R``, ``-X``, ``-L``) or the numbers ``-16`` … ``-19`` is announced as its base call (the
bench case ``B-CQSFX-COMPARE`` compares this with VARA).
