#!/usr/bin/env python3
"""The opennmsmodem GUI as a witness of every interop test.

For each opennmsmodem station of the bench there is one GUI window (gui/main_window.py, the program a user runs) on the
X display of the bench: the screen of the session by default, so the windows can be watched while the tests run, or a
private Xvfb when there is none. The bench keeps its own host client (it drives the test); every line and every data byte that client
receives from the modem is also handed to the window through a small host server of this module, so the window shows
exactly what the modem told its host: link state, call, indicators, meters, spectrum, constellation, bitrate and the
received text. The window starts like a real session (it connects, asks VERSION, sends the station settings, enables the
extension lines) and after every test case the bench checks that the window processed everything the modem sent and that
its link state agrees with the modem.

Three parts:
    MirrorServer  the host interface (command port and data port) the window connects to.
    GuiMirror     starts the window process, serves it, and checks it after each case.
    probe_main    the window process: builds the real window, runs its event loop and answers JSON requests.

The window process is this same file started with --probe; the bench never imports tkinter.
"""

import argparse
import collections
import json
import os
import queue
import random
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time

EXT_RE = re.compile(r"^(METER|TXSPECTRUM|SPECTRUM|TXCONST|CONST|IND)\b")
MIRROR_VERSION = "VERSION VARA opennmsmodem bench mirror"
PENDING_MAX = 20000     # lines or data chunks kept for a window that has not connected yet


class MirrorError(Exception):
    """The window could not be started or does not answer."""


def _free_pair(host="127.0.0.1"):
    """Two adjacent free TCP ports (command, data)."""
    for _ in range(200):
        port = random.randint(20000, 60000)
        socks = []
        try:
            for p in (port, port + 1):
                s = socket.socket()
                s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                s.bind((host, p))
                s.listen(1)
                socks.append(s)
            return socks
        except OSError:
            for s in socks:
                s.close()
    raise MirrorError("no free pair of adjacent TCP ports for the GUI mirror")


class MirrorServer:
    """Plays the modem for the window. Lines and data from the real modem go through line() and data(); the window's own
    commands are answered here (VERSION with a VARA reply, everything else OK) and never reach the modem."""

    def __init__(self, log, name):
        self.log = log
        self.name = name
        self.lock = threading.Lock()
        self.listeners = []
        self.cmd = None
        self.dat = None
        self.out_cmd = collections.deque()
        self.out_dat = collections.deque()
        self.lines = 0           # lines handed to the window, extension lines included
        self.ext_lines = 0
        self.data_bytes = 0
        self.replies = 0         # lines the server itself sent (answers to the window's commands)
        self.commands = []       # commands the window sent
        self.closed = False
        self.port = 0

    def start(self):
        self.listeners = _free_pair()
        self.port = self.listeners[0].getsockname()[1]
        for which, sock in enumerate(self.listeners):
            threading.Thread(target=self._accept, args=(which, sock), daemon=True).start()
        return self

    def _accept(self, which, lsock):
        while not self.closed:
            try:
                s, _ = lsock.accept()
            except OSError:
                return
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            with self.lock:
                old = self.cmd if which == 0 else self.dat
                if which == 0:
                    self.cmd = s
                else:
                    self.dat = s
            if old:
                self._drop(old)
            if which == 0:
                threading.Thread(target=self._read_cmd, args=(s,), daemon=True).start()
            self._flush(which)

    @staticmethod
    def _drop(sock):
        try:
            sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            sock.close()
        except OSError:
            pass

    def _read_cmd(self, sock):
        buf = b""
        while True:
            try:
                chunk = sock.recv(4096)
            except OSError:
                return
            if not chunk:
                return
            buf += chunk
            while True:
                m = re.search(rb"[\r\n]", buf)
                if not m:
                    break
                raw, buf = buf[:m.start()], buf[m.end():]
                if not raw:
                    continue
                text = raw.decode("latin-1")
                with self.lock:
                    self.commands.append(text)
                    self.replies += 1
                reply = MIRROR_VERSION if text.upper() == "VERSION" else "OK"
                try:
                    sock.sendall(reply.encode("latin-1") + b"\r")
                except OSError:
                    return

    def _send(self, which, payload):
        with self.lock:
            sock = self.cmd if which == 0 else self.dat
            queue_ = self.out_cmd if which == 0 else self.out_dat
            if sock is None:
                if len(queue_) < PENDING_MAX:
                    queue_.append(payload)
                return
        try:
            sock.sendall(payload)
        except OSError:
            with self.lock:
                if (self.cmd if which == 0 else self.dat) is sock:
                    if which == 0:
                        self.cmd = None
                    else:
                        self.dat = None
                if len(queue_) < PENDING_MAX:
                    queue_.append(payload)

    def _flush(self, which):
        while True:
            with self.lock:
                queue_ = self.out_cmd if which == 0 else self.out_dat
                payload = queue_.popleft() if queue_ else None
                sock = self.cmd if which == 0 else self.dat
            if payload is None or sock is None:
                return
            try:
                sock.sendall(payload)
            except OSError:
                return

    def line(self, text):
        """A line the modem sent to the bench's host client."""
        with self.lock:
            self.lines += 1
            if EXT_RE.match(text):
                self.ext_lines += 1
        self._send(0, text.encode("latin-1", "replace") + b"\r")

    def data(self, chunk):
        """Bytes the modem sent on the data port to the bench's host client."""
        with self.lock:
            self.data_bytes += len(chunk)
        self._send(1, bytes(chunk))

    def counts(self):
        with self.lock:
            return {"lines": self.lines, "ext": self.ext_lines, "data": self.data_bytes, "replies": self.replies,
                    "commands": list(self.commands)}

    def close(self):
        self.closed = True
        for s in self.listeners + [self.cmd, self.dat]:
            if s:
                self._drop(s)


