.. _readme-19-signals-shutdown-and-safety:

Signals, shutdown and safety
============================

The signals below are those of the Linux system port. On Windows the same behaviour is reached with the console control
events (Ctrl+C, Ctrl+Break, closing the console, logoff and shutdown stop the program), a timer-queue watchdog that ends the
process with exit status 130, and an exception filter for fatal errors; the release helper is the same executable started
with a private environment variable (:doc:`port/system/windows </internals/ports/system-windows>`).

-  ``SIGINT``, ``SIGTERM``, ``SIGHUP`` and ``SIGQUIT`` stop the program. The **first** one ends the audio loop and **releases the
   transmitter** on the way out.
-  A **second** signal does *not* kill the process (that could leave the transmitter keyed).
-  A shutdown that does not finish within **15 seconds** is ended by a watchdog (``SIGALRM``).
-  If the radio interface registered a *release tool* (``opennmsmodem_app_set_release()``), a *release helper* process is started
   in advance. When the watchdog or a fatal signal needs the tool, the handler only signals the helper; the helper waits
   for opennmsmodem to be gone and then runs the tool. A helper that is stopped without a request is collected, so it does
   not stay a zombie process. Without a tool the program prints a hint instead. The tool must be an
   absolute path: a relative name is refused with a warning, because it is not searched in ``PATH``.
-  If the radio interface keys the transmitter through the sample stream (not VOX) and names no release tool, opennmsmodem
   warns at start-up: a watchdog exit or a fatal error then leaves the transmitter keyed until the device is reset. With VOX
   the radio releases itself when the audio stops.
-  ``LISTEN ON`` answers every station that calls, whatever its callsign: the modem transmits its acknowledgements and accepts
   the connection without any list of allowed callers. Leave listening off (``LISTEN OFF``) unless you expect calls, and do not
   leave it on unattended on a frequency where unknown stations may transmit to you.
-  ``--exit-with-parent`` stops and releases the transmitter when the process that started opennmsmodem ends.
-  ``--pidfile FILE`` writes the process ID while running (handy for service scripts) and keeps FILE locked, so a second instance with the same FILE refuses to start instead of fighting the first one over the audio device and the PTT.
