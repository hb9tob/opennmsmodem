.. _readme-20-logging-and-recording:

Logging and recording
=====================

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Feature
      - Option
      - Details
   -

      - Console output
      - *(default)*
      - Time-stamped lines on stderr; ``--quiet`` limits it to warnings and errors
   -

      - Log file
      - ``--log FILE``
      - UTC time stamps, appended. At the size limit the file is renamed to ``FILE.1`` (keeping the previous 64 MiB) and a new file starts
   -

      - Audio recording
      - ``--record PATH``
      - WAV file with receive audio, transmit audio and the PTT state
   -

      - Non-blocking
      - always
      - A logger thread writes the output so the real-time loop never blocks
   -

      - Rate limiting
      - always
      - Repetitive lines that a client or the engine can produce in bursts are limited (see below)
   -

      - Audio health
      - always
      - The audio loop reports ``audio loop: processing took N ms …`` when a block takes longer than two blocks, and once a second compares the samples read with the system clock: ``audio input: N s of audio did not arrive (M s in all) …`` means the capture stream stalled (the sound server stopped delivering it) or overflowed, so whatever was on the air meanwhile was not received. Frames lost at such a moment are not a protocol fault

.. _readme-symbolic-links:

Symbolic links
--------------

The log file and the recording may be written by root into a directory that another account controls, so opennmsmodem
does not write through a symbolic link:

-  **``--log FILE``** is opened for appending with ``O_NOFOLLOW``: if ``FILE`` is a symbolic link, even a dangling one, opennmsmodem
   prints ``--log FILE: …(symbolic links are refused)`` and exits with status 1. Nothing is created or written through the
   link. A missing ``FILE`` is created with mode ``0640`` (before the umask), because the log holds the addresses of the
   clients; an existing ``FILE`` keeps its mode.
-  **Rotation** renames ``FILE`` to ``FILE.1`` only after ``lstat()`` shows that neither ``FILE`` nor ``FILE.1`` is a symbolic link
   (a missing ``FILE.1`` is fine). If one is, or cannot be examined, nothing is renamed, an error line goes to stderr and
   **logging to the file stops** (console output continues). Logging to the file stops in the same way when the rename
   itself fails (for example with ``EACCES``), so the file never grows past the limit. The new ``FILE`` is again opened with
   ``O_NOFOLLOW``.
-  **``--record PATH``** is opened with ``O_NOFOLLOW`` as well: a symbolic link at ``PATH`` is refused and opennmsmodem exits with
   status 1. An existing regular file is truncated and a missing one is created with mode ``0644`` (before the umask).
-  Only the last component of the name is checked: a symbolic link in a directory part of the path is followed as usual.
-  **``--pidfile FILE``** is opened with ``O_NOFOLLOW`` as well: a symbolic link at ``FILE`` is refused and opennmsmodem exits with
   status 1. Only a regular file with a single hard link is accepted. An existing file is not truncated until the lock is
   held, and a missing one is created with mode ``0644`` (before the umask).
-  The files are not inherited by child processes (``O_CLOEXEC``).

.. _readme-rate-limiting:

Rate limiting
-------------

A client of the command or KISS port must not be able to flood the console or the log file and push out the useful
lines. Three kinds of line are therefore limited, each on its own, to 10 lines per second:

-  the engine trace lines;
-  the ``Exceeded KISS buffer`` line, logged when a KISS frame does not fit the transmit queue;
-  the echo of a rejected host command: the ``> "…"`` line and the ``< WRONG`` line.

When a one-second window ends, one line such as ``590 rejected command lines suppressed`` reports how many lines of that
kind it left out. Only the log is limited: the host always receives its ``WRONG`` answer, and KISS frames and commands are
handled as usual.
