Scale and language
==================

Scale (normal and high-dpi displays)
------------------------------------

The **SCALE** selector at the top right sets the size of the whole window: ``auto``, ``100%``, ``125%``, ``150%``,
``175%``, ``200%``, ``250%`` or ``300%``. The change is applied immediately: the window is rebuilt at the new size and
the monitor and engine log keep their text, colours, link state and modem state.

.. figure:: /_images/gui_scale150.png
   :class: screenshot
   :width: 100%
   :alt: The console at 150 percent scale.

   The console at **150 %** on a screen large enough to show it all.

* ``auto`` (the default) uses the screen's dots per inch: 96 dpi is 100 %, 192 dpi is 200 %.
* The choice is saved in the settings file, and every start uses the last scale chosen in the window. Only while the
  selector is ``auto`` does the environment variable ``OPENNMSMODEM_GUI_SCALE`` (for example ``1.5``) set the scale at
  start-up:

  .. code-block:: sh

     OPENNMSMODEM_GUI_SCALE=1.5 python3 gui/opennmsmodem_gui.py

* At start-up and after every scale change the window is sized to show all components, capped to the screen. When the
  layout is larger than the screen the body scrolls and a scrollbar appears. Measured: on 1920×1080 everything is
  visible at 100 %, 125 % and 150 %; on 2560×1440 up to about 200 %.
* On Windows the GUI declares per-monitor DPI awareness, so text stays sharp on scaled displays. The CustomTkinter and
  plain tkinter paths scale the same way.
* Every indicator, meter value and display caption reserves the width of the longest text it can show, so a new value,
  state or mode never moves the other components.

Language (English and Español)
------------------------------

The **LANGUAGE** selector switches the whole window: menus, captions, dialogs and the messages the GUI writes to the
monitor. The change is applied at once and the monitor keeps its text.

.. figure:: /_images/gui_es_stopped.png
   :class: screenshot
   :width: 100%
   :alt: The console in Spanish.

   The console in Spanish.

* The choice is saved the moment it is made and used at every start. When no language is saved the GUI uses the system
  language if it has a translation (Spanish for ``es`` locales such as ``es_AR``) and English otherwise.
* A language or scale in the file that cannot be used (a scale outside 75 %–400 %, a malformed language code) is reset
  and reported in the monitor.
* The modem's own output is *not* translated: the engine log, the VARA command names (LISTEN, CHAT, CWID …), the lines
  the modem sends and values such as ``narrow``/``wide`` or ``TEXT`` are shown as they are.

Adding a language
~~~~~~~~~~~~~~~~~

Every language is one Python file in ``gui/i18n/``: ``en.py`` (English, the reference) and ``es.py``. To add French, for
example:

1. Copy ``i18n/en.py`` to ``i18n/fr.py``.
2. Set ``NAME = "Français"`` — the name shown in the selector, written in that language.
3. Translate the values in ``STRINGS``. Keep the keys and the ``{name}`` placeholders.
4. Run ``python3 -m i18n.check`` in the ``gui`` folder. It lists the keys still missing and any placeholder that does not
   match English.

Nothing else has to change: the file is found automatically and appears in the selector after a restart. A missing key
shows the English text, and a language file that cannot be loaded (a syntax error) is skipped and reported by
``i18n.check``.
