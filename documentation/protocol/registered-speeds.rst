.. _readme-15-registered-speeds-optional-build-feature:

Registered speeds (optional build feature)
==========================================

By default, opennmsmodem behaves like an **unregistered** station: on HF its highest speed level is limited (level 4,
``OPENNMSMODEM_HF_UNREGISTERED_MAX_LEVEL``), and on FM the higher data levels are not available.

If you build with ``-DOPENNMSMODEM_REGISTERED=ON``, two extra options appear:

.. list-table::
   :header-rows: 1
   :widths: auto

   -

      - Option
      - Effect
   -

      - ``--registered``
      - Allow the registered speed levels (all data levels)
   -

      - ``--offer-level N``
      - Offer HF level N (1–17) instead of the adaptive choice

Registered behaviour also matters for **FM digipeated links**: VARA FM accepts a link through a digipeater only from a
registered caller, and opennmsmodem applies the same rule (see :ref:`readme-16-fm-digipeater-mode`).

Only enable this in the way the software you interoperate with allows; it is your responsibility to respect the licensing
terms of any software you talk to.
