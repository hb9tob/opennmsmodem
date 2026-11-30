.. _internals-ports-system-system-port:

System port
===========

Everything opennmsmodem needs from the operating system besides audio and network is behind one contract,
``port/system/opennmsmodem_port_system.h``. It uses only C11 (and ``pthread_t``, because the libraries create
their threads with the pthread API) and names no operating system.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Area
      - Functions
      - What the program uses it for
   -

      - Clocks and calendar
      - ``mono_ns``, ``cpu_seconds``, ``wall``, ``gmtime``
      - Pacing, load report, log time stamps
   -

      - Process information
      - ``cores``, ``pid``, ``privileged``, ``default_host_account``, ``path_absolute``, ``config_path``
      - Worker threads, seeding, the account check of the host ports, the default configuration file
   -

      - Scheduling
      - ``set_cpu``, ``set_rt_priority``, ``thread_rt_priority``, ``lock_memory``
      - ``--cpu``, ``--rt-priority``
   -

      - Interruption
      - ``trap``, ``watchdog``, ``request_stop``, ``write_stderr``
      - Stop requests, the 15 s shutdown watchdog, fatal errors with a call trace
   -

      - Instance and parent
      - ``instance_lock``, ``instance_release``, ``parent_watch``, ``parent_alive``
      - ``--pidfile``, ``--exit-with-parent``
   -

      - Files
      - ``fopen_private``, ``is_link``, ``replace``
      - Log file, log rotation, ``--record``, ``--ptt mock:FILE``: links are refused, files are not inherited
   -

      - Release helper
      - ``helper_start``, ``helper_stop``, ``helper_request``
      - Runs the release tool of a radio interface after a fatal error or a hung shutdown

A port is a directory ``port/system/<name>/`` whose ``CMakeLists.txt`` defines the library target ``opennmsmodem_port_system``.
The port is selected at configure time with ``-DOPENNMSMODEM_SYSTEM_PORT=<name>`` (default: ``linux``, or ``windows`` when
building for Windows) or ``-DOPENNMSMODEM_SYSTEM_PORT_DIR=/path/to/port`` for a port kept outside this tree.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Directory
      - What it is
   -

      - :doc:`linux/ </internals/ports/system-linux>`
      - POSIX: ``CLOCK_MONOTONIC``, ``SCHED_FIFO``, ``sigaction`` with an alternate stack, ``flock()`` PID file, ``O_NOFOLLOW``, a forked release helper
   -

      - :doc:`windows/ </internals/ports/system-windows>`
      - Win32 (MinGW-w64): ``QueryPerformanceCounter``, MMCSS “Pro Audio”, console control events, share-mode PID file lock, ``FILE_FLAG_OPEN_REPARSE_POINT``, a release helper that is another instance of the executable
   -

      - :doc:`example/ </internals/ports/system-example>`
      - The whole contract on the C11 library alone: the template to copy for a new platform

.. _internals-ports-system-rules-for-a-port:

Rules for a port
----------------

-  Functions documented as *safe in a handler* (``write_stderr``, ``instance_release``, ``helper_request``, and everything the
   ``handlers`` structure calls) allocate nothing, take no lock that normal code can hold and use no stdio.
-  ``trap()`` installs the handlers once; ``stop`` is called for every stop request, ``watchdog`` when the timer armed by
   ``watchdog()`` expires (the port ends the process with status 130 afterwards) and ``fatal`` before the process ends because of
   an invalid memory access, an abort or an arithmetic fault (the port then writes the cause and a call trace to the error
   output).
-  A file opened by ``fopen_private()`` is never reached through a link in its last path component (``errno`` is ``ELOOP``) and is
   not inherited by child processes.
-  The port uses no memory from the allocator of the program: static storage and the operating system only. The libraries
   that call it (``modemcommon``) keep their no-allocation rule (``libs_no_alloc``).

.. _internals-ports-system-writing-a-new-port:

Writing a new port
------------------

1. Copy ``example/`` to ``port/system/<name>/`` and change ``CMakeLists.txt`` if the port needs libraries.
2. Replace the functions one by one; every function of the example says what it does there and what a real port does.
3. Build with ``-DOPENNMSMODEM_SYSTEM_PORT=<name>``. The tests that do not depend on the system run as they are (``t_audio``,
   ``t_dsp``, ``t_ax25``, ``t_link``, …); ``t_release`` forks real processes and runs with the Linux port only.
