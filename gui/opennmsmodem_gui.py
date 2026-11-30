#!/usr/bin/env python3
"""VARA HF / VARA FM style console for opennmsmodem.

Usage:
    python3 opennmsmodem_gui.py

Requirements: Python 3.9+ with tkinter. CustomTkinter is optional (pip install customtkinter);
without it the same window is drawn with plain tkinter widgets.
"""

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)


def enable_windows_dpi_awareness():
    """Without this, Windows scales the whole window as a bitmap and the text looks blurred on high dpi."""
    if sys.platform.startswith("win"):
        try:
            import ctypes
            ctypes.windll.shcore.SetProcessDpiAwareness(2)   # per-monitor aware (Windows 8.1 and later)
        except (OSError, AttributeError):
            try:
                ctypes.windll.user32.SetProcessDPIAware()    # Windows 7: system-wide awareness
            except (OSError, AttributeError):
                pass


def main():
    try:
        from tkinter import font as tkfont
    except ImportError:
        print("tkinter is not available. On Debian/Ubuntu: sudo apt install python3-tk", file=sys.stderr)
        return 1

    import i18n
    import ui_toolkit as ui
    import orbitron_font
    from i18n import t
    from settings import Settings
    from main_window import App
    from scale import choose_scale

    enable_windows_dpi_awareness()
    settings = Settings.load()
    i18n.set_language(i18n.resolve(settings.ui_language))
    root = ui.make_root()
    detected = ui.detect_scale(root)
    ui.apply_scale(root, choose_scale(settings.ui_scale, detected))

    note = ""
    if orbitron_font.register_all() and orbitron_font.family_available(root):
        ui.set_family(orbitron_font.FAMILY)
    else:
        ui.set_family(tkfont.nametofont("TkDefaultFont").actual()["family"])
        note = t("note.no_font")
    ui.set_mono(tkfont.nametofont("TkFixedFont").actual()["family"])

    App(root, settings, font_note=note)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
