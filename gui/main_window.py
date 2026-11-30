"""Operator console for opennmsmodem, laid out as a VARA HF / VARA FM style window.

The window drives opennmsmodem through the VARA host protocol (command port + data port), so every command
the console sends is the same one a VARA client sends. The mode radio switches between HF and FM; both use
the same window. The opennmsmodem extras (options the original VARA does not offer) are in Modem → Settings.
"""

import codecs
import math
import os
import re
import socket
import sys
import time
import traceback
import tkinter as tk
import queue

import i18n
import ui_toolkit as ui
from i18n import t
from ui_toolkit import P, tfont, tmono, S

# Activity indicators the modem reports as "IND <name>", and the colour of each lamp.
IND_LAMPS = [("DATA", "ok"), ("ACK", "accent"), ("IDLE", "muted"), ("NACK", "danger"),
             ("BREAK", "warn"), ("REQ", "accent"), ("QRT", "danger")]
IND_HOLD_S = 0.8     # A lamp stays lit this long after the modem reports its indicator.

from nms_host import EVENTS_MAX, HostClient
from modem_proc import (STOP_TIMEOUT_S, ModemProcess, build_args, built_modes, features_summary, find_modem, modem_features, modem_has_gui,
                        normalize_call, valid_call)
from settings import ENUM_VALUES, LOG_WARN_BYTES, file_size, window_origin
from scale import UI_SCALE_CHOICES, choose_scale, parse_scale
import displays
import modem_stats as ms

BW_HF = ("500", "2300", "2750")
BW_FM = ("narrow", "wide")
COMPRESSION = ("OFF", "TEXT", "FILES")
DRIVES = tuple(str(v) for v in range(-30, 1))
TUNE_AUTOSTOP_S = 60
MONITOR_MAX_LINES = 4000
POLL_MS = 40            # Period of the event poll while nothing is waiting.
POLL_BACKLOG_MS = 1     # Delay before the next poll while events are still queued, so Tk can redraw in between.
POLL_MAX_EVENTS = 200   # Most host events, and most modem lines, handled in one poll.
POLL_BUDGET_S = 0.02    # Longest time one poll spends handling host events.
CLOSE_FLUSH_S = 2.0     # Longest wait for queued commands to reach the modem before the window closes.
CLOSE_STEP_MS = 50      # Delay between the checks made while the window closes.
CLOSE_KILL_WAIT_S = 3.0 # Time allowed for a killed opennmsmodem to exit before the window closes anyway.
VERIFY_TIMEOUT_S = 5.0  # Time the modem host has to answer VERSION after the connection is made.
WATCHDOG_S = 150.0      # opennmsmodem sends IAMALIVE every 60 s; no line for this long means the host has hung.
MONITOR_CHUNK_MAX = 4096  # Most characters of one text chunk added to a log; the rest of a longer chunk is dropped.
ERR_REPORT_MIN_S = 1.0  # Shortest time between two internal error reports in the monitor.


def _num(text):
    # Return the value of a numeric text as a float, or None when it is not a finite number.
    try:
        value = float(text)
    except (TypeError, ValueError):
        return None
    return value if math.isfinite(value) else None


def same_call(a, b):
    """True when two calls are the same station: the SSID spellings -0N and -N, and -0, are one SSID."""
    def canon(call):
        base, _, ssid = call.strip().upper().partition("-")
        ssid = ssid.lstrip("0")
        return base, ssid
    return canon(a) == canon(b)


def _choice(key, value, previous):
    """The value typed or chosen in a combo box when it is allowed for that setting, otherwise the previous value."""
    return value if value in ENUM_VALUES[key] else previous


