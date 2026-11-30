"""Settings dialog: program path, audio and PTT, host ports, and the opennmsmodem extras with their files."""

import dataclasses
import os
import queue
import threading
import tkinter as tk

import ui_toolkit as ui
from i18n import t
from ui_toolkit import P, tfont, S
from modem_proc import (features_summary, find_modem, modem_features, modem_registered, normalize_call,
                        scan_devices)
from settings import AUDIO_CHOICES, DEFAULT_AUDIO, PTT_CHOICES, Settings, file_size, invalid_fields

SCAN_POLL_MS = 100   # How often the dialog checks whether a device scan has finished.


class SettingsDialog:
    def __init__(self, app):
        self.app = app
        self.s = app.s
        self.win = ui.toplevel(app.root)
        self.win.title(t("set.title"))
        self.win.geometry(ui.window_size(app.root, 660, 840) + "+60+30")
        self.win.minsize(*ui.min_size(app.root, 380, 320))
        self.win.transient(app.root)
        ui.grab_later(self.win, 150, self._grab)
        self._scanning = False
        self._rescan = False        # a quiet scan was asked while another one ran
        self._quiet_scan = False
        self._scan_results = None

        self.v = {
            "modem_path": tk.StringVar(value=self.s.modem_path),
            "audio": tk.StringVar(value=self.s.audio),
            "capture": tk.StringVar(value=self.s.capture),
            "playback": tk.StringVar(value=self.s.playback),
            "radio": tk.IntVar(value=int(self.s.radio)),
            "tx_buffer_ms": tk.StringVar(value=str(self.s.tx_buffer_ms)),
            "ptt": tk.StringVar(value=self.s.ptt),
            "ptt_arg": tk.StringVar(value=self.s.ptt_arg),
            "ptt_lead_ms": tk.StringVar(value=str(self.s.ptt_lead_ms)),
            "ptt_tail_ms": tk.StringVar(value=str(self.s.ptt_tail_ms)),
            "ptt_max_s": tk.StringVar(value=str(self.s.ptt_max_s)),
            "port": tk.StringVar(value=str(self.s.port)),
            "kiss_port": tk.StringVar(value=str(self.s.kiss_port) if self.s.kiss_port else "off"),
            "rt_priority": tk.StringVar(value=str(self.s.rt_priority)),
            "autostart": tk.IntVar(value=int(self.s.autostart)),
            "quiet": tk.IntVar(value=int(self.s.quiet)),
            "record_path": tk.StringVar(value=self.s.record_path),
            "log_path": tk.StringVar(value=self.s.log_path),
            "digi_enabled": tk.IntVar(value=int(self.s.digi_enabled)),
            "digi_call": tk.StringVar(value=self.s.digi_call),
            "record_enabled": tk.IntVar(value=int(self.s.record_enabled)),
            "log_enabled": tk.IntVar(value=int(self.s.log_enabled)),
            "persistence": tk.StringVar(value=self.s.persistence),
            "cpu": tk.StringVar(value=str(self.s.cpu) if self.s.cpu >= 0 else ""),
            "host_uid": tk.StringVar(value=self.s.host_uid),
            "emulate_version": tk.StringVar(value=self.s.emulate_version),
            "pidfile": tk.StringVar(value=self.s.pidfile),
            "registered": tk.IntVar(value=int(self.s.registered)),
            "offer_level": tk.StringVar(value=str(self.s.offer_level) if self.s.offer_level else ""),
        }
        self.registered_build = modem_registered(find_modem(self.s.modem_path))

        body = tk.Frame(self.win, bg=P["bg"])
        body.pack(fill="both", expand=True, padx=S(12), pady=S(12))

        # buttons stay pinned at the bottom; the form scrolls when the window is too small for it
        bar = tk.Frame(body, bg=P["bg"])
        bar.pack(side="bottom", fill="x", pady=(S(10), S(0)))
        ui.button(bar, t("btn.save"), self.save, "primary", 110).pack(side="right")
        ui.button(bar, t("btn.cancel"), self.win.destroy, "secondary", 110).pack(side="right", padx=S(8))

        self.scroll = ui.ScrollArea(body, P["bg"])
        self.scroll.pack(side="top", fill="both", expand=True)
        self.form = ui.panel(self.scroll.content)
        self.form.pack(fill="both", expand=True)
        f = self.form
        f.grid_columnconfigure(1, weight=1)

        r = 0
        def section(title):
            nonlocal r
            r += 1
            tk.Label(f, text=title, bg=P["panel"], fg=P["accent"], font=tfont(8, True)).grid(
                row=r, column=0, columnspan=3, sticky="w", padx=S(12), pady=(S(10), S(2)))
            r += 1

        def field(caption, widget, extra=None):
            nonlocal r
            ui.label(f, caption, size=8, bold=True, muted=True).grid(row=r, column=0, sticky="w", padx=(S(12), S(6)), pady=S(3))
            widget.grid(row=r, column=1, sticky="ew", padx=(S(0), S(6)), pady=S(3))
            if extra is not None:
                extra.grid(row=r, column=2, padx=(S(0), S(12)), pady=S(3))
            r += 1

        section(t("set.sec_program"))
        field(t("set.modem_path"), ui.entry(f, self.v["modem_path"], 300),
              ui.button(f, t("btn.browse"), self.browse_modem, width=80))
        field(t("set.found"), ui.label(f, find_modem(self.s.modem_path) or t("common.not_found"), size=8, muted=True))
        field(t("set.autostart"), ui.switch(f, t("set.autostart_switch"), self.v["autostart"]))
        field(t("set.quiet"), ui.switch(f, t("set.quiet_switch"), self.v["quiet"]))
        field(t("set.rt_priority"), ui.entry(f, self.v["rt_priority"], 80))

        section(t("set.sec_audio"))
        field(t("set.audio_backend"), ui.combo(f, self.v["audio"], AUDIO_CHOICES, 200, command=self.on_audio_change))
        self.capture_combo = ui.combo(f, self.v["capture"], [], 300, editable=True)
        field(t("set.capture"), self.capture_combo)
        self.playback_combo = ui.combo(f, self.v["playback"], [], 300, editable=True)
        self.scan_button = ui.button(f, t("btn.scan"), self.scan, width=110)
        field(t("set.playback"), self.playback_combo, self.scan_button)
        field(t("set.radio"), ui.switch(f, t("set.radio_switch"), self.v["radio"]))
        field(t("set.tx_buffer"), ui.entry(f, self.v["tx_buffer_ms"], 80))
        field(t("set.ptt"), ui.combo(f, self.v["ptt"], PTT_CHOICES, 200))
        field(t("set.ptt_arg"), ui.entry(f, self.v["ptt_arg"], 300), ui.label(f, t("set.ptt_arg_hint"), size=8, muted=True))
        field(t("set.ptt_lead"), ui.entry(f, self.v["ptt_lead_ms"], 80))
        field(t("set.ptt_tail"), ui.entry(f, self.v["ptt_tail_ms"], 80))
        field(t("set.ptt_max"), ui.entry(f, self.v["ptt_max_s"], 80))

        section(t("set.sec_ports"))
        field(t("set.command_port"), ui.entry(f, self.v["port"], 80))
        field(t("set.kiss_port"), ui.entry(f, self.v["kiss_port"], 80))
        field(t("set.address"), ui.label(f, t("set.loopback", addr=self.s.addr), size=8, muted=True))

        section(t("set.sec_extras"))
        features = modem_features(find_modem(self.s.modem_path))
        field(t("set.built"), ui.label(f, features_summary(features), size=8, muted=True))
        field(t("set.digi"), ui.switch(f, t("set.digi_switch"), self.v["digi_enabled"]))
        field(t("set.digi_call"), ui.entry(f, self.v["digi_call"], 150))
        field(t("set.recording"), ui.switch(f, t("set.recording_switch"), self.v["record_enabled"]))
        field(t("set.recording_file"), ui.entry(f, self.v["record_path"], 300),
              ui.button(f, t("btn.browse"), lambda: self.browse_save("record_path", ".wav"), width=80))
        field(t("set.record_size"), ui.label(f, self._size_text(self.s.record_path), size=8, muted=True))
        field(t("set.log"), ui.switch(f, t("set.log_switch"), self.v["log_enabled"]))
        field(t("set.log_path"), ui.entry(f, self.v["log_path"], 300),
              ui.button(f, t("btn.browse"), lambda: self.browse_save("log_path", ".log"), width=80))
        field(t("set.log_size"), ui.label(f, self._size_text(self.s.log_path), size=8, muted=True))

        section(t("set.sec_advanced"))
        field(t("set.persistence"), ui.entry(f, self.v["persistence"], 80), ui.label(f, t("set.persistence_hint"), size=8, muted=True))
        field(t("set.cpu"), ui.entry(f, self.v["cpu"], 80), ui.label(f, t("set.cpu_hint"), size=8, muted=True))
        field(t("set.host_uid"), ui.entry(f, self.v["host_uid"], 120), ui.label(f, t("set.host_uid_hint"), size=8, muted=True))
        field(t("set.emulate_version"), ui.entry(f, self.v["emulate_version"], 120),
              ui.label(f, t("set.emulate_version_hint"), size=8, muted=True))
        field(t("set.pidfile"), ui.entry(f, self.v["pidfile"], 300))
        if self.registered_build:
            field(t("set.registered"), ui.switch(f, t("set.registered_switch"), self.v["registered"]))
            field(t("set.offer_level"), ui.entry(f, self.v["offer_level"], 80), ui.label(f, t("set.offer_level_hint"), size=8, muted=True))
        else:
            field(t("set.registered"), ui.label(f, t("set.registered_absent"), size=8, muted=True))
        # the devices of the backend in use are listed when the dialog opens
        self.win.after(250, lambda: self.scan(quiet=True))

    @staticmethod
    def _size_text(path):
        size = file_size(path) if path else None
        return t("set.file_none") if size is None else t("set.file_size", mb=size / 1048576)

    def _confirm_risky(self, s):
        """One-time confirmation for radio mode. Returns False when the user answers no,
        and the settings are then not saved."""
        if s.radio and not s.radio_ack:
            if not ui.ask_yes_no(t("msg.radio_title"), t("msg.radio_confirm"), parent=self.win):
                return False
            s.radio_ack = True
        return True

    def _grab(self):
        try:
            self.win.grab_set()
        except tk.TclError:
            pass

    def browse_modem(self):
        path = ui.ask_open_file(title=t("set.dialog_program"), parent=self.win)
        if path:
            self.v["modem_path"].set(path)

    def browse_save(self, key, ext):
        path = ui.ask_save_file(title=t("file.save_as"), defaultextension=ext, parent=self.win)
        if path:
            self.v[key].set(path)

    def on_audio_change(self):
        """A new audio backend lists its devices at once."""
        self.scan(quiet=True)

    def scan(self, quiet=False):
        # The device scan runs on a worker thread, so the dialog stays responsive while opennmsmodem lists the devices.
        # A quiet scan (opening the dialog, choosing a backend) only fills the lists and shows no message.
        if self._scanning:
            if quiet:
                self._rescan = True
            return
        binary = find_modem(self.v["modem_path"].get().strip())
        audio = self.v["audio"].get()
        if audio == "null":
            if not quiet:
                ui.show_info(t("set.scan_title"), t("set.null_no_devices"), parent=self.win)
            return
        if not binary:
            if not quiet:
                ui.show_error("opennmsmodem", t("set.set_program_first"), parent=self.win)
            return
        self._quiet_scan = quiet
        self._scanning = True
        self._set_scan_busy(True)
        self._scan_results = queue.Queue(maxsize=1)
        threading.Thread(target=self._scan_worker, args=(binary, audio, self._scan_results),
                         name="device-scan", daemon=True).start()
        self.win.after(SCAN_POLL_MS, self._check_scan)

    @staticmethod
    def _scan_worker(binary, audio, results):
        # Runs on the worker thread: it does not touch any Tk widget, it only passes on the outcome.
        try:
            results.put(("ok", scan_devices(binary, audio)))
        except Exception as e:  # noqa: BLE001  (show any failure to the user)
            results.put(("error", str(e)))

    def _check_scan(self):
        try:
            kind, payload = self._scan_results.get_nowait()
        except queue.Empty:
            try:
                self.win.after(SCAN_POLL_MS, self._check_scan)
            except tk.TclError:
                pass   # the dialog was closed while the scan ran
            return
        self._scanning = False
        self._set_scan_busy(False)
        quiet = self._quiet_scan
        if self._rescan:
            # The backend changed while this scan ran: its list belongs to the old backend, so scan again.
            self._rescan = False
            self.scan(quiet=True)
            return
        if kind == "error":
            if not quiet:
                ui.show_error(t("set.scan_failed_title"), payload, parent=self.win)
            return
        found = payload
        if not found["capture"] and not found["playback"]:
            if not quiet:
                ui.show_info(t("set.scan_title"), found["raw"] or t("set.no_devices"), parent=self.win)
            return
        self.capture_combo.configure(values=list(found["capture"]))
        self.playback_combo.configure(values=list(found["playback"]))
        if not quiet:
            ui.show_info(t("set.scan_title"),
                         t("set.scan_summary", capture=len(found["capture"]), playback=len(found["playback"])),
                         parent=self.win)

    def _set_scan_busy(self, busy):
        try:
            self.scan_button.configure(state="disabled" if busy else "normal")
        except (ValueError, TypeError, tk.TclError):
            pass

    def save(self):
        # The edits go to a copy: the live settings change only when every field of the copy is valid and saved.
        s = dataclasses.replace(self.s)
        try:
            s.modem_path = self.v["modem_path"].get().strip()
            s.audio = self.v["audio"].get().strip() or DEFAULT_AUDIO
            s.capture = self.v["capture"].get().strip()
            s.playback = self.v["playback"].get().strip()
            s.radio = bool(self.v["radio"].get())
            s.tx_buffer_ms = int(self.v["tx_buffer_ms"].get())
            s.ptt = self.v["ptt"].get()
            s.ptt_arg = self.v["ptt_arg"].get().strip()
            s.ptt_lead_ms = int(self.v["ptt_lead_ms"].get())
            s.ptt_tail_ms = int(self.v["ptt_tail_ms"].get())
            s.ptt_max_s = int(self.v["ptt_max_s"].get())
            s.port = int(self.v["port"].get())
            kiss = self.v["kiss_port"].get().strip().lower()
            s.kiss_port = 0 if kiss in ("", "off", "0") else int(kiss)
            s.rt_priority = int(self.v["rt_priority"].get() or 0)
            s.cpu = int(self.v["cpu"].get().strip() or -1)
            if self.registered_build:
                s.offer_level = int(self.v["offer_level"].get().strip() or 0)
        except ValueError:
            ui.show_error(t("msg.settings_title"), t("set.numbers_expected"), parent=self.win)
            return
        s.autostart = bool(self.v["autostart"].get())
        s.quiet = bool(self.v["quiet"].get())
        s.record_path = self.v["record_path"].get().strip()
        s.log_path = self.v["log_path"].get().strip()
        s.persistence = self.v["persistence"].get().strip()
        s.host_uid = self.v["host_uid"].get().strip()
        s.emulate_version = self.v["emulate_version"].get().strip()
        s.pidfile = self.v["pidfile"].get().strip()
        if self.registered_build:
            s.registered = bool(self.v["registered"].get())
        s.digi_enabled = bool(self.v["digi_enabled"].get())
        s.digi_call = normalize_call(self.v["digi_call"].get())
        s.record_enabled = bool(self.v["record_enabled"].get())
        s.log_enabled = bool(self.v["log_enabled"].get())

        bad = invalid_fields(s)
        if bad:
            message = t("set.tx_buffer_range") if "tx_buffer_ms" in bad else t("set.out_of_range")
            ui.show_error(t("msg.settings_title"), message, parent=self.win)
            return
        if not self._confirm_risky(s):
            return
        if s.log_path:
            try:
                os.makedirs(os.path.dirname(os.path.abspath(s.log_path)), exist_ok=True)
            except OSError as e:
                ui.show_error(t("msg.file_title"), t("msg.folder_error", path=s.log_path, error=e), parent=self.win)
                return
        try:
            s.save()
        except OSError as e:
            ui.show_error(t("msg.settings_title"), str(e), parent=self.win)
            return
        for f in dataclasses.fields(Settings):
            setattr(self.s, f.name, getattr(s, f.name))
        self.app.refresh_features()
        self.app.log(t("log.settings_saved") + (t("log.restart_to_apply") if self.app.modem.running() else ""),
                     "ok")
        self.win.destroy()
