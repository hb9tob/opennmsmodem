.. _readme-24-testing:

Testing
========

.. code:: sh

   cd opennmsmodem/build && ctest --output-on-failure

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Test
      - What it checks
   -

      - ``t_link``
      - (Each test program prints ``built: …`` and runs the parts that the build contains.) Two stations cross-wired **in memory**, HF 500 / 2300 / 2750 and FM narrow / wide: connect, transfer 3000 bytes, disconnect; ``CLEANTXBUFFER`` during a link (the peer gets an unbroken prefix, then the data sent after it); refusal of links VARA would encrypt; FM ping and autotune replies; links with SSIDs that have several spellings (``-01``, ``-16`` … ``-19``) come up, the caller shown in its on-air form and the answerer with the spelling of its MYCALL
   -

      - ``t_host``
      - Command parser (spelling of the calls of MYCALL and CONNECT, the SSID rule of CQFRAME, the call comparison and second-spelling helpers) and command port: one client, refusal line, over-long line, reconnection, account check as root; KISS port numbers, and frames of another KISS port discarded
   -

      - ``t_release``
      - (Linux system port) Release helper: a request followed by the end of the program runs the tool, a normal end does not, a newer helper replaces an older one, a stopped helper is collected and leaves no child process, relative paths are refused
   -

      - ``t_dsp``
      - A front end shared by two receivers gives the output of a front end of its own, median and selection edge cases (checked against a full sort), a track with reserved room equals one that grows on demand, the pruned nearest-constellation-point search (checked against a scan of all points, ties included), HF / FM frames with an empty payload (for the modems that are built), the worker pool with and without threads
   -

      - ``t_ax25``
      - VARA compact encoding of AX.25 / APRS frames and KISS unproto fragmentation
   -

      - ``t_ptt``
      - The PTT drivers: VOX drives no line, the mock records every keying in order, calls the driver only on a change, releases the line when freed and refuses an unknown driver, an unwritable file and a symbolic link
   -

      - ``t_audio``
      - The audio port contract as the program sees it: the quantiser, the driver selection, the null driver and the driver of the port that was built (opened, read, written and closed); it runs against any port
   -

      - ``t_net_example``
      - The host servers (command, data and KISS ports) on the in-memory network of the example network port: one client per port, the end of a session, back-pressure, the output queue limit and the KISS clients
   -

      - ``t_ptt_port``
      - The drivers of the PTT port that is built: the table against the contract; with the Linux port the grammar of every driver, the bytes of the CM108 report (against a FIFO), the commands, answers, errors and time-outs of ``rigctld`` (against a server inside the test) and the refusal of a device that is not a serial port; with the example port the register, its polarity and its refusals
   -

      - ``cli_features``
      - ``opennmsmodem --features`` prints exactly the modems of the build and the ``gui:`` line; further ``cli_*`` cases refuse ``--hf`` and ``--fm`` for what the build leaves out
   -

      - ``libs_no_alloc``
      - The libraries that are built (``libmodemcommon``, ``libmodemhf``, ``libmodemfm``, ``libmodemnetwork``) leave no C library allocation, file or name-resolution function (``malloc``, ``free``, ``strdup``, ``fopen``, ``opendir``, ``getaddrinfo``, …) undefined: they use the allocator and the services installed by the program
   -

      - ``libs_separation``
      - The four libraries stay separated by functionality (``tests/check_separation.py``): the common library holds no ``hf_*`` / ``fm_*`` file and no conditional on ``OPENNMSMODEM_HAVE_HF`` / ``OPENNMSMODEM_HAVE_FM``, and no library includes a header of a sibling mode
   -

      - ``host_conformance``
      - The command port against VARA HF 4.9.0’s recorded replies to 98 commands when idle (``tests/vectors/vara_hf_host``, from xara under the MIT licence, see its ``NOTICE.md``): each answer, without the lines a modem sends on its own, must be VARA’s. Needs Python 3; about 100 s
   -

      - ``cli_*``
      - ``opennmsmodem`` refuses: ``--drive-db`` below −30, ``--ptt`` without ``--radio``, an unknown ``--iface``, an unknown ``--ptt`` driver, ``--radio`` without ``--ptt vox`` or a PTT line driver, transmitting into ``--audio null``, an ``--emulate-version`` older than the mode’s earliest version, PulseAudio playback without ``--radio`` and to ``@DEFAULT_SINK@`` (with the PulseAudio backend), ``--log`` and ``--record`` on a symbolic link (``cli_log_symlink``, ``cli_record_symlink``)

.. _readme-sanitizer-builds:

Sanitizer builds
----------------

.. code:: sh

   cmake -S opennmsmodem -B build-asan -DOPENNMSMODEM_SANITIZE=address,undefined
   cmake --build build-asan -j4 && (cd build-asan && ctest --output-on-failure)

   cmake -S opennmsmodem -B build-tsan -DOPENNMSMODEM_SANITIZE=thread      # thread needs its own build dir

Sanitizers are built with ``-fno-sanitize-recover=all``, so the first finding fails the run (and the CTest entry).
