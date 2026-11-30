.. _readme-12-the-host-interface-vara-command-data-and-kiss-ports:

The host interface (VARA command, data and KISS ports)
======================================================

opennmsmodem presents the host interface of VARA to your application.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Port
      - Default
      - Content
   -

      - **command**
      - 8300 (``--port``)
      - Text commands and responses, each line ended by a **CR** (``\r``)
   -

      - **data**
      - 8301 (command port + 1)
      - The payload of the link — raw bytes both ways
   -

      - **KISS**
      - 8100 (``--kiss-port``)
      - KISS frames, up to **ten** clients

.. _readme-121-connection-rules:

Connection rules
----------------

-  The command and data ports each serve **one client at a time**.
-  As in VARA, a port does not listen while its client is attached: a second client’s connection is **refused** by the
   TCP stack. When the client leaves, the session ends first (LISTEN off, link and TUNE stopped) and the port then
   listens again, so the station never stays on the air for incoming calls while the port cannot be bound.
-  A new command client receives ``BUSY ON`` and ``BUSY OFF`` (the busy state, as VARA HF announces it); on FM nothing is
   sent. A data client is not greeted.
-  A command line is at most **1024 characters**; a longer line or an unknown command is answered like any unknown command (``WRONG``).
-  A client that falls more than **4 MiB** behind on output is closed.
-  Up to **600 000 bytes** of host data are accepted for transmission before the data port is held back (flow control).
-  A FM record 0 whose callsign field is not a callsign (1 to 7 characters ``A-Z0-9``, space padded, with an SSID of 0 to 15) is
   discarded, even when its CRC is correct.
-  A files-mode chunk that cannot be decompressed cancels the transfer: the host receives a log line, and the data that
   follows on the link is discarded.
-  Line endings: CR is the standard terminator; the parser also copes with several commands in one TCP segment and a command
   split across segments.

.. _readme-122-command-reference:

Command reference
-----------------

