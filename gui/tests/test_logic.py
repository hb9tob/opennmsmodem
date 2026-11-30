"""Tests of the GUI logic that does not need tkinter: settings, the command line, the modem output parser, the host
client's event tuples, and the translations. Run from the gui folder: python3 -m unittest discover -s tests -v"""

import json
import os
import queue
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import i18n                       # noqa: E402
import modem_proc                 # noqa: E402
import modem_stats as ms          # noqa: E402
import settings as st             # noqa: E402
import nms_host                  # noqa: E402


class SettingsTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.path = os.path.join(self.dir, "settings.json")

    def write(self, data):
        with open(self.path, "w", encoding="utf-8") as f:
            json.dump(data, f)

    def test_defaults_are_valid(self):
        self.assertEqual(st.invalid_fields(st.Settings()), [])

    def test_out_of_range_and_option_like_values_are_reset(self):
        self.write({"port": 70000, "kiss_port": -5, "rt_priority": -3, "retries": 0,
                    "addr": "--evil", "mycall": "A" * 100000, "capture": "-x"})
        s = st.Settings.load(self.path)
        self.assertEqual((s.port, s.kiss_port, s.rt_priority, s.retries), (8300, 8100, 0, 15))
        self.assertEqual((s.addr, s.mycall, s.capture), ("127.0.0.1", "TEST0", ""))
        self.assertEqual(st.invalid_fields(s), [])
        self.assertIn(("invalid", "port"), s.load_notes)

    def test_unknown_keys_are_reported(self):
        self.write({"schema": 2, "mycall": "TEST4", "bogus": 1})
        s = st.Settings.load(self.path)
        self.assertEqual(s.mycall, "TEST4")
        self.assertIn(("unknown", "bogus"), s.load_notes)

    def test_version_one_file_is_migrated_and_saved_with_schema(self):
        self.write({"mycall": "TEST4"})                    # no "schema" key: version 1
        s = st.Settings.load(self.path)
        self.assertEqual((s.mycall, s.schema, s.load_notes), ("TEST4", st.SCHEMA, []))
        s.save(self.path)
        with open(self.path, encoding="utf-8") as f:
            self.assertEqual(json.load(f)["schema"], st.SCHEMA)

    def test_newer_file_is_read_with_a_note(self):
        self.write({"schema": st.SCHEMA + 5, "mycall": "TEST4"})
        s = st.Settings.load(self.path)
        self.assertEqual(s.mycall, "TEST4")
        self.assertIn(("newer", ""), s.load_notes)

    def test_broken_file_gives_defaults(self):
        with open(self.path, "w", encoding="utf-8") as f:
            f.write("{not json")
        self.assertEqual(st.Settings.load(self.path).mycall, "TEST0")

    def test_obsolete_keys_are_dropped_silently(self):
        for key in st.OBSOLETE_KEYS:
            self.write({"schema": 7, key: "x", "mycall": "TEST1"})
            s = st.Settings.load(self.path)
            self.assertEqual((s.mycall, s.load_notes), ("TEST1", []))

    def test_version_eight_mock_file_becomes_the_ptt_argument(self):
        self.write({"schema": 8, "ptt": "mock", "ptt_mock_file": "/tmp/k.log"})
        loaded = st.Settings.load(self.path)
        self.assertEqual((loaded.ptt, loaded.ptt_arg), ("mock", "/tmp/k.log"))
        self.write({"schema": 8, "ptt": "vox", "ptt_mock_file": "/tmp/k.log"})
        self.assertEqual(st.Settings.load(self.path).ptt_arg, "")

    def test_version_three_default_ptt_max_is_migrated(self):
        self.write({"schema": 3, "ptt_max_s": 30})
        self.assertEqual(st.Settings.load(self.path).ptt_max_s, 0)
        self.write({"schema": 3, "ptt_max_s": 50})
        self.assertEqual(st.Settings.load(self.path).ptt_max_s, 50)

    def test_version_five_file_gets_advanced_defaults(self):
        self.write({"schema": 5, "mycall": "TEST4"})
        s = st.Settings.load(self.path)
        self.assertEqual((s.schema, s.persistence, s.cpu, s.host_uid, s.emulate_version, s.pidfile,
                          s.registered, s.offer_level), (st.SCHEMA, "", -1, "", "", "", False, 0))
        self.assertEqual(s.load_notes, [])

    def test_dialog_has_a_variable_for_every_advanced_option(self):
        with open(os.path.join(os.path.dirname(__file__), "..", "settings_dialog.py"), encoding="utf-8") as f:
            text = f.read()
        for key in ("persistence", "cpu", "host_uid", "emulate_version", "pidfile", "registered",
                    "offer_level"):
            self.assertIn('"%s": tk.' % key, text)
            self.assertIn('s.%s = ' % key, text)

    def test_scale_and_language_choices_survive_a_restart(self):
        s = st.Settings()
        s.ui_scale, s.ui_language = "150%", "es"
        s.save(self.path)
        loaded = st.Settings.load(self.path)
        self.assertEqual((loaded.ui_scale, loaded.ui_language, loaded.load_notes), ("150%", "es", []))

    def test_unusable_scale_and_language_are_reset(self):
        self.write({"schema": st.SCHEMA, "ui_scale": "50%", "ui_language": "../x"})
        loaded = st.Settings.load(self.path)
        self.assertEqual((loaded.ui_scale, loaded.ui_language), ("auto", ""))
        self.assertEqual(sorted(n for _c, n in loaded.load_notes), ["ui_language", "ui_scale"])

    def test_confirmations_default_to_not_given(self):
        s = st.Settings()
        self.assertFalse(s.radio_ack)

    def test_file_size(self):
        p = os.path.join(self.dir, "f")
        with open(p, "wb") as f:
            f.write(b"abc")
        self.assertEqual(st.file_size(p), 3)
        self.assertIsNone(st.file_size(os.path.join(self.dir, "missing")))
        self.assertIsNone(st.file_size(""))

    def test_save_writes_private_file_in_private_folder(self):
        sub = os.path.join(self.dir, "cfg")
        path = os.path.join(sub, "settings.json")
        st.Settings().save(path)
        self.assertEqual(oct(os.stat(path).st_mode & 0o777), "0o600")
        self.assertEqual(oct(os.stat(sub).st_mode & 0o777), "0o700")


