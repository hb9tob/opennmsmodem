.. _internals-ports-system-linux-linux-system-port:

Linux system port
=================

The system services of Linux, written against the contract in
``port/system/opennmsmodem_port_system.h``.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - File
      - Contents
   -

      - ``port_system_linux.c``
      - Clocks (``CLOCK_MONOTONIC``, ``CLOCK_PROCESS_CPUTIME_ID``), ``SCHED_FIFO`` and ``sched_setaffinity``, ``mlockall`` (``MCL_FUTURE`` only without a memlock limit), signals with a 64 KiB alternate stack and a ``backtrace()`` on fatal errors, the ``flock()`` PID file (``O_NOFOLLOW``, regular file with one link, checked again after the lock), the parent watch (``PR_SET_PDEATHSIG`` and the parent PID), ``O_NOFOLLOW`` / ``O_CLOEXEC`` file opening, the ``SUDO_UID`` rule of the default host account
   -

      - ``helper_linux.c``
      - The release helper: a forked process that waits on a pipe; one byte written by a signal handler asks it to wait for the program to end and run the release tool
   -

      - ``CMakeLists.txt``
      - Defines ``opennmsmodem_port_system``

The configuration file is searched in ``$XDG_CONFIG_HOME/opennmsmodem/opennmsmodem.conf`` or ``~/.config/opennmsmodem/opennmsmodem.conf``,
and never by a privileged process.
