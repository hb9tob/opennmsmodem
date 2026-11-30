.. _testing-full-test-plan-full-test-plan-opennmsmodem-against-the-original-vara-hf-and-vara-fm:

Full test plan: opennmsmodem against the original VARA HF and VARA FM
=====================================================================

This plan runs every case of the interoperability bench on every configuration that changes what goes over the air or
the host ports. Everything runs on your machine with your licensed VARA HF and VARA FM under Wine; nothing needs a radio
until section 5.

.. _1-one-command:

.. _testing-full-test-plan-1-one-command:

1. One command
--------------

.. code:: sh

   cd <opennmsmodem source folder>
   WINEPREFIX_VARA=<wine prefix> VARA_CALL=TEST0 OPENNMSMODEM_CALL=TEST0-1 DIGI_CALL=TEST0-9 \
       tests/interop/run_all_tests.sh complete

``complete`` runs, in order: ``deps build unit self full unreg stress latency drive enc``. It takes a
day or more; every stage can also run on its own (``run_all_tests.sh stress latency``), and a stage that failed can be
run again alone. Results go to ``~/opennmsmodem_tests/<date-time>/`` (``OUT=`` to change it): one folder per bench run with
``summary.txt``, ``report.json``, ``junit.xml`` and ``logs/``, and ``summary.txt`` for the whole run.

Settings that matter for this plan (environment, defaults in brackets):

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Variable
      - Meaning
   -

      - ``VARA_REGISTERED`` [``yes``]
      - VARA is licensed for ``VARA_CALL``; the FM ``VIA`` tests from VARA then must pass
   -

      - ``GUI`` [``on``]
      - every opennmsmodem station of every stage runs in its real GUI window, checked after each case (``off``: no windows); ``GUI_SHOTS`` [``all``] chooses the screenshots (``all``, ``fail``, ``none``); ``GUI_DISPLAY`` [``auto``] picks the X display of the windows (``auto``: ``$DISPLAY``, the screen you watch, else a private Xvfb; ``xvfb``; ``current``); needs python3 tkinter
   -

      - ``OPENNMSMODEM_REGISTERED`` [= ``VARA_REGISTERED``]
      - build opennmsmodem with the registered speeds for the main stages (``unreg`` always builds without)
   -

      - ``HF_BWS``, ``FM_MODES`` [``2300``, ``narrow``]
      - bandwidths of the quick stages (``latency``, ``drive``)
   -

      - ``FULL_HF_BWS``, ``FULL_FM_MODES`` [``500,2300,2750``, ``narrow,wide``]
      - bandwidths of ``unreg`` and ``stress``
   -

      - ``STRESS_BULK_SCALE`` [``4``], ``STRESS_CYCLES`` [``20``]
      - size of the stress stage
   -

      - ``LATENCIES`` [``150 300``], ``DRIVES`` [``-20 -1``]
      - audio loopback latencies (ms) and drive levels (dB)
   -

      - ``ENC_HF_SETS``, ``ENC_FM_SETS``
      - VARA ``.ini`` keys that switch its AES link encryption on
   -

      - ``FM_NARROW_SETS`` [``Setup/FM Mode=1``], ``FM_WIDE_SETS`` [``Setup/FM Mode=2``]
      - the ``VARAFM.ini`` keys that switch VARA FM to NARROW and WIDE for every run; the ``FMxxx-PROBE`` case checks that VARA FM links in the mode asked for (if the WIDE probe fails, set WIDE once in the VARA FM settings and copy the ``FM Mode`` value it writes)
   -

      - ``EXTRA_BENCH_ARGS``
      - extra bench options for every run, for example ``--timeout-scale 1.5`` on a slow machine

.. _2-configurations:

.. _testing-full-test-plan-2-configurations:

2. Configurations
-----------------

