C API reference
===============

The pages below are **generated at build time** from the Doxygen-style comments of the headers (``tools/gen_api.py``), so
they always match the source. Each page lists the types, macros and functions of one library or port with the
documentation written in the header.

.. toctree::
   :maxdepth: 1

   generated/common
   generated/hf
   generated/fm
   generated/network
   generated/mainmodem
   generated/port_audio
   generated/port_network
   generated/port_system
   generated/port_ptt

See :doc:`/internals/source-tree` for how the libraries fit together and :doc:`/internals/embedding` for how to use them
from another CMake project. The libraries never allocate memory themselves; the allocation interface is described in
:doc:`/getting-started/how-it-works`.