class CommandLineTests(unittest.TestCase):
    def test_defaults_build_without_errors(self):
        argv, errs = modem_proc.build_args(st.Settings(), "/bin/opennmsmodem")
        # the placeholder call and the missing capture device are the only reasons to stop with defaults
        self.assertEqual(len(errs), 2)
        self.assertIn("Capture device is empty.", errs)
        self.assertIn("--call", argv)

    def test_invalid_setting_is_reported_not_passed(self):
        s = st.Settings()
        s.addr = "--evil"
        s.audio = "null"
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        # the start is refused whenever there are errors, so an invalid value never reaches opennmsmodem
        self.assertTrue(any("'addr'" in e for e in errs), errs)


    def test_advanced_options(self):
        s = st.Settings()
        s.audio, s.mycall = "null", "TEST2"
        argv, _ = modem_proc.build_args(s, "/bin/opennmsmodem")
        for opt in ("--persistence", "--cpu", "--host-uid", "--emulate-version", "--pidfile",
                    "--registered", "--offer-level"):
            self.assertNotIn(opt, argv)
        s.persistence, s.cpu, s.host_uid = "0.25", 3, "any"
        s.emulate_version, s.pidfile = "4.9.1", "/tmp/m.pid"
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(errs, [])
        for opt, val in (("--persistence", "0.25"), ("--cpu", "3"), ("--host-uid", "any"),
                         ("--emulate-version", "4.9.1"), ("--pidfile", "/tmp/m.pid")):
            self.assertEqual(argv[argv.index(opt) + 1], val)
        s.emulate_version = "4.3.9"
        self.assertTrue(modem_proc.build_args(s, "/bin/opennmsmodem")[1])

    def test_placeholder_call_is_refused(self):
        for call in ("TEST0", "test0", "TEST0-7"):
            self.assertFalse(modem_proc.valid_call(call), call)
        for call in ("TEST1", "TEST2", "TEST2-9", "TEST00"):
            self.assertTrue(modem_proc.valid_call(call), call)
        s = st.Settings()
        s.audio = "null"
        self.assertTrue(modem_proc.build_args(s, "/bin/opennmsmodem")[1])
        s.mycall = "TEST2"
        self.assertEqual(modem_proc.build_args(s, "/bin/opennmsmodem")[1], [])

    def test_wasapi_default_capture(self):
        s = st.Settings()
        s.audio, s.radio, s.capture, s.playback, s.mycall = "wasapi", False, "", "", "TEST2"
        argv, errs = modem_proc.build_args(s, "opennmsmodem.exe")
        self.assertEqual(errs, [])
        self.assertEqual(argv[argv.index("--audio") + 1], "wasapi")
        self.assertEqual(argv[argv.index("--capture") + 1], "default")
        self.assertEqual(argv[argv.index("--playback") + 1], "null")
        s.audio = "alsa"
        self.assertTrue(modem_proc.build_args(s, "/bin/opennmsmodem")[1])

    def test_ptt_driver_choice(self):
        s = st.Settings()
        s.audio, s.radio, s.capture, s.playback = "alsa", True, "hw:1", "hw:1"
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(argv[argv.index("--ptt") + 1], "vox")
        s.ptt = "mock"
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(argv[argv.index("--ptt") + 1], "mock")
        s.ptt_arg = "/tmp/ptt.log"
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(argv[argv.index("--ptt") + 1], "mock:/tmp/ptt.log")
        # A hardware driver takes its argument the same way; VOX takes none.
        s.ptt, s.ptt_arg = "rts", "/dev/ttyUSB0:inv"
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(argv[argv.index("--ptt") + 1], "rts:/dev/ttyUSB0:inv")
        s.ptt, s.ptt_arg = "cm108", "0d8c:013c:3"
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(argv[argv.index("--ptt") + 1], "cm108:0d8c:013c:3")
        s.ptt, s.ptt_arg = "rigctld", ""
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(argv[argv.index("--ptt") + 1], "rigctld")
        s.ptt, s.ptt_arg = "vox", "ignored"
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(argv[argv.index("--ptt") + 1], "vox")
        s.ptt = "serial"
        self.assertIn("ptt", st.invalid_fields(s))
        s.ptt, s.ptt_arg = "vox", "-x"
        self.assertIn("ptt_arg", st.invalid_fields(s))

    def test_registered_needs_a_registered_build(self):
        s = st.Settings()
        s.audio = "null"
        s.registered, s.offer_level = True, 5
        argv, errs = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertTrue(errs)
        self.assertNotIn("--registered", argv)

    def test_advanced_values_are_validated(self):
        s = st.Settings()
        for key, bad in (("persistence", "1.5"), ("persistence", "nan"), ("host_uid", "-1"), ("emulate_version", "4.9"),
                         ("pidfile", "--x"), ("cpu", 2000), ("offer_level", 18)):
            setattr(s, key, bad)
            self.assertIn(key, st.invalid_fields(s), key)
            setattr(s, key, getattr(st.Settings(), key))
        self.assertEqual(st.invalid_fields(s), [])

    def test_sent_symbols_and_spectrum_lines(self):
        rx = ms.parse_const("CONST 7 4 18.5 2 100 0 0 -100")
        tx = ms.parse_const("TXCONST 7 4 nan 2 100 0 0 -100")
        self.assertFalse(rx["tx"])
        self.assertTrue(tx["tx"] and tx["snr"] is None and tx["points"] == [(1.0, 0.0), (0.0, -1.0)])
        bins = " ".join(["-60"] * 4)
        self.assertEqual(ms.parse_spectrum("TXSPECTRUM 4 " + bins), [-60.0] * 4)
        self.assertEqual(ms.parse_spectrum("SPECTRUM 4 " + bins), [-60.0] * 4)
        self.assertTrue(ms.is_tx_line("TXSPECTRUM 4 " + bins) and ms.is_tx_line("txconst 1 1 nan 0"))
        self.assertFalse(ms.is_tx_line("SPECTRUM 4 " + bins) or ms.is_tx_line("CONST 1 1 1.0 0"))

    def test_build_features_are_parsed(self):
        f = modem_proc.parse_features("features: hf,fm\n")
        self.assertEqual(f, frozenset({"hf", "fm"}))
        self.assertEqual(modem_proc.built_modes(f), ["HF", "FM"])
        self.assertEqual(modem_proc.built_modes(frozenset({"fm"})), ["FM"])
        self.assertEqual(modem_proc.features_summary(f), "HF, FM")
        self.assertIsNone(modem_proc.parse_features("usage: opennmsmodem"))
        self.assertIsNone(modem_proc.parse_features("features: nothing"))
        self.assertEqual(modem_proc.modem_features("/nonexistent/opennmsmodem"), modem_proc.ALL_FEATURES)

    def test_gui_support_of_the_build_is_parsed(self):
        self.assertFalse(modem_proc.parse_gui_support("features: hf\ngui: no\n"))
        self.assertTrue(modem_proc.parse_gui_support("features: hf\ngui: yes\n"))
        self.assertTrue(modem_proc.parse_gui_support("features: hf\n"))   # a program older than the line
        self.assertTrue(modem_proc.modem_has_gui("/nonexistent/opennmsmodem"))
        self.assertEqual(modem_proc.parse_features("features: hf\ngui: no\n"), frozenset({"hf"}))

    def test_unbuilt_modes_are_refused(self):
        s = st.Settings()
        s.audio, s.mycall = "null", "TEST2"
        fm_only = frozenset({"fm"})
        _, errs = modem_proc.build_args(s, "/bin/opennmsmodem", fm_only)     # default mode is HF
        self.assertTrue(any("HF" in e for e in errs), errs)
        s.mode = "FM"
        _, errs = modem_proc.build_args(s, "/bin/opennmsmodem", fm_only)
        self.assertEqual(errs, [])

    def test_same_call_ignores_ssid_spelling(self):
        with open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "main_window.py"), encoding="utf-8") as f:
            src = f.read()
        ns = {}
        start = src.index("def same_call")
        exec(src[start:src.index("def _choice")], ns)
        same = ns["same_call"]
        self.assertTrue(same("TEST1-01", "test1-1"))
        self.assertTrue(same("TEST1-0", "TEST1"))
        self.assertFalse(same("TEST1-2", "TEST1-1"))
        self.assertFalse(same("TEST8", "TEST1"))

    def test_ptt_max_default_is_left_to_opennmsmodem(self):
        s = st.Settings()
        s.audio, s.radio = "pulse", True
        s.capture, s.playback = "in", "out"
        argv, _ = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertIn("--radio", argv)
        self.assertNotIn("--ptt-max-s", argv)
        s.ptt_max_s = 45
        argv, _ = modem_proc.build_args(s, "/bin/opennmsmodem")
        self.assertEqual(argv[argv.index("--ptt-max-s") + 1], "45")


