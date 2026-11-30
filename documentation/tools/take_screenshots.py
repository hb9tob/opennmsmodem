#!/usr/bin/env python3
"""Take the GUI screenshots of the manual from the real console window.

The program builds the real window of ``gui/`` (the same code a user runs), plays a scripted modem session into it
through the same entry points the host connection uses (``_handle_line`` for the command port lines, the data event for
received text, ``send_cmd`` for what the operator presses), and grabs the window from an X display. Nothing is drawn by
this script: every pixel comes from the console.

Requirements: Python 3 with tkinter, Pillow (with X11 grab support) and, optionally, CustomTkinter (the window then looks
as the released program does); an X server such as Xvfb with a screen of at least 2560x1600.

Usage::

    Xvfb :77 -screen 0 2560x1600x24 &
    DISPLAY=:77 python3 tools/take_screenshots.py en OUTDIR
    DISPLAY=:77 python3 tools/take_screenshots.py es OUTDIR

``OUTDIR`` receives the raw frames ``gui_*.png`` of that language (the Spanish ones with ``.es`` before the extension is
added by ``annotate_gui.py``, which also writes the numbered overview and the sections of the settings dialog), plus
``layout.json`` with the position of the numbered controls and of the sections of the settings dialog in the frames.
"""

import json
import os
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
GUI = os.path.join(HERE, "..", "..", "gui")

CALL, REMOTE = "TEST1", "TEST3"


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("en", "es"):
        print(__doc__)
        return 2
    lang, outdir = sys.argv[1], os.path.abspath(sys.argv[2])
    os.makedirs(outdir, exist_ok=True)
    os.environ["XDG_CONFIG_HOME"] = tempfile.mkdtemp(prefix="opennmsmodem_shots_")
    os.environ["APPDATA"] = os.environ["XDG_CONFIG_HOME"]
    sys.path.insert(0, os.path.abspath(GUI))
    shots = Shots(lang, outdir)
    shots.run()
    return 0


class FakeHost:
    """Stands in for the command and data connection: it accepts what the console sends and records it."""

    def __init__(self):
        self.sent = []

    def send_cmd(self, text):
        self.sent.append(text)
        return True

    def send_data(self, payload):
        self.sent.append(payload)
        return True

    def close(self):
        pass


