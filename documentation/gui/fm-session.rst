An FM session with constellation
================================

FM links differ from HF in a few visible ways: the speed levels are **PSK/QAM from the start** (so the constellation
display is live even without registered speeds), there is **no CW identification**, a link can go **through digipeaters**
(**VIA**), and the bandwidth is chosen as a **MODE** (narrow, wide) when the modem starts. The walk-through below is the
same sequence as :doc:`hf-session` in FM *narrow* mode, between two stations.

Switching to FM
---------------

Press the **FM** radio button at the top. If the modem is running the GUI asks to restart it in FM mode.

.. figure:: /_images/gui_fm_idle_running.png
   :class: screenshot
   :width: 100%
   :alt: FM mode, modem running and idle.

   FM, modem running: the title reads ``OPENNMSMODEM FM``, the field below *STATION* is **MODE** (narrow), the VIA field
   is available, and the **CWID** switch is greyed out. On FM nothing is announced when a client attaches (HF
   sends ``BUSY ON/OFF``).

Calling and answering
---------------------

.. figure:: /_images/gui_fm_calling.png
   :class: screenshot
   :width: 100%
   :alt: FM mode, calling.

   Calling in FM. LINK shows PENDING. The FM modem sends a connect record (record 0) and waits for the answer.

.. figure:: /_images/gui_fm_connected.png
   :class: screenshot
   :width: 100%
   :alt: FM mode, connected.

   Connected: ``CONNECTED TEST1 TEST3 NARROW`` in the monitor, with the link at level 1 (``BITRATE (1) 566 bps``).

Data on FM
----------

.. figure:: /_images/gui_fm_receiving.png
   :class: screenshot
   :width: 100%
   :alt: FM mode, receiving data with the constellation shown.

   Receiving on FM narrow at level 1: **DATA** and **ACK** lamps lit, SN 23.7 dB, the bit-rate graph shows the frame of
   566 bit/s and the **constellation** shows the four ideal points of QPSK on the I/Q axes
   (*4 points, 2 bit/symbol · frame SNR 27.2 dB*). A green point means a good frame SNR; white, yellow and red mean
   progressively worse reception, as VARA draws it.

.. figure:: /_images/gui_fm_session.png
   :class: screenshot
   :width: 100%
   :alt: FM mode, after several messages.

   After a longer exchange the monitor holds the whole conversation; the footer shows ``RX 192 B · TX 142 B``. While
   the audio is silent the spectrum shows *no signal* but the constellation still holds the last received frame until
   the link is closed.

VIA digipeaters
---------------

On FM you can route a call through one or two digipeaters. Type their call signs in **VIA**, separated by a space (for
example ``DIGI2 DIGI1``). The GUI validates every call and refuses more than two (*Use one or two valid digipeater call
signs*). The call is sent as ``CONNECT mycall remote VIA d1 [d2]``. A digipeated link needs a *registered* caller: like VARA FM,
the digipeater relays connect requests only from registered callers (:doc:`/protocol/registered-speeds`). The
digipeater station itself runs ``--digi CALL`` — in the GUI the **FM digipeater** switch in :doc:`settings`; see
:doc:`/operating/digipeater`.

FM modes in the settings
------------------------

The two modes **narrow** and **wide** differ in channel width and the speed levels available (see
:doc:`/operating/modes` and :doc:`/protocol/speed-levels`). Changing the mode while the modem runs needs a restart
(``FM mode narrow: restart opennmsmodem to apply.``).
