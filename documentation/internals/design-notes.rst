.. _readme-27-design-notes-for-contributors:

Design notes for contributors
=============================

-  **Determinism first.** No ``-ffast-math``, no FMA contraction, fixed evaluation order. Tests compare exact behaviour.
-  **Time is samples.** All timers are in 48 kHz samples (``opennmsmodem_time``); no wall-clock calls inside the protocol logic.
-  **Pure state machines.** ARQ sessions have no I/O of their own; everything flows through explicit inputs and outputs.
-  **The audio loop never blocks.** Logging goes through a queue; the host servers poll the non-blocking network port from the
   modem thread, so a slow or absent client never delays a block.
-  **Bounded everything.** Command lines (1024 B), client output queues (4 MiB), host data buffer (600 000 B), thread stacks.
-  **Fail closed on transmit.** Anything that could send audio to the wrong place or key a radio by accident is refused at
   start-up.
-  **The libraries never allocate.** Memory comes from the ``opennmsmodem_allocator`` the program installs; release it with ``opennmsmodem_free()``. A library
   function that needs a buffer asks ``opennmsmodem_malloc()`` / ``opennmsmodem_calloc()``, never the C library.
-  **Doxygen everywhere.** Every file has a header with its license and origin; every public declaration is documented.
-  **Formatting.** Use the provided ``.clang-format``.
-  **Before you send a change:** build with ``-DOPENNMSMODEM_WERROR=ON``, run ``ctest``, and run an ``address,undefined`` build; if
   you touched anything on the air path, run the interoperability bench.