Each command is answered with ``OK`` or ``WRONG`` unless the table says otherwise. As in VARA, command words and keywords are
**case-sensitive** and matched byte for byte: ``version``, ``LISTEN on`` or ``bw2300`` are unknown commands (``WRONG``). Call
signs may be given in any case; they are stored in upper case.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Command
      - Effect
   -

      - ``MYCALL call [call …]``
      - Own call signs, up to **five**, kept with the spelling given (see 12.3). While a link is up or being set up it is answered with ``WRONG``; the call signs are applied when the link ends. While a CQ or KISS frame is on the air it is answered with ``OK`` and the call signs are applied as soon as the frame has gone out, as VARA does. Invalid calls: ``WRONG`` then ``OK`` on HF, ``WRONG`` alone on FM (as VARA). Empty fields after a call are skipped (``MYCALL A  B`` sets two calls); an empty first field (``MYCALL  A``) is an invalid call
   -

      - ``CONNECT mycall remote``
      - Connect to a station
   -

      - ``CONNECT mycall remote VIA d1 [d2]``
      - Connect through one or two digipeaters (**FM only**). A route through the station’s own call is answered ``OK`` and ends at once with ``DISCONNECTED``, as in VARA FM
   -

      - ``DISCONNECT``
      - End the link gracefully
   -

      - ``ABORT``
      - Abort the link at once
   -

      - ``CQFRAME call [bw]``
      - Send a CQ frame while idle (HF: the bandwidth word is required, ``500`` or ``2300``, any other word meaning 2750 Hz, and a missing or extra word is refused; FM: the bandwidth word is optional and the words after the call are ignored). The SSID rule is VARA’s (see 12.3). On FM the ``OK`` follows ``PENDING`` once the frame is keyed; the frame is keyed as soon as the station is idle, without waiting for a clear channel, as on HF
   -

      - ``LISTEN ON|OFF``
      - Accept or ignore incoming calls. During an HF link it also leaves the link, as VARA HF does: nothing is sent to the peer and no ``DISCONNECTED`` follows until the host sends ``DISCONNECT`` or ``ABORT``, which is then answered ``OK`` and ``DISCONNECTED`` (at once, or as soon as the transmission in progress when LISTEN came has ended). During an FM link the link is kept
   -

      - ``CHAT ON|OFF``
      - Chat mode. ``CHAT ON`` also enables listening
   -

      - ``LISTEN CQ``
      - Same as ``CHAT ON``
   -

      - ``WINLINK SESSION`` / ``P2P SESSION``
      - Session type
   -

      - ``COMPRESSION OFF|ON|TEXT|FILES``
      - Link compression (``ON`` selects ``TEXT``)
   -

      - ``BW500`` / ``BW2300`` / ``BW2750``
      - HF bandwidth — only while idle
   -

      - ``RETRIES n``
      - Connect retries, 0–255 (``0`` restores the value in use before the last change). HF sends the first connect request and then ``n`` more, as VARA HF does; an HF caller that hears a signal when its next request is due (a long reply still coming in) waits for the channel to go quiet, at most 8 s per attempt. A header the answerer refuses is sent again at most ``n`` times, and the header phase ends 60 s after the answer at the latest (``DISCONNECTED``)
   -

      - ``TUNE drive``
      - Start the tuning tone at a drive of −30 to 0 dB (stops by itself after 60 s). Any line starting with ``TUNE`` other than the two below is this command (``TUNE  ?`` starts the tone and keeps the drive)
   -

      - ``TUNE OFF``
      - Stop the tuning tone (the exact line)
   -

      - ``TUNE ?``
      - Answered with ``TUNE n`` — the current drive in dB (the exact line)
   -

      - ``DRIVELEVEL drive``
      - Transmit drive, −30 to 0 dB
   -

      - ``IGNOREKISSDCD ON|OFF``
      - Transmit unproto (KISS) frames without waiting for a free channel. With ``OFF`` (the default) a KISS frame waits for a clear channel on every HF bandwidth and on FM
   -

      - ``CWID ON|OFF``
      - CW identification — accepted on **HF only** (``WRONG`` on FM)
   -

      - ``GATEWAY …``
      - Accepted on **HF only**
   -

      - ``PUBLIC ON|OFF``
      - Accepted, no effect
   -

      - ``CLEANTXBUFFER``
      - ``CLEANTXBUFFER BUFFEREMPTY`` when nothing waits to be sent. During an HF link the data not on the air yet is dropped and the answer is ``CLEANTXBUFFER OK``, without a ``BUFFER`` line (data already sent and not yet acknowledged stays, so the peer receives an unbroken stream). During an FM link, and without a link, ``CLEANTXBUFFER FAILED`` and the queue is kept, as in VARA FM
   -

      - ``NMSGUI ON|OFF``
      - opennmsmodem extension (only in a build with ``USE_GUI=1``; otherwise an unknown command), never sent by a VARA host: switches on (or off) the GUI lines ``METER``, ``SPECTRUM``, ``TXSPECTRUM``, ``CONST``, ``TXCONST`` and ``IND`` for the attached host. They are off when a host attaches, so other hosts see only VARA’s lines. The opennmsmodem GUI sends ``NMSGUI ON``
   -

      - ``VERSION``
      - ``VERSION VARA HF v4.9.3`` or ``VERSION VARA FM v4.4.3`` (the macros ``VERSION_RESPONSE_HF`` and ``VERSION_RESPONSE_FM``, or the version chosen with ``--emulate-version``)

A malformed or unknown command is answered with ``WRONG``.

.. _readme-123-call-sign-rules:

Call-sign rules
---------------

Call signs are validated strictly, as VARA does:

