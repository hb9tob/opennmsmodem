.. _opennmsmodem--vara-interoperability-bench:

.. _testing-interop-reference-opennmsmodem--vara-interoperability-bench:

opennmsmodem ↔ VARA interoperability bench
==========================================

``opennmsmodem_vara_interop.py`` checks that opennmsmodem and the original **VARA HF** (``VARA.exe``) and **VARA FM** (``VARAFM.exe``) agree
on the host interface and understand each other on the air. Both modems run on the same Linux PC: VARA under Wine,
opennmsmodem natively, joined by virtual audio cables in PulseAudio or PipeWire. The bench is the host application of both
modems at once. It sends every command to both and compares the answers, links them in both directions, moves data,
sends KISS frames, injects noise, and writes a report.

The run is unattended. The bench builds opennmsmodem (or uses a given binary), creates the audio devices, starts a private X
display when there is none, starts VARA HF and then VARA FM under Wine, routes their sound, runs the suites, and
afterwards stops everything, restores the VARA ``.ini`` files and the default audio devices.

.. warning::

   Nothing is transmitted on a radio: all audio stays inside virtual devices. While VARA runs, the default sink and
   source of the desktop point at the bench devices (restored at the end), so other programs are silent meanwhile.

--------------

.. _testing-interop-reference-contents:

Contents
--------

-  :ref:`Requirements <testing-interop-reference-requirements>`
-  :ref:`Quick start <testing-interop-reference-quick-start>`
-  :ref:`Step by step on your own Wine installation <testing-interop-reference-step-by-step-on-your-own-wine-installation>`
-  :ref:`Options <testing-interop-reference-options>`
-  :ref:`Audio topology <testing-interop-reference-audio-topology>`
-  :ref:`How VARA is started and routed <testing-interop-reference-how-vara-is-started-and-routed>`
-  :ref:`Suites and tests <testing-interop-reference-suites-and-tests>`
-  :ref:`Compatibility run: every mode, every speed (–compat) <testing-interop-reference-compatibility-run-every-mode-every-speed---compat>`
-  :ref:`The GUI in every test <testing-interop-reference-the-gui-in-every-test>`
-  :ref:`Console output <testing-interop-reference-console-output>`
-  :ref:`Reading the results <testing-interop-reference-reading-the-results>`
-  :ref:`Self-test without Wine (–peer opennmsmodem) <testing-interop-reference-self-test-without-wine---peer-opennmsmodem>`
-  :ref:`Comparing with xara (–subject xara, –peer xara) <testing-interop-reference-comparing-with-xara---subject-xara---peer-xara>`
-  :ref:`Troubleshooting <testing-interop-reference-troubleshooting>`
-  :ref:`License and origin <testing-interop-reference-license-and-origin>`

--------------

.. _testing-interop-reference-requirements:

Requirements
------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Need
      - Fedora
      - Debian / Ubuntu
   -

      - Python 3.8 or later (standard library only)
      - ``python3``
      - ``python3``
   -

      - ``pactl``, ``parec``, ``pacat`` (they also drive PipeWire)
      - ``pulseaudio-utils``
      - ``pulseaudio-utils``
   -

      - Sound server: PipeWire with ``pipewire-pulseaudio``, or PulseAudio
      - default desktop
      - default desktop
   -

      - Wine with VARA HF and VARA FM installed in one prefix
      - ``wine``
      - ``wine``
   -

      - ``Xvfb`` when no X display is available (headless, SSH, cron)
      - ``xorg-x11-server-Xvfb``
      - ``xvfb``
   -

      - Building opennmsmodem: CMake, a C compiler, libpulse headers
      - see the :doc:`main README </index>`
      -
   -

      - ``tkinter`` (``python3-tkinter`` / ``python3-tk``): every opennmsmodem of the bench runs in its GUI window, on your screen (``$DISPLAY``); ``Xvfb`` only when there is no ``$DISPLAY``; ``--gui off`` runs without (optional: ``customtkinter``)
      - ``python3-tkinter``
      - ``python3-tk``
   -

      - Optional: ``xdotool`` (dismisses VARA message boxes), ImageMagick ``import`` (screenshot when VARA fails to start)
      - ``xdotool ImageMagick``
      - ``xdotool imagemagick``

opennmsmodem must be built with the PulseAudio backend (``--audio pulse``). The bench builds it with ``-DOPENNMSMODEM_PULSE=ON`` unless
you pass ``--opennmsmodem-bin``.

VARA HF and VARA FM must have been started at least once under Wine, so that their ``.ini`` files exist. For a
registered VARA, give its licensed call with ``--vara-call``. Unregistered VARA (and opennmsmodem built without
``OPENNMSMODEM_REGISTERED``) is limited to low speed levels. The default transfer sizes assume that; with registered modems,
raise ``--bulk-scale``.

--------------

.. _testing-interop-reference-quick-start:

Quick start
-----------

.. code:: sh

   python3 tests/interop/opennmsmodem_vara_interop.py \
       --wine-prefix ~/.wine-vara \
       --vara-hf-dir 'C:\VARA' \
       --vara-fm-dir 'C:\VARA FM' \
       --vara-call TEST0 --opennmsmodem-call TEST0-1 --digi-call TEST0-9

The two VARA folders can be Linux paths (``~/.wine-vara/drive_c/VARA``) or Windows paths inside the prefix. The run
takes from one to several hours (HF at 500 Hz is slow). For a first check:

.. code:: sh

   python3 tests/interop/opennmsmodem_vara_interop.py --wine-prefix ~/.wine-vara --vara-hf-dir 'C:\VARA' \
       --vara-fm-dir 'C:\VARA FM' --quick --hf-bws 2300 --fm-modes narrow

The exit status is 0 when no test failed, 1 when a test failed, 2 on bad options, and 3 when the bench itself could
not run (missing program, VARA did not start, audio cannot be routed).

--------------

.. _testing-interop-reference-step-by-step-on-your-own-wine-installation:

Step by step on your own Wine installation
------------------------------------------

.. _testing-interop-reference-all-tests-with-one-script:

All tests with one script
~~~~~~~~~~~~~~~~~~~~~~~~~

``run_all_tests.sh`` runs everything below in order and writes one summary. Set your prefix, folders and calls, then run it:

.. code:: sh

   export WINEPREFIX_VARA=~/.wine-vara VARA_HF_DIR='C:\VARA' VARA_FM_DIR='C:\VARA FM'
   export VARA_CALL=TEST0 OPENNMSMODEM_CALL=TEST0-1 DIGI_CALL=TEST0-9
   tests/interop/run_all_tests.sh            # deps build unit dat self legacy
   tests/interop/run_all_tests.sh full       # every bandwidth and FM mode, digipeater (hours)
   tests/interop/run_all_tests.sh enc        # encryption tests (ENC_HF_SETS / ENC_FM_SETS: the VARA .ini keys)

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Stage
      - What runs
   -

      - ``deps``
      - checks the programs, the sound server and the Wine prefix
   -

      - ``build``
      - builds opennmsmodem with PulseAudio (``WERROR=ON`` in the environment makes warnings errors)
   -

      - ``unit``
      - every CTest unit and CLI test, and the GUI tests
   -

      - ``self``
      - the bench with a second opennmsmodem in the VARA role (no Wine)
   -

      - ``xara-vara``, ``xara-peer``
      - the open legacy cases with xara in opennmsmodem’s place against VARA, or in VARA’s place against opennmsmodem (``XARA_BIN``)
   -

      - ``legacy``
      - the quick bench against your Wine VARA HF and FM
   -

      - ``full``, ``enc``
      - ``--full-test``, and the encryption tests
   -

      - ``open`` (``open-self``, ``open-legacy``)
      - only the cases still being worked on: the self-test cases matched by ``OPEN_SELF``, and the cases against VARA matched by ``OPEN_LEGACY`` (regular expressions, as with ``--only``; by default all three cover the SSID spellings, short generic KISS frames, DCD, the command battery, CQ frames, LISTEN during a link, noise, WINLINK compression, the digipeater refusal, the FM mode probe and AUD00)
   -

      - ``unreg``
      - a second build without the registered speeds (``$BUILD-unreg``) against VARA, every HF bandwidth and both FM modes (``FULL_HF_BWS``, ``FULL_FM_MODES``): speed limits, compression, FM ``VIA`` links refused
   -

      - ``stress``
      - transfers scaled by ``STRESS_BULK_SCALE`` (default 4), ``STRESS_CYCLES`` (default 20) connect cycles, noise, collisions and idle links, every bandwidth and mode; ``STRESS_ONLY`` is a regular expression that restricts the cases; a transfer case needs the link of its ``CONNECT`` case, so keep ``CONNECT`` in the expression (for example \`STRESS_ONLY=’(CONNECT
   -

      - ``latency``
      - the quick bench with audio loopbacks of ``LATENCIES`` ms (default ``150 300``)
   -

      - ``drive``
      - the quick bench with opennmsmodem drive levels of ``DRIVES`` dB (default ``-20 -1``)
   -

      - ``complete``
      - ``deps build unit self full unreg stress latency drive enc``: every case on every configuration (a day or more); see ``FULL_TEST_PLAN.md``

``open`` is the stage for working on what does not pass yet: it leaves out the cases that already work (about 60 to 70
cases instead of about 300). ``OPEN_LEGACY`` can be set from the environment to narrow it further, for
example ``OPEN_LEGACY='^FMNARROW-K-.*$' tests/interop/run_all_tests.sh build open-legacy``. Run ``legacy``
again before a release, to check that nothing that worked has stopped working.

Other settings (environment): ``VARA_REGISTERED=yes|no``, ``OPENNMSMODEM_REGISTERED=yes|no`` (default: the same as
``VARA_REGISTERED``, so that opennmsmodem is built and run with the registered speeds when VARA is registered and both are
compared like for like), ``HF_BWS``, ``FM_MODES``, ``FM_NARROW_SETS`` and ``FM_WIDE_SETS``
(the ``VARAFM.ini`` keys that select each FM mode, passed as ``--fm-narrow-ini-set`` / ``--fm-wide-ini-set``; defaults
``Setup/FM Mode=1`` and ``Setup/FM Mode=2``; VARA FM writes ``FM Mode=1`` for NARROW and ``FM Mode=2`` for WIDE; if the WIDE probe fails anyway set VARA FM
to WIDE once in its settings and copy the value it writes; empty: VARA FM runs in the mode it was left in),
``EXTRA_BENCH_ARGS``, ``CMAKE_ARGS``, ``BUILD``, ``OUT`` (default ``~/opennmsmodem_tests/<date-time>``). The exit status is 0 when
every stage passed. Each bench stage leaves its ``summary.txt``, ``report.json``, ``junit.xml`` and ``logs/`` under ``$OUT/<stage>/``.

.. _testing-interop-reference-the-same-steps-by-hand:

The same steps by hand
~~~~~~~~~~~~~~~~~~~~~~

These steps check, with your licensed VARA HF and VARA FM under Wine, that opennmsmodem talks to them on the network side
and on the air. Nothing is
transmitted: the audio goes through virtual devices. The example uses a prefix ``~/.wine-vara`` with VARA HF in
``C:\VARA`` and VARA FM in ``C:\VARA FM``. Change the paths and calls to yours; ``--vara-call`` must be the call VARA is
licensed for.

1. **Install the tools** (Fedora shown; Debian/Ubuntu names in :ref:`Requirements <testing-interop-reference-requirements>`):

   .. code:: sh

      sudo dnf install python3 pulseaudio-utils wine xorg-x11-server-Xvfb xdotool \
           gcc cmake zlib-devel pulseaudio-libs-devel

2. **Start each VARA once by hand** (``WINEPREFIX=~/.wine-vara wine 'C:\VARA\VARA.exe'``, then the same for
   ``C:\VARA FM\VARAFM.exe``) and close it, so that ``VARA.ini`` and ``VARAFM.ini`` exist. Leave link encryption off.

3. **Build opennmsmodem** with the PulseAudio backend. It needs no file from VARA:

   .. code:: sh

      cmake -S . -B build -DOPENNMSMODEM_PULSE=ON && cmake --build build -j4
      (cd build && ctest --output-on-failure)

4. **Quick check**:

   .. code:: sh

      python3 tests/interop/opennmsmodem_vara_interop.py --wine-prefix ~/.wine-vara \
          --vara-hf-dir 'C:\VARA' --vara-fm-dir 'C:\VARA FM' \
          --vara-call TEST0 --opennmsmodem-call TEST0-1 --digi-call TEST0-9 \
          --quick --hf-bws 2300 --fm-modes narrow --out ~/interop/legacy

5. **Full test** (hours, unattended; every bandwidth, both FM modes, digipeater):

   .. code:: sh

      python3 tests/interop/opennmsmodem_vara_interop.py --wine-prefix ~/.wine-vara \
          --vara-hf-dir 'C:\VARA' --vara-fm-dir 'C:\VARA FM' \
          --vara-call TEST0 --opennmsmodem-call TEST0-1 --digi-call TEST0-9 \
          --vara-registered --full-test --out ~/interop/full

   Leave out ``--vara-registered`` if your VARA FM is not registered. ``~/interop/full/summary_full_test.txt`` gives the
   result; every FAIL is described in ``<pass>/summary.txt`` with the transcripts in ``<pass>/logs/``.

6. **Encryption (optional).** Give the ``.ini`` keys that make your VARA request an encrypted link (look them up in your
   ``VARA.ini`` / ``VARAFM.ini`` after enabling encryption in the VARA setup window). The ``HF2300-ENC-*`` and
   ``FMNARROW-ENC-*`` tests then run, and check that opennmsmodem never carries an encrypted link:

   .. code:: sh

      python3 tests/interop/opennmsmodem_vara_interop.py --wine-prefix ~/.wine-vara \
          --vara-hf-dir 'C:\VARA' --vara-fm-dir 'C:\VARA FM' \
          --vara-call TEST0 --opennmsmodem-call TEST0-1 --digi-call TEST0-9 \
          --quick --hf-bws 2300 --fm-modes narrow --no-digi --only 'SETUP|ENC' --out ~/interop/enc \
          --hf-enc-ini-set 'Setup/Encryption=1' --hf-enc-ini-set 'Setup/Password encryption=0123456789ABCDEF' \
          --fm-enc-ini-set 'Setup/Encryption=1' --fm-enc-ini-set 'Setup/Password encryption=0123456789ABCDEF'

   The key names above are the ones VARA reads (``[Setup]`` ``Encryption``, ``Password encryption``); the values are an
   example. A WARN saying that VARA reported neither ``ENCRYPTED LINK`` nor ``UNENCRYPTED LINK`` means the keys did not
   switch encryption on.

7. **FM ping and autotune (by hand).** These are started from the VARA FM window, so the bench cannot start them. Run a
   opennmsmodem FM station on the bench devices, or on a real radio pair with a dummy load, with ``LISTEN ON``. In VARA FM
   use *Ping* (and then *Autotune*) to the opennmsmodem call. VARA FM must show ``Ping response from <call> S/N: …`` and an
   autotune verdict; opennmsmodem’s log shows ``ping received from …`` / ``autotune n/10 received from …``..

--------------

.. _testing-interop-reference-options:

Options
-------

``--help`` lists every option with its default. The main ones:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Meaning
   -

      - ``--wine-prefix DIR``
      - main Wine directory (``WINEPREFIX``) holding VARA HF and VARA FM; default ``$WINEPREFIX`` or ``~/.wine``
   -

      - ``--wine PATH``, ``--wineserver PATH``
      - Wine programs (default ``wine`` on ``PATH``, ``wineserver`` next to it)
   -

      - ``--vara-hf-dir DIR``, ``--vara-fm-dir DIR``
      - the VARA HF and VARA FM folders (required for their suites)
   -

      - ``--vara-hf-exe``, ``--vara-fm-exe``
      - program files (default ``VARA.exe``, ``VARAFM.exe``)
   -

      - ``--vara-hf-port``, ``--vara-fm-port``, ``--vara-*-kiss-port``
      - VARA’s ports (default 8300 and 8100); written into the ``.ini`` when it has a matching key
   -

      - ``--opennmsmodem-bin PATH`` / ``--opennmsmodem-src DIR``
      - opennmsmodem to test, or the source tree to build it from (default: this repository)
   -

      - ``--opennmsmodem-cmake-args``
      - extra CMake arguments for that build, e.g. ``-DOPENNMSMODEM_REGISTERED=ON``
   -

      - ``--opennmsmodem-port``, ``--opennmsmodem-kiss-port``
      - opennmsmodem’s ports (default 18300 and 18100, so they never clash with VARA’s)
   -

      - ``--gui on|off``, ``--gui-display auto|xvfb|current``, ``--gui-dir DIR``, ``--gui-shots all|fail|none``
      - the GUI windows (default on, see :ref:`The GUI in every test <testing-interop-reference-the-gui-in-every-test>`); ``--gui-display`` is the X display they show on (default ``auto``: ``$DISPLAY``, the screen you watch; a private Xvfb when it is not set); ``--gui-dir`` defaults to ``gui/`` of the sources
   -

      - ``--opennmsmodem-call``, ``--vara-call``, ``--digi-call``
      - the three calls (they must differ)
   -

      - ``--vara-registered``
      - VARA is registered: its FM VIA links must then work
   -

      - ``--opennmsmodem-registered``
      - builds opennmsmodem with ``OPENNMSMODEM_REGISTERED=ON`` and runs it with ``--registered`` (registered speeds; needed for opennmsmodem to call VIA a digipeater)
   -

      - ``--suites hf,fm``
      - suites to run
   -

      - ``--hf-bws 500,2300,2750``, ``--fm-modes narrow,wide``
      - the HF bandwidths and FM modes of the transfer matrix
   -

      - ``--quick``
      - smaller transfers, fewer compression and bandwidth variants
   -

      - ``--long``
      - adds the long tests: IAMALIVE (130 s), idle links (150 s)
   -

      - ``--full-matrix``
      - runs the extra tests for every HF bandwidth and FM mode, not only 2300 Hz and the first FM mode
   -

      - ``--no-digi``
      - leaves out the FM digipeater tests (three stations)
   -

      - ``--only REGEX``, ``--skip REGEX``
      - selects tests by id (e.g. ``--only 'HF2300-X2V'``, ``--skip 'NOISE'``)
   -

      - ``--fail-fast``
      - skips the remaining tests after the first failure
   -

      - ``--timeout-scale F``, ``--bulk-scale F``
      - scale all timeouts / all bulk transfer sizes
   -

      - ``--noise-dbfs``, ``--harsh-noise-dbfs``
      - noise levels of the noise tests (RMS over the 48 kHz band)
   -

      - ``--hf-ini-set``, ``--fm-ini-set`` ``SECTION/KEY=VALUE``
      - sets keys of ``VARA.ini`` / ``VARAFM.ini`` before the start (repeatable)
   -

      - ``--fm-narrow-ini-set``, ``--fm-wide-ini-set``
      - the ``VARAFM.ini`` keys that switch VARA FM to NARROW / WIDE, so the bench can test both modes
   -

      - ``--no-ini-autopatch``, ``--dump-ini``
      - leave the sound card and port keys alone / print the ``.ini`` files to the log
   -

      - ``--display auto|xvfb|current``
      - X display for Wine: ``auto`` uses ``$DISPLAY``, otherwise starts Xvfb
   -

      - ``--kill-existing``
      - stops the Wine programs of the prefix when VARA’s port is already taken
   -

      - ``--verbosity 0-3``, ``-q``
      - console detail, see :ref:`Console output <testing-interop-reference-console-output>` (default 3; ``-q`` = 0)
   -

      - ``--color auto|always|never``
      - coloured results on the console (``auto``: only on a terminal, not with ``NO_COLOR``)
   -

      - ``--record-audio``
      - records opennmsmodem’s receive and transmit audio to WAV files in the log folder
   -

      - ``--record-unproto``
      - records only the KISS frames’ bursts, one short WAV file per case (see the KISS tests)
   -

      - ``--record-unproto-rate HZ``
      - sample rate of those files: 12000 (default), 24000 or 48000
   -

      - ``--hf-enc-ini-set``, ``--fm-enc-ini-set`` ``SECTION/KEY=VALUE``
      - ``.ini`` keys that switch VARA’s link encryption on; given, the ``-ENC-`` tests run (repeatable)
   -

      - ``--full-test`` (or ``--full_test``)
      - unattended complete run, see :ref:`Full test <testing-interop-reference-full-test>`: the whole bench with every suite, bandwidth, mode and extra test
   -

      - ``--peer opennmsmodem``
      - self-test: a second opennmsmodem plays the VARA role, no Wine needed
   -

      - ``--peer xara``, ``--subject xara``
      - xara in VARA’s or in opennmsmodem’s place (see :ref:`Comparing with xara <testing-interop-reference-comparing-with-xara---subject-xara---peer-xara>`); ``--xara-bin PATH``, ``--xara-arg ARGS``
   -

      - ``--out DIR``
      - result folder (default ``interop_results/<date-time>``)
   -

      - ``--opennmsmodem-build-dir DIR``
      - build folder of opennmsmodem (default: inside the result folder)
   -

      - ``--opennmsmodem-drive-db N``
      - opennmsmodem drive level (default −5)
   -

      - ``--opennmsmodem-arg ARGS``
      - extra opennmsmodem arguments (repeatable)
   -

      - ``--digi-port``, ``--digi-kiss-port``
      - command and KISS ports of the opennmsmodem digipeater (default 28300 and 28100)
   -

      - ``--retries N``
      - ``RETRIES`` set on both modems (default 10)
   -

      - ``--vara-settle S``
      - seconds to wait after VARA opened its port (default 3)
   -

      - ``--winedebug VALUE``, ``--xvfb PROGRAM``
      - ``WINEDEBUG`` for VARA (default ``-all``) and the Xvfb program
   -

      - ``--dialog-class-re REGEX``, ``--no-dismiss-dialogs``
      - window class of the VARA dialogs that are dismissed (POSIX extended regex as ``xdotool`` reads it) / leave the dialogs alone
   -

      - ``--idle-gap S``, ``--net-quiet S``, ``--loopback-ms MS``
      - silence between tests (default 2 s), silence that ends the answer to a command (default 0.6 s; opennmsmodem’s GUI lines ``METER``, ``SPECTRUM``, ``TXSPECTRUM``, ``CONST``, ``TXCONST`` and ``IND`` do not break it), latency of the audio loopbacks (default 40 ms)
   -

      - ``--version``
      - print the version of the bench and exit

--------------

.. _testing-interop-reference-vara-clock:

VARA clock
----------

The bench always starts the Wine VARA programs on the real clock of the system. A clock-faking preload (``LD_PRELOAD`` with
``libfaketime``, ``FAKETIME``) inherited from the calling shell is removed from the environment of the Wine programs.

--------------

.. _testing-interop-reference-full-test:

Full test
---------

``--full-test`` runs everything with nobody at the keyboard:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Pass
      - VARA clock
      - Results
   -

      - 1
      - real clock of the system
      - ``<out>/run/``

The pass is a complete bench run (its own ``bench.log``, ``report.json``, ``junit.xml``, ``summary.txt``) with ``--suites hf,fm``,
``--hf-bws 500,2300,2750``, ``--fm-modes narrow,wide``, ``--full-matrix``, ``--long`` and the digipeater tests; ``--quick``, ``--only``,
``--skip`` and ``--no-digi`` cannot be combined with it. A pass that cannot run exits with status 3.
At the end ``<out>/summary_full_test.txt`` gives the result and the exit status: 3 when the pass
could not run, otherwise 1 when any test failed, otherwise 0. Add ``--opennmsmodem-registered`` and ``--vara-registered`` (with registered VARAs) so the FM VIA
tests run instead of being skipped. A full test takes hours.

--------------

.. _testing-interop-reference-full-test-against-the-real-vara-hf-and-vara-fm:

Full test against the real VARA HF and VARA FM
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

``tests/run_wine_vara_full.sh --vara-call CALL --wine-prefix DIR [PHASE ...]`` runs the whole
matrix with the original VARA HF and VARA FM under Wine as the only peer; no phase runs opennmsmodem against another
opennmsmodem, and the unit tests that do (``t_link``) are skipped. The phases, in order: ``build`` (build with warnings as
errors, CTest, GUI tests), ``main`` (every case: HF 500/2300/2750 Hz and FM narrow/wide, network and on
air), ``unreg`` (unregistered build),
``enc`` (VARA with encryption), ``robust`` (stress,
latency, weak and near-clipping drive). ``quick`` runs the build and the quick
bench (about an hour) and ``compat`` the compatibility run of every mode and speed (see below). The call VARA is licensed for is always passed (``--vara-call`` or ``VARA_CALL``).
Every station shows in its GUI window; results are in ``~/opennmsmodem_tests/matrix-<date>/MATRIX.txt``.

.. _testing-interop-reference-audio-topology:

Audio topology
--------------

Every station *S* (``opennmsmodem``, ``vara``, and ``digi`` in the digipeater tests) gets three devices:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Device
      - Kind
      - Used by
   -

      - ``xit_S_tx`` (“XIT S OUT”)
      - null sink
      - S transmits into it
   -

      - ``xit_S_rx`` (“XIT S MIX”)
      - null sink
      - what S hears: loopbacks from the stations it can hear, plus injected noise
   -

      - ``xit_S_in`` (“XIT S IN”)
      - remapped source of ``xit_S_rx.monitor``
      - VARA records from it (Wine lists it as a microphone); opennmsmodem records from ``xit_S_rx.monitor``

A ``module-loopback`` copies ``xit_A_tx.monitor`` into ``xit_B_rx`` for every pair where B hears A. Two-station suites link
opennmsmodem and VARA both ways. The digipeater suite links each of them only with the digipeater, so a link can only work
through it (``NODIRECT`` checks this). A station never hears itself. The devices are mono, 16-bit, 48 kHz. Modules
left behind by an interrupted run (names starting with ``xit_``) are removed at the next start.

--------------

.. _testing-interop-reference-how-vara-is-started-and-routed:

How VARA is started and routed
------------------------------

1. The ``.ini`` file next to the program (``VARA.ini``, ``VARAFM.ini``) is saved to the log folder and restored at the end,
   also after a failure or Ctrl-C.
2. Unless ``--no-ini-autopatch`` is given, keys that name the input or output sound device are set to “XIT VARA IN” /
   “XIT VARA OUT”, and keys that name the TCP command or KISS port are set to the bench’s ports. Every change is
   logged. ``--hf-ini-set`` / ``--fm-ini-set`` set any other key.
3. While VARA runs, the default sink and source are the bench devices, and ``PULSE_SINK`` / ``PULSE_SOURCE`` name them,
   so VARA’s default sound card is the bench cable.
4. A stream router checks the audio streams twice a second. A stream from a Wine program (``--stream-binary-re``) on
   another device is moved to the bench devices. This covers a VARA that keeps a device name of its own.
5. VARA starts with ``WINEPREFIX``, ``WINEDEBUG=-all`` and the chosen ``DISPLAY`` (a private Xvfb when there is no
   display). With ``xdotool`` installed, small dialog windows of VARA (message boxes) are closed with Return, so a
   warning cannot stop the run. If the command port does not open within ``--vara-start-timeout``, the bench saves a
   screenshot of the display (with ImageMagick) and stops with status 3.
6. After its suite, VARA is stopped (process group SIGTERM, then SIGKILL) and ``wineserver -k`` ends the Wine session
   of the prefix (``--no-kill-wineserver`` keeps it).
   If VARA ends at once during start-up (a Wine process of an earlier run still alive in the prefix), the bench stops the
   Wine programs of the prefix and starts it once more before it reports the failure.

VARA FM’s narrow/wide setting is not a host command. Without ``--fm-narrow-ini-set`` / ``--fm-wide-ini-set``, each FM
mode starts with a probe link (``FMNARROW-PROBE``, ``FMWIDE-PROBE``). The mode VARA FM is not set to fails its probe, and
its tests are skipped with a hint. With the assignments, the bench restarts VARA FM in each mode. Use ``--dump-ini`` to
find the key.

--------------

.. _testing-interop-reference-suites-and-tests:

Suites and tests
----------------

Test ids are ``<suite>-<test>``: ``HF-`` for network tests of the HF pair, ``HF2300-`` for on-air tests at 2300 Hz,
``FMNARROW-`` / ``FMWIDE-`` for FM. In on-air ids, ``X2V`` means opennmsmodem calls VARA, and ``V2X`` means VARA calls opennmsmodem.
``-OPENNMSMODEM`` / ``-VARA`` name the station that plays the role being tested. A ``-COMPARE`` test checks that opennmsmodem and VARA,
in the same role, gave the same lines.

.. _testing-interop-reference-network-side-n-both-modems-idle-answers-compared:

Network side (``N``): both modems idle, answers compared
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Test
      - Checks
   -

      - ``N01``
      - lines sent to a newly attached host
   -

      - ``N02``
      - ``VERSION``: the answers must be equal (opennmsmodem answers ``VERSION VARA HF v4.9.3`` / ``VERSION VARA FM v4.4.3``; for another VARA version pass ``--opennmsmodem-arg '--emulate-version X'``)
   -

      - ``N03``
      - 133 commands sent to both modems at once, every answer compared (both are given the same call: the base of their own calls, so VARA’s and opennmsmodem’s answers to ``MYCALL {SELF}-T`` and the like concern the same text): every command and its argument forms, letter case, spaces, empty lines, unknown commands, invalid calls and SSIDs, five / six MYCALLs, RETRIES and DRIVELEVEL boundaries and VB number forms (``&H``, ``2.5``, ``1E1``), ``TUNE ?`` after each drive level, malformed CONNECT / VIA / CQFRAME, an over-long line, SSID spellings that share one on-air code (``MYCALL {SELF}-01``, ``MYCALL {SELF}-16 {SELF}-19``) and the SSID rule of CQFRAME (``CQFRAME {SELF}-T``, ``-R``, ``-X``, ``-L``, ``-1``, ``-9``, ``-10``, ``-15``, ``-16``, ``-17``, ``-01``, ``-02``, ``-18``, ``-19`` with ``2300``, and the refused ``-20`` and ``-00``). After each CQFRAME the bench waits until each modem that took it has sent its frame, so a late answer cannot move into the next row. The full table is saved to ``<suite>net_commands.json``
   -

      - ``N04``
      - MYCALL and the REGISTERED / ENCRYPTION lines that follow it
   -

      - ``N05``
      - TCP framing: a command split over two segments, several commands in one segment, LF, CR LF and LF CR line ends
   -

      - ``N06``
      - a second client on the command port and on the data port (VARA does not listen while a host is attached, so the connection is refused) while the first stays served
   -

      - ``N07``
      - data written without a link, the BUFFER lines, CLEANTXBUFFER (IAMALIVE, sent every minute whatever the command, is left out)
   -

      - ``N08``
      - 64 KiB written without a link: last BUFFER, CLEANTXBUFFER answer, BUFFER after it
   -

      - ``N09``
      - three clients on the KISS port
   -

      - ``N10``
      - the host detaches and re-attaches: lines, state kept (``TUNE ?``)
   -

      - ``N11``
      - IAMALIVE lines over 130 s: 2 or 3 per modem, 60 s apart (``--long``)

.. _testing-interop-reference-audio-path-aud:

Audio path (``AUD``)
~~~~~~~~~~~~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Test
      - Checks
   -

      - ``AUD00``
      - VARA’s playback and capture streams exist and are on the bench devices. The streams are looked for during 8 s; one not seen is a WARN, since ``AUD02`` … ``AUD04`` and ``AUD-CAPTURE`` decide whether VARA hears and is heard
   -

      - ``AUD01``, ``AUD02``
      - opennmsmodem’s transmission reaches VARA’s capture device, and VARA’s reaches opennmsmodem’s (level above ``--min-level-dbfs``). If either fails, the on-air tests of the suite are skipped. They run whatever ``--only`` says (a ``--skip`` that names them still skips them): VARA hears nothing (``MISSING SOUNDCARD``) until it has transmitted once, and ``AUD02`` is where it first keys
   -

      - ``AUD-CAPTURE``
      - recorded only when VARA still reports ``MISSING SOUNDCARD`` after ``AUD01`` / ``AUD02``: it does not hear the bench, so the on-air tests of the suite are skipped instead of failing one by one
   -

      - ``AUD03``, ``AUD04``
      - each modem reports BUSY ON while the other transmits and BUSY OFF afterwards
   -

      - ``AUD05``
      - TUNE / TUNE OFF lines of both modems

The audio tests key the modem with ``TUNE`` at its own drive level (``TUNE ?``), or with a CQFRAME when the modem refuses
TUNE.

.. _testing-interop-reference-on-air-transfer-matrix-every-hf-bandwidth-and-fm-mode-both-callers:

On-air transfer matrix: every HF bandwidth and FM mode, both callers
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Test
      - Checks
   -

      - ``CONNECT``
      - CONNECT answer OK. Both sides report CONNECTED, with identical lines (``CONNECTED caller answerer 2300`` / ``NARROW`` / ``WIDE``); PENDING / CANCELPENDING of the answerer recorded
   -

      - ``SMALL-FWD``, ``SMALL-REV``
      - 1 byte and 64 bytes each way
   -

      - ``BINARY-FWD``, ``BINARY-REV``
      - every byte value (KISS / escape bytes included) each way
   -

      - ``BULK-FWD``, ``BULK-REV``
      - random data each way (size per mode, ``--bulk-scale``); throughput logged for both directions
   -

      - ``BIDIR``
      - both directions at once
   -

      - ``REPORTS``
      - SN and BITRATE lines on both sides during the link, BITRATE format
   -

      - ``DISC-CALLER``, ``DISC-ANSWERER``
      - each side ends the link; both report DISCONNECTED

Every transfer checks the data byte for byte: no bytes missing, none extra, none changed. The sender must report
BUFFER with the queued count (payloads above ``--single-frame-bytes``) and end with ``BUFFER 0``.

.. _testing-interop-reference-extra-on-air-tests-b-at-2300-hz-and-in-the-first-fm-mode---full-matrix-everywhere:

Extra on-air tests (``B``): at 2300 Hz and in the first FM mode (``--full-matrix``: everywhere)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Test
      - Checks
   -

      - ``B-NOBODY``, ``B-LISTEN-OFF``, ``B-DISCONNECT``, ``B-ABORT`` (``-OPENNMSMODEM`` / ``-VARA``)
      - connect to a call nobody has, to a station with LISTEN OFF, and DISCONNECT / ABORT ``--cancel-after`` seconds into a connect to a call nobody has; the caller ends with DISCONNECTED and the answerer never links. ``B-NEGATIVE-COMPARE``: the caller lines of opennmsmodem and VARA match
   -

      - ``B-SSID-CALLER0N``, ``-CALLER16``, ``-ANSWER0N``, ``-ANSWER17``
      - SSID spellings that share one on-air code (``-0N`` is ``-N``, ``-16`` … ``-19`` are ``-T``, ``-R``, ``-X``, ``-L``): the caller uses one for its own call, or dials one that the answerer has as a second MYCALL, spelled the same way; both sides must show the same ``CONNECTED`` line and the data must cross. The leading-zero spelling uses the first SSID 2 … 9 that is neither station’s call, so that two stations on one base call (``TEST0`` and ``TEST0-1``) never call themselves. The lines are recorded in the metrics, so the run shows the form VARA gives such a call. A VARA FM that is the answerer never answers a second MYCALL spelled ``-0N`` or ``-16`` … ``-19`` (it compares the text of the MYCALL with the on-air form, ``-N``, ``-T`` …), so on FM the ``-ANSWER0N`` and ``-ANSWER17`` cases against VARA pass when the caller gives up with ``DISCONNECTED``
   -

      - ``B-ALIAS``
      - the answerer has two MYCALLs; a link to the second one (``-7``, also ``-15`` with ``--full-matrix``); the metrics give the length of each reply before the link and whether the caller keyed while a reply was still on the air (a FAIL for opennmsmodem, a WARN for VARA)
   -

      - ``B-ABORT`` (``-OPENNMSMODEM`` / ``-VARA``)
      - ABORT during a bulk transfer: the aborting side disconnects at once, the other drops the link by its timeout (``--link-timeout``); ``B-ABORT-COMPARE``
   -

      - ``B-DURING1…8``
      - commands during a link (CLEANTXBUFFER with queued data: the queue drains or is dropped, what the peer received before the next data must be an unbroken prefix of the queue, an ``OK`` answer must really drop data, and ``-COMPARE`` checks that both modems drop or keep alike; then the link must still carry data; MYCALL (deferred), LISTEN OFF, CHAT ON, COMPRESSION, RETRIES, LISTEN ON, BW500 on HF): the answer and the lines up to 7 s after the link, compared between opennmsmodem and VARA
   -

      - ``B-CQ``, ``B-CQ500/2300/2750``
      - CQFRAME (with each bandwidth word on HF) received by the other side with CHAT ON; ``-COMPARE``: the received lines match
   -

      - ``B-CQSFX-OPENNMSMODEM``, ``-VARA``
      - ``CQFRAME <base>-T`` (a letter suffix, which the 4-bit SSID field of a CQ frame cannot hold) is accepted and received by the other side; ``B-CQSFX-COMPARE``: both modems put the same form on the air
   -

      - ``B-COMP1…7``
      - P2P and WINLINK sessions with compression TEXT, FILES, OFF and mixed settings, text and random data, both ways
   -

      - ``B-BW…`` (HF)
      - bandwidth mismatch (caller and answerer on different BW settings): a 500 Hz caller must link with a wider station, a wider caller must get no answer (no ``PENDING``) from a 500 Hz station; ``-COMPARE``: the same bandwidth is negotiated whoever calls
   -

      - ``B-HOSTDROP``
      - the host of one side leaves during a link: does the link drop? ``-COMPARE``
   -

      - ``B-COLLISION``
      - both stations call each other at once, then a normal link must still work
   -

      - ``B-CYCLES``
      - ``--cycles`` connect / transfer / disconnect cycles with alternating callers and disconnecting sides
   -

      - ``B-IDLE``
      - an idle link kept 150 s, then data (``--long``)
   -

      - ``B-NOISE``
      - link and transfers with noise on both receivers (``--noise-dbfs``)
   -

      - ``B-HARSHNOISE``
      - heavy noise (``--harsh-noise-dbfs``): the link may fail, but delivered data must not be corrupted

.. _encryption-enc-only-with---hf-enc-ini-set----fm-enc-ini-set:

.. _testing-interop-reference-encryption-enc-only-with---hf-enc-ini-set----fm-enc-ini-set:

Encryption (``ENC``): only with ``--hf-enc-ini-set`` / ``--fm-enc-ini-set``
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

VARA is restarted with its link encryption on. opennmsmodem has no AES, so it must never bring up a link that VARA reports
as ``ENCRYPTED LINK``.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Test
      - Checks
   -

      - ``ENC-V2X``
      - VARA (encryption on) calls opennmsmodem: no link, or a link VARA itself reports as ``UNENCRYPTED LINK``, which then carries 64 bytes byte for byte
   -

      - ``ENC-X2V``
      - opennmsmodem calls VARA (encryption on): the same


.. _testing-interop-reference-kiss-k-hf-and-fm-both-directions:

KISS (``K``): HF and FM, both directions
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Each frame goes in at one modem’s KISS port and must come out at the other’s unchanged. Frames: APRS position,
message, status, timestamped position with a two-hop path, object, third-party, telemetry, plain text to CQ, binary
info with every byte value, an info field of KISS escape bytes only, empty info, a path with a repeated digipeater
(H bit), SSID 15, PID 0xCF, 7-character calls (KISS command 1), and VARA generic data (KISS command 2: 1 byte and
3 bytes before the long frame (``generic-short-first``, ``generic-3-text-first``), 302 bytes, 1 byte, and ``generic-N-text`` / ``generic-N-bin`` with N = 1 to 8, 40 and 120, ``generic-N-bin`` with N = 160, 200, 240 and 280, ``generic-200-no14`` and ``generic-280-no14`` (the same bytes with every ``0x14``, the terminator of a short payload, replaced by ``0x15``) and ``generic-160-with14`` (a ``0x14`` in the last fragment), so that the shortest frame a modem stops
delivering can be read off). Also: a burst of 5 frames (all delivered, in order), KISS control frames (not transmitted), a frame queued
while VARA is on the air with frames of its own (``K-DCD``: opennmsmodem must not key until VARA stops, and the frame is
delivered after), and ``K-SYMMETRY``. A frame re-encoded with the same
addresses, PID and info is a WARN. The command/response bits of the addresses are not carried by VARA’s compact encoding, so
a frame that differs only in them passes with a note. Two more changes happen between two VARA stations too and pass with
a note: the hop count of a ``WIDE1-N`` / ``WIDE2-N`` digipeater is sent as two bits that are read back as a decimal number
(``WIDE2-2`` arrives as ``WIDE2-10``), and a frame that is not a UI frame with PID F0 loses the top bit of its control and PID
bytes when the rest of it is text (VARA sends such a frame as text; PID CF arrives as 4F). Any other change is a FAIL. The KISS tests are skipped when VARA’s KISS port is
closed.

When VARA does not deliver a frame, the failure says whether VARA’s KISS connection was still open, and the bench
sends the same frame once more on a fresh KISS connection: “delivered” after reconnecting means the frame was right
and VARA had stopped delivering on the old connection; “not delivered either” means VARA did not decode it. With
``--record-unproto`` each KISS case records the frame’s bursts (VARA’s as opennmsmodem’s capture device hears it,
opennmsmodem’s as it plays it) to ``logs/unproto_*.wav``, mono at ``--record-unproto-rate`` (12 kHz by default, 48 kHz keeps
everything the modems hear), and notes the start and length of every burst, so the bursts of the two modems can be
compared without recording the whole run. ``generic-N-*`` frames of 1 to 8 bytes find the shortest generic frame a
modem delivers: VARA delivers opennmsmodem’s from 4 bytes up. The cases of 1 to 3 bytes sent to VARA (``K-X2V-GENERIC-SHORT``,
``-SHORT-FIRST``, ``-1-…``, ``-2-…``, ``-3-…``, ``-3-TEXT-FIRST``, in any order relative to ``generic-opaque``) end as a warning when VARA
delivers nothing, or a text with extra characters: the frame opennmsmodem sends equals byte for byte the one VARA itself sends
for the same payload (``K-V2X-GENERIC-…`` receives it), so this is a limit of VARA’s receiver (see the main README, KISS).
opennmsmodem’s run log has the bytes of every unproto frame it sends (``tx L… unproto frame``, ``tx rec16 unproto … frame``)
beside the ones it receives.

.. _testing-interop-reference-fm-digipeater-digi-three-stations:

FM digipeater (``DIGI``): three stations
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

VARA FM and opennmsmodem hear each other only through a third station, a opennmsmodem with ``--digi`` (``--digi-call``). VARA FM
accepts a link through a digipeater only from a registered caller, and opennmsmodem applies the same rule (as answerer
and as digipeater). So ``X2V`` needs ``--opennmsmodem-registered`` and ``V2X`` needs ``--vara-registered``. Without them, a
refused link is a SKIP that says where it was refused (the answerer or the digipeater) and names the flag.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Test
      - Checks
   -

      - ``AUD01``
      - VARA keys once, then the digipeater, so that VARA starts using its capture device; if VARA still reports ``MISSING SOUNDCARD``, the digipeater tests are skipped
   -

      - ``NODIRECT``
      - a direct CONNECT fails (the topology has no shortcut)
   -

      - ``X2V``, ``V2X``
      - CONNECT … VIA the digipeater both ways: CONNECTED lines name the path, data both ways, disconnect
   -

      - ``TWOHOP-ANSWER``
      - CONNECT VIA two digipeaters: opennmsmodem and VARA give the same answer

--------------

.. _definitive-run-against-vara-hf-493--fm-443-run_wine_vara_lastsh:

.. _testing-interop-reference-one-hour-check-run_wine_vara_hoursh:

One-hour check (``run_wine_vara_hour.sh``)
------------------------------------------

``tests/run_wine_vara_hour.sh --vara-call CALL [--wine-prefix PATH] [--features-minutes N] [--modes-minutes N]`` runs two passes against the
original VARA HF and VARA FM under Wine, each with its own time budget, so the whole run (build included) ends in less than an hour:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Pass
      - Budget
      - What it runs
   -

      - ``features``
      - 26 min (60 % HF, 40 % FM)
      - the quick bench, run first on HF 2300 Hz and then on FM narrow with the digipeater, each with its own share of the budget so FM is always reached: audio paths, carrier detection, the host commands and their answers, connect and disconnect both ways, data and compression, KISS and AX.25, CQ frames, the FM VIA rules, the digipeater, LISTEN, CLEANTXBUFFER, SSID spellings, the CW ID, the encryption refusal
   -

      - ``modes``
      - 20 min
      - HF 500 / 2300 / 2750 Hz and FM narrow / wide: one link per mode with traffic both ways under a noise ramp that walks every speed, compared byte for byte, and the call the other way round

No new case starts after a budget ends; a case that was not reached is a SKIP in ``summary.txt``, never a PASS. A case that fails while the sound server stops delivering audio is repeated once when the budget allows it, and is otherwise reported as INCONCLUSIVE; the script warns before the run when the load average is high. The FM ping and autotune start from
the VARA FM window and are checked by hand. Results: ``~/opennmsmodem_tests/hour-<date>/`` (``features-hf/``, ``features-fm/``, ``modes/``, ``hour-<date>.tar.gz``); the last line is
``RESULT: PASS`` or ``RESULT: FAIL``.

.. _testing-interop-reference-overnight-check-run_wine_vara_nightsh:

Overnight check (``run_wine_vara_night.sh``)
--------------------------------------------

``tests/run_wine_vara_night.sh --vara-call CALL [--wine-prefix PATH] [--hours N]`` is the exhaustive run for the night (8 hours by default,
2 to 24 allowed). The time is shared between the phases by weight; a phase that ends early hands its time to the later ones, and no new case
starts after the budget of its phase, so the run ends inside the hours asked for.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Phase
      - Weight
      - What it runs
   -

      - ``build``
      -
      - warnings as errors, unit and GUI tests (through ``run_all_tests.sh``), the bench and channel simulator self-tests, the registered and the unregistered program
   -

      - ``main-hf2300``
      - 115
      - every case of the bench on the reference HF mode: network ports (command, data, KISS), audio path, connect and disconnect both ways, the transfer matrix, P2P / WINLINK, compression, CHAT, CQ, KISS and AX.25, SSID and alias rules, events during transfers, connect / disconnect cycles, noise, collisions, idle links and the long tests
   -

      - ``main-hf500``, ``main-hf2750``
      - 45 / 42
      - what depends on the waveform, once per mode: audio path, connect, the transfer matrix both ways, compression, bandwidth changes, CQ, noise, collisions and idle links
   -

      - ``main-fm-narrow``
      - 72
      - every case of the bench on the reference FM mode, including the VIA rules and the digipeater
   -

      - ``main-fm-wide``
      - 52
      - the waveform-dependent cases on FM wide and the digipeater
   -

      - ``compat-hf``, ``compat-fm``
      - 66 / 34
      - one link per mode, traffic both ways under a noise ramp with 15 s per 3 dB step (HF -66 to -3 dBFS, FM -84 to -30 dBFS, ramps of up to 1100 s) that walks every speed up and down, then the call the other way round; every byte compared
   -

      - ``chan-hf-fade``, ``chan-hf-poor``, ``chan-hf-flutter``
      - 26 / 16 / 14
      - the compat link through simulated HF fading (two Rayleigh paths: moderate on 500, 2300 and 2750 Hz, poor and flutter on 2300 Hz), noise ramp -60 to -6 dBFS, ramps of up to 420 s
   -

      - ``chan-hf-offset-a``, ``chan-hf-offset-b``
      - 14 each
      - frequency offset (+15 Hz, and -12 Hz with a drift of 0.05 Hz/s) and sample-clock error (+50 and -40 ppm) on 500 and 2300 Hz
   -

      - ``chan-hf-qrm``
      - 14
      - impulse bursts, two tones and a 300-2700 Hz radio passband on 2300 Hz
   -

      - ``chan-fm``
      - 16
      - FM narrow and wide with a clock error of 100 ppm, impulse noise and a 300-3400 Hz passband
   -

      - ``enc``
      - 10
      - VARA with encryption on: no link may carry ciphertext
   -

      - ``unreg``
      - 15
      - the unregistered program on HF 2300 and FM narrow: speed limits and refused digipeated links
   -

      - ``latency150``, ``latency300``, ``drive-20``, ``drive-1``
      - 7 each
      - audio latency of 150 and 300 ms, weak (-20 dB) and near-clipping (-1 dB) drive on HF 2300 and FM narrow: audio path, connect and bulk transfer both ways
   -

      - repeat
      - 25
      - the cases that failed, ended INCONCLUSIVE (the sound server stopped delivering audio) or were not reached are run once more; a failure that does not repeat is listed as flaky, never as a pass

Every case runs once: the cases that do not depend on the waveform (network ports, KISS, the protocol cases of the B group) run on the reference mode of each suite, HF 2300 and FM narrow. The weights are minutes of an 8-hour run and scale with ``--hours``. A phase that ends early hands its time to the later ones, and a phase that runs out of time reports the cases it did not reach as not reached, never as passed.

The bench needs a quiet machine: a busy one stalls the sound server and turns cases into INCONCLUSIVE (a night with a web browser open and a load average of 30 lost more than half of its cases). The script warns when a browser is running and, before every phase, waits up to ``OPENNMSMODEM_NIGHT_QUIET_WAIT`` minutes (default 15) until the one-minute load average is at most ``OPENNMSMODEM_NIGHT_LOAD_MAX`` (default half of the cores, at least 2). Close the browser and other programs for the night. Every 30 seconds the console shows the start hour, the elapsed time, the end hour and the phase in progress. The repeat at the end shares the time that is left among the phases in proportion to their cases, so the whole night is used. The folder that receives the result (``night-<date>/``) is ``OPENNMSMODEM_NIGHT_OUT`` (default ``~/opennmsmodem_tests``). With ``OPENNMSMODEM_NIGHT_RECORD=1`` the opennmsmodem audio (rx, tx, PTT) of every case is recorded to WAV files in the phase's ``logs`` folder, to replay a flaky failure (the files are not packed into the tar.gz).

The ``chan-*`` phases use ``--channel``: ``tests/tools/chansim.c`` sits between the two modems in place of the plain audio cable, each direction with its own seed. There is no VARA baseline for a simulated channel, so wrong data fails, and a link or transfer that the channel lost is a warning.

``STRICT_SPEEDS=1`` makes a speed that no BITRATE report showed fail the compat phases; by default it is listed as a note, because the speeds
the channel allows depend on VARA. Before leaving: close browsers and other heavy programs (a loaded machine stalls the sound server), keep the
machine on power and the X session running (or use Xvfb); the script asks systemd not to suspend the machine. Results:
``~/opennmsmodem_tests/night-<date>/`` with ``NIGHT.txt`` (the table and the verdict, rewritten after every phase, so an interrupted run still
has its record), one folder per phase and ``night-<date>.tar.gz``. Exit status: 0 PASS, 1 FAIL, 2 nothing failed but some cases were not reached
or were flaky, 3 the script could not start.

.. _testing-interop-reference-simulated-channel:

Simulated channel (``--channel``)
---------------------------------

``--channel SPEC`` replaces the plain audio cable of every link with ``tests/tools/chansim.c``, which impairs the signal the way a radio channel and two sound cards do. SPEC holds the options of ``chansim`` (the bench builds it, or use ``--channel-bin PATH``):

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Effect
   -

      - ``--profile good|moderate|poor|flutter``
      - two equal-power Rayleigh paths: 0.5 ms / 0.1 Hz, 1 ms / 0.5 Hz, 2 ms / 1 Hz, 0.5 ms / 10 Hz (delay between the paths / Doppler spread)
   -

      - ``--paths N --delay-ms MS --doppler-hz HZ``
      - a fading profile of your own (up to 4 paths)
   -

      - ``--freq-offset HZ``, ``--freq-drift HZ_PER_S``
      - frequency shift of the signal, constant and drifting
   -

      - ``--clock-ppm PPM``
      - sample-clock error: every frequency is scaled by 1 + PPM * 1e-6
   -

      - ``--impulse BURSTS_PER_S:MS:DBFS``
      - noise bursts
   -

      - ``--tone HZ:DBFS``
      - an interfering carrier (repeatable)
   -

      - ``--bandpass LOW:HIGH``, ``--gain DB``, ``--clip DBFS``
      - radio passband, level and clipping
   -

      - ``--seed N``
      - the bench gives each direction its own seed, so a run can be repeated

Without options ``chansim`` copies its input bit for bit. Under a channel a failure that shows wrong data stays a failure; a link, connect or transfer that does not complete is a warning, because no VARA reference exists for that channel. ``selftest_chansim.py`` checks the simulator (``python3 tests/interop/selftest_chansim.py PATH_TO_CHANSIM``); CTest runs it as ``chansim``.

.. _testing-interop-reference-definitive-run-against-vara-hf-493--fm-443-run_wine_vara_lastsh:

Definitive run against VARA HF 4.9.3 / FM 4.4.3 (``run_wine_vara_last.sh``)
---------------------------------------------------------------------------

``tests/run_wine_vara_last.sh --vara-call CALL [--wine-prefix PATH] [--minutes N]`` runs ``opennmsmodem_interop_matrix.sh`` (every case on
every mode, unregistered, encryption, stress, latency and drive level) and then ``run_wine_vara_compat.sh``, and ends with ``RESULT: PASS`` or ``RESULT: FAIL``
and the version each VARA answered. To run only the matrix phases use ``run_wine_vara_full.sh``.

.. _testing-interop-reference-compatibility-run-every-mode-every-speed---compat:

Compatibility run: every mode, every speed (``--compat``)
---------------------------------------------------------

``tests/run_wine_vara_compat.sh --vara-call CALL [--wine-prefix PATH]... [--minutes N] [--hf LIST] [--fm LIST] [--strict]``
(or ``tests/run_wine_vara_full.sh compat ...``) checks opennmsmodem against the real VARA HF and VARA FM in every mode (HF 500 / 2300 / 2750 Hz,
FM narrow / wide), in under an hour (``--minutes`` is the budget of one prefix, 28 by default; the modes of a suite after two that never linked in either direction are skipped), and writes
data only: the GUI windows run, but no screenshot is taken (``--gui-shots none`` is forced). opennmsmodem is built with the registered
speeds, as the unregistered ones stop at level 4 (HF) and 2 (FM).

``--wine-prefix`` can be repeated to test several VARA versions in turn (for example ``--wine-prefix ~/.wine-vara-491 --wine-prefix ~/.wine-vara-493``):
each prefix gets its own directory (``<prefix name>/run``) and ``--minutes`` divides by default (28 over the number of prefixes). The bench asks each VARA
for its ``VERSION`` and starts opennmsmodem with ``--emulate-version`` set to that version, so the ``VERSION`` answers are compared like for like;
``--no-follow-vara-version`` keeps the 4.9.3 / 4.4.3 default. The version of VARA is written in ``COMPAT.txt`` next to every mode.

For each mode the bench runs the audio path checks of the suite once, then:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Case
      - What it does
   -

      - ``…-SPD-CONNECT``
      - opennmsmodem calls VARA; the link must come up (the ramp that follows carries the data)
   -

      - ``…-SPD-RAMP``
      - one link, traffic both ways all the time, and white noise on both receivers: first none until the top speed is reported (at most 30 percent of the time), then louder in ``--compat-noise`` steps (default ``-42:-6:3`` dBFS for HF and ``-66:-36:3`` for FM, give it as ``--compat-noise=FROM:TO:STEP``; the ramp of one mode lasts at most ``--compat-ramp-max`` seconds, default 300, and a short ramp gets coarser steps, never steps shorter than 5 s) until a modem reports level 3 or lower (below it the modems drop the link), then quieter step by step until the noise is gone. Each modem adapts to the channel, so both walk their speeds. Every byte sent is compared with what arrived; a link that drops under the noise is reported (WARN), corrupted or missing data fails, except one case: when the original VARA takes a whole write, reports an empty queue right after it and never sends it (the receiver's stream skips exactly that write), the missing bytes are a WARN (``peer_dropped_bytes`` in the JSON) because nothing of them was on the air
   -

      - ``…-SPD-COVERAGE``
      - the speeds (BITRATE levels) that were reported, against the modes’ numbers (HF 13 / 16 / 17, FM 11 / 13); a missing one is a WARN, a FAIL with ``--strict``
   -

      - ``…-SPD-REVERSE``
      - VARA calls opennmsmodem; 64 bytes each way; disconnect

The ramp time of each mode is its share of the budget (45 to 240 s). The GUI check after every case is the usual one: the window handled
every line and byte, agrees with the modem about the link and reports no internal error.

Results (``~/opennmsmodem_tests/compat-<date>/``): ``run/COMPAT_ALL.txt`` and ``run/compat_all.json`` (per mode: speeds seen by direction
with their bit rates, bytes sent and received, the noise at which a link dropped, the lines each GUI window handled), ``run/summary.txt``
and ``report.json`` (every case with its metrics), ``logs/`` (host transcripts, opennmsmodem logs) and ``compat-<date>.tar.gz`` with all of it but audio
and images. ``selftest_compat.py`` checks the ramp logic against a simulated channel without Wine (the script runs it first).

.. _testing-interop-reference-focused-checks:

Focused checks (``speed_check.sh``, ``full_check.sh``, ``record_failing_phases.sh``, ``run_fm_series.sh``)
----------------------------------------------------------------------------------------------------------

Four scripts in ``tests/`` run one part of the bench against the real VARA when the whole matrix is not needed. All of them read the
call VARA is licensed for from ``VARA_CALL`` (and ``OPENNMSMODEM_CALL``, ``DIGI_CALL``), use the Wine prefix ``$HOME/.wine-vara`` (``WINEPREFIX_VARA``
changes it), look for the binaries in ``build-night``, ``build`` and ``build-release`` (``BUILD`` changes it) and write under ``~/opennmsmodem_speeds``
or ``~/opennmsmodem_wavs`` (``OUT``).

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Script
      - What it does
   -

      - ``speed_check.sh [hf|fm|all]``
      - every speed of every mode and nothing else: the ``--compat`` ramps (HF 500 / 2300 / 2750 Hz, FM narrow / wide) in strict mode, so a speed that no ``BITRATE`` report showed fails the run. About one hour (HF about 40 minutes, FM about 20). ``EXTRA_BENCH_ARGS`` adds bench arguments (for example ``--opennmsmodem-drive-db -20``) and ``TAG`` names the output folders. Look at the ``…-SPD-COVERAGE`` lines of the two ``summary.txt``
   -

      - ``full_check.sh [all|build|ctest|hf|fm]``
      - build, CTest, then the HF 500 Hz ramp and the FM wide ramp. After the HF ramp it prints the bytes written to the data port and the bytes VARA delivered (they must be equal) and the number of two-frame turns
   -

      - ``record_failing_phases.sh run|clips``
      - the two ramps of ``full_check.sh`` with audio recorded by opennmsmodem itself (``--record``), then ``clips`` cuts 30 s around every two-frame turn (HF) and every rejected record (FM) into ``wav_clips.zip``
   -

      - ``run_fm_series.sh NAME COUNT 'CHANSIM ARGS'``
      - the FM wide ramp ``COUNT`` times through one simulated channel, with a one-line result per run

``--compat`` cannot be combined with ``--full-test``: the ramp needs the whole link time of a mode, the matrix needs many short links. Run
them one after the other (``run_wine_vara_last.sh`` does). ``run_all_tests.sh complete`` does not walk the speeds; use ``speed_check.sh`` or
``--compat`` for that.

.. _testing-interop-reference-vara-behaviours-seen-by-the-bench:

VARA behaviours seen by the bench
---------------------------------

These are properties of the original VARA, not of opennmsmodem. The bench knows them, so it reports them as a warning (never as a failure of opennmsmodem) when
the data on air shows that VARA was the one that did not send or did not answer:

* **A write that VARA accepts and never sends.** VARA FM takes a whole write on the data port (344 bytes in some runs, 12000 once), reports an empty queue
  right after it and then discards it. The receiver's stream skips exactly that write; the bench counts the bytes as ``peer_dropped_bytes`` and warns.
* **Silence after a lost second frame.** In a two-frame turn (HF), when the second frame is not decoded VARA stays silent. A later ``ACK REQ``
  is answered with the stale code of the first frame (``ACK STAY``). opennmsmodem therefore sends two frames only while the peer's SNR is at least 30 dB above the
  threshold of the current level (see :doc:`/protocol/arq`).
* **VARA FM gives up after about four unanswered ``ACK REQ``.** The link drops (``DISCONNECTED``). opennmsmodem sends the full lead-in on the third
  identical control frame and on every ``ACK REQ`` (see :doc:`/protocol/framing`), which keeps the link up on a weak channel.
* **VARA chooses the speed.** It can skip levels, so a mode may end without every speed reported; that is a warning, and a failure with ``--compat-strict``.
* **The virtual audio cable limits the SNR.** The cable between two Wine processes does not go beyond about 38 dB, so the highest FM wide levels
  are not reached on it. Use a ``--channel`` run or an air test for those.
* **A harsh simulated channel can drop the link.** When the noise is above what VARA decodes it ignores the replies of opennmsmodem as well, so a link
  that drops there is a warning, not a failure.

.. _testing-interop-reference-the-gui-in-every-test:

The GUI in every test
---------------------

Every opennmsmodem station of the bench (the subject, the peer in a self-test and the FM digipeater) runs together with the
real opennmsmodem GUI (``gui/main_window.py``, the program a user starts with ``gui/opennmsmodem_gui.py``). Each window runs in its own
process on the X display of ``--gui-display``: by default your screen (``$DISPLAY``), so you can watch the tests run; a
private Xvfb when ``$DISPLAY`` is not set. Its settings folder is a temporary one, so your ``~/.config/opennmsmodem_gui`` is never
touched. The wiring:

-  opennmsmodem has one host client, which is the bench’s (it drives the test and compares the answers with VARA’s). Every
   command-port line and every data-port byte that client receives is also handed to the window through a small host
   server (``gui_mirror.py``) that plays the modem for it. The window behaves as in a real session: it connects, asks
   ``VERSION``, checks the VARA answer, sends ``MYCALL``, ``BW``, ``RETRIES``, ``LISTEN``, ``CHAT``, ``DRIVELEVEL`` and ``NMSGUI ON``, then
   draws what arrives: link LED and remote call, PTT and BUSY, ``IND`` lamps, ``METER`` VU / CPU / AFC / S/N, ``CONST`` / ``TXCONST``,
   ``SPECTRUM`` / ``TXSPECTRUM``, the bitrate graph and the received text. The window’s own commands never reach the modem.
   Each window starts with the scale and the language last chosen in your own GUI (the ``ui_scale`` and ``ui_language`` of
   its ``settings.json``; ``auto`` and the system language when there is none); the rest of its settings are the bench’s own and
   never touch your file.
-  The GUI windows need a program built with ``USE_GUI=1`` (the default); with ``GUI=off`` a ``USE_GUI=0`` program can be tested.
-  The bench sends ``NMSGUI ON`` to opennmsmodem in its station set-up, so the extension lines flow during the tests. Every
   comparison with VARA already leaves them out.
-  After every test case the bench checks each window and adds the checks to the case (a failed check fails the case):
   the window handled every line and every data byte the modem sent, its link state (connected or not) agrees with the
   modem’s, it still has its host connection, and it logged no internal error (traceback). The metrics ``gui_<role>`` of
   the case in ``report.json`` count what the window received during the case (lines, ``METER``, ``IND``, ``CONST``, ``TXCONST``,
   ``SPECTRUM``, ``TXSPECTRUM``, ``BITRATE``, ``CONNECTED``) and show what it displayed at the end (link, remote call, level, S/N, bitrate,
   lit lamps).
-  ``logs/gui_<case>_<role>.png`` is a screenshot of the window at the end of each case (``--gui-shots fail`` only for the
   failed ones, ``none`` for no screenshots; needs ImageMagick ``import``), and ``logs/gui_<role>_*.log`` the window’s
   console output. With the windows on your screen the picture is of the whole screen, so it can show your desktop;
   use ``--gui-shots none`` if that must stay private.
-  ``--gui off`` (``GUI=off`` with ``run_all_tests.sh``) runs the bench without windows; xara stations have no window.

.. _testing-interop-reference-console-output:

Console output
--------------

Each level adds to the one before. ``bench.log`` in the result folder always holds every line, whatever the level.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - ``--verbosity``
      - The console shows
   -

      - ``0``
      - one result line per test, errors, the final summary
   -

      - ``1``
      - + suite and test headers, modem start and stop, set-up information (``.ini`` changes, moved audio streams), warnings, failed checks
   -

      - ``2``
      - + every test step (what is sent, waited for, received), every passed check, every metric, transfer progress every 10 s
   -

      - ``3`` (default)
      - + every host line of each modem (``>>`` sent, ``<<`` received), every data block with a hex preview (``D>``, ``<D``), every KISS frame (``K>``, ``K<``), the output of opennmsmodem, the digipeater and VARA / Wine, every ``pactl`` call

Every result line ends with the time elapsed since the bench started and the ETA, for example
``PASS HF2300-X2V-CONNECT (14.2 s) ...  [elapsed 12m05s, ETA 31m10s (ends about 18:42)]``. The ETA is the time the cases
that have not run yet took in the last complete run of the same configuration (same suites, bandwidths, modes and
selection); it is kept in ``~/.cache/opennmsmodem_bench/times.json`` (``OPENNMSMODEM_BENCH_CACHE`` changes the folder), and a
run that was aborted, stopped by ``--fail-fast`` or cut by its time budget does not replace it. The first run of a
configuration shows ``ETA unknown``; with ``--max-runtime`` or ``--compat-minutes`` the time left of the budget is the ETA when
it is shorter. ``summary.txt`` ends with ``TIME``, the total duration. ``run_all_tests.sh`` prints
``[progress] stage 3/9, elapsed ..., ETA ...`` before each stage, from the durations of the stages that passed last time
(``stages.txt`` in the same folder), and ``opennmsmodem_interop_matrix.sh`` prints the same line before each run
(``matrix.txt``); stages or runs without history are not counted in the ETA.

Colours: **green** PASS and passed checks, **red** FAIL, failed checks and errors, **yellow** WARN, **cyan** SKIP,
bold test headers, dimmed traffic and modem output. They are on when the output is a terminal (``--color auto``).
``--color always`` keeps them in a pipe (``| tee run.txt``, ``less -R``), and ``--color never`` (or ``NO_COLOR``) turns them
off.

--------------

.. _testing-interop-reference-reading-the-results:

Reading the results
-------------------

The result folder holds:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - File
      - Content
   -

      - ``summary.txt``
      - one line per test, the details of every FAIL / WARN / SKIP, the totals
   -

      - ``report.json``
      - every test with status, details, notes, metrics (connect time, throughput, levels, lines) and duration
   -

      - ``junit.xml``
      - JUnit report for CI
   -

      - ``bench.log``
      - the full run log, at the highest detail: test steps, checks, metrics, every host line, data block and KISS frame, and the modems’ output
   -

      - ``*net_commands.json``
      - the N03 table: every command with both answers
   -

      - ``logs/host_*.log``, ``logs/kiss_*.log``
      - every line and frame exchanged with each modem, time-stamped (``>>`` sent, ``<<`` received, ``D>`` / ``<D`` data)
   -

      - ``logs/opennmsmodem_*.log``, ``logs/vara_*.log``
      - output of each opennmsmodem and of Wine / VARA
   -

      - ``logs/*.ini.orig``
      - the VARA ``.ini`` files as they were before the run
   -

      - ``logs/audio_*.wav``
      - opennmsmodem’s audio, with ``--record-audio``
   -

      - ``logs/unproto_*.wav``
      - the burst of each KISS case, with ``--record-unproto``

PASS: as expected. WARN: works, with a difference worth a look (a VARA version other than the emulated one, a
re-encoded KISS frame, a collision where only one side linked). FAIL: an incompatibility, or a modem that did not do
what the test needs. SKIP: could not run (option not given, VARA’s KISS port closed, no link).

Audio stalls: opennmsmodem stamps its log lines with the time of its audio input. The bench compares those stamps with
its own clock; when a modem’s audio clock falls 2 s or more behind, the sound server stopped delivering its capture
stream, and the bench logs ``…: its audio input stalled: N s of audio did not reach it``. A case that fails while such a
stall happens is repeated once (note ``repeated: …``); if the second attempt fails during a stall too, the case is recorded as SKIP with the detail ``INCONCLUSIVE: the audio stalled during both attempts (…); the failure was: …``, and the summary lists such cases so that they can be repeated. A case is not repeated when the time left of the budget is shorter than the case itself; it is recorded in the same way. At the first stall and every tenth after it the bench logs ``stall diagnostics for …`` lines (load, busiest processes, audio streams). opennmsmodem itself logs the same event as ``audio input: N s of audio did not arrive``. Stalls of both modems at once point at the sound server or the machine (load, power saving), not
at the modems.

Bench health: after 4 failures in a row the bench sends ``VERSION`` to both modems of the suite. When one of them does not
answer (VARA hung under Wine, a process gone), the bench logs the reason, and every later failure of the suite carries
the note ``INCONCLUSIVE: …``: such a result says nothing about opennmsmodem; restart the stage. The check is reset when a
suite starts its modems again.

--------------

.. _testing-interop-reference-self-test-without-wine---peer-opennmsmodem:

Self-test without Wine (``--peer opennmsmodem``)
------------------------------------------------

``--peer opennmsmodem`` runs every suite with a second opennmsmodem in the VARA role, on ports 38300 / 38100. It needs no Wine and no
VARA, and checks the bench itself, the audio devices and the sound server. A failure there is a bench or opennmsmodem
problem, not an interoperability problem.

.. code:: sh

   python3 tests/interop/opennmsmodem_vara_interop.py --peer opennmsmodem --quick --hf-bws 2300 --fm-modes narrow

--------------

.. _testing-interop-reference-comparing-with-xara---subject-xara---peer-xara:

Comparing with xara (``--subject xara``, ``--peer xara``)
---------------------------------------------------------

xara is an independent open VARA-compatible modem. Running
the same cases with it tells whether a failure is opennmsmodem’s own:

-  ``--subject xara`` puts xara in opennmsmodem’s place against VARA. A case that fails for opennmsmodem but passes for xara
   points at opennmsmodem; one that fails for both points at what the two implementations share.
-  ``--peer xara`` puts xara in VARA’s place against opennmsmodem (no Wine).

``--xara-bin PATH`` names the program (default: ``xara`` on ``PATH``; ``cargo build --release`` puts it in
``target/release/xara``), ``--xara-arg`` adds arguments. xara gets opennmsmodem’s options except the ones it does not have
(``--iface``, ``--host-uid``, ``--exit-with-parent``); the digipeater stays a opennmsmodem.  In ``run_all_tests.sh`` the stages ``xara-vara`` and ``xara-peer`` run the open legacy cases
(``OPEN_LEGACY``) this way, with ``XARA_BIN`` set to the program:

.. code:: sh

   XARA_BIN=~/src/xara/target/release/xara tests/interop/run_all_tests.sh build open-legacy xara-vara

--------------

.. _testing-interop-reference-troubleshooting:

Troubleshooting
---------------

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Symptom
      - Cause and fix
   -

      - FAIL ``HF-SETUP`` or ``FMNARROW-SETUP`` / ``FMWIDE-SETUP``, “did not open its command port” (the message ends with the status and the end of the program’s log)
      - The program did not start or stopped at a dialog; the other suites and modes still run. Look at ``logs/vara_*.log`` and ``logs/*_start_failure.png``; install ``xdotool``; raise ``--vara-start-timeout``. Run VARA once by hand in the prefix to create its ``.ini`` Look at ``logs/vara_*.log`` and ``logs/*_start_failure.png``; install ``xdotool``; raise ``--vara-start-timeout``. Run VARA once by hand in the prefix to create its ``.ini``
   -

      - ``AUD01`` / ``AUD02`` fail
      - VARA records or plays elsewhere: see ``AUD00``, the “moved … stream” lines in ``bench.log``, and ``pactl list sink-inputs``. Set the device keys with ``--hf-ini-set`` / ``--fm-ini-set`` (``--dump-ini`` shows the file)
   -

      - “port 8300 is already open”
      - another VARA (or opennmsmodem) is running: close it or pass ``--kill-existing``
   -

      - FM probe fails for one mode
      - VARA FM is set to the other mode: pass ``--fm-narrow-ini-set`` / ``--fm-wide-ini-set``
   -

      - transfers time out at low speed
      - unregistered modems are slow: raise ``--timeout-scale`` or lower ``--bulk-scale``
   -

      - VARA reports ``MISSING SOUNDCARD`` (WARN in ``bench.log``)
      - VARA has received nothing but digital silence since it started; it then also ignores ``DRIVELEVEL`` and may refuse to call. The bench plays a short burst of low noise into every receiver after the modems start, but VARA hears nothing until it has transmitted once: ``AUD02`` (and ``DIGI-AUD01``) makes it key. If the warning persists after that (``AUD-CAPTURE``), VARA does not capture from the bench device (see ``AUD00``)
   -

      - “the GUI needs tkinter” or “the GUI window exited at start-up”
      - install ``python3-tkinter`` / ``python3-tk`` (and Xvfb when there is no ``$DISPLAY``), or run with ``--gui off``; the window’s output is in ``logs/gui_<role>_*.log``. The windows show on your screen when ``$DISPLAY`` is set (``--gui-display current`` requires it)
   -

      - “this opennmsmodem has no PulseAudio backend”
      - install the libpulse headers and rebuild, or let the bench build opennmsmodem

--------------

.. _testing-interop-reference-license-and-origin:

License and origin
------------------

The bench is part of opennmsmodem and is released under the MIT License; the full text is in
``LICENSE.md``. opennmsmodem is based on the code of xara, written by x0rro
(2026); the original repository and its author no longer exist, and they are credited here out of respect for the
original author.