class Shots:
    def __init__(self, lang, outdir):
        self.lang, self.outdir = lang, outdir
        self.layout = {}

    # ---------------------------------------------------------------- window

    def build(self, mode="HF", scale="auto"):
        """A fresh console window in the given mode, with the modem stopped."""
        import tkinter as tk
        from tkinter import font as tkfont
        import i18n
        import main_window
        import orbitron_font
        import ui_toolkit as ui
        from scale import choose_scale
        from settings import Settings

        self.tk, self.ui, self.i18n = tk, ui, i18n
        s = Settings()
        s.mode = mode
        s.mycall = CALL
        s.remote = ""
        s.addr, s.port = "127.0.0.1", 8300
        s.ui_scale = scale
        s.ui_language = self.lang
        s.modem_path = "/usr/local/bin/opennmsmodem"
        s.record_path = "/home/operator/opennmsmodem.wav"
        s.log_path = "/home/operator/opennmsmodem.log"
        s.capture, s.playback = "plughw:CARD=Device,DEV=0", "plughw:CARD=Device,DEV=0"
        i18n.set_language(i18n.resolve(self.lang))
        root = ui.make_root()
        ui.apply_scale(root, choose_scale(scale, 1.0))
        if orbitron_font.register_all() and orbitron_font.family_available(root):
            ui.set_family(orbitron_font.FAMILY)
        else:
            ui.set_family(tkfont.nametofont("TkDefaultFont").actual()["family"])
        ui.set_mono(tkfont.nametofont("TkFixedFont").actual()["family"])
        self.root = root
        self.app = main_window.App(root, s)
        self.settle(1.2)
        return self.app

    def settle(self, seconds=0.4):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.root.update()
            time.sleep(0.02)

    def close(self):
        try:
            self.app._closing = True
            for ident in self.root.tk.splitlist(self.root.tk.call("after", "info")):
                try:
                    self.root.after_cancel(ident)
                except Exception:  # noqa: BLE001
                    pass
            self.root.destroy()
        except Exception:  # noqa: BLE001
            pass

    # ---------------------------------------------------------------- modem session

    def attach(self, running=True):
        """The modem runs and the console is attached to its command port."""
        app = self.app
        app.host = FakeHost()
        app._host_ready = lambda: True
        app.host_verified = True
        app.modem.running = lambda: running
        app.last_line_at = time.monotonic()
        app.silent = False

    def lines(self, *lines):
        for line in lines:
            self.app._handle_line(line)
        self.settle(0.1)

    def engine(self, *lines):
        for line in lines:
            self.app._append(self.app.engine_text, line + "\n", "engine")

    def rx(self, text):
        data = text.encode("utf-8")
        self.app._on_host_event("data", data)

    def tx(self, text):
        self.app.chat_var.set(text)
        self.app.send_text()

    def lamps(self, *names, hold=600.0):
        """Lights the activity lamps for the whole shot."""
        for name in names:
            self.app.ind_until[name] = time.monotonic() + hold

    def spectrum(self, peak_hz, peak_db=-13.0, tx=False, floor=-92.0):
        """A SPECTRUM / TXSPECTRUM line: 128 bins of 23.4 Hz, a narrow peak and a noise floor."""
        import random
        rng = random.Random(7)
        bins = []
        for i in range(128):
            hz = i * 48000.0 / 2048.0
            v = floor + rng.uniform(-4.0, 4.0)
            if tx:
                v = -118.0 + rng.uniform(-2.0, 2.0)
            d = abs(hz - peak_hz)
            if d < 180.0:
                v = max(v, peak_db - d * 0.18)
            bins.append(max(-120.0, min(0.0, v)))
        word = "TXSPECTRUM" if tx else "SPECTRUM"
        return f"{word} {len(bins)} " + " ".join(f"{v:.1f}" for v in bins)

    def noise_spectrum(self):
        return self.spectrum(-1000.0, floor=-88.0)

    def const(self, tx, level, bps, snr, points, spread, seed=3):
        import random
        rng = random.Random(seed)
        vals = []
        for k in range(48):
            px, py = points[k % len(points)]
            vals += [int((px + rng.gauss(0, spread)) * 100), int((py + rng.gauss(0, spread)) * 100)]
        word = "TXCONST" if tx else "CONST"
        return f"{word} {level} {bps} {snr} 48 " + " ".join(str(v) for v in vals)

    def meter(self, vu, cpu, afc, sn, state):
        return f"METER VU {vu} CPU {cpu} AFC {afc} SN {sn} STATE {state}"

    # ---------------------------------------------------------------- grabbing

    def grab_rect(self):
        """Screen rectangle of the window with its menu bar (the bar sits above the area that winfo_rooty reports)."""
        r = self.root
        r.update_idletasks()
        x, y = r.winfo_rootx(), r.winfo_rooty()
        top = int(str(r.tk.call("wm", "geometry", r)).split("+")[2])
        return x, min(top, y), x + r.winfo_width(), y + r.winfo_height()

    def snap(self, name, rect=None):
        from PIL import ImageGrab
        self.settle(0.3)
        box = rect or self.grab_rect()
        img = ImageGrab.grab(bbox=box, xdisplay=os.environ.get("DISPLAY"))
        path = os.path.join(self.outdir, name + ".png")
        img.convert("RGB").save(path)
        print("  ", name, img.size)
        return box

    def snap_toplevel(self, name, find):
        """Grabs a window that opens on top of the console (a dialog, the settings window) while it is open."""
        def take():
            for w in self.root.winfo_children():
                if isinstance(w, self.tk.Toplevel) and find(w):
                    w.update_idletasks()
                    x, y = w.winfo_rootx(), w.winfo_rooty()
                    self.snap(name, (x, y, x + w.winfo_width(), y + w.winfo_height()))
                    w.destroy()
                    return
            self.root.after(150, take)
        self.root.after(500, take)

    # ---------------------------------------------------------------- scenarios

    def hf_sequence(self, prefix, mode_word, bw_word, bitrate_level, bitrate, snr, rx_text, rx_total, tx_total, peak_rx, points,
                    bps_const, tx_cq):
        """The sessions of the HF and FM chapters: stopped, idle, tune (HF), calling, connected, transmitting,
        receiving and the end of the session."""
        app = self.app
        hf = prefix == "hf"

        self.snap(f"gui_{prefix}_stopped" if hf else f"gui_{prefix}_stopped_layout")

        self.attach()
        app.log(self.i18n.t("log.host_connected"), "ok")
        self.lines("VERSION VARA HF v4.9.3" if hf else "VERSION VARA FM v4.4.3")
        self.engine("opennmsmodem 0.1.5 (HF 2300)" if hf else "opennmsmodem 0.1.5 (FM narrow)",
                    "audio: capture plughw:CARD=Device,DEV=0 at 48000 Hz, playback plughw:CARD=Device,DEV=0",
                    "ptt: vox", "host: command port 127.0.0.1:8300, data port 127.0.0.1:8301",
                    f"station {CALL} ready")
        self.lines(self.meter("-23.0", "4", "0", "--", "IDLE"), self.noise_spectrum())
        self.snap(f"gui_{prefix}_idle_running")

        if hf:
            app.drive_var.set("-10")
            app.toggle_tune()
            self.lines("PTT ON", self.meter("-23.0", "4", "0", "--", "TUNE"), self.spectrum(1500.0, -13.0, tx=False),
                       self.spectrum(1500.0, -13.0).replace("SPECTRUM", "TXSPECTRUM", 1))
            self.engine("tune: tone 1500 Hz at -10 dB")
            self.snap("gui_hf_tune")
            app.toggle_tune()
            self.lines("PTT OFF", self.noise_spectrum())

        app.remote_var.set(REMOTE)
        app.do_connect()
        self.lines("PENDING", "PTT ON", self.spectrum(1500.0, -15.0).replace("SPECTRUM", "TXSPECTRUM", 1))
        self.engine("call: " + CALL + " calls " + REMOTE)
        self.snap(f"gui_{prefix}_calling")
        self.lines("PTT OFF", "BUSY ON")
        self.engine("rx: carrier detected")
        self.lines(self.noise_spectrum())
        if hf:
            self.snap("gui_hf_calling")
        self.lines("BUSY OFF")

        now = time.monotonic()
        for k, (age, level_k, bps_k, is_tx) in enumerate(((95, 1, bitrate // 3, True), (80, 2, bitrate // 2, False),
                                                           (62, 3, int(bitrate * 0.75), True), (45, bitrate_level, bitrate, False),
                                                           (28, bitrate_level, bitrate, True), (12, bitrate_level, bitrate, False))):
            app.bps_hist.add(now - age, bps_k, is_tx, level_k)
        app._bps_dirty = True
        self.lines(f"CONNECTED {CALL} {REMOTE} {bw_word}", f"BITRATE ({bitrate_level}) {bitrate} bps" + (" TX" if True else ""),
                   "REGISTERED", "ENCRYPTION DISABLED", "UNENCRYPTED LINK", self.meter("-21.0", "6", "2", "18.0", "CONNECTED"))
        self.engine("link: connected, level " + str(bitrate_level))
        self.snap(f"gui_{prefix}_connected")

        # transmitting
        self.tx(tx_cq)
        self.lines("PTT ON", "BUFFER 0", self.spectrum(1480.0, -14.0).replace("SPECTRUM", "TXSPECTRUM", 1),
                   self.const(True, bitrate_level, bps_const, 0.0, points, 0.0),
                   f"BITRATE ({bitrate_level}) {bitrate} bps TX")
        self.engine("tx: frame, level " + str(bitrate_level), "ptt: keyed")
        if hf:
            self.snap("gui_hf_transmitting")
        self.lines("PTT OFF", "IND ACK")

        # receiving
        self.rx(rx_text)
        self.lines("IND DATA", "IND BREAK" if hf else "IND ACK", f"SN {snr}", self.meter("-19.0", "7", "3", snr, "CONNECTED"),
                   self.spectrum(peak_rx, -21.0),
                   self.const(False, bitrate_level, bps_const, snr, points, 0.05, seed=5),
                   f"BITRATE ({bitrate_level}) {bitrate} bps RX")
        self.lamps("DATA", "BREAK" if hf else "ACK")
        self.engine("rx: frame decoded, level " + str(bitrate_level))
        self.snap(f"gui_{prefix}_receiving")

        # end of the session: pad the counters to the totals of the chapter
        app.rx_bytes, app.tx_bytes = rx_total, tx_total
        self.lines("DISCONNECTED", self.meter("-23.0", "4", "0", "--", "IDLE"))
        self.snap(f"gui_{prefix}_session")

    # ---------------------------------------------------------------- menus, dialogs, settings, layout

    def find_text(self, text, root=None):
        """The widget (label or button) that shows exactly this text."""
        stack = [root or self.root]
        while stack:
            w = stack.pop()
            try:
                if w.cget("text") == text:
                    return w
            except Exception:  # noqa: BLE001
                pass
            stack.extend(w.winfo_children())
        return None

    def menus(self):
        """The three menus of the menu bar, opened one by one."""
        app, r = self.app, self.root
        r.update_idletasks()
        x = r.winfo_rootx()
        cascades = app._menubar.winfo_children()
        for index, key in ((0, "menu.file"), (1, "menu.modem"), (2, "menu.commands")):
            menu = cascades[index]
            top = self.grab_rect()[1]
            first = 1 if app._menubar.type(0) == "tearoff" else 0
            menu.post(x + app._menubar.xposition(index + first), r.winfo_rooty())
            self.settle(0.3)
            mx, my, mw, mh = menu.winfo_rootx(), menu.winfo_rooty(), menu.winfo_width(), menu.winfo_height()
            name = {"menu.file": "gui_menu_file", "menu.modem": "gui_menu_modem", "menu.commands": "gui_menu_commands"}[key]
            self.snap(name, (r.winfo_rootx(), top, max(mx + mw, r.winfo_rootx() + 330) + 6, my + mh + 6))
            menu.unpost()
            self.settle(0.2)

    def tk_font(self, app):
        from tkinter import font as tkfont
        return tkfont.nametofont("TkMenuFont")

    def dialogs(self):
        """The 'Not connected' warning and the error shown when the modem exits at start-up."""
        app = self.app
        self.snap_toplevel("gui_dialog_not_connected", lambda w: True)
        app.do_connect()                       # nothing is attached yet: the warning opens and waits for the shot
        self.settle(0.3)
        self.engine("opennmsmodem: TEST0 is not a callsign")
        self.snap_toplevel("gui_dialog_exit_error", lambda w: True)
        app._on_modem_exit(2)
        self.settle(1.5)
        self.engine_clear()
        app.log_clear = None

    def engine_clear(self):
        self.app._clear(self.app.engine_text)
        self.app._clear(self.app.monitor)

    def settings_dialog(self):
        """The whole settings dialog (every section visible), and where its sections start."""
        app = self.app
        app.open_settings()
        self.settle(0.8)
        dlg = [w for w in self.root.winfo_children() if isinstance(w, self.tk.Toplevel)][-1]
        form = None
        title = self.i18n.t("set.sec_program")
        label = self.find_text(title, dlg)
        form = label.master
        form.update_idletasks()
        need = form.winfo_reqheight()
        bar = 70 * self.ui.SCALE
        dlg.geometry(f"{int(1240 * self.ui.SCALE)}x{int(need + bar + 60)}+60+20")
        self.settle(0.8)
        dlg.update_idletasks()
        x0, y0 = dlg.winfo_rootx(), dlg.winfo_rooty()
        sections = {}
        for key, name in (("set.sec_program", "program"), ("set.sec_audio", "audio_ptt"), ("set.sec_ports", "ports_extras"),
                          ("set.sec_extras", "extras"), ("set.sec_advanced", "advanced")):
            w = self.find_text(self.i18n.t(key), dlg)
            sections[name] = w.winfo_rooty() - y0
        sections["end"] = form.winfo_rooty() + form.winfo_height() - y0
        self.layout["settings"] = sections
        self.snap("gui_settings_full", (x0, y0, x0 + dlg.winfo_width(), y0 + dlg.winfo_height()))
        dlg.destroy()
        self.settle(0.3)

    def record_layout(self):
        """Centres of the numbered controls of the overview, in the pixels of a frame of the main window."""
        app, r = self.app, self.root
        ox, oy, _, _ = self.grab_rect()

        def box(w):
            return (w.winfo_rootx() - ox, w.winfo_rooty() - oy, w.winfo_width(), w.winfo_height())

        def corner(w, dx=-14, dy=14):
            x, y, ww, hh = box(w)
            return (x + ww + dx, y + dy)

        def left(w, dx=-8):
            x, y, ww, hh = box(w)
            return (x + dx, y + hh // 2)

        t = self.i18n.t
        pts = {}
        top = r.winfo_rooty() - oy
        pts[1] = (180, top // 2 if top > 6 else 12)
        pts[2] = left(app.mode_radios["HF"], -16)
        pts[3] = left(app.led_engine.frame, -30)
        pts[4] = corner(self.find_text(t("top.scale")).master, 6, 2)
        pts[5] = corner(self.find_text(t("top.language")).master, 6, 2)
        pts[6] = corner(app.via_entry.master, -10, 12)
        pts[7] = corner(app.sw_listen.master, -10, 12)
        pts[8] = corner(app.tune_btn.master.master, -10, 12)
        pts[9] = corner(app.led_busy.frame.master.master, -10, 12)
        pts[10] = left(app.lamps["DATA"].label, -20)
        pts[11] = left(app.meter_vu.frame, -20)
        pts[12] = left(self.find_text(t("btn.connect")), -18)
        mon = app.monitor
        while mon.master is not None and mon.master.winfo_width() < 300:
            mon = mon.master
        pts[13] = corner(mon.master.master, -10, 12)
        pts[14] = corner(app.chat_entry.master.master, -10, 12)
        pts[15] = corner(app.engine_text.master.master, -10, 12)
        pts[16] = corner(app.cst_view.canvas, -12, 12)
        pts[17] = corner(app.spec_view.canvas, -12, 12)
        pts[18] = corner(app.bps_graph.canvas, -12, 12)
        pts[19] = corner(app.statusbar, -14, 10)
        self.layout["markers"] = {str(k): [int(v[0]), int(v[1])] for k, v in pts.items()}

    def run(self):
        qpsk = [(0.7, 0.7), (-0.7, 0.7), (-0.7, -0.7), (0.7, -0.7)]
        psk8 = [(1.0, 0.0), (0.7, 0.7), (0.0, 1.0), (-0.7, 0.7), (-1.0, 0.0), (-0.7, -0.7), (0.0, -1.0), (0.7, -0.7)]
        hf_texts = dict(rx_text="Roger, signal 59, QTH is the lake. Please repeat your last line.\n",
                        tx_cq=f"CQ CQ CQ de {CALL} K")

        # ---- HF: dialogs and menus first (modem stopped), then the session
        self.build("HF")
        self.dialogs()
        self.menus()
        self.settings_dialog()
        self.root.update()
        self.hf_sequence("hf", "HF", "2300", 4, 175, "21.4", rx_total=96, tx_total=148, peak_rx=1453.0, points=psk8,
                         bps_const=3, **hf_texts)
        self.record_layout()
        self.close()

        # ---- FM
        self.build("FM")
        self.app.bw_var.set("narrow")
        self.app.on_bw_change()
        self.hf_sequence("fm", "FM", "NARROW", 1, 566, "23.7", rx_total=192, tx_total=142, peak_rx=1500.0, points=qpsk,
                         bps_const=2, rx_text="Copy. Link is stable, signal 59.\n", tx_cq=f"CQ CQ CQ de {CALL} K")
        self.close()

        # ---- scale 150 % (HF, connected) and the Spanish layout are taken in their own windows
        self.build("HF", scale="150%")
        self.attach()
        self.lines("VERSION VARA HF v4.9.3", f"CONNECTED {CALL} {REMOTE} 2300", "BITRATE (4) 175 bps TX",
                   self.meter("-21.0", "6", "2", "18.0", "CONNECTED"), self.noise_spectrum())
        self.snap("gui_scale150")
        self.close()

        with open(os.path.join(self.outdir, "layout.json"), "w") as f:
            json.dump(self.layout, f, indent=1)


if __name__ == "__main__":
    sys.exit(main())