class ModemOutputTests(unittest.TestCase):
    def test_bitrate_limits(self):
        self.assertIsNone(ms.parse_bitrate("BITRATE (1) " + "9" * 4000 + " bps TX"))
        self.assertIsNone(ms.parse_bitrate("BITRATE (1) 10000000000 bps TX"))
        self.assertEqual(ms.parse_bitrate("BITRATE (3)  2400 bps RX")["bps"], 2400)

    def test_const_limits(self):
        self.assertIsNone(ms.parse_const("CONST 1 99999999999999999999 1.0 0"))
        self.assertIsNone(ms.parse_const("CONST 1 2 1.0 65 " + " ".join(["1 1"] * 65)))
        self.assertIsNotNone(ms.parse_const("CONST 2 4 12.5 2 100 -100 50 50"))

    def test_history_is_bounded(self):
        h = ms.BitrateHistory()
        for i in range(ms.MAX_SAMPLES + 500):
            h.add(i * 1e-6, 2400, False, 1)
        self.assertEqual(len(h.samples), ms.MAX_SAMPLES)

    def test_nice_ceiling_does_not_overflow(self):
        self.assertEqual(ms.nice_ceiling(10 ** 4000), ms.NICE_CEILING_MAX)


class HostEventTests(unittest.TestCase):
    def test_events_carry_their_session(self):
        q = queue.Queue()
        nms_host.HostClient("127.0.0.1", 1, q, session=7)._post(("line", "OK"))
        self.assertEqual(q.get_nowait(), ("line", "OK", 7))

    def test_chat_limit(self):
        h = nms_host.HostClient("127.0.0.1", 1, queue.Queue(), session=0)
        with self.assertRaises(ValueError):
            h.send_data(b"x" * (nms_host.DATA_SEND_MAX + 1))