Each row is one bench run (a folder under ``$OUT``) with VARA on the real clock of the system.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Stage
      - Runs
      - opennmsmodem
      - VARA
      - HF
      - FM
      - What it adds
   -

      - ``unit``
      - —
      - in memory
      - —
      - all
      - all
      - protocol logic, SSID spellings, table files
   -

      - ``self``
      - 1
      - opennmsmodem
      - a second opennmsmodem
      - ``HF_BWS``
      - ``FM_MODES``
      - the bench itself, without Wine
   -

      - ``full``
      - 1
      - registered (if ``OPENNMSMODEM_REGISTERED``)
      - registered
      - 500, 2300, 2750
      - narrow, wide
      - every case, ``--full-matrix --long``, digipeater
   -

      - ``unreg``
      - 1
      - unregistered build
      - registered
      - 500, 2300, 2750
      - narrow, wide
      - speed limit (level 4 HF, 2 FM), no compression from the unregistered caller, FM ``VIA`` refused, ``LINK REGISTERED`` / ``LINK UNREGISTERED``
   -

      - ``stress``
      - 1
      - as ``full``
      - as ``full``
      - 500, 2300, 2750
      - narrow, wide
      - 4× transfers, 20 connect cycles, noise, harsh noise, collisions, idle links
   -

      - ``latency``
      - 1
      - as ``full``
      - as ``full``
      - ``HF_BWS``
      - ``FM_MODES``
      - 150 ms and 300 ms audio paths: turn timing, acknowledgement windows
   -

      - ``drive``
      - 1
      - −20 dB and −1 dB
      - as ``full``
      - ``HF_BWS``
      - ``FM_MODES``
      - weak and near-clipping transmit levels
   -

      - ``enc``
      - 1
      - as ``full``
      - AES on
      - 2300
      - first mode
      - an encrypted VARA never gets a link that carries ciphertext


.. _3-coverage:

.. _testing-full-test-plan-3-coverage:

3. Coverage
-----------

Every protocol feature and the bench cases that check it. Prefixes: ``HF-``, ``HF<bw>-``, ``FMNARROW-``, ``FMWIDE-``. “X” is
opennmsmodem, “V” is VARA; cases with ``-X2V`` / ``-V2X`` or ``-OPENNMSMODEM`` / ``-VARA`` run in both directions.

.. _31-host-interface-no-audio:

.. _testing-full-test-plan-31-host-interface-no-audio:

3.1 Host interface (no audio)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Feature
      - Cases
      - Stages
   -

      - Greeting on attach (``BUSY`` pairs)
      - ``N01``
      - full
   -

      - ``VERSION``
      - ``N02``
      - full
   -

      - Every command, argument form and malformed variant, call-sign grammar, SSID spellings, numeric parsing, over-long line
      - ``N03`` (about 120 lines, answers compared)
      - full
   -

      - ``MYCALL`` and the delayed ``REGISTERED`` / ``ENCRYPTION`` lines
      - ``N04``
      - full
   -

      - Line endings, split and batched commands
      - ``N05``
      - full
   -

      - Second client on each port
      - ``N06``
      - full
   -

      - Data without a link, ``BUFFER``, ``CLEANTXBUFFER``, 64 KiB back-pressure
      - ``N07``, ``N08``
      - full
   -

      - Several KISS clients
      - ``N09``
      - full
   -

      - Detach and re-attach, settings kept
      - ``N10``
      - full
   -

      - ``IAMALIVE`` every 60 s
      - ``N11`` (``--long``)
      - full

.. _32-links:

.. _testing-full-test-plan-32-links:

3.2 Links
~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Feature
      - Cases
      - Stages
   -

      - Connect, both callers, every bandwidth and mode
      - ``X2V``/``V2X`` ``CONNECT``, ``REPORTS``
      - full, unreg, latency, drive
   -

      - Small, bulk and binary transfers, both directions
      - ``SMALL-FWD/REV``, ``BULK-FWD/REV``, ``BINARY-FWD/REV``
      - full, unreg, stress, latency, drive
   -

      - Two-way data, turn changes, reconnect
      - ``BIDIR``, ``BIDIR-CHAT``, ``BIDIR-RECONNECT``
      - full, stress
   -

      - CHAT and non-CHAT idle links
      - ``CHAT-LINKED``, ``NOCHAT-LINKED``, ``B-IDLE``
      - full, stress
   -

      - Disconnect by caller / answerer, abort
      - ``DISC-CALLER``, ``DISC-ANSWERER``, ``B-ABORT-*``
      - full
   -

      - Failed connects (nobody, LISTEN OFF, DISCONNECT / ABORT while calling)
      - ``B-NEGATIVE-*``
      - full
   -

      - Bandwidth mismatch (500 calls 2300, 2300 calls 500, 2750)
      - ``B-BW*``
      - full
   -

      - Second MYCALL, SSID 15
      - ``B-ALIAS``, ``B-ALIAS15``
      - full
   -

      - SSID spellings ``-0N``, ``-16``, ``-17`` on caller and answerer (``-0N`` with an SSID that is neither station’s)
      - ``B-SSID-*``
      - full
   -

      - Commands during a link (CLEANTXBUFFER, MYCALL, LISTEN, CHAT, COMPRESSION, RETRIES, BW)
      - ``B-DURING1..8``
      - full
   -

      - Session types and compression (TEXT, FILES, OFF; registered and unregistered caller)
      - ``B-COMP*``, ``B-<session>``
      - full, unreg
   -

      - Host application crash during a link
      - ``B-HOSTDROP-*``
      - full
   -

      - Connect / disconnect cycles
      - ``B-CYCLES``
      - full, stress
   -

      - Collision (both call at once)
      - ``B-COLLISION``
      - full, stress
   -

      - Noise, heavy noise (no corrupted data)
      - ``B-NOISE-*``, ``B-HARSHNOISE-*``
      - full, stress
   -

      - Registration: speed levels, ``LINK REGISTERED``
      - metrics of every link
      - full against unreg
   -

      - Encryption refused
      - ``ENC-X2V``, ``ENC-V2X``
      - enc

