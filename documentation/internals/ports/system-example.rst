.. _internals-ports-system-example-example-system-port:

Example system port
===================

The whole contract of ``port/system/opennmsmodem_port_system.h`` written with the C11 standard library
only. It is the template to copy when starting a port for a new platform: every function says what it does here and what a
real port does there.

What it lacks, by design: a monotonic clock (it reads the wall clock), real-time scheduling, a shutdown watchdog, the
single-instance lock, the parent watch, protection against links when opening files and the release helper (a release tool
is refused). The program builds and runs with it, which is how the contract is kept free of any operating system.

The Linux tests that check a symbolic link refusal (``t_ptt`` link case, ``cli_log_symlink``, ``cli_record_symlink``) are skipped
with this port.
