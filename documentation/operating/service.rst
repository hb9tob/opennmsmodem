.. _readme-21-running-as-a-service-systemd:

Running as a service (systemd)
==============================

A starting point for a headless Raspberry Pi (adapt user, device names and paths):

.. code:: ini

   # /etc/systemd/system/opennmsmodem.service
   [Unit]
   Description=opennmsmodem VARA-compatible HF modem
   After=sound.target network.target

   [Service]
   User=pi
   ExecStart=/usr/local/bin/opennmsmodem --config /home/USER/.config/opennmsmodem/opennmsmodem.conf \
             --log /var/log/opennmsmodem.log --rt-priority 50 --pidfile /run/opennmsmodem.pid
   Restart=on-failure
   RestartSec=5
   LimitRTPRIO=99
   LimitMEMLOCK=infinity

   [Install]
   WantedBy=multi-user.target

.. code:: sh

   sudo systemctl daemon-reload
   sudo systemctl enable --now opennmsmodem
   journalctl -u opennmsmodem -f

``LimitRTPRIO`` and ``LimitMEMLOCK`` let a non-root user use ``--rt-priority`` (which also uses ``mlockall``).
