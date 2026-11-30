"""The scale chosen in the window is used at every start; the environment variable only applies to "auto"."""

import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import scale  # noqa: E402


class ChooseScaleTest(unittest.TestCase):
    def run_with_env(self, env_value, setting, detected=1.0):
        with mock.patch.dict(os.environ, {"OPENNMSMODEM_GUI_SCALE": env_value}):
            return scale.choose_scale(setting, detected)

    def test_saved_choice_is_used_without_environment(self):
        self.assertEqual(self.run_with_env("", "150%"), 1.5)

    def test_saved_choice_beats_environment(self):
        self.assertEqual(self.run_with_env("1.0", "200%"), 2.0)

    def test_auto_uses_environment_when_set(self):
        self.assertEqual(self.run_with_env("1.25", "auto"), 1.25)

    def test_auto_without_environment_uses_detected_scale(self):
        self.assertEqual(self.run_with_env("", "auto", detected=1.75), 1.75)

    def test_detected_scale_is_clamped(self):
        self.assertEqual(self.run_with_env("", "auto", detected=9.0), scale.MAX_SCALE)


if __name__ == "__main__":
    unittest.main()
