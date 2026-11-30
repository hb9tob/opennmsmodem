"""The window opens at its last position, or centred on the first start; settings store the position."""

import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import settings as st  # noqa: E402


class WindowOriginTest(unittest.TestCase):
    def test_first_start_is_centred(self):
        self.assertEqual(st.window_origin(False, 0, 0, 1920, 1080, 800, 600), (560, 240))

    def test_stored_position_on_screen_is_used(self):
        self.assertEqual(st.window_origin(True, 300, 120, 1920, 1080, 800, 600), (300, 120))

    def test_position_almost_out_of_screen_is_centred(self):
        self.assertEqual(st.window_origin(True, 1900, 1070, 1920, 1080, 800, 600), (560, 240))

    def test_title_bar_above_top_edge_is_centred(self):
        self.assertEqual(st.window_origin(True, 100, -5, 1920, 1080, 800, 600), (560, 240))

    def test_window_larger_than_screen_is_placed_at_corner(self):
        self.assertEqual(st.window_origin(False, 0, 0, 800, 600, 1000, 900), (0, 0))


class SettingsPositionTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.dir.name, "settings.json")

    def tearDown(self):
        self.dir.cleanup()

    def test_position_round_trips(self):
        s = st.Settings()
        s.win_saved, s.win_x, s.win_y = True, 412, 96
        s.save(self.path)
        loaded = st.Settings.load(self.path)
        self.assertEqual((loaded.win_saved, loaded.win_x, loaded.win_y), (True, 412, 96))
        self.assertEqual(loaded.load_notes, [])

    def test_version_four_file_loads_without_position(self):
        with open(self.path, "w", encoding="utf-8") as f:
            json.dump({"schema": 4, "mycall": "TEST4"}, f)
        s = st.Settings.load(self.path)
        self.assertEqual((s.mycall, s.win_saved, s.schema), ("TEST4", False, st.SCHEMA))

    def test_position_of_wrong_type_is_rejected(self):
        with open(self.path, "w", encoding="utf-8") as f:
            json.dump({"schema": 5, "win_saved": True, "win_x": "left"}, f)
        s = st.Settings.load(self.path)
        self.assertEqual((s.win_x, s.load_notes), (0, [("invalid", "win_x")]))


if __name__ == "__main__":
    unittest.main()
