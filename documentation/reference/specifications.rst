Protocol specifications (PDF)
=============================

The project ships two technical specifications (each in English and Spanish) and an addendum in ``protocols_documentation/``. They are the
companion documents of this manual: the manual explains how to *use and build* opennmsmodem; the specifications describe
the *protocol* in reproduction-grade detail.

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - File
     - Subject
   * - ``VARA_Air_Interface_Specification.pdf`` (64 pages), ``…_ES.pdf`` (65 pages)
     - **Air interface**, revision 1.0, November 2026: modulation, coding, framing, control signalling, link protocol and
       every other on-air function of the VARA HF and VARA FM modems.
   * - ``VARA_Host_Network_Interface_Specification.pdf`` (41 pages), ``…_ES.pdf`` (42 pages)
     - **Host network interface**, revision 1.0, November 2026: every byte a host application exchanges with the modem
       on the command, data, KISS and scan ports.
   * - ``VARA_Observed_Behaviours.md``, ``…_ES.md``
     - **Addendum** to both specifications: what VARA HF 4.9.3 and VARA FM 4.4.3 do on the air in the cases the specifications
       leave open (two data frames in one turn, FM lead-in after unanswered requests, writes that VARA accepts and never sends,
       speed choice), as seen by the interoperability bench.

Both documents say they are derived from the independent reference implementation, its measurements and its
interoperability tests, and that they are neither affiliated with nor endorsed by the author of VARA.

When a statement of this manual and the behaviour of the program differ, the program and its tests (see
:doc:`/testing/unit-tests`) are the reference.