-  Base call: **1 to 7** characters, letters and digits only (stored in upper case).
-  Optional SSID after a dash: ``-1`` … ``-19``, ``-01`` … ``-09``, or one of the letters ``-T``, ``-R``, ``-X``, ``-L``.
-  An 8-character call whose last letter is ``R``, ``T``, ``X`` or ``L`` and has no dash is rewritten as ``BASE-R`` etc.
-  Invalid calls and SSIDs are answered with ``WRONG``.
-  A frame carries the SSID as a code, and the letters ``T``, ``R``, ``X``, ``L`` use the codes of the numbers 16 to 19, so
   several spellings share one code on the air: ``-01`` … ``-09`` are ``-1`` … ``-9``, and ``-16``, ``-17``, ``-18``, ``-19`` are ``-T``,
   ``-R``, ``-X``, ``-L``. Hashes, codebooks and frame markers are computed from the call **text**, and VARA keeps the
   spelling: it hashes its own calls (its MYCALL list, the target it dials) as its host spelled them, and the other
   station’s call as it unpacks it from the air. opennmsmodem does the same:

   -  the calls of ``MYCALL`` and ``--call`` keep their spelling: ``MYCALL TEST1 TEST1-01`` is answered ``OK`` and reported as
      ``REGISTERED TEST1 TEST1-01``, and a link answered on that alias shows ``CONNECTED TEST3 TEST1-01 …``;
   -  the target of ``CONNECT`` keeps its spelling: dial an alias the way its station spelled it in its MYCALL
      (``CONNECT TEST1 TEST2-17`` for a station that set ``MYCALL TEST2-17``; ``TEST2-R`` reaches only a station that set
      ``TEST2-R``), as with VARA;
   -  the own call of ``CONNECT``, the ``VIA`` calls and ``--digi`` are used in their on-air form: ``CONNECT TEST1-16 TEST3``
      calls as ``TEST1-T`` and both sides show ``CONNECTED TEST1-T TEST3 …``;
   -  a station that answers a caller whose call has two spellings uses the on-air form first. When the caller does not
      take its replies (the caller’s host spelled its own call ``-01`` or ``-16``), the answerer tries the other spelling on
      the next replies: HF from the second unanswered BREAK of its first turn, FM from the first repeated connect
      request. The ``CONNECTED`` line keeps the on-air form.
      The library entry points follow the same rules (``opennmsmodem_station_connect()``, ``opennmsmodem_station_reconfigure()``,
      ``opennmsmodem_hf_config_init()``, ``opennmsmodem_fm_config_init()``).

-  A connect request that carries one of the station’s own calls as the caller is refused (HF) or ignored (FM).
-  ``CQFRAME`` takes every call that ``MYCALL`` takes, as VARA HF 4.9.1 and VARA FM 4.4.1 do: no SSID, one character
   (``-1`` … ``-9``, ``-T``, ``-R``, ``-X``, ``-L``), a leading zero (``-01`` … ``-09``) or ``-10`` … ``-19``. The SSID field of a CQ frame
   holds 0 … 15, so a call with a letter suffix (``-T``, ``-R``, ``-X``, ``-L``, or the numbers ``-16`` … ``-19`` that share their codes)
   is announced as its base call (the bench case ``B-CQSFX-COMPARE`` compares this with VARA).

.. _readme-124-a-first-session-by-hand:

A first session, by hand
------------------------

.. code:: text

   $ nc 127.0.0.1 8300
   VERSION
   VERSION VARA HF v4.9.3
   MYCALL TEST1
   OK
   LISTEN ON
   OK
   BW2300
   OK
   CONNECT TEST1 TEST3
   OK
   PENDING
   CONNECTED TEST1 TEST3 2300
   …                       (type data on the data port, port 8301)
   DISCONNECT
   OK
   DISCONNECTED

(Exact lines depend on the link; see the next section.)

.. _readme-125-status-lines-sent-by-opennmsmodem:

Status lines sent by opennmsmodem
---------------------------------