def user_display_choices():
    """The scale and language last chosen in the user's own GUI: (ui_scale, ui_language) from its settings file, or the
    defaults ("auto", "") when there is no usable file. The file is the one the GUI itself reads (opennmsmodem_gui/settings.json
    in the user's config folder), looked up before the window of the bench gets a folder of its own."""
    if os.name == "nt":
        base = os.environ.get("APPDATA") or os.path.expanduser("~")
    else:
        base = os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    try:
        with open(os.path.join(base, "opennmsmodem_gui", "settings.json"), encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        return "auto", ""
    scale, lang = data.get("ui_scale"), data.get("ui_language")
    return (scale if isinstance(scale, str) else "auto"), (lang if isinstance(lang, str) else "")


class GuiMirror:
    """One GUI window for one opennmsmodem station of the bench."""

    def __init__(self, station, display, gui_dir, shots="all"):
        self.st = station
        self.ctx = station.ctx
        self.display = display          # the bench's Display object of the X display of the windows
        self.gui_dir = gui_dir
        self.shots = shots
        self.name = "gui(%s)" % station.role
        self.server = MirrorServer(self.ctx.log, self.name)
        self.proc = None
        self.replies = queue.Queue()
        self.req_lock = threading.Lock()
        self.cfg = None
        self.logf = None
        self.base = None               # extension counters at the start of the current case

    # Start and stop

    def log_path(self):
        return os.path.join(self.ctx.logs, "gui_%s_%s_%s.log" % (self.st.role, self.st.mode[0], self.st.mode[1]))

    def start(self):
        a = self.ctx.args
        self.server.start()
        self.cfg = tempfile.mkdtemp(prefix="opennmsmodem_gui_cfg_")
        env = dict(os.environ)
        env["DISPLAY"] = self.display.display
        env["XDG_CONFIG_HOME"] = self.cfg
        env["APPDATA"] = self.cfg
        env.pop("WAYLAND_DISPLAY", None)
        env["PYTHONUNBUFFERED"] = "1"
        scale, lang = user_display_choices()
        spec = {"ui_scale": scale, "ui_language": lang, "gui_dir": self.gui_dir, "port": self.server.port, "call": self.st.call, "mode": self.st.mode[0],
                "bw": self.st.mode[1], "drive_db": a.opennmsmodem_drive_db, "retries": a.retries,
                "engine_log": getattr(self.st, "engine_log", None)}
        argv = [sys.executable, os.path.abspath(__file__), "--probe", json.dumps(spec)]
        self.logf = open(self.log_path(), "ab")
        self.ctx.log.info("%s: starting the GUI window on %s: %s" % (self.name, self.display.display, " ".join(argv[:2])))
        self.proc = subprocess.Popen(argv, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.logf,
                                     start_new_session=True)
        threading.Thread(target=self._read_replies, daemon=True).start()
        deadline = time.monotonic() + self.ctx.t(45)
        state = None
        while time.monotonic() < deadline:
            if self.proc.poll() is not None:
                self._fail("the GUI window exited at start-up (status %s)" % self.proc.returncode)
            state = self.state(timeout=3.0, quiet=True)
            if state and state.get("host_verified") and state.get("version"):
                break
            time.sleep(0.5)
        else:
            self._fail("the GUI window did not connect and verify the host interface in time (last state %s)" % (state,))
        want = ["MYCALL %s" % self.st.call, "NMSGUI ON"]
        cmds = self.server.counts()["commands"]
        # The window sends its settings right after the VERSION answer; give it a moment.
        end = time.monotonic() + self.ctx.t(5)
        while any(w not in cmds for w in want) and time.monotonic() < end:
            time.sleep(0.2)
            cmds = self.server.counts()["commands"]
        missing = [w for w in want if w not in cmds]
        if missing:
            self._fail("the GUI window did not send %s (it sent %s)" % (missing, cmds))
        self.ctx.log.ok("%s: window up, host verified (%s), it configured the station with %s" % (
            self.name, state.get("version"), cmds))
        self.mark()
        return self

    def _fail(self, msg):
        tail = ""
        try:
            with open(self.log_path(), "rb") as f:
                tail = b"\n".join(f.read().splitlines()[-25:]).decode("utf-8", "replace")
        except OSError:
            pass
        self.stop()
        raise MirrorError("%s: %s\nend of %s:\n%s\n(install tkinter / customtkinter, or run the bench with --gui off)" % (
            self.name, msg, self.log_path(), tail))

    def stop(self):
        if self.proc and self.proc.poll() is None:
            try:
                self._send({"cmd": "quit"})
                self.proc.wait(8)
            except (subprocess.TimeoutExpired, OSError):
                self.proc.kill()
                self.proc.wait(5)
        self.proc = None
        self.server.close()
        if self.logf:
            self.logf.close()
            self.logf = None

    # Requests to the window process

    def _read_replies(self):
        proc = self.proc
        for raw in proc.stdout:
            try:
                self.replies.put(json.loads(raw.decode("utf-8", "replace")))
            except ValueError:
                continue
        self.replies.put(None)

    def _send(self, req):
        self.proc.stdin.write((json.dumps(req) + "\n").encode())
        self.proc.stdin.flush()

    def request(self, req, timeout=10.0):
        with self.req_lock:
            if self.proc is None or self.proc.poll() is not None:
                return None
            while True:
                try:
                    self.replies.get_nowait()
                except queue.Empty:
                    break
            try:
                self._send(req)
                rep = self.replies.get(timeout=timeout)
            except (OSError, queue.Empty):
                return None
            return rep

    def state(self, timeout=10.0, quiet=False):
        return self.request({"cmd": "state"}, timeout)

    def screenshot(self, path):
        return bool(self.display.screenshot(path))

    # Checks

    def mark(self):
        """Counters at the start of a case, so its metrics show only what the case produced."""
        self.st.host_left = False
        self.base = self.server.counts()
        st = self.state(timeout=5.0)
        self.base_state = st

    def verify(self, tc):
        """After a case: the window processed everything the modem sent, shows no internal error and agrees with the
        modem about the link."""
        ctx = self.ctx
        label = self.name
        deadline = time.monotonic() + ctx.t(6)
        host = self.st.host
        while True:
            st = self.state(timeout=5.0)
            if st is None:
                tc.check(False, "%s: the GUI window does not answer (process %s)" % (
                    label, "gone" if self.proc is None or self.proc.poll() is not None else "alive"))
                return
            c = self.server.counts()
            caught_up = st["lines"] - c["replies"] >= c["lines"] and st["rx_bytes"] >= c["data"]
            linked = host is not None and host.connected
            # While the host is away the modem tells the window nothing, so the window keeps the link it last saw.
            agrees = getattr(self.st, "host_left", False) or (st["link"] == "CONNECTED") == linked
            if (caught_up and agrees) or time.monotonic() >= deadline:
                break
            time.sleep(0.2)
        tc.check(caught_up, "%s: the window handled all %d lines and %d data bytes the modem sent (it handled %d lines, %d bytes)" % (
            label, c["lines"], c["data"], st["lines"] - c["replies"], st["rx_bytes"]))
        tc.check(agrees, "%s: the window shows the link as %s%s, the modem's host client sees it %s" % (
            label, st["link"], " with %s" % st["remote"] if st["remote"] else "", "up" if linked else "down"))
        tc.check(st["host_verified"] and st["host_connected"], "%s: the window keeps its host connection (verified=%s connected=%s)" % (
            label, st["host_verified"], st["host_connected"]))
        tc.check(not st["internal_errors"], "%s: the window reported no internal error%s" % (
            label, (": " + st["internal_errors"][0][:300]) if st["internal_errors"] else ""))
        base = self.base or {"lines": 0, "ext": 0, "data": 0}
        bs = getattr(self, "base_state", None) or {}
        delta = {"lines": c["lines"] - base["lines"], "extension_lines": c["ext"] - base["ext"],
                 "data_bytes": c["data"] - base["data"],
                 "meter": st["counts"].get("METER", 0) - bs.get("counts", {}).get("METER", 0),
                 "ind": st["counts"].get("IND", 0) - bs.get("counts", {}).get("IND", 0),
                 "const": st["counts"].get("CONST", 0) - bs.get("counts", {}).get("CONST", 0),
                 "spectrum": st["counts"].get("SPECTRUM", 0) - bs.get("counts", {}).get("SPECTRUM", 0),
                 "txconst": st["counts"].get("TXCONST", 0) - bs.get("counts", {}).get("TXCONST", 0),
                 "txspectrum": st["counts"].get("TXSPECTRUM", 0) - bs.get("counts", {}).get("TXSPECTRUM", 0),
                 "bitrate": st["counts"].get("BITRATE", 0) - bs.get("counts", {}).get("BITRATE", 0),
                 "connected_seen": st["counts"].get("CONNECTED", 0) - bs.get("counts", {}).get("CONNECTED", 0),
                 "link": st["link"], "remote": st["remote"], "vu_db": st["vu_db"], "sn": st["sn"],
                 "bitrate_text": st["bitrate"], "state": st["state"], "ptt": st["ptt"], "busy": st["busy"],
                 "ind_on": st["ind_on"], "const_shown": st["const_shown"], "spectrum_shown": st["spectrum_shown"]}
        tc.metrics["gui_" + self.st.role] = delta
        if self.shots == "all" or (self.shots == "fail" and tc.failures):
            safe = re.sub(r"[^A-Za-z0-9_.-]+", "_", tc.id)
            path = os.path.join(ctx.logs, "gui_%s_%s.png" % (safe, self.st.role))
            if self.screenshot(path):
                tc.note("%s: screenshot %s" % (label, path))
        self.mark()


# ----------------------------------------------------------------------------------------------------------------
# The window process
# ----------------------------------------------------------------------------------------------------------------


def follow_engine_log(app, path):
    """Feeds the engine log of the window with the lines the opennmsmodem of this station writes to its log file.

    In a real session the window starts opennmsmodem itself and reads its output from the process. Here the bench starts
    the modem, so the window follows the bench's file; the lines enter the same queue the window reads its engine
    output from, and the window shows them exactly as it would a real modem's output.
    """
    def run():
        while not os.path.exists(path):
            time.sleep(0.1)
        partial = ""
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            while True:
                chunk = f.readline()
                if not chunk:
                    time.sleep(0.1)
                    continue
                partial += chunk
                if partial.endswith("\n"):
                    app.modem._put(partial.rstrip("\r\n"))
                    partial = ""
    threading.Thread(target=run, daemon=True).start()


def probe_main(spec):
    """Builds the real GUI window, connects it to the mirror server and answers requests on stdin until told to quit."""
    gui_dir = spec["gui_dir"]
    sys.path.insert(0, gui_dir)
    from tkinter import font as tkfont
    import i18n
    import ui_toolkit as ui
    import orbitron_font
    import main_window
    from settings import Settings
    from scale import choose_scale

    s = Settings()
    s.mode = "HF" if spec["mode"] == "hf" else "FM"
    s.mycall = spec["call"]
    if s.mode == "HF":
        s.hf_bw = spec["bw"]
    else:
        s.fm_mode = spec["bw"]
    s.addr = "127.0.0.1"
    s.port = spec["port"]
    s.kiss_port = 0
    s.retries = spec["retries"]
    s.drive_db = spec["drive_db"]
    s.listen = True
    # The window starts with the scale and language last chosen in the user's own GUI.
    s.ui_scale = spec.get("ui_scale", "auto")
    s.ui_language = spec.get("ui_language", "")
    i18n.set_language(i18n.resolve(s.ui_language))
    root = ui.make_root()
    ui.apply_scale(root, choose_scale(s.ui_scale, ui.detect_scale(root)))
    if orbitron_font.register_all() and orbitron_font.family_available(root):
        ui.set_family(orbitron_font.FAMILY)
    else:
        ui.set_family(tkfont.nametofont("TkDefaultFont").actual()["family"])
    ui.set_mono(tkfont.nametofont("TkFixedFont").actual()["family"])
    app = main_window.App(root, s)
    root.geometry("+0+0")
    if spec.get("engine_log"):
        follow_engine_log(app, spec["engine_log"])

    counts = collections.Counter()
    shown = {"const": 0, "spectrum": 0}
    handle = app._handle_line
    show_const = app._show_const
    show_spectrum = app._show_spectrum
    totals = {"lines": 0}

    def counting_handle(line):
        totals["lines"] += 1
        word = line.split(None, 1)[0].upper() if line.strip() else ""
        counts[word] += 1
        handle(line)

    def counting_const(data):
        if data is not None:
            shown["const"] += 1
        show_const(data)

    def counting_spectrum(values, tx=False):
        shown["spectrum"] += 1
        show_spectrum(values, tx)

    app._handle_line = counting_handle
    app._show_const = counting_const
    app._show_spectrum = counting_spectrum
    app.connect_host()

    requests = queue.Queue()

    def read_stdin():
        for raw in sys.stdin:
            try:
                requests.put(json.loads(raw))
            except ValueError:
                continue
        requests.put({"cmd": "quit"})

    threading.Thread(target=read_stdin, daemon=True).start()

    def snapshot():
        now = time.monotonic()
        text = app.monitor.get("1.0", "end")
        return {
            "host_connected": app._host_ready(), "host_verified": app.host_verified, "version": app.version,
            "link": app.link_state, "remote": app.remote, "busy": app.busy, "ptt": app.ptt, "sn": app.sn,
            "bitrate": app.bitrate, "vu_db": app.vu_db, "cpu": app.cpu, "afc": app.afc, "state": app.state,
            "buffer": app.buffer, "rx_bytes": app.rx_bytes, "lines": totals["lines"], "counts": dict(counts),
            "ind_on": sorted(k for k, v in app.ind_until.items() if v > now),
            "const_shown": shown["const"], "spectrum_shown": shown["spectrum"],
            "internal_errors": [ln for ln in text.splitlines() if "Traceback (most recent call last)" in ln][:5],
            "monitor_chars": len(text),
        }

    while True:
        try:
            root.update()
        except Exception:  # noqa: BLE001 - the window was closed
            break
        try:
            req = requests.get(timeout=0.02)
        except queue.Empty:
            continue
        cmd = req.get("cmd")
        if cmd == "quit":
            break
        if cmd == "state":
            rep = snapshot()
        else:
            rep = {"error": "unknown request"}
        sys.stdout.write(json.dumps(rep) + "\n")
        sys.stdout.flush()
    try:
        app.disconnect_host()
        root.destroy()
    except Exception:  # noqa: BLE001
        pass
    return 0


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--probe", metavar="JSON", help="run the window process (started by the bench)")
    a = p.parse_args()
    if a.probe:
        return probe_main(json.loads(a.probe))
    p.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
