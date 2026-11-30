"""Smoke test: the window builds and closes. It runs only when a display is available (CI runs it under xvfb-run)."""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


class WindowSmokeTest(unittest.TestCase):
    def test_window_builds_and_closes(self):
        try:
            import tkinter as tk
        except ImportError:
            self.skipTest("tkinter is not installed")
        try:
            root = tk.Tk()
        except tk.TclError:
            self.skipTest("no display: run under xvfb-run")
        try:
            import main_window
            from settings import Settings
            app = main_window.App(root, Settings())
            root.update()
            self.assertIsNotNone(app.monitor)
            # The window offers only the modes of the opennmsmodem build it found (all of them when none was found).
            self.assertTrue(app.features)
            self.assertIn(app.s.mode, main_window.built_modes(app.features))
            root.update_idletasks()
        finally:
            root.destroy()


if __name__ == "__main__":
    unittest.main()