opennmsmodem sends the same family of unsolicited lines as VARA:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Line
      - Meaning
   -

      - ``PENDING``
      - An incoming call is being answered
   -

      - ``CANCELPENDING``
      - The incoming call was cancelled; after DISCONNECT or ABORT during its own call, VARA FM sends it twice (opennmsmodem too)
   -

      - ``CONNECTED caller answerer bw``
      - A link is up; ``bw`` is ``500``/``2300``/``2750`` on HF, ``NARROW``/``WIDE`` on FM
   -

      - ``DISCONNECTED``
      - The link ended
   -

      - ``BUSY ON`` / ``BUSY OFF``
      - The channel became busy / free (from the busy detector)
   -

      - ``PTT ON`` / ``PTT OFF``
      - The transmitter was keyed / released
   -

      - ``BUFFER n``
      - Bytes waiting to be transmitted (ends with ``BUFFER 0``)
   -

      - ``SN x.x``
      - Measured signal-to-noise ratio
   -

      - ``BITRATE (level) bps text``
      - Net bitrate of the last frame sent or received, with its speed level
   -

      - ``METER VU dB CPU % AFC Hz SN dB STATE name``
      - GUI extension (after ``NMSGUI ON`` only), not in the engine log: receive level, CPU load, frequency offset, last S/N and modem state, ten times a second
   -

      - ``IND name``
      - GUI extension (after ``NMSGUI ON`` only): activity lamp — ``DATA``, ``ACK``, ``IDLE``, ``NACK``, ``BREAK``, ``REQ`` or ``QRT`` for each frame sent or heard
   -

      - ``CONST level bps snr n i1 q1 … in qn``
      - GUI extension (after ``NMSGUI ON`` only), not in the engine log: the received symbols of one frame. ``level`` is the speed level (HF) or record (FM), ``bps`` the bits per symbol, ``snr`` the frame SNR in dB, then ``n`` (at most 64) points as pairs of integers, each value times 100, scaled to unit mean power. Sent only for PSK, QAM and FM frames; FSK frames have no constellation
   -

      - ``SPECTRUM n dB0 … dBn-1``
      - GUI extension (after ``NMSGUI ON`` only), not in the engine log: the averaged spectrum of the received audio (sent instead of the ``TXSPECTRUM`` line while the transmitter is keyed), ``n`` (128) bins from 0 Hz upwards, 23.4 Hz apart (0 to about 3 kHz), each in whole dB relative to full scale (a full-scale sine reads 0 dB, the floor is −120 dB). Sent ten times a second, like ``METER``
   -

      - ``TXCONST level bps nan n i1 q1 … in qn``
      - GUI extension (after ``NMSGUI ON`` only), not in the engine log: the symbols of one frame the modem sends, in the same form as ``CONST`` (the SNR field is the word ``nan``). They are the symbols the data cells of the frame carry, taken from the first frame of the transmission; FSK frames have none
   -

      - ``TXSPECTRUM n dB0 … dBn-1``
      - GUI extension (after ``NMSGUI ON`` only): like ``SPECTRUM``, for the audio the modem sends; it replaces ``SPECTRUM`` ten times a second while the transmitter is keyed
   -

      - ``IAMALIVE``
      - Periodic heartbeat
   -

      - ``REGISTERED`` / ``LINK REGISTERED`` / ``LINK UNREGISTERED``
      - Registration status lines, as VARA sends them
   -

      - ``UNENCRYPTED LINK``, ``ENCRYPTION DISABLED``
      - Encryption status lines (opennmsmodem does not encrypt). An HF caller sends ``UNENCRYPTED LINK`` with the first header of a call, as VARA HF; an FM caller sends it with every connect request, as VARA FM

.. _readme-encrypted-links:

Encrypted links
~~~~~~~~~~~~~~~

VARA HF 4.9.1 and VARA FM 4.4.1 can encrypt a link with AES when their operator enables it. The request travels in the
link set-up: bits 4–5 of the flags byte of the HF header frame (the key slot, 0 for a clear link) and the AES bit of the FM
connect request. opennmsmodem has no AES. It never brings such a link up, because the data would be ciphertext:

-  **HF**: a header with a key slot is answered with a reject and the link does not come up.
-  **FM**: a connect request with the AES bit is not answered.
-  In both cases the log (and the host, as a log line) says ``encrypted link requested by CALL … encryption is not supported``.

To link with such a station, its operator has to turn encryption off, or allow links with unencrypted gateways.

.. _readme-fm-ping-and-autotune:

FM ping and autotune
~~~~~~~~~~~~~~~~~~~~

A VARA FM station can **ping** another one, or send an **autotune** burst of ten frames at rising drive to find the best
level. opennmsmodem answers both while it listens (``LISTEN ON``), with the reply record VARA FM 4.4.1 sends:

-  **Ping**: the reply carries the S/N of the ping and the VU level of the received audio. The pinging VARA shows
   ``Ping response from CALL S/N: …``.
-  **Autotune**: the reply carries the best S/N of the burst and the index of the frame it was heard on. It is sent after
   frame 10, or when the burst’s time runs out. The calling VARA shows its level advice.

The log shows ``ping received from …`` and ``autotune n/10 received from …``. opennmsmodem does not send pings or autotune
bursts itself. A ping that comes through a digipeater is answered back through the same digipeaters, but the opennmsmodem
digipeater only relays connect requests.