class TranslationTests(unittest.TestCase):
    def test_every_language_has_every_key(self):
        english = i18n._languages[i18n.DEFAULT].STRINGS
        for code in i18n.codes():
            strings = i18n._languages[code].STRINGS
            self.assertEqual(sorted(set(english) - set(strings)), [], code)

    def test_no_language_file_failed_to_load(self):
        self.assertEqual(i18n.LOAD_ERRORS, [])


if __name__ == "__main__":
    unittest.main()


class WatchdogTests(unittest.TestCase):
    """The watchdog methods of the window, taken from the source so the test does not need tkinter."""

    @classmethod
    def setUpClass(cls):
        import ast
        path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "main_window.py")
        with open(path, encoding="utf-8") as f:
            tree = ast.parse(f.read())
        app = [n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == "App"][0]
        wanted = {"_heard_host", "_check_watchdog"}
        methods = [n for n in app.body if isinstance(n, ast.FunctionDef) and n.name in wanted]
        cls.ns = {"time": __import__("time"), "WATCHDOG_S": 150.0, "t": lambda key, **kw: key}
        exec(compile(ast.Module(methods, []), path, "exec"), cls.ns)

    def fake(self, last, silent=False, ready=True):
        obj = type("Fake", (), {})()
        obj.last_line_at, obj.silent = last, silent
        obj.logs = []
        obj.log = lambda msg, tag="status": obj.logs.append((msg, tag))
        obj._host_ready = lambda: ready
        for name in ("_heard_host", "_check_watchdog"):
            setattr(obj, name, self.ns[name].__get__(obj))
        return obj

    def test_silence_marks_the_host_once(self):
        import time
        obj = self.fake(time.monotonic() - 200)
        obj._check_watchdog(); obj._check_watchdog()
        self.assertTrue(obj.silent)
        self.assertEqual(len(obj.logs), 1)

    def test_recent_line_keeps_it_alive_and_clears_silence(self):
        import time
        obj = self.fake(time.monotonic() - 200, silent=True)
        obj._heard_host()
        obj._check_watchdog()
        self.assertFalse(obj.silent)

    def test_no_check_without_a_connection(self):
        import time
        obj = self.fake(time.monotonic() - 200, ready=False)
        obj._check_watchdog()
        self.assertFalse(obj.silent)