.. _33-connectionless:

.. _testing-full-test-plan-33-connectionless:

3.3 Connectionless
~~~~~~~~~~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Feature
      - Cases
      - Stages
   -

      - CQ frames, every bandwidth, lines compared; a call with a letter suffix
      - ``B-CQ*``, ``B-CQ*-COMPARE``, ``B-CQSFX-*``
      - full
   -

      - KISS frames: APRS kinds, paths, PID, 7-character calls, binary, generic data of every length, burst, control frames
      - ``K-X2V-*``, ``K-V2X-*``, ``K-*-BURST``, ``K-*-CONTROL``, ``K-SYMMETRY``
      - full
   -

      - Generic data with and without the 0x14 byte in the last fragment
      - ``K-X2V-GENERIC-200-NO14``, ``-280-NO14``, ``-160-WITH14``
      - full
   -

      - Short generic data before and after a long multi-fragment frame
      - ``K-X2V-GENERIC-SHORT-FIRST``, ``-3-TEXT-FIRST``, ``-SHORT``, ``-3-TEXT``
      - full
   -

      - Channel access (DCD)
      - ``K-DCD``
      - full, stress
   -

      - FM digipeater, one and two hops, registered rule
      - ``DIGI-*``
      - full

.. _4-reading-the-results:

.. _testing-full-test-plan-4-reading-the-results:

4. Reading the results
----------------------

-  ``summary.txt`` of the whole run: one line per bench run with PASS / FAIL / NOT-RUN.
-  ``<run>/summary.txt``: every case with its result, then the details of every FAIL, WARN and SKIP.
-  ``<run>/logs/``: the host transcripts of both modems, VARA’s log and, with ``EXTRA_BENCH_ARGS="--record-audio"`` or
   ``--record-unproto``, the audio.
-  A SKIP names its reason (KISS port of VARA closed, a registered caller needed). Fix the setting
   and run the stage again rather than reading a SKIP as a pass.
-  A failure with the note ``INCONCLUSIVE: …`` came after the bench found a modem that no longer answers (VARA hung under
   Wine): run the stage again.
-  Expected results today: the short generic KISS frames sent to VARA after ``generic-opaque`` (``K-X2V-GENERIC-SHORT``,
   ``-1/2/3-*``) may fail; ``B-SSID-CALLER0N-VARA`` and ``-CALLER16-VARA`` show whether VARA takes the answerer’s second
   spelling; ``B-COMP2-VARA`` with a 150 or 300 ms audio path may fail.
   Everything else should pass.
-  ``run_all_tests.sh open`` re-runs only these cases (``OPEN_SELF``, ``OPEN_LEGACY``).
-  To report a failure, send ``<run>/summary.txt`` and the files of ``<run>/logs/`` named in its details.

.. _5-by-hand:

.. _testing-full-test-plan-5-by-hand:

5. By hand
----------

The bench cannot drive these; check them once per release.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Check
      - How
   -

      - FM ping and autotune
      - From the VARA FM window, ping and autotune opennmsmodem (FM narrow and wide); VARA must show the S/N, VU and the best drive step opennmsmodem answers
   -

      - Host programs
      - Pat (Linux), Winlink Express and VarAC (in the same Wine prefix): point each at opennmsmodem’s ports, make a connect to the VARA instance, send and receive a message or a chat, disconnect. Watch for any program that rejects a line opennmsmodem sends
   -

      - Real radios
      - One HF pair and one FM pair, opennmsmodem on one station and VARA on the other: a connect at each bandwidth, a Winlink message, a KISS APRS beacon, the CW ID after a disconnect
   -

      - Older VARA versions
      - If you have VARA HF before 4.9.0 or VARA FM before 4.4.0, run ``legacy`` with ``VARA_HF_DIR`` / ``VARA_FM_DIR`` pointing at them

Not covered, because opennmsmodem does not implement them yet: AES link encryption (only the refusal is tested) and the
VARA FM scan port.
