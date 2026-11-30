Compression
===========

A VARA link may compress its data. The mode is chosen by the *caller* and is announced in the session header (HF) or
the connect record (FM); the host selects it with the ``COMPRESSION`` command (``OFF``, ``ON``, ``TEXT``, ``FILES``;
``ON`` means ``TEXT``) or the GUI's **COMPRESSION** box.

.. list-table::
   :header-rows: 1
   :widths: 14 86

   * - Mode
     - Behaviour
   * - ``OFF``
     - No compression.
   * - ``TEXT``
     - **VARA text compression**: a dictionary-based coder that compresses the beginning of the queue into one frame.
       opennmsmodem first tries about **150 bytes** (``OPENNMSMODEM_TC_TRIAL_BYTES``) and compresses a turn only when the
       compressed trial is shorter than its input. The decompressor is bounded (**282 344 bytes per frame**). The
       built-in dictionary is ``textcomp_dict.inc``.
   * - ``FILES``
     - **Deflate chunks** (zlib), intended for B2F binary transfers: the host data is collected after a pause into
       chunks with a 2-byte header (deflate flag and length). A chunk that cannot be decompressed cancels the transfer:
       the host receives a log line and the data that follows on the link is discarded.

Registered and unregistered callers
-----------------------------------

An **unregistered caller** does not get compression on the original VARA, and opennmsmodem behaves the same way: with an
unregistered caller the compression stays off. (The interoperability bench checks the matrix: ``B-COMP*`` cases in
:doc:`/testing/interop-bench`.)

Practical choice
----------------

* Winlink message sessions: ``FILES`` (set by the application, or choose it in the GUI).
* Keyboard chat or plain text: ``TEXT``.
* Already compressed data (zip, jpeg): ``OFF`` or ``FILES`` — the text compressor falls back to sending the frame
  uncompressed when the trial is not shorter.
