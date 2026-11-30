.. _readme-16-fm-digipeater-mode:

FM digipeater mode
==================

``--digi CALL`` makes the FM modem work as a digipeater station for ``CALL``:

.. code:: sh

   opennmsmodem --call TEST1-9 --fm narrow --digi TEST1-9 \
              --capture plughw:1,0 --playback plughw:1,0 --radio --ptt vox

Other stations then connect through it with ``CONNECT mycall remote VIA TEST1-9`` (or two digipeaters:
``VIA d1 d2``). Frames on digipeated links carry an extra *chain SNR* byte, so payload room per frame is slightly smaller.

   A digipeated link needs a registered caller (:ref:`readme-15-registered-speeds-optional-build-feature`). The digipeater relays connect requests only from registered callers; requests from unregistered callers are not relayed.
