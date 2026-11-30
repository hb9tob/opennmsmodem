.. _readme-22-radio-interfaces-and-how-to-write-your-own:

Radio interfaces and how to write your own
==========================================

The program drives **exactly one radio interface**, chosen with ``--iface NAME`` (config file: ``iface = NAME``). The first
registered one is the default. ``opennmsmodem --help`` lists the interfaces of the binary on its ``--iface`` line.

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Interface
      - Built in
      - Receive
      - Transmit
      - Keying
   -

      - ``audio``
      - always (this project)
      - ``--capture`` (``--audio alsa``, ``pulse`` or ``null``)
      - ``--playback``; without ``--radio`` only the ALSA ``null`` PCM
      - VOX: ``--radio --ptt vox``

.. _readme-221-the-interface-api:

The interface API
-----------------

An interface is an ``opennmsmodem_iface`` (declared in ``mainmodem/iface.h``) passed to ``opennmsmodem_app_main()``. The program:

1. allocates one **state block** per interface for its parsed options;
2. routes the interface’s own options (listed in ``options``) to ``take()``;
3. after the shared checks, calls ``check_idle()`` of every interface that is **not** selected (to refuse their options) and
   ``check()`` of the selected one;
4. calls ``open()``, which fills an ``opennmsmodem_iface_link``:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Field
      - Meaning
   -

      - ``src``, ``sink``
      - The receive source and the transmit sink (``port/audio/opennmsmodem_port_audio.h``); the program owns and frees them
   -

      - ``stream_keyed``
      - The transmitter is keyed by the sample stream: keying follows the air time of the station, and the PTT tail applies
   -

      - ``tx_latency``
      - A measured transmit-path latency in samples, or −1 for the model (capture lag + sink latency)
   -

      - ``rx_name``, ``tx_name``, ``tx_desc``
      - Names for the start-up line (``... null -> name``) and the radio-mode line

A stream-keyed sink can fill optional operations: ``set_drive`` (follow ``DRIVELEVEL`` / ``TUNE`` changes) and ``timing`` (receive
guard after a burst, gap before the next one). An interface may also provide:

-  ``action()`` — runs *instead of* the modem;
-  ``opennmsmodem_app_set_release()`` — names a release tool; a release helper runs it when the signal handlers ask for it and normal
   shutdown cannot run.

.. _readme-222-a-minimal-program-with-two-interfaces:

A minimal program with two interfaces
-------------------------------------

.. code:: c

   #include "iface.h"
   #include "iface_mine.h"   // extern const opennmsmodem_iface opennmsmodem_iface_mine;

   int main(int argc, char **argv) {
       static const opennmsmodem_iface *const ifaces[] = {&opennmsmodem_iface_audio, &opennmsmodem_iface_mine};
       return opennmsmodem_app_main(argc, argv, ifaces, sizeof ifaces / sizeof *ifaces);
   }

``mainmodem/iface_audio.c`` is the simplest complete interface — start reading there.
