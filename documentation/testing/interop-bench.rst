.. _readme-25-interoperability-bench-against-the-original-vara:

Interoperability bench against the original VARA
================================================

:doc:`tests/interop/opennmsmodem_vara_interop.py </testing/interop-reference>` tests opennmsmodem against the **original VARA HF and VARA FM**
running under **Wine** on the same Linux PC, joined by virtual PulseAudio / PipeWire audio cables. **Nothing is transmitted
on a radio** — all audio stays inside virtual devices.

It runs unattended: it builds opennmsmodem, starts VARA HF and VARA FM, sends every host command to both modems and compares the
answers, links them in both directions at every HF bandwidth and FM mode, checks data **byte for byte**, tests KISS frames,
compression, aborts, noise and FM digipeating, then writes text, JSON and JUnit reports and restores the VARA ``.ini`` files
and the default audio devices. Every opennmsmodem station of the bench also runs in its real **GUI window** (``gui/``, on a private
X display): the window receives what the modem tells its host, and after each case the bench checks that it handled
everything and shows the same link state as the modem (screenshots per case; ``--gui off`` or ``GUI=off`` to run without).

``tests/interop/run_all_tests.sh complete`` runs every case on every configuration that matters for interoperability:
registered and unregistered opennmsmodem, every HF bandwidth and FM mode, stress, audio latency, drive
level and encryption. :doc:`tests/interop/FULL_TEST_PLAN.md </testing/full-test-plan>` lists the configurations, maps
every feature to its cases and says how to read the results.

.. code:: sh

   python3 tests/interop/opennmsmodem_vara_interop.py --wine-prefix ~/.wine-vara \
       --vara-hf-dir 'C:\VARA' --vara-fm-dir 'C:\VARA FM' \
       --vara-call TEST1 --opennmsmodem-call TEST1-1

A compatibility run of every mode and speed, in under an hour, data only (see ``tests/interop/README.md``):

.. code:: sh

   tests/run_wine_vara_compat.sh --vara-call TEST1 --wine-prefix ~/.wine-vara

Every speed of every mode and nothing else, in strict mode (a speed that no ``BITRATE`` report showed fails), about one hour:

.. code:: sh

   VARA_CALL=TEST1 OPENNMSMODEM_CALL=TEST1-1 DIGI_CALL=TEST1-9 BUILD=build tests/speed_check.sh all

The definitive test against the latest VARA HF 4.9.3 and VARA FM 4.4.3: the whole matrix plus the compatibility run, several hours, one verdict at the end:

.. code:: sh

   tests/run_wine_vara_last.sh --vara-call TEST1 --wine-prefix ~/.wine-vara

Several VARA versions in turn: repeat ``--wine-prefix`` (one Wine prefix per VARA install); opennmsmodem emulates the version each VARA answers.

A quick first check:

.. code:: sh

   python3 tests/interop/opennmsmodem_vara_interop.py --wine-prefix ~/.wine-vara \
       --vara-hf-dir 'C:\VARA' --vara-fm-dir 'C:\VARA FM' --quick --hf-bws 2300 --fm-modes narrow

No Wine? Self-test the bench with a **second opennmsmodem in the VARA role**:

.. code:: sh

   python3 tests/interop/opennmsmodem_vara_interop.py --peer opennmsmodem --quick --hf-bws 2300 --fm-modes narrow

What it covers (highlights):

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Group
      - Examples
   -

      - **Network side**
      - Every host command compared (~110), framing, second clients, data without a link, KISS clients, host detach / re-attach
   -

      - **Audio path**
      - Each modem’s audio reaches the other, BUSY on/off, TUNE
   -

      - **Transfer matrix**
      - Connect, small / binary / bulk data both ways, bidirectional, SN / BITRATE reports, disconnect from either side
   -

      - **Extras**
      - Calls to nobody, ``LISTEN OFF``, abort, alias calls, commands during a link, CQ frames, compression combinations, bandwidth mismatch, host drop, call collision, connect/transfer cycles, idle links, noise and harsh noise
   -

      - **KISS**
      - APRS position / message / status / object / telemetry, binary payloads, 7-character calls, VARA generic data, bursts, DCD behaviour
   -

      - **FM digipeater**
      - Three stations; direct connection must fail; connect via digipeater both ways; two-hop

``tests/interop/run_all_tests.sh open`` runs only the cases still being worked on (self-test and legacy), and
``FM_NARROW_SETS`` / ``FM_WIDE_SETS`` select the VARA FM mode of every run. After four failures in a row the bench checks
that both modems still answer; when one does not, the later failures of the suite are marked ``INCONCLUSIVE``.

Exit status: ``0`` all passed, ``1`` a test failed, ``2`` bad options, ``3`` the bench itself could not run. See the
:doc:`bench README </testing/interop-reference>` for every option, the audio topology and troubleshooting.