.. _readme-126-kiss-port:

KISS port
---------

The KISS port carries **unproto / broadcast** traffic — typically APRS and plain AX.25 UI frames. opennmsmodem:

-  accepts up to ten KISS clients, standard FEND/FESC escaping (``0xC0``);
-  reads the KISS port from the high nibble of the command byte and serves **port 0 only** (the modem has one radio): a
   frame for another port is discarded, and the log says so once per client;
-  discards data frames (command 0 or 1) with fewer than 16 bytes of content: the shortest AX.25 UI frame has two 7-byte addresses, a control field and a PID;
-  compresses AX.25 addresses to 6-bit tokens (with shortcuts for common aliases and APRS destinations), packs APRS
   positions and messages field by field, uses 7-bit characters for free text, then **fragments** the buffer to fit the
   unproto records, exactly like VARA. The command/response bits of the addresses are not carried: they decode as 0;
-  supports KISS command 1 (7-character calls) and command 2 (VARA generic data). The generic frames of 1 to 3 bytes that
   opennmsmodem sends are byte for byte the frames VARA sends for the same payloads (the run log has every unproto frame as
   sent, ``tx L… unproto frame`` on HF and ``tx rec16 unproto … frame`` on FM, next to the received ones, ``rx L… unproto frame``,
   ``rx rec16 …``), yet VARA’s own receiver delivers nothing on HF and a text padded with extra characters on FM; the
   interoperability bench reports those cases as a warning that names this limit of VARA’s receiver;
-  honours **DCD** on every HF bandwidth and on FM: a KISS frame queued while the channel is busy waits until it clears
   (or send immediately with ``IGNOREKISSDCD ON``);
-  uses **p-persistence** (``--persistence P``) for channel access: on FM a frame waits until the channel has been clear
   for 200 ms, then takes each 200 ms slot with probability P; on HF the broadcast scheduler does the same. Known
   limitation: the FM busy detector is the HF one (tone peaks and PSK signatures in the 2750 Hz band), so a VARA FM
   transmission is not always seen as busy; the bench case ``FMNARROW-K-DCD`` measures it.

A frame re-encoded with the same addresses, PID and info is delivered unchanged in meaning; the interop bench checks this
against VARA frame by frame.

--------------

.. _readme-127-network-ports-other-platforms-and-hardware:

Network ports: other platforms and hardware
-------------------------------------------

The host servers do not talk to a network stack themselves. Everything that depends on the platform is behind one
contract, ``port/network/opennmsmodem_port_network.h``: a *listener*, accepted *connections*, non-blocking ``recv`` and ``send``,
and a clock. The header uses only C11 and names no operating system, socket API or thread library, so a port can be
written for Windows, a real-time kernel with a TCP/IP stack or any transport that behaves like a byte stream.

The contract has **no threads and no blocking calls**. The servers of ``libmodemnetwork`` poll the port from the one thread
that runs the modem: every call of their API first accepts a waiting client, reads what arrived and writes what is queued,
and then does its work. The command parser, the one-client-per-port rule, the KISS framing, the output queues (4 MiB per
client), back-pressure (``hold_data``) and the session logic are the same on every platform.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Directory
      - What it is
   -

      - ``port/network/opennmsmodem_port_network.h``
      - The contract, with the complete Doxygen documentation
   -

      - ``port/network/linux/``
      - The port of Linux: non-blocking BSD sockets, the account check (sock_diag, ``/proc/net/tcp``), ``CLOCK_MONOTONIC``
   -

      - ``port/network/windows/``
      - The port of Windows: non-blocking Winsock2 sockets with an exclusive bind, the account check (TCP table, process token)
   -

      - ``port/network/example/``
      - A complete port on an in-memory network, the template to copy for a new platform. It also lets the whole host server run without a socket: ``tests/t_net_example.c`` does that

Select the port at configure time: ``cmake -DOPENNMSMODEM_NETWORK_PORT=example ..``, or ``-DOPENNMSMODEM_NETWORK_PORT_DIR=/path/to/port``
for a port kept outside this tree. :doc:`port/network/README.md </internals/ports/network>` describes the contract and the steps to
write a port.
