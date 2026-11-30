ARQ and session state machines
==============================

The HF and FM sessions are **pure state machines**: they take events (time in 48 kHz samples, received frames,
commands from the host) and return decisions. They own no audio, sockets or threads, which is what makes the in-memory
tests possible (two stations cross-wired without any audio device; see :doc:`/testing/unit-tests`).

Time
----

All time is counted in **samples at 48 kHz** (``opennmsmodem_time``), never in wall-clock time. A timeout of 10 s is
480 000 samples. The audio loop advances time by the blocks it processes.

HF session states
-----------------

.. list-table::
   :header-rows: 1
   :widths: 22 78

   * - State
     - Meaning
   * - ``Listen``
     - Waiting for a call (also the idle state of a station with LISTEN on).
   * - ``Answering``
     - A connect request for one of the station's calls was heard and answered.
   * - ``Calling``
     - Sending connect requests (up to ``RETRIES``).
   * - ``HeaderSent``
     - The session header frame was sent; waiting for its reply.
   * - ``Receiving``
     - Receiving the peer's turn.
   * - ``Break``
     - Requesting the turn (the listener has data to send).
   * - ``Sending``
     - Sending data frames of its own turn.
   * - ``Qrt``
     - Disconnect sent.
   * - ``Closing``
     - CW identification being sent.
   * - ``IdleSent``
     - An idle poll was sent.
   * - ``Idle``
     - Link idle (no data to send on either side).
   * - ``FqWait``
     - Waiting after the B2F quit (``FQ``) of a Winlink session.

These names are exactly what the GUI shows in the engine log and what the modem reports in ``METER … STATE`` lines.

FM session states
-----------------

``Listen`` · ``Receiving`` · ``AwaitGo`` (waiting for the turn) · ``Calling`` · ``Sending`` · ``Qrt`` (disconnecting) ·
``IdleSent`` · ``Idle`` · ``FqWait``.

Turn taking
-----------

Both modems are half-duplex ARQ links: one side *sends* its turn, the other *receives* and answers, and the turn can
be taken over with a ``Break``. Good frames are acknowledged and lost ones are asked for again. Every data frame carries
a 3-bit *queue hint* (how much the sender still has queued).

HF sends two data frames in one turn after more than five consecutive ``ACK STAY`` answers, and only while the peer's
SNR exceeds the threshold of the current level by 30 dB. Below that margin the second frame is the first to be lost and
the peer may stay silent, so the turn carries one frame; the receiver follows the number of frames that actually arrive.

Rate adaptation
---------------

See :doc:`speed-levels`. HF keeps an adaptation state (SNR margin, decay per good frame, run of good frames, failed
climbs, last good level); FM keeps the highest level received well and a decision structure with margins. An unregistered
station never climbs above level 4 (HF) or 2 (FM).

Receive re-ordering
-------------------

Frames may arrive out of order after retransmissions. The receiver keeps a **bounded reordering buffer of 64 KiB**; frames
that do not fit are not acknowledged, so the sender repeats them. Delivered data is handed to the TNC in order.

Digipeating (FM)
----------------

A digipeater station (``--digi CALL``) relays connect requests and data between two stations. The link carries an extra
*chain SNR* byte per frame and a connect request is relayed only from a **registered** caller. See
:doc:`/operating/digipeater`.

Unproto and CQ
--------------

Connectionless transmissions (CQ frames and KISS/APRS) do not use the ARQ at all; they are a *broadcast plan* with
events ``Pending``, ``Send``, ``Expect``, ``SN``, ``KISS``, ``CQ`` (``hf_arq.h``, ``fm_arq.h``). See :doc:`unproto`.
