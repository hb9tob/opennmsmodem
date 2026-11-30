.. _readme-8-configuration-file:

Configuration file
==================

The file contains one ``key = value`` per line. The key is an option name **without** the leading ``--``.

-  A key alone, or a key with the value ``yes``, ``true`` or ``on``, enables a switch.
-  ``no``, ``false`` or ``off`` leaves it off.
-  Every value is validated when the file is read, and an error message names the **file and the line**.
-  Default location: ``~/.config/opennmsmodem/opennmsmodem.conf`` (override with ``--config FILE``). Running as root, the default location is not read, so root takes its settings only from a file named with ``--config FILE``.
-  The command line always wins over the file.

.. code:: text

   # ~/.config/opennmsmodem/opennmsmodem.conf
   call     = TEST1
   hf       = 2300
   audio    = pulse
   capture  = alsa_input.usb-Device-00.mono-fallback
   playback = alsa_output.usb-Device-00.analog-stereo
   radio    = yes
   ptt      = vox

With that file in place, starting the modem is just:

.. code:: sh

   opennmsmodem
