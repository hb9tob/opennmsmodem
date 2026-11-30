.. _readme-4-quick-start-in-five-minutes:

Quick start in five minutes
===========================

.. code:: sh

   # 1. Dependencies

   ## Debian / Ubuntu / Raspberry Pi OS
   sudo apt install build-essential cmake pkg-config zlib1g-dev libasound2-dev libpulse-dev

   ## Fedora
   sudo dnf install gcc make cmake pkgconf-pkg-config zlib-devel alsa-lib-devel pulseaudio-libs-devel

   # 2. Build
   cmake -S opennmsmodem -B opennmsmodem/build -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_NATIVE=ON
   cmake --build opennmsmodem/build -j4          # use -j1 on a Pi Zero / Pi 1
   sudo cmake --install opennmsmodem/build       # installs /usr/local/bin/opennmsmodem

   # 3. Find your sound card
   opennmsmodem --list-devices

   # 4. Run it (HF, 2300 Hz, USB sound card, VOX keying)
   opennmsmodem --call TEST1 --hf 2300 \
       --capture  plughw:CARD=Device,DEV=0 \
       --playback plughw:CARD=Device,DEV=0 \
       --radio --ptt vox

   # 5. From another terminal, check that it answers like VARA
   printf 'VERSION\r' | nc -q1 127.0.0.1 8300
   # → VERSION VARA HF v4.9.3

No radio yet? Try it with **no hardware at all**:

.. code:: sh

   opennmsmodem --call TEST1 --hf 500 --audio null
   printf 'VERSION\r' | nc -q1 127.0.0.1 8300