class App:
    def __init__(self, root, settings, font_note=""):
        self.root = root
        self.s = settings
        self.font_note = font_note
        self.events = queue.Queue(maxsize=EVENTS_MAX)
        self.session_id = 0                    # number of the current host connection; older events are dropped
        self.host = None
        self.modem = ModemProcess()
        self.pending_restart = False
        self.decoder = codecs.getincrementaldecoder("utf-8")("replace")
        self.scale_applied = False
        self._closing = False                  # set once the window starts to close
        self._close_deadline = 0.0             # monotonic time after which closing stops waiting for the modem host
        self._modem_wait_started = None        # monotonic time when the window started waiting for opennmsmodem to exit
        self._messages = []                    # (title, text) error dialogs waiting to be shown
        self._message_busy = False             # True while one of those dialogs is open
        self._err_last = float("-inf")   # monotonic time of the last internal error report

        self.link_state = "DISCONNECTED"   # DISCONNECTED / PENDING / CONNECTED
        self.remote = ""
        self.busy = False
        self.ptt = False
        self.cst_tx = False             # the constellation display shows a frame that was sent
        self._rx_const = None           # the last received frame with symbols (a parsed CONST line)
        self.sn = "--"
        self.bitrate = "--"
        self.vu_db = None      # RX level in dBFS from the modem METER line (None: no reading yet)
        self.cpu = 0.0         # CPU load of opennmsmodem, percent
        self.afc = 0.0         # AFC correction, Hz
        self.state = "--"      # link state name reported by the modem
        self.ind_until = {name: 0.0 for name, _color in IND_LAMPS}
        self.buffer = "0"
        self.version = ""
        self.tuning = False
        self.tune_started = 0.0
        self.rx_bytes = 0
        self.tx_bytes = 0
        self.bps_hist = ms.BitrateHistory()   # BITRATE lines of the modem, for the bitrate graph
        self._bps_dirty = True                # the graph must be drawn again
        self._bps_drawn = 0.0                 # monotonic time of the last graph drawing
        self.host_verified = False            # True once the connected host has answered VERSION as VARA
        self.last_line_at = 0.0               # monotonic time of the last line or data from the host
        self.silent = False                   # True while the host has sent nothing for WATCHDOG_S
        self.verify_deadline = 0.0            # monotonic time by which that answer must arrive

        self.features = modem_features(find_modem(self.s.modem_path))   # modems of the program in use
        self._build_vars()
        self._build_menu()
        self._build_ui()
        self._apply_mode()
        self._refresh_status()
        self._fit_window()
        root.after(60, self._fit_after_start)

        root.protocol("WM_DELETE_WINDOW", self.on_close)
        root.after(POLL_MS, self._poll)
        self.log(t("log.ready_note", note=self.font_note) if self.font_note else t("log.ready"))
        for code, name in getattr(self.s, "load_notes", []):
            self.log(t("log.setting_" + code, name=name), "warn")
        self.refresh_features(announce=True)
        if self.s.autostart:
            self.root.after(300, self.start_modem)

    # ------------------------------------------------------------------ variables

    def _build_vars(self):
        s = self.s
        self.mode_var = tk.StringVar(value=s.mode)
        self.mycall_var = tk.StringVar(value=s.mycall)
        self.remote_var = tk.StringVar(value=s.remote)
        self.via_var = tk.StringVar(value=s.via)
        self.bw_var = tk.StringVar(value=s.hf_bw if s.mode == "HF" else s.fm_mode)
        self.retries_var = tk.StringVar(value=str(s.retries))
        self.comp_var = tk.StringVar(value=s.compression)
        self.drive_var = tk.StringVar(value=str(s.drive_db))
        self.chat_var = tk.StringVar()
        self.listen_var = tk.IntVar(value=int(s.listen))
        self.chat_mode_var = tk.IntVar(value=int(s.chat))
        self.cwid_var = tk.IntVar(value=int(s.cwid))
        self.kiss_dcd_var = tk.IntVar(value=int(s.ignore_kiss_dcd))
        self.scale_var = tk.StringVar(value=s.ui_scale)
        self.lang_var = tk.StringVar(value=i18n.name_of(i18n.current()))

    # ------------------------------------------------------------------ menus

    def _build_menu(self):
        menu_font = tfont(9)                       # menus follow the UI scale
        bar = tk.Menu(self.root, font=menu_font)
        f = tk.Menu(bar, tearoff=0, font=menu_font)
        f.add_command(label=t("menu.save_monitor"), command=self.save_monitor)
        f.add_separator()
        f.add_command(label=t("menu.exit"), command=self.on_close)
        bar.add_cascade(label=t("menu.file"), menu=f)

        m = tk.Menu(bar, tearoff=0, font=menu_font)
        m.add_command(label=t("menu.start"), command=self.start_modem)
        m.add_command(label=t("menu.stop"), command=self.stop_modem)
        m.add_separator()
        m.add_command(label=t("menu.connect_host"), command=self.connect_host)
        m.add_command(label=t("menu.disconnect_host"), command=self.disconnect_host)
        m.add_separator()
        m.add_command(label=t("menu.settings"), command=self.open_settings)
        bar.add_cascade(label=t("menu.modem"), menu=m)

        c = tk.Menu(bar, tearoff=0, font=menu_font)
        c.add_command(label="VERSION", command=lambda: self.send_cmd("VERSION"))
        c.add_command(label=t("menu.tune_query"), command=lambda: self.send_cmd("TUNE ?"))
        c.add_command(label="CLEANTXBUFFER", command=lambda: self.send_cmd("CLEANTXBUFFER"))
        bar.add_cascade(label=t("menu.commands"), menu=c)

        old_bar = getattr(self, "_menubar", None)
        self.root.config(menu=bar)
        self._menubar = bar
        if old_bar is not None:
            old_bar.destroy()          # the menu bar of a previous build

    # ------------------------------------------------------------------ layout

    def _build_ui(self):
        r = self.root
        r.title("OPENNMSMODEM HF")
        r.minsize(*ui.min_size(r, 400, 300))
        r.grid_columnconfigure(0, weight=1)
        r.grid_rowconfigure(0, weight=1)
        self.area = ui.ScrollArea(r, P["bg"])
        self.area.grid(row=0, column=0, sticky="nsew")
        body = self.area.content
        body.grid_columnconfigure(1, weight=1)
        body.grid_rowconfigure(1, weight=1)

        # top bar: title, mode switch, LEDs
        top = tk.Frame(body, bg=P["bg"])
        top.grid(row=0, column=0, columnspan=3, sticky="ew", padx=S(14), pady=(S(10), S(4)))
        # The title keeps the room of the wider of its two texts, so the mode switch beside it does not move with the mode.
        title_box = tk.Frame(top, bg=P["bg"])
        title_box.pack(side="left")
        self.title_lbl = tk.Label(title_box, text="OPENNMSMODEM HF", bg=P["bg"], fg=P["text"], font=tfont(22, True))
        title_box.configure(width=ui.fix_width(self.title_lbl, ["OPENNMSMODEM HF", "OPENNMSMODEM FM"]),
                            height=self.title_lbl.winfo_reqheight())
        title_box.pack_propagate(False)
        self.title_lbl.pack(side="left", anchor="w")
        modes = tk.Frame(top, bg=P["bg"])
        modes.pack(side="left", padx=S(24))
        self.mode_radios = {}
        for mode in ("HF", "FM"):
            self.mode_radios[mode] = ui.radio(modes, mode, self.mode_var, mode, self.on_mode_change)
            self.mode_radios[mode].pack(side="left", padx=S(6))

        lang_box = tk.Frame(top, bg=P["bg"])
        lang_box.pack(side="right", padx=S(16))
        tk.Label(lang_box, text=t("top.language"), bg=P["bg"], fg=P["muted"], font=tfont(7, True)).pack(anchor="w")
        ui.combo(lang_box, self.lang_var, [i18n.name_of(c) for c in i18n.codes()], 130,
                 command=self.on_language_change).pack()
        scale_box = tk.Frame(top, bg=P["bg"])
        scale_box.pack(side="right", padx=S(16))
        tk.Label(scale_box, text=t("top.scale"), bg=P["bg"], fg=P["muted"], font=tfont(7, True)).pack(anchor="w")
        ui.combo(scale_box, self.scale_var, UI_SCALE_CHOICES, 110, command=self.on_scale_change).pack()

        leds = tk.Frame(top, bg=P["bg"])
        leds.pack(side="right")
        link_texts = [t("link." + state) for state in ("disconnected", "pending", "connected")]
        self.led_engine = ui.Led(leds, t("top.engine"), P["bg"], [t("word.running").upper(), t("word.stopped").upper()])
        self.led_host = ui.Led(leds, t("top.host"), P["bg"], [t("word.offline").upper(), t("word.silent").upper(),
                                                           f"{self.s.addr}:{self.s.port}"])
        self.led_link = ui.Led(leds, t("top.link"), P["bg"], link_texts)
        for led in (self.led_engine, self.led_host, self.led_link):
            led.frame.pack(side="left", padx=S(10))

        # left column
        left = tk.Frame(body, bg=P["bg"])
        left.grid(row=1, column=0, sticky="ns", padx=(S(14), S(8)), pady=S(4))

        station = ui.panel(left)
        station.pack(fill="x", pady=(S(0), S(6)))
        self._panel_title(station, t("station.title"))
        self._row(station, 1, t("station.my_call"), ui.entry(station, self.mycall_var, 150))
        self._row(station, 2, t("station.remote_call"), ui.entry(station, self.remote_var, 150))
        self.via_entry = self._row(station, 3, t("station.via"), ui.entry(station, self.via_var, 150))
        self.bw_caption = ui.label(station, t("station.bandwidth"), size=8, bold=True, muted=True)
        self.bw_caption.grid(row=4, column=0, sticky="w", padx=(S(12), S(6)), pady=S(4))
        self.bw_combo = ui.combo(station, self.bw_var, BW_HF, 150, command=self.on_bw_change)
        self.bw_combo.grid(row=4, column=1, sticky="ew", padx=(S(0), S(12)), pady=S(4))
        self._row(station, 5, t("station.retries"), ui.entry(station, self.retries_var, 150))
        self._row(station, 6, t("station.compression"), ui.combo(station, self.comp_var, COMPRESSION, 150,
                                                       command=self.on_compression))
        station.grid_columnconfigure(1, weight=1)

        ops = ui.panel(left)
        ops.pack(fill="x", pady=(S(0), S(6)))
        self._panel_title(ops, t("op.title"))
        self.sw_listen = ui.switch(ops, t("op.listen"), self.listen_var, self.on_listen)
        self.sw_listen.grid(row=1, column=0, columnspan=2, sticky="w", padx=S(12), pady=S(1))
        self.sw_chat = ui.switch(ops, t("op.chat"), self.chat_mode_var, self.on_chat)
        self.sw_chat.grid(row=2, column=0, columnspan=2, sticky="w", padx=S(12), pady=S(1))
        self.sw_cwid = ui.switch(ops, t("op.cwid"), self.cwid_var, self.on_cwid)
        self.sw_cwid.grid(row=3, column=0, columnspan=2, sticky="w", padx=S(12), pady=S(1))
        self.sw_kiss = ui.switch(ops, t("op.kiss_dcd"), self.kiss_dcd_var, self.on_kiss_dcd)
        self.sw_kiss.grid(row=4, column=0, columnspan=2, sticky="w", padx=S(12), pady=(S(1), S(8)))

        tx = ui.panel(left)
        tx.pack(fill="x", pady=(S(0), S(6)))
        self._panel_title(tx, t("tx.title"))
        self._row(tx, 1, t("tx.drive"), ui.combo(tx, self.drive_var, DRIVES, 150, command=self.on_drive))
        btns = tk.Frame(tx, bg=P["panel"])
        btns.grid(row=2, column=0, columnspan=2, sticky="ew", padx=S(12), pady=(S(6), S(10)))
        self.tune_btn = ui.button(btns, t("tx.tune"), self.toggle_tune, width=100, samples=[t("tx.stop_tune")])
        self.tune_btn.pack(side="left", padx=(S(0), S(6)))
        ui.button(btns, t("tx.cq"), self.send_cq, width=100).pack(side="left")
        tx.grid_columnconfigure(1, weight=1)

        # Live link displays: the constellation of the last received frame and the bitrate of the modem over time.
        # Link displays: a column of their own at the right of the window.
        links = tk.Frame(body, bg=P["bg"])
        links.grid(row=1, column=2, sticky="ns", padx=(S(8), S(14)), pady=S(4))
        disp = ui.panel(links)
        disp.pack(fill="x")
        self.cst_dir = self._direction_title(disp, 0, t("disp.constellation"))
        self.cst_view = displays.ConstellationView(disp, 236)
        self.cst_view.canvas.grid(row=1, column=0, columnspan=2, padx=S(12), pady=(S(0), S(3)))
        self.cst_info = tk.Label(disp, width=1, anchor="w", text=t("disp.no_frame"), bg=P["panel"], fg=P["muted"], font=tfont(8))
        self.cst_info.grid(row=2, column=0, columnspan=2, sticky="ew", padx=S(12), pady=(S(0), S(6)))
        self.spec_dir = self._direction_title(disp, 3, t("disp.spectrum"))
        self.spec_view = displays.SpectrumView(disp, 236, 110)
        self.spec_view.canvas.grid(row=4, column=0, columnspan=2, padx=S(12), pady=(S(0), S(3)))
        self.spec_info = tk.Label(disp, width=1, anchor="w", text=t("disp.no_audio"), bg=P["panel"], fg=P["muted"], font=tfont(8))
        self.spec_info.grid(row=5, column=0, columnspan=2, sticky="ew", padx=S(12), pady=(S(0), S(6)))
        tk.Label(disp, text=t("disp.bitrate"), bg=P["panel"], fg=P["accent"], font=tfont(8, True)).grid(
            row=6, column=0, columnspan=2, sticky="w", padx=S(12), pady=(S(5), S(2)))
        self.bps_graph = displays.BitrateGraph(disp, 236, 110)
        self.bps_graph.canvas.grid(row=7, column=0, columnspan=2, padx=S(12), pady=(S(0), S(3)))
        self.bps_info = tk.Label(disp, width=1, anchor="w", text=t("disp.no_frame"), bg=P["panel"], fg=P["muted"], font=tfont(8))
        self.bps_info.grid(row=8, column=0, columnspan=2, sticky="ew", padx=S(12), pady=(S(0), S(10)))
        disp.grid_columnconfigure(0, weight=1)


        # main column: status, monitor and engine log
        right = tk.Frame(body, bg=P["bg"])
        right.grid(row=1, column=1, sticky="nsew", padx=(S(8), S(8)), pady=S(4))
        right.grid_columnconfigure(0, weight=1)
        right.grid_rowconfigure(3, weight=1)

        status = ui.panel(right)
        status.grid(row=0, column=0, sticky="ew", pady=(S(0), S(6)))
        srow = tk.Frame(status, bg=P["panel"])
        srow.pack(fill="x", padx=S(12), pady=S(10))
        self.led_busy = ui.Led(srow, t("status.busy"), P["panel"], [t("status.busy"), t("status.clear")])
        self.led_ptt = ui.Led(srow, t("status.ptt"), P["panel"], [t("status.keyed"), t("status.rx")])
        self.led_buffer = ui.Led(srow, t("status.buffer"), P["panel"], ["0000000"])
        self.led_sn = ui.Led(srow, t("status.sn"), P["panel"], ["-00.0"])
        self.led_rate = ui.Led(srow, t("status.bitrate"), P["panel"], ["00000 bps TX"])
        self.led_remote = ui.Led(srow, t("status.remote"), P["panel"], ["WWWWWWW-00"])
        for led in (self.led_busy, self.led_ptt, self.led_buffer, self.led_sn, self.led_rate, self.led_remote):
            led.frame.pack(side="left", padx=S(12))
        self.led_remote.text("—")

        # Indicators and meters, as in VARA: real values from the modem's METER and IND lines.
        irow = tk.Frame(status, bg=P["panel"])
        irow.pack(fill="x", padx=S(12), pady=(S(0), S(8)))
        self.lamps = {}
        for name, color in IND_LAMPS:
            lamp = ui.Lamp(irow, t("lamp." + name.lower()), P["panel"], P[color] if color in P else color)
            lamp.label.pack(side="left", padx=S(3))
            self.lamps[name] = lamp
        mrow = tk.Frame(status, bg=P["panel"])
        mrow.pack(fill="x", padx=S(12), pady=(S(0), S(10)))
        self.meter_vu = ui.Meter(mrow, t("meter.vu"), P["panel"], -60, 0,
                                 zones=((-60, -18, "yellow"), (-18, -6, "green"), (-6, 0, "red")),
                                 samples=["-60.0 dBFS"])
        self.meter_cpu = ui.Meter(mrow, t("meter.cpu"), P["panel"], 0, 100,
                                  zones=((0, 50, "green"), (50, 80, "yellow"), (80, 100, "red")),
                                  samples=["100 %"])
        self.meter_afc = ui.Meter(mrow, t("meter.afc"), P["panel"], -200, 200, centered=True, samples=["+200 Hz"])
        self.meter_sn = ui.Meter(mrow, t("meter.sn"), P["panel"], 0, 30,
                                 zones=((0, 10, "yellow"), (10, 30, "green")), samples=["30.0 dB"])
        for meter in (self.meter_vu, self.meter_cpu, self.meter_afc, self.meter_sn):
            meter.frame.pack(side="left", fill="x", expand=True, padx=S(6))
        actions = tk.Frame(right, bg=P["bg"])
        actions.grid(row=1, column=0, sticky="ew", pady=(S(0), S(6)))
        ui.button(actions, t("btn.connect"), self.do_connect, "primary", 120).pack(side="left", padx=(S(0), S(6)))
        ui.button(actions, t("btn.disconnect"), self.do_disconnect, "secondary", 120).pack(side="left", padx=S(6))
        ui.button(actions, t("btn.abort"), self.do_abort, "danger", 100).pack(side="left", padx=S(6))
        ui.button(actions, t("btn.start_modem"), self.start_modem, "secondary", 130).pack(side="right", padx=(S(6), S(0)))
        ui.button(actions, t("btn.stop_modem"), self.stop_modem, "secondary", 120).pack(side="right", padx=S(6))

        mon_wrap = ui.panel(right)
        mon_wrap.grid(row=2, column=0, sticky="nsew", pady=(S(0), S(6)))
        right.grid_rowconfigure(2, weight=3)
        self._panel_title(mon_wrap, t("panel.monitor"))
        mon_frame, self.monitor = ui.text_box(mon_wrap, height=7)
        mon_frame.grid(row=1, column=0, sticky="nsew", padx=S(12), pady=(S(0), S(10)))
        mon_wrap.grid_rowconfigure(1, weight=1)
        mon_wrap.grid_columnconfigure(0, weight=1)
        self._tags(self.monitor)

        send = ui.panel(right)
        send.grid(row=3, column=0, sticky="nsew", pady=(S(0), S(6)))
        srow2 = tk.Frame(send, bg=P["panel"])
        srow2.pack(fill="x", padx=S(12), pady=(S(10), S(4)))
        self.chat_entry = ui.entry(srow2, self.chat_var, 600)
        self.chat_entry.pack(side="left", fill="x", expand=True, padx=(S(0), S(6)))
        self.chat_entry.bind("<Return>", lambda _e: self.send_text())
        ui.button(srow2, t("btn.send"), self.send_text, "primary", 90).pack(side="left", padx=(S(0), S(6)))
        ui.button(srow2, t("btn.clear"), self.clear_monitor, "secondary", 90).pack(side="left")

        eng = ui.panel(right)
        eng.grid(row=4, column=0, sticky="nsew")
        self._panel_title(eng, t("panel.engine_log"))
        eng_frame, self.engine_text = ui.text_box(eng, height=3, use_mono=True)
        eng_frame.grid(row=1, column=0, sticky="nsew", padx=S(12), pady=(S(0), S(10)))
        eng.grid_rowconfigure(1, weight=1)
        eng.grid_columnconfigure(0, weight=1)
        self._tags(self.engine_text)
        right.grid_rowconfigure(4, weight=1)

        # status bar
        self.statusbar = tk.Label(r, width=1, text="", anchor="w", bg=P["panel"], fg=P["muted"], font=tfont(8),
                                  highlightbackground=P["border"], highlightthickness=1, padx=S(10), pady=S(4))
        self.statusbar.grid(row=1, column=0, sticky="ew")
        self._fit_window()

    def _fit_window(self):
        """Sizes the window to show every component at the current scale. The size is limited to the desktop's
        work area; when the layout is still larger, the window opens maximized and the body scrolls. The window
        always stays resizable by hand."""
        r = self.root
        margin = S(24)
        work_w, work_h = ui.work_area(r)
        cap_w, cap_h = work_w - S(16), work_h - S(40)     # window borders and title bar
        try:
            r.state("normal")
        except tk.TclError:
            pass
        previous = None
        for _ in range(6):   # widgets settle after a few layout passes; stop when the size no longer changes
            r.update_idletasks()
            content_w = self.area.content.winfo_reqwidth() + self.area.winfo_reqwidth() - self.area.canvas.winfo_reqwidth()
            content_h = self.area.content.winfo_reqheight() + self.statusbar.winfo_reqheight()
            if (content_w, content_h) == previous:
                break
            previous = (content_w, content_h)
            w = min(content_w + margin, cap_w)
            h = min(content_h + margin, cap_h)
            gw, gh = (round(w / ui.SCALE), round(h / ui.SCALE)) if ui.USE_CTK else (w, h)
            r.geometry(f"{gw}x{gh}")
            r.minsize(*ui.min_size(r, 400, 300))
        fits = content_w + margin <= cap_w and content_h + margin <= cap_h
        if not fits:
            try:
                r.state("zoomed")          # largest window the desktop allows
            except tk.TclError:
                pass
        return fits

    def _fit_after_start(self):
        """Fonts and the window manager settle after the first draw, so the size is measured again. The window then
        goes to its last position, or to the centre of the screen on the first start."""
        self._fit_window()
        self._place_window()
        self.root.after(400, self._fit_window)     # resizing keeps the position

    def _place_window(self):
        """Moves the window to the stored position when that is still on the desktop, otherwise centres it."""
        r = self.root
        r.update_idletasks()
        w = r.winfo_width() if r.winfo_width() > 1 else r.winfo_reqwidth()
        h = r.winfo_height() if r.winfo_height() > 1 else r.winfo_reqheight()
        work_w, work_h = ui.work_area(r)
        x, y = window_origin(self.s.win_saved, self.s.win_x, self.s.win_y, work_w, work_h, w, h)
        r.geometry(f"+{x}+{y}")

    def _remember_window(self):
        """Stores the position of a window that is not maximized, so the next start opens at the same place."""
        r = self.root
        try:
            if r.state() != "normal":          # maximized or minimized: keep the last normal position
                return
            match = re.search(r"([+-]\d+)([+-]\d+)$", r.geometry())   # outer frame, as the window manager places it
        except tk.TclError:
            return
        if match:
            self.s.win_x, self.s.win_y = int(match.group(1)), int(match.group(2))
            self.s.win_saved = True

    def _panel_title(self, parent, text):
        tk.Label(parent, text=text, bg=P["panel"], fg=P["accent"], font=tfont(8, True)).grid(
            row=0, column=0, columnspan=2, sticky="w", padx=S(12), pady=(S(5), S(2)))

    def _direction_title(self, parent, row, text):
        """Title of a display with, after it, the label of the direction it shows (receive or transmit). Returns the label."""
        bar = tk.Frame(parent, bg=P["panel"])
        bar.grid(row=row, column=0, columnspan=2, sticky="w", padx=S(12), pady=(S(5), S(2)))
        tk.Label(bar, text=text, bg=P["panel"], fg=P["accent"], font=tfont(8, True)).pack(side="left")
        # The label keeps the room of the wider of its two texts, so the title bar never changes the width of the panel.
        box = tk.Frame(bar, bg=P["panel"])
        box.pack(side="left", padx=(S(8), S(0)))
        tag = tk.Label(box, bg=P["panel"], font=tfont(8, True))
        box.configure(width=ui.fix_width(tag, ["· " + t("disp.dir_rx"), "· " + t("disp.dir_tx")]),
                      height=tag.winfo_reqheight())
        box.pack_propagate(False)
        tag.pack(side="left", anchor="w")
        self._set_direction(tag, False)
        return tag

    @staticmethod
    def _set_direction(tag, tx):
        tag.configure(text="· " + (t("disp.dir_tx") if tx else t("disp.dir_rx")),
                      fg=displays.TX_DIR_COLOUR if tx else displays.RX_DIR_COLOUR)

    def _row(self, parent, r, caption, widget):
        ui.label(parent, caption, size=8, bold=True, muted=True).grid(row=r, column=0, sticky="w", padx=(S(12), S(6)), pady=S(2))
        widget.grid(row=r, column=1, sticky="ew", padx=(S(0), S(12)), pady=S(2))
        return widget

    def _tags(self, text):
        text.tag_configure("time", foreground=P["muted"])
        text.tag_configure("cmd", foreground=P["accent"], font=tmono(9, True))
        text.tag_configure("ok", foreground=P["ok"])
        text.tag_configure("warn", foreground=P["warn"])
        text.tag_configure("err", foreground=P["danger"])
        text.tag_configure("status", foreground=P["text"])
        text.tag_configure("rx", foreground=P["text"])
        text.tag_configure("tx", foreground=P["accent"])
        text.tag_configure("engine", foreground=P["muted"])

    # ------------------------------------------------------------------ scale

    def on_scale_change(self):
        # run after the combo's own event has finished, because the widgets are rebuilt
        text = self.scale_var.get()
        self.root.after(10, lambda: self.set_ui_scale(text))

    def set_ui_scale(self, text):
        try:
            parse_scale(text)
        except ValueError as e:
            ui.show_error(t("msg.scale_title"), str(e))
            self.scale_var.set(self.s.ui_scale)
            return
        if text == self.s.ui_scale and self.scale_applied:
            return
        self.s.ui_scale = text
        self._save_settings()
        scale = choose_scale(text, ui.detect_scale(self.root))
        if text == "auto" and os.environ.get("OPENNMSMODEM_GUI_SCALE", "").strip():
            self.log(t("log.scale_env"), "warn")
        if ui.USE_CTK:
            # CustomTkinter widgets cannot be destroyed and rebuilt while the window is alive (the window turns grey and stops
            # answering), so the new scale is used the next time the GUI starts.
            self.scale_applied = True
            self.log(t("log.scale_restart", scale=text), "ok")
            ui.show_info(t("msg.scale_title"), t("msg.scale_restart"))
            return
        self.rebuild_ui(scale)
        self.log(t("log.scale", scale=f"{scale:.0%}"), "ok")

    def on_language_change(self):
        # run after the combo's own event has finished, because the widgets are rebuilt
        name = self.lang_var.get()
        self.root.after(10, lambda: self.set_language(name))

    def set_language(self, name):
        code = i18n.code_for_name(name)
        if code is None:
            self.lang_var.set(i18n.name_of(i18n.current()))
            return
        if code == i18n.current():
            # The window already shows this language; the choice is still stored, so it stays when the system language changes.
            if self.s.ui_language != code:
                self.s.ui_language = code
                self._save_settings()
            self.lang_var.set(name)
            return
        i18n.set_language(code)
        self.s.ui_language = code
        self._save_settings()
        if ui.USE_CTK:
            # Same limit as the scale: the widgets are not rebuilt while the CustomTkinter window is alive.
            self.lang_var.set(name)
            ui.show_info(t("msg.language_title"), t("msg.language_restart"))
            return
        self.rebuild_ui(ui.SCALE)
        self.lang_var.set(i18n.name_of(code))
        self.log(t("log.language", name=name), "ok")

    def _save_settings(self):
        """Saves the settings. A failure is shown to the user; the settings stay in use for this session."""
        try:
            self.s.save()
            return True
        except OSError as e:
            ui.show_error(t("msg.settings_title"), t("msg.settings_save_error", error=e))
            return False

    def _link_label(self):
        return t("link." + self.link_state.lower())

    def _tune_text(self):
        return t("tx.stop_tune") if self.tuning else t("tx.tune")

    def rebuild_ui(self, scale):
        """Rebuilds the widgets at a new scale. Variables and settings are kept; monitor text keeps its colours."""
        monitor_segments = self._snapshot(self.monitor)
        engine_segments = self._snapshot(self.engine_text)
        self.area.destroy()
        self.statusbar.destroy()      # placed on the root window, so the scroll area does not remove it
        ui.apply_scale(self.root, scale)
        self.scale_applied = True
        self._build_menu()
        self._build_ui()
        self._apply_mode()
        for text, tag in monitor_segments:
            self._append(self.monitor, text, tag)
        for text, tag in engine_segments:
            self._append(self.engine_text, text, tag)
        self.tune_btn.configure(text=self._tune_text())
        self._refresh_status()
        self._fit_window()

    @staticmethod
    def _snapshot(widget):
        """Returns [(text, tag), ...] for a Text widget, so its content can be re-inserted after a rebuild."""
        segments, active = [], []
        for key, value, _index in widget.dump("1.0", "end-1c", text=True, tag=True):
            if key == "tagon":
                active.append(value)
            elif key == "tagoff" and value in active:
                active.remove(value)
            elif key == "text":
                styles = [tag for tag in active if tag != "sel"]
                segments.append((value, styles[-1] if styles else "status"))
        return segments

    # ------------------------------------------------------------------ mode

    def _apply_mode(self):
        hf = self.s.mode == "HF"
        self.title_lbl.configure(text="OPENNMSMODEM HF" if hf else "OPENNMSMODEM FM")
        self.root.title("OPENNMSMODEM HF" if hf else "OPENNMSMODEM FM")
        self.bw_caption.configure(text=t("station.bandwidth") if hf else t("station.mode"))
        self.bw_combo.configure(values=list(BW_HF if hf else BW_FM))
        self.bw_var.set(self.s.hf_bw if hf else self.s.fm_mode)
        self._enable(self.sw_cwid, hf)
        self._enable(self.via_entry, not hf)
        modes = built_modes(self.features)
        for mode, radio in self.mode_radios.items():
            self._enable(radio, mode in modes)

    def refresh_features(self, announce=False):
        """Reads the modems of the opennmsmodem program in use and offers only the modes it contains. A saved
        mode that the program lacks is replaced by the first mode it has."""
        binary = find_modem(self.s.modem_path)
        self.features = modem_features(binary)
        modes = built_modes(self.features)
        if announce and binary:
            self.log(t("log.build", built=features_summary(self.features)))
            if not modem_has_gui(binary):
                self.log(t("log.no_gui"), "warn")
        if modes and self.s.mode not in modes:
            old, self.s.mode = self.s.mode, modes[0]
            self.mode_var.set(self.s.mode)
            self.log(t("log.mode_unbuilt", old=old, new=self.s.mode), "warn")
        self._apply_mode()

    def _enable(self, widget, on):
        try:
            widget.configure(state="normal" if on else "disabled")
        except tk.TclError:
            pass

    def on_mode_change(self):
        new = self.mode_var.get()
        if new == self.s.mode:
            return
        if self._link_active():
            ui.show_warning(t("msg.mode_title"), t("msg.mode_link_active"))
            self.mode_var.set(self.s.mode)
            return
        self._collect()
        self.s.mode = new
        self._apply_mode()
        self.log(t("log.mode_set", mode=new))
        if self.modem.running():
            if ui.ask_yes_no(t("msg.restart_title"), t("msg.restart_question", old=self.prev_mode(), new=new)):
                self.stop_modem(restart=True)
            else:
                self.log(t("log.restart_for_mode"), "warn")
        self._save_settings()

    def prev_mode(self):
        return "FM" if self.s.mode == "HF" else "HF"

    def on_bw_change(self):
        value = self.bw_var.get()
        if self.s.mode == "HF":
            self.s.hf_bw = value
            if self._host_ready() and not self._link_active():
                self.send_cmd(f"BW{value}")
            elif self._link_active():
                self.log(t("msg.bw_link_active"), "warn")
        else:
            self.s.fm_mode = value
            self.log(t("log.fm_mode_restart", mode=value), "warn")

    def on_compression(self):
        self.s.compression = self.comp_var.get()
        self.send_cmd(f"COMPRESSION {self.s.compression}")

    # ------------------------------------------------------------------ switches

    def on_listen(self):
        on = bool(self.listen_var.get())
        self.s.listen = on
        self.send_cmd(f"LISTEN {'ON' if on else 'OFF'}")

    def on_chat(self):
        on = bool(self.chat_mode_var.get())
        self.s.chat = on
        self.send_cmd(f"CHAT {'ON' if on else 'OFF'}")
        if on:
            self.listen_var.set(1)
            self.s.listen = True

    def on_cwid(self):
        on = bool(self.cwid_var.get())
        self.s.cwid = on
        self.send_cmd(f"CWID {'ON' if on else 'OFF'}")

    def on_kiss_dcd(self):
        on = bool(self.kiss_dcd_var.get())
        self.s.ignore_kiss_dcd = on
        self.send_cmd(f"IGNOREKISSDCD {'ON' if on else 'OFF'}")

    def on_drive(self):
        try:
            self.s.drive_db = int(self.drive_var.get())
        except ValueError:
            return
        self.send_cmd(f"DRIVELEVEL {self.s.drive_db}")

    # ------------------------------------------------------------------ settings collection

    def _collect(self):
        s = self.s
        s.mycall = normalize_call(self.mycall_var.get())
        s.remote = normalize_call(self.remote_var.get())
        s.via = self.via_var.get().strip().upper()
        if s.mode == "HF":
            s.hf_bw = _choice("hf_bw", self.bw_var.get(), s.hf_bw)
        else:
            s.fm_mode = _choice("fm_mode", self.bw_var.get(), s.fm_mode)
        try:
            s.retries = min(max(int(self.retries_var.get()), 1), 255)
        except ValueError:
            s.retries = 15
        s.compression = _choice("compression", self.comp_var.get(), s.compression)
        s.listen = bool(self.listen_var.get())
        s.chat = bool(self.chat_mode_var.get())
        s.cwid = bool(self.cwid_var.get())
        s.ignore_kiss_dcd = bool(self.kiss_dcd_var.get())
        try:
            s.drive_db = int(self.drive_var.get())
        except ValueError:
            s.drive_db = -5

    # ------------------------------------------------------------------ modem and host

    def _host_ready(self):
        return self.host is not None and self.host.connected

    def _link_active(self):
        return self.link_state in ("CONNECTED", "PENDING")

    def _port_in_use(self):
        ports = [self.s.port, self.s.port + 1]
        if self.s.kiss_port:
            ports.append(self.s.kiss_port)
        for port in ports:
            with socket.socket() as sock:
                sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                try:
                    sock.bind((self.s.addr, port))
                except (OSError, OverflowError, ValueError):
                    return port
        return None

    def start_modem(self):
        if self.modem.running():
            self.log(t("log.already_running"), "warn")
            return
        self._collect()
        binary = find_modem(self.s.modem_path)
        if not binary:
            ui.show_error(t("msg.modem_not_found_title"),
                                 t("msg.modem_not_found"))
            return
        if not self._confirm_binary(binary):
            return
        if not self._confirm_files():
            return
        self.refresh_features(announce=True)
        argv, errs = build_args(self.s, binary, self.features)
        if errs:
            ui.show_error(t("msg.settings_title"), "\n".join(errs))
            return
        busy = self._port_in_use()
        if busy is not None:
            ui.show_error(t("msg.port_in_use_title"),
                                 t("msg.port_in_use", port=busy))
            return
        for path in (self.s.log_path if self.s.log_enabled else "", self.s.record_path if self.s.record_enabled else ""):
            if path:
                try:
                    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
                except OSError as e:
                    ui.show_error(t("msg.file_title"), t("msg.folder_error", path=path, error=e))
                    return
        self._save_settings()
        try:
            self.modem.start(argv)
        except OSError as e:
            ui.show_error(t("msg.cannot_start_title"), str(e))
            return
        self.log(t("log.starting", command=" ".join(argv)), "cmd")
        self.connect_host(engine=True)

    def _confirm_binary(self, binary):
        """Logs the absolute path of the program that will run. A program other than the one confirmed last time
        needs the user's yes, and the confirmation is kept with the settings."""
        self.log(t("log.binary_path", path=binary), "status")
        if binary == self.s.confirmed_binary:
            return True
        if ui.ask_yes_no(t("msg.binary_title"), t("msg.binary_confirm", path=binary)):
            self.s.confirmed_binary = binary
            return True
        self.log(t("log.binary_refused"), "warn")
        return False

    def _confirm_files(self):
        """Asks before a recording replaces the file it finds, and before a log file that is already large is appended
        to. Answering no cancels the start."""
        if self.s.record_enabled and self.s.record_path and os.path.exists(self.s.record_path):
            if not ui.ask_yes_no(t("msg.record_title"), t("msg.record_replace", path=self.s.record_path)):
                self.log(t("log.start_refused"), "warn")
                return False
        if self.s.log_enabled:
            size = file_size(self.s.log_path)
            if size is not None and size > LOG_WARN_BYTES:
                if not ui.ask_yes_no(t("msg.log_title"),
                                     t("msg.log_big", path=self.s.log_path, mb=size / 1048576)):
                    self.log(t("log.start_refused"), "warn")
                    return False
        return True

    def stop_modem(self, restart=False):
        self.pending_restart = restart
        if not self.modem.running():
            return
        self.log(t("log.stopping"), "warn")
        self.disconnect_host()
        self.modem.stop()

    def connect_host(self, engine=False):
        """Opens the host connection. With engine=True the modem was started by the GUI, so the attempts stop as soon as it exits."""
        if self._host_ready():
            return
        self._collect()
        self.disconnect_host()     # closes and resets a previous connection
        self.session_id += 1
        self.host = HostClient(self.s.addr, self.s.port, self.events, session=self.session_id,
                               alive=self.modem.running if engine else None)
        self.host.start()
        self.log(t("log.connecting", addr=self.s.addr, port=self.s.port, data_port=self.s.port + 1))

    def disconnect_host(self):
        if self.host is not None:
            self.host.close()
            self.host = None
            self._on_host_event("host_state", "disconnected")   # the event from close() may be dropped at shutdown

    def _begin_verify(self):
        """First step after connecting: VERSION alone. The station state is sent only after the reply shows that the peer
        speaks the VARA host protocol, so the callsign and settings never go to an unknown program."""
        self.host_verified = False
        self.verify_deadline = time.monotonic() + VERIFY_TIMEOUT_S
        self.send_cmd("VERSION", quiet=True)

    def _sync_vara(self):
        """Sends the operating state to a freshly connected modem (same commands a VARA client sends)."""
        s = self.s
        cmds = [f"MYCALL {s.mycall}"]
        if s.mode == "HF":
            cmds.append(f"BW{s.hf_bw}")
            cmds.append(f"CWID {'ON' if s.cwid else 'OFF'}")
        cmds += [
            f"RETRIES {s.retries}",
            f"COMPRESSION {s.compression}",
            f"LISTEN {'ON' if s.listen else 'OFF'}",
            f"CHAT {'ON' if s.chat else 'OFF'}",
            f"IGNOREKISSDCD {'ON' if s.ignore_kiss_dcd else 'OFF'}",
            f"DRIVELEVEL {s.drive_db}",
            # opennmsmodem extension: the METER, SPECTRUM, TXSPECTRUM, CONST, TXCONST and IND lines the meters and displays need.
            "NMSGUI ON",
        ]
        for c in cmds:
            self.send_cmd(c, quiet=True)

    def send_cmd(self, text, quiet=False):
        if not self._host_ready():
            if not quiet:
                self.log(t("log.not_connected"), "err")
            return False
        if not self.host_verified and text != "VERSION":
            if not quiet:
                self.log(t("err.host_not_verified"), "err")
            return False
        try:
            queued = self.host.send_cmd(text)
        except (OSError, ValueError) as e:
            self.log(t("log.send_failed", error=e), "err")
            return False
        if not queued:
            self.log(t("err.send_queue_full"), "err")
            return False
        if not quiet:
            self.log(f"> {text}", "cmd")
        return True

    # ------------------------------------------------------------------ link actions

    def do_connect(self):
        self._collect()
        s = self.s
        if not self._host_ready():
            ui.show_warning(t("msg.not_connected_title"), t("msg.not_connected"))
            return
        if not valid_call(s.mycall):
            ui.show_warning(t("msg.my_call_title"), t("msg.my_call_invalid"))
            return
        if not valid_call(s.remote):
            ui.show_warning(t("msg.remote_call_title"), t("msg.remote_call_invalid"))
            return
        parts = ["CONNECT", s.mycall, s.remote]
        if s.via:
            if s.mode != "FM":
                ui.show_warning(t("msg.via_title"), t("msg.via_fm_only"))
                return
            vias = s.via.split()
            if len(vias) > 2 or not all(valid_call(v) for v in vias):
                ui.show_warning(t("msg.via_title"), t("msg.via_invalid"))
                return
            parts += ["VIA"] + vias
        self._sync_vara()
        self.send_cmd(" ".join(parts))

    def do_disconnect(self):
        self.send_cmd("DISCONNECT")

    def do_abort(self):
        self.send_cmd("ABORT")

    def send_cq(self):
        self._collect()
        if not valid_call(self.s.mycall):
            ui.show_warning(t("msg.my_call_title"), t("msg.my_call_invalid"))
            return
        if self.s.mode == "HF":
            self.send_cmd(f"CQFRAME {self.s.mycall} {self.s.hf_bw}")
        else:
            self.send_cmd(f"CQFRAME {self.s.mycall}")

    def _clear_tuning(self):
        """Ends the tuning state of the window. Used when the host is lost or the modem exits, as the modem stops its
        tone then."""
        self.tuning = False
        if hasattr(self, "tune_btn"):
            self.tune_btn.configure(text=self._tune_text())

    def toggle_tune(self):
        if self.tuning:
            if self.send_cmd("TUNE OFF"):
                self.tuning = False
        else:
            self._collect()
            if self.send_cmd(f"TUNE {self.s.drive_db}"):
                self.tuning = True
                self.tune_started = time.monotonic()
        self.tune_btn.configure(text=self._tune_text())

    def send_text(self):
        text = self.chat_var.get()
        if not text:
            return
        if not self._host_ready() or not self.host_verified:
            self.log(t("log.data_not_connected"), "err")
            return
        payload = text.encode("utf-8") + b"\r"
        try:
            queued = self.host.send_data(payload)
        except (OSError, ValueError) as e:
            self.log(t("log.data_send_failed", error=e), "err")
            return
        if not queued:
            self.log(t("err.send_queue_full"), "err")
            return
        self.tx_bytes += len(payload)
        self._append(self.monitor, f"{time.strftime('%H:%M:%S')}  TX  {text}\n", "tx")
        self.chat_var.set("")

    def clear_monitor(self):
        self._clear(self.monitor)

    def save_monitor(self):
        path = ui.ask_save_file(title=t("file.save_title"), defaultextension=".txt",
                                filetypes=[(t("filetype.text"), "*.txt")], initialfile="opennmsmodem_monitor.txt",
                                parent=self.root)
        if path:
            try:
                with open(path, "w", encoding="utf-8") as f:
                    f.write(self.monitor.get("1.0", "end"))
            except OSError as e:
                ui.show_error(t("msg.file_title"), t("msg.file_error", path=path, error=e))
                return
            self.log(t("log.monitor_saved", path=path))

    def open_settings(self):
        from settings_dialog import SettingsDialog
        SettingsDialog(self)

    # ------------------------------------------------------------------ events

    def _poll(self):
        try:
            deadline = time.monotonic() + POLL_BUDGET_S
            handled = 0
            while handled < POLL_MAX_EVENTS and time.monotonic() < deadline:
                try:
                    kind, payload, session = self.events.get_nowait()
                except queue.Empty:
                    break
                handled += 1
                if session != self.session_id:
                    continue   # an event of a connection that has been closed
                try:
                    self._on_host_event(kind, payload)
                except Exception:
                    self._report_internal_error()
            for item in self.modem.drain(POLL_MAX_EVENTS):
                try:
                    if isinstance(item, tuple):
                        if item[1] == self.modem.serial:   # the exit of an earlier process is ignored
                            self._on_modem_exit(item[2])
                    else:
                        self._append(self.engine_text, item + "\n", "engine")
                except Exception:
                    self._report_internal_error()
            try:
                if self.tuning and time.monotonic() - self.tune_started > TUNE_AUTOSTOP_S:
                    self.tuning = False
                    self.tune_btn.configure(text=t("tx.tune"))
                    self.log(t("log.tune_stopped", seconds=TUNE_AUTOSTOP_S), "status")
                self._check_watchdog()
                if self._host_ready() and not self.host_verified and time.monotonic() > self.verify_deadline:
                    self.log(t("err.host_verify_timeout", seconds=VERIFY_TIMEOUT_S), "err")
                    self.disconnect_host()
                self.modem.check_stop()
                self._refresh_status()
            except Exception:
                self._report_internal_error()
        finally:
            backlog = not self.events.empty() or self.modem.pending()
            self.root.after(POLL_BACKLOG_MS if backlog else POLL_MS, self._poll)
            self._schedule_messages()

    def _ask_later(self, title, text):
        """Queues an error dialog. It is shown from the Tk loop after the current poll has been rescheduled, never
        inside the poll, so a dialog that waits for the user cannot stop the host and modem events."""
        self._messages.append((title, text))
        self._schedule_messages()

    def _schedule_messages(self):
        if self._message_busy or not self._messages or self._closing:
            return
        self.root.after(0, self._show_next_message)

    def _show_next_message(self):
        if self._message_busy or not self._messages:
            return
        title, text = self._messages.pop(0)
        self._message_busy = True
        try:
            ui.show_error(title, text)
        finally:
            self._message_busy = False
        self._schedule_messages()

    def _report_internal_error(self):
        # Write the traceback of a failed step to the monitor, at most once per ERR_REPORT_MIN_S,
        # so an error that repeats on every poll cannot flood the monitor.
        now = time.monotonic()
        if now - self._err_last < ERR_REPORT_MIN_S:
            return
        self._err_last = now
        self.log(traceback.format_exc(limit=4).rstrip(), "err")

    def _set_sn(self, text):
        # The S/N keeps its display text: one decimal place, or "--" when the modem sent no finite number.
        value = _num(text)
        self.sn = "--" if value is None else f"{value:.1f}"

    def _heard_host(self):
        self.last_line_at = time.monotonic()
        if self.silent:
            self.silent = False
            self.log(t("log.host_responding"), "ok")

    def _check_watchdog(self):
        """Marks the host as silent when nothing has arrived for WATCHDOG_S. The connection itself is kept, so the user
        decides whether to reconnect."""
        if not self._host_ready() or self.silent:
            return
        if time.monotonic() - self.last_line_at > WATCHDOG_S:
            self.silent = True
            self.log(t("err.host_silent", seconds=int(WATCHDOG_S)), "err")

    def _on_host_event(self, kind, payload):
        if kind in ("line", "data"):
            self._heard_host()
        if kind == "host_state":
            if payload == "connected":
                self.last_line_at = time.monotonic()
                self.log(t("log.host_connected"), "ok")
                self.decoder = codecs.getincrementaldecoder("utf-8")("replace")
                self._begin_verify()
            else:
                self.host_verified = False
                self.silent = False
                self.busy = False
                self.ptt = False
                self._clear_tuning()
                self._reset_meters()
                if self.link_state != "DISCONNECTED":
                    self.link_state = "DISCONNECTED"
                    self.remote = ""
                self.buffer = "0"
        elif kind == "line":
            self._handle_line(payload)
        elif kind == "data":
            self.rx_bytes += len(payload)
            text, binary = ms.monitor_text(self.decoder, payload)
            if binary:
                self._append(self.monitor, f"{time.strftime('%H:%M:%S')}  {t('monitor.rx_binary', n=len(payload))}\n",
                             "engine")
            elif text:
                self._append(self.monitor, text, "rx")
        elif kind == "error":
            self.log(payload, "err")

    def _on_modem_exit(self, code):
        self.log(t("log.modem_exited", code=code), "warn" if code == 0 else "err")
        self.disconnect_host()
        self._clear_tuning()
        self.link_state = "DISCONNECTED"
        self.remote = ""
        self.busy = False
        self.ptt = False
        self._reset_meters()
        if self.pending_restart:
            self.pending_restart = False
            self.root.after(500, self.start_modem)
        elif code not in (0, None) and not self.modem.stopping:
            self._ask_later(t("msg.exit_title"), t("msg.exit_error", code=code))

    def _handle_line(self, line):
        up = line.upper()
        if up == "BUSY ON":
            self.busy = True
            self.log(t("log.channel_busy"), "warn")
        elif up == "BUSY OFF":
            self.busy = False
            self.log(t("log.channel_clear"), "status")
        elif up == "PTT ON":
            self.ptt = True
        elif up == "PTT OFF":
            self.ptt = False
            if self.cst_tx:
                self._show_const(self._rx_const)       # the transmitted symbols give way to the last received frame
        elif up == "PENDING":
            self.link_state = "PENDING"
            self.log(t("log.pending"), "warn")
        elif up == "CANCELPENDING":
            self.link_state = "DISCONNECTED"
            self.log(t("log.call_cancelled"), "warn")
        elif up.startswith("CONNECTED "):
            parts = line.split()
            if len(parts) >= 3:
                caller, answerer = parts[1].upper(), parts[2].upper()
                self.remote = answerer if same_call(caller, self.s.mycall) else caller
            elif len(parts) == 2 and not same_call(parts[1], self.s.mycall):
                self.remote = parts[1].upper()
            else:
                self.remote = ""
            self.link_state = "CONNECTED"
            self.log(line, "ok")
        elif up == "DISCONNECTED":
            self.link_state = "DISCONNECTED"
            self.remote = ""
            self.buffer = "0"
            self.sn = "--"
            self.bitrate = "--"
            self._rx_const = None
            self._show_const(None)
            self.log(t("log.link_disconnected"), "warn")
        elif up.startswith("METER "):
            self._on_meter(line)
        elif up.startswith("IND "):
            name = up.split()[1] if len(up.split()) > 1 else ""
            if name in self.ind_until:
                self.ind_until[name] = time.monotonic() + IND_HOLD_S
        elif up.startswith("BUFFER "):
            self.buffer = line.split()[1]
        elif up.startswith("SN "):
            parts = line.split()
            self._set_sn(parts[1] if len(parts) > 1 else "--")
        elif up.startswith("BITRATE"):
            info = ms.parse_bitrate(line)
            if info:
                self.bitrate = f"{info['bps']} bps {'TX' if info['tx'] else 'RX'}"
                self.bps_hist.add(time.monotonic(), info["bps"], info["tx"], info["level"])
                self._bps_dirty = True
            self.log(line, "status")
        elif up.startswith(("CONST ", "TXCONST ")):
            data = ms.parse_const(line)
            if data is not None and data["tx"]:
                self._show_const(data)
            elif data is not None:
                self._rx_const = data
                if not self.ptt:                       # while keyed the display belongs to the frames sent
                    self._show_const(data)
        elif up.startswith(("SPECTRUM ", "TXSPECTRUM ")):
            values = ms.parse_spectrum(line)
            if values is not None:
                self._show_spectrum(values, ms.is_tx_line(line))
        elif up == "IAMALIVE":
            return
        elif up == "OK":
            return
        elif up == "WRONG":
            self.log(t("log.wrong"), "err")
        elif up.startswith("VERSION"):
            self.version = line
            if self.host_verified:
                self.log(line, "ok")
            elif up.startswith("VERSION VARA "):
                self.host_verified = True
                self.log(line, "ok")
                self._sync_vara()
            else:
                self.log(t("err.host_not_vara", reply=line), "err")
                self.disconnect_host()
        elif up.startswith("TUNE "):
            self.log(line, "status")
        else:
            self.log(line, "status")

    def _on_meter(self, line):
        # METER VU <dBFS> CPU <pct> AFC <Hz> SN <dB or --> STATE <name>
        parts = line.split()
        fields = {parts[i]: parts[i + 1] for i in range(1, len(parts) - 1, 2)}
        try:
            vu = float(fields["VU"])
            self.vu_db = vu if vu > -120.0 else None
            self.cpu = float(fields["CPU"])
            self.afc = float(fields["AFC"])
        except (KeyError, ValueError):
            return
        self._set_sn(fields.get("SN", "--"))
        self.state = fields.get("STATE", "--")

    def _reset_meters(self):
        self.vu_db = None
        self.cpu = 0.0
        self.afc = 0.0
        self.sn = "--"
        self.state = "--"
        self.bitrate = "--"
        self.bps_hist.clear()
        self._bps_dirty = True
        self._rx_const = None
        self._show_const(None)
        self._show_spectrum(None)
        self.ind_until = {name: 0.0 for name, _color in IND_LAMPS}

    def _show_spectrum(self, values, tx=False):
        """Show the averaged spectrum of the received audio, or of the audio sent when tx is set (modem_stats.parse_spectrum),
        or clear it when values is None."""
        self.spec_view.show(values, tx)
        self._set_direction(self.spec_dir, tx)
        peak = ms.spectrum_peak(values) if values else None
        if peak is None:
            self.spec_info.configure(text=t("disp.no_audio"))
        elif peak[1] <= ms.SPEC_FLOOR_DB + 0.5:
            self.spec_info.configure(text=t("disp.no_signal"))
        else:
            self.spec_info.configure(text=t("disp.peak", hz=f"{peak[0]:.0f}", db=f"{peak[1]:.0f}"))

    def _show_const(self, data):
        """Show the symbols of the last frame received or sent (a parsed CONST or TXCONST line), or clear them when data is
        None."""
        self.cst_tx = bool(data and data["tx"])
        self._set_direction(self.cst_dir, self.cst_tx)
        self.cst_view.show(data)
        if data is None:
            self.cst_info.configure(text=t("disp.no_frame"))
            return
        if data["tx"]:
            self.cst_info.configure(text=t("disp.cst_info_tx", points=ms.points_label(data["bps"]), level=data["level"]))
            return
        snr = "--" if data["snr"] is None else f"{data['snr']:.1f} dB"
        self.cst_info.configure(text=t("disp.cst_info", points=ms.points_label(data["bps"]), snr=snr, level=data["level"]))

    # ------------------------------------------------------------------ status

    def _refresh_status(self):
        engine_on = self.modem.running()
        self.led_engine.set(engine_on, P["ok"])
        self.led_engine.text(t("word.running").upper() if engine_on else t("word.stopped").upper())
        host_on = self._host_ready()
        self.led_host.set(host_on, P["warn"] if self.silent else P["ok"])
        if not host_on:
            self.led_host.text(t("word.offline").upper())
        elif self.silent:
            self.led_host.text(t("word.silent").upper())
        else:
            self.led_host.text(f"{self.s.addr}:{self.s.port}")
        linked = self.link_state == "CONNECTED"
        self.led_link.set(linked or self.link_state == "PENDING", P["ok"] if linked else P["warn"])
        self.led_link.text(self._link_label())

        self.led_busy.set(self.busy, P["warn"])
        self.led_busy.text(t("status.busy") if self.busy else t("status.clear"))
        self.led_ptt.set(self.ptt, P["danger"])
        self.led_ptt.text(t("status.keyed") if self.ptt else t("status.rx"))
        self.led_buffer.text(str(self.buffer))
        self.led_sn.text(self.sn)
        self.led_rate.text(self.bitrate)
        self.led_remote.text(self.remote or "—")

        now = time.monotonic()
        for name, lamp in self.lamps.items():
            lamp.set(self.ind_until.get(name, 0.0) > now)
        if self._bps_dirty or now - self._bps_drawn >= 0.5:
            self._bps_dirty = False
            self._bps_drawn = now
            self.bps_graph.show(self.bps_hist.window(now), now)
            last = self.bps_hist.last()
            if last is None:
                ui.set_text(self.bps_info, t("disp.no_frame"))
            else:
                ui.set_text(self.bps_info, t("disp.last_frame", bps=last[1], direction="TX" if last[2] else "RX", level=last[3]))
        if self.vu_db is None:
            self.meter_vu.set(None, "--")
        else:
            self.meter_vu.set(max(-60.0, min(0.0, self.vu_db)), f"{self.vu_db:.1f} dBFS")
        self.meter_cpu.set(min(100.0, self.cpu), f"{self.cpu:.0f} %")
        self.meter_afc.set(max(-200.0, min(200.0, self.afc)), f"{self.afc:+.0f} Hz")
        snr = _num(self.sn)
        if snr is None:
            self.meter_sn.set(None, "--")
        else:
            self.meter_sn.set(max(0.0, min(30.0, snr)), f"{snr:.1f} dB")

        hf = self.s.mode == "HF"
        bw = self.s.hf_bw + " Hz" if hf else self.s.fm_mode
        ui.set_text(self.statusbar, t("status.line1", mode=self.s.mode, bw=bw, call=self.s.mycall,
                                      engine=t("word.running") if engine_on else t("word.stopped"),
                                      host=t("word.connected") if host_on else t("word.offline"),
                                      link=self._link_label(), rx=self.rx_bytes, tx=self.tx_bytes))

    # ------------------------------------------------------------------ text helpers

    def log(self, message, tag="status"):
        self._append(self.monitor, f"{time.strftime('%H:%M:%S')}  {message}\n", tag)

    def _append(self, widget, text, tag):
        if len(text) > MONITOR_CHUNK_MAX:
            text = text[:MONITOR_CHUNK_MAX] + " [...]"
        widget.configure(state="normal")
        at_bottom = widget.yview()[1] >= 0.999
        widget.insert("end", text, tag)
        lines = int(widget.index("end-1c").split(".")[0])
        if lines > MONITOR_MAX_LINES:
            widget.delete("1.0", f"{lines - MONITOR_MAX_LINES // 2}.0")
        if at_bottom:
            widget.see("end")
        widget.configure(state="disabled")

    def _clear(self, widget):
        widget.configure(state="normal")
        widget.delete("1.0", "end")
        widget.configure(state="disabled")

    # ------------------------------------------------------------------ close

    def on_close(self):
        if self._closing:
            return
        self._closing = True
        try:
            self._collect()
            self._remember_window()
            self._save_settings()
            if self._host_ready():
                if self.tuning:
                    self.send_cmd("TUNE OFF", quiet=True)
                    self.tuning = False
                if self._link_active():
                    self.send_cmd("ABORT", quiet=True)
        except Exception:
            self._report_internal_error()   # closing goes on: the window must always close
        self._close_deadline = time.monotonic() + CLOSE_FLUSH_S
        self._close_step()

    def _close_step(self):
        """One step of closing, scheduled with after() so the Tk loop keeps running. The steps: wait briefly for the
        queued commands, close the host connection, send SIGINT to opennmsmodem and kill it when it does not exit in time,
        then destroy the window. An error in a step never stops the closing: the window is destroyed in every case."""
        try:
            if self._close_wait():
                self.root.after(CLOSE_STEP_MS, self._close_step)
                return
        except Exception:
            self._report_internal_error()
        self._destroy_window()

    def _close_wait(self):
        """Runs one closing step. Returns True while the closing has to wait for the host writers or for the modem."""
        now = time.monotonic()
        if self.host is not None:
            if not self.host.commands_sent() and now < self._close_deadline:
                return True
            self.disconnect_host()
        if self.modem.running():
            if self._modem_wait_started is None:
                self.modem.stop()
                self._modem_wait_started = now
            if now - self._modem_wait_started >= STOP_TIMEOUT_S and not self.modem.kill():
                if sys.stderr is not None:   # pythonw has no stderr
                    sys.stderr.write("opennmsmodem could not be killed: the process may still be running\n")
            if now - self._modem_wait_started < STOP_TIMEOUT_S + CLOSE_KILL_WAIT_S:
                return True
        return False

    def _destroy_window(self):
        """Destroys the main window and ends the Tk loop, whatever state the widgets are in."""
        try:
            self.root.destroy()
        except Exception:
            try:
                self.root.quit()
            except Exception:
                pass
