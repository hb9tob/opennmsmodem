.. _internals-ports-system-windows-windows-system-port:

Windows system port
===================

The system services of Windows, written against the contract in
``port/system/opennmsmodem_port_system.h`` for MinGW-w64 (UCRT64 or the “posix” threading variant; the
libraries use pthreads through winpthreads). Windows 7 SP1 or later (build with ``OPENNMSMODEM_WINDOWS_MIN=0x0601``).

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - File
      - Contents
   -

      - ``port_system_windows.c``
      - ``QueryPerformanceCounter`` clock, ``GetProcessTimes``, ``GetSystemTimePreciseAsFileTime`` (looked up at run time, ``GetSystemTimeAsFileTime`` before Windows 8); ``SetPriorityClass`` / ``SetThreadPriority`` plus the “Pro Audio” task of the multimedia class scheduler (``--rt-priority``), ``SetProcessAffinityMask`` (``--cpu``, first 64 processors), a raised minimum working set instead of ``mlockall``; console control events (Ctrl+C, Ctrl+Break, close, logoff, shutdown) as stop requests, a timer-queue watchdog, an unhandled-exception filter and an ``abort()`` handler that report the cause and the return addresses; the PID file lock; the parent process handle; ``CreateFileW`` with ``FILE_FLAG_OPEN_REPARSE_POINT``
   -

      - ``helper_windows.c``
      - The release helper: another instance of the executable, marked by an environment variable, started with only an event handle inherited. It waits for the request event or for the end of the program
   -

      - ``system_windows.h``
      - Internal declarations shared by the two files
   -

      - ``CMakeLists.txt``
      - Defines ``opennmsmodem_port_system`` (links ``avrt``, ``psapi``, ``advapi32``)

.. _internals-ports-system-windows-how-the-contract-is-met:

How the contract is met
-----------------------

-  **PID file.** The file is opened with a share mode that allows no other writer and with ``FILE_FLAG_DELETE_ON_CLOSE``, so a
   second instance gets a sharing violation (the instance lock), and the file goes away when the process ends however it ends.
   A link, a directory or a file with several links is refused.
-  **Links.** A name that resolves to a symbolic link or a junction is opened as the link itself and refused with ``ELOOP``.
-  **Stop.** The GUI sends Ctrl+Break to the process group of the modem (``gui/modem_proc.py``); a program started from a console
   stops with Ctrl+C. Closing the console window, logging off or shutting down are stop requests too.
-  **Accounts.** The account number is the last sub-authority (RID) of the user SID; ``--host-uid`` takes that number. A
   process is privileged when its token is elevated.
-  **Release helper.** ``opennmsmodem_system_init()`` runs first in ``opennmsmodem_app_main()``; when the environment carries the
   helper marker the process only waits and then runs the tool (``CREATE_BREAKAWAY_FROM_JOB`` when the launcher allows it).
