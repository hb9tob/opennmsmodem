.. _readme-1-what-is-opennmsmodem:

What is opennmsmodem?
=====================

**opennmsmodem** is a software modem (a “soundcard TNC”) for amateur-radio digital data. You connect the audio of a normal
HF or FM radio to your computer’s sound card, run ``opennmsmodem``, and any program that already speaks the **VARA host
protocol** (Winlink clients, packet programs, chat programs…) can use it as if it were VARA HF or VARA FM.

In plain words:

-  **On the radio side** it makes and understands audio signals: robust modulation (FSK, PSK, OFDM/QAM), turbo error
   correction, automatic speed adaptation, and an ARQ (automatic repeat request) protocol that retransmits whatever is lost.
-  **On the computer side** it opens TCP ports that look exactly like VARA’s: a *command* port, a *data* port and a *KISS*
   port.
-  **On the air** it speaks the protocol of **VARA HF** and **VARA FM** (VARA HF 4.9.0 / 4.9.3 and VARA FM 4.4.0 / 4.4.3).

It is written in plain **C11**, has no GUI, and is built with **CMake**. It is tuned for the **Raspberry Pi** (from the Pi Zero
and Pi 1 up to the Pi 5): a 16-bit fixed-point turbo decoder with **NEON / ARMv6 SIMD32** kernels, real-time scheduling and
CPU pinning. It also builds and runs on ordinary x86-64 Linux PCs.

opennmsmodem is also **a library**: the same source tree can be embedded in a parent project as a set of static libraries.
