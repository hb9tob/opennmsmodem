.. _readme-3-how-it-works-the-big-picture:

How it works (the big picture)
==============================

.. figure:: /_images/diagram_architecture.svg
   :class: diagram
   :width: 100%
   :alt: Block diagram of opennmsmodem: audio backends, station, HF and FM transmitters and receivers, TNC and host servers, with the radio on one side and the client programs on the other.

   Architecture of opennmsmodem: the audio side on the left, the station and the physical layer in the middle, and the
   host servers on the network ports that the client programs use.

.. _readme-the-life-of-a-byte-transmit:

The life of a byte (transmit)
-----------------------------

1. Your application writes bytes to the **data port** (8301).
2. The **ARQ session** splits them into frames sized for the current *speed level*, optionally compresses them, and adds
   sequence and control information.
3. The **physical layer** adds a CRC-16, whitens the bits, encodes them with the turbo code, interleaves them and maps them to
   symbols (FSK / PSK / OFDM-QAM).
4. The **transmit scheduler** renders the audio, keys the transmitter (VOX), inserts the configured latency and queues the
   burst on the audio sink.
5. When the burst has left the antenna, the receiver un-mutes and listens for the answer.

.. _readme-the-life-of-a-byte-receive:

The life of a byte (receive)
----------------------------

1. The audio source delivers a **10 ms block** (480 samples at 48 kHz).
2. The receiver brings the audio down to a complex baseband (**3 kHz for HF**, **6 kHz for FM**), detects control frames and
   data frames, tracks frequency (AFC) and equalises with pilots.
3. Soft decisions (LLRs) go to the **turbo decoder**; decoding stops early as soon as the CRC checks.
4. The ARQ session acknowledges good frames, asks for repeats of lost ones, re-orders data, decompresses it, and hands it to the
   **TNC**, which writes it to the data port.

.. _readme-time:

Time
----

Everything inside the modem is counted in **samples at 48 kHz** (``opennmsmodem_time``), never in wall-clock time, so the logic is
deterministic and testable (the tests wire two stations together in memory with no audio device at all).
