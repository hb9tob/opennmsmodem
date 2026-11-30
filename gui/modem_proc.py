"""Starts and stops the opennmsmodem process, and builds its command line from Settings."""

import os
import queue
import re
import shutil
import signal
import subprocess
import threading
import time

from i18n import t
from settings import Settings, invalid_fields

HERE = os.path.dirname(os.path.abspath(__file__))
CALL_RE = re.compile(r"^[A-Z0-9]{1,7}(-([1-9]|1[0-9]|[TRXL]))?$")
LINE_MAX_CHARS = 4096    # Longest modem output line kept, in characters. The rest of a longer line is discarded.
QUEUE_MAX_ITEMS = 5000   # Most modem output items waiting for the GUI. When full, the oldest item is dropped.
STOP_TIMEOUT_S = 10.0    # Time opennmsmodem has to exit after SIGINT before check_stop() kills it.
FEATURES_TIMEOUT_S = 5.0  # Time opennmsmodem has to answer --features.

# The modems a opennmsmodem program can be built with (mainmodem_config.h): "hf" and "fm".
ALL_FEATURES = frozenset({"hf", "fm"})
_features_cache = {}
_gui_cache = {}
_help_cache = {}
VERSION_MIN = {"HF": (4, 9, 0), "FM": (4, 4, 0)}   # earliest --emulate-version of each mode


def normalize_call(text):
    return (text or "").strip().upper()


def valid_call(text):
    """True for a call sign the modem accepts. TEST0 (with or without an SSID) is the placeholder of a new installation, not a
    call sign, and the program refuses it."""
    call = normalize_call(text)
    return bool(CALL_RE.match(call)) and call.split("-")[0] != "TEST0"


def find_modem(explicit=""):
    """Explicit path first, then PATH, then the installed program (../bin) and the build folder next to this GUI (../build)."""
    candidates = []
    if explicit:
        candidates.append(explicit)
    found = shutil.which("opennmsmodem")
    if found:
        candidates.append(found)
    for rel in ("../bin/opennmsmodem.exe", "../build/opennmsmodem", "../build/Release/opennmsmodem",
                "../build/opennmsmodem.exe", "../build/Release/opennmsmodem.exe"):
        candidates.append(os.path.join(HERE, rel))
    for c in candidates:
        if c and os.path.isfile(c) and os.access(c, os.X_OK):
            return os.path.abspath(c)
    return None


def parse_features(text):
    """Returns the set of features in the output of `opennmsmodem --features` ("features: hf,fm"), or None when
    the text has no such line or names nothing this GUI knows."""
    for line in (text or "").splitlines():
        if line.startswith("features:"):
            found = {item.strip() for item in line[len("features:"):].split(",")} & ALL_FEATURES
            return frozenset(found) if found else None
    return None


def modem_features(binary):
    """The modems `binary` was built with. A program that cannot be asked (it does not run, or it is older
    than --features) is taken as built with everything, and its own refusals report what is missing."""
    if not binary:
        return ALL_FEATURES
    key = os.path.abspath(binary)
    try:
        stamp = os.stat(key).st_mtime_ns
    except OSError:
        return ALL_FEATURES
    cached = _features_cache.get(key)
    if cached and cached[0] == stamp:
        return cached[1]
    try:
        out = subprocess.run([key, "--features"], capture_output=True, text=True, timeout=FEATURES_TIMEOUT_S).stdout
    except (OSError, subprocess.SubprocessError):
        return ALL_FEATURES
    found = parse_features(out) or ALL_FEATURES
    _features_cache[key] = (stamp, found)
    return found


def parse_gui_support(text):
    """False when the output of `opennmsmodem --features` has the line "gui: no" (a program built with USE_GUI=0); True
    otherwise, also for a program old enough not to print the line."""
    for line in (text or "").splitlines():
        if line.startswith("gui:"):
            return line[len("gui:"):].strip().lower() != "no"
    return True


def modem_has_gui(binary):
    """True when `binary` serves a GUI (built with USE_GUI=1). A program that cannot be asked is taken as built with it."""
    if not binary:
        return True
    key = os.path.abspath(binary)
    try:
        stamp = os.stat(key).st_mtime_ns
    except OSError:
        return True
    cached = _gui_cache.get(key)
    if cached and cached[0] == stamp:
        return cached[1]
    try:
        out = subprocess.run([key, "--features"], capture_output=True, text=True, timeout=FEATURES_TIMEOUT_S).stdout
    except (OSError, subprocess.SubprocessError):
        return True
    found = parse_gui_support(out)
    _gui_cache[key] = (stamp, found)
    return found


def modem_registered(binary):
    """True when `binary` was built with the registered speeds (its --help lists --registered). A program that cannot be
    asked is taken as built without them."""
    if not binary:
        return False
    key = os.path.abspath(binary)
    try:
        stamp = os.stat(key).st_mtime_ns
    except OSError:
        return False
    cached = _help_cache.get(key)
    if cached and cached[0] == stamp:
        return cached[1]
    try:
        out = subprocess.run([key, "--help"], capture_output=True, text=True, timeout=FEATURES_TIMEOUT_S)
        found = "--registered" in (out.stdout + out.stderr)
    except (OSError, subprocess.SubprocessError):
        return False
    _help_cache[key] = (stamp, found)
    return found


def version_tuple(text):
    """(A, B, C) of a version written A.B.C, or None."""
    parts = text.split(".")
    if len(parts) != 3 or not all(p.isdigit() for p in parts):
        return None
    return tuple(int(p) for p in parts)


def built_modes(features):
    """The modes ("HF", "FM") of a build, HF first."""
    return [m for m in ("HF", "FM") if m.lower() in features]


def features_summary(features):
    """A short text of a build, for example "HF, FM"."""
    return ", ".join(built_modes(features))


def build_args(s: Settings, binary, features=None):
    """Returns (argv, errors). Errors mean the settings cannot be started safely. `features` is the build of `binary`
    (modem_features() when omitted)."""
    errs = [t("err.setting_invalid", name=key) for key in invalid_fields(s)]
    argv = [binary]
    if features is None:
        features = modem_features(binary)
    if s.mode not in built_modes(features):
        errs.append(t("err.mode_not_built", mode=s.mode, built=features_summary(features)))

    call = normalize_call(s.mycall)
    if not valid_call(call):
        errs.append(t("err.my_call", call=s.mycall))
    argv += ["--call", call]

    if s.mode == "HF":
        if s.hf_bw not in ("500", "2300", "2750"):
            errs.append(t("err.hf_bw"))
        argv += ["--hf", s.hf_bw]
    else:
        if s.fm_mode not in ("narrow", "wide"):
            errs.append(t("err.fm_mode"))
        argv += ["--fm", s.fm_mode]
        if s.digi_enabled:
            digi = normalize_call(s.digi_call)
            if valid_call(digi):
                argv += ["--digi", digi]
            else:
                errs.append(t("err.digi_call"))

    retries = min(max(int(s.retries), 1), 255)
    argv += ["--retries", str(retries)]
    argv += ["--addr", s.addr, "--port", str(s.port)]
    argv += ["--kiss-port", str(s.kiss_port) if s.kiss_port else "off"]

    if s.audio == "null":
        if s.radio:
            errs.append(t("err.null_tx"))
        argv += ["--audio", "null"]
    else:
        argv += ["--audio", s.audio]
        # WASAPI receives from the default capture endpoint when none is named; the other backends need a device.
        capture = s.capture or ("default" if s.audio == "wasapi" else "")
        if not capture:
            errs.append(t("err.capture_empty"))
        if s.radio:
            if not s.playback:
                errs.append(t("err.playback_empty"))
            argv += ["--capture", capture, "--playback", s.playback,
                     "--radio", "--ptt", s.ptt + (":" + s.ptt_arg if s.ptt != "vox" and s.ptt_arg else ""),
                     "--drive-db", str(s.drive_db),
                     "--ptt-lead-ms", str(s.ptt_lead_ms),
                     "--ptt-tail-ms", str(s.ptt_tail_ms)]
            if s.ptt_max_s:
                argv += ["--ptt-max-s", str(s.ptt_max_s)]  # 0: opennmsmodem's default for the mode
        else:
            argv += ["--capture", capture, "--playback", "null"]
        argv += ["--tx-buffer-ms", str(s.tx_buffer_ms)]

    if s.record_enabled:
        if s.record_path:
            argv += ["--record", s.record_path]
        else:
            errs.append(t("err.record_no_file"))
    if s.log_enabled:
        if s.log_path:
            argv += ["--log", s.log_path]
        else:
            errs.append(t("err.log_no_path"))
    if s.persistence:
        argv += ["--persistence", s.persistence]
    if s.cpu >= 0:
        argv += ["--cpu", str(s.cpu)]
    if s.host_uid:
        argv += ["--host-uid", s.host_uid]
    if s.pidfile:
        argv += ["--pidfile", s.pidfile]
    if s.emulate_version:
        low = VERSION_MIN[s.mode if s.mode in VERSION_MIN else "HF"]
        if (version_tuple(s.emulate_version) or (0, 0, 0)) < low:
            errs.append(t("err.emulate_version", mode=s.mode, low=".".join(map(str, low))))
        else:
            argv += ["--emulate-version", s.emulate_version]
    if s.registered or s.offer_level:
        if not modem_registered(binary):
            errs.append(t("err.registered_not_built"))
        else:
            argv.append("--registered")
            if s.offer_level and s.mode == "HF":
                argv += ["--offer-level", str(s.offer_level)]
    if s.rt_priority > 0:
        argv += ["--rt-priority", str(min(s.rt_priority, 99))]
    if s.quiet:
        argv.append("--quiet")
    argv.append("--exit-with-parent")
    return argv, errs


def scan_devices(binary, audio):
    """Runs 'opennmsmodem --list-devices'. Returns {'capture': [...], 'playback': [...], 'raw': text}."""
    result = {"capture": [], "playback": [], "raw": ""}
    proc = subprocess.run([binary, "--list-devices", "--audio", audio],
                          capture_output=True, text=True, timeout=20)
    text = (proc.stdout or "") + (proc.stderr or "")
    result["raw"] = text
    section = None
    for line in text.splitlines():
        if line and not line.startswith(" ") and line.endswith(":"):
            low = line.lower()
            section = "capture" if "capture" in low else "playback" if "playback" in low else None
            continue
        if section and line.startswith("  ") and line.strip():
            result[section].append(line.strip().split("  (")[0].strip())
    return result


class ModemProcess:
    """One opennmsmodem child process. Its output is read on a thread and queued for the GUI.

    The queue holds at most QUEUE_MAX_ITEMS items and every line at most LINE_MAX_CHARS characters.
    When the queue is full the oldest item is dropped. A line is a string; the end of a process is the tuple
    ("exit", serial, code), where serial is the value of `serial` when the process was started.
    """

    def __init__(self):
        self.proc = None
        self.lines = queue.Queue(maxsize=QUEUE_MAX_ITEMS)
        self.serial = 0
        self.stopping = False
        self.stop_started = 0.0
        self.kill_sent = False

    def running(self):
        return self.proc is not None and self.proc.poll() is None

    def start(self, argv):
        if self.running():
            raise RuntimeError("opennmsmodem is already running")
        self.stopping = False
        self.kill_sent = False
        self.serial += 1
        extra = {}
        if os.name == "nt":
            # Its own process group, so Ctrl+Break can be sent to it alone (stop()), and a hidden console window when this
            # program has no console.
            info = subprocess.STARTUPINFO()
            info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            info.wShowWindow = subprocess.SW_HIDE
            extra = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP, "startupinfo": info}
        self.proc = subprocess.Popen(
            argv, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True, encoding="utf-8", errors="replace", bufsize=1, **extra)
        threading.Thread(target=self._pump, args=(self.proc, self.serial), name="modem-out", daemon=True).start()

    def _put(self, item):
        """Queues an item without blocking. A full queue loses its oldest item."""
        while True:
            try:
                self.lines.put_nowait(item)
                return
            except queue.Full:
                pass
            try:
                self.lines.get_nowait()
            except queue.Empty:
                pass

    def _pump(self, proc, serial):
        # readline(n) returns at most n characters. A chunk without a line end is the cut start of an
        # over-long line: it is queued and the remainder of that line is discarded.
        discarding = False
        try:
            while True:
                chunk = proc.stdout.readline(LINE_MAX_CHARS)
                if not chunk:
                    break
                if not discarding:
                    self._put(chunk.rstrip("\r\n"))
                discarding = not chunk.endswith("\n")
        finally:
            proc.stdout.close()
        code = proc.wait()
        self._put(("exit", serial, code))

    def drain(self, limit=None):
        """Returns the queued items, at most `limit` of them when a limit is given."""
        items = []
        while limit is None or len(items) < limit:
            try:
                items.append(self.lines.get_nowait())
            except queue.Empty:
                break
        return items

    def pending(self):
        """True while items are still queued."""
        return not self.lines.empty()

    def stop(self):
        """Asks opennmsmodem to stop: SIGINT (Ctrl+Break on Windows) lets it release the transmitter. Returns at once. When it is
        still running STOP_TIMEOUT_S later, check_stop() kills it."""
        proc = self.proc
        if proc is None or proc.poll() is not None or self.stopping:
            return
        self.stopping = True
        self.stop_started = time.monotonic()
        try:
            if os.name == "nt":
                # Ctrl+Break reaches the process group of the child when this program shares a console with it; without a
                # console (pythonw) the event cannot be sent and the process is ended at once.
                try:
                    proc.send_signal(signal.CTRL_BREAK_EVENT)
                except OSError:
                    proc.terminate()
            else:
                proc.send_signal(signal.SIGINT)
        except OSError:
            pass

    def kill(self):
        """Kills opennmsmodem at once. Does nothing when it is not running or a kill was already sent.
        Returns False when the kill could not be sent, True otherwise."""
        proc = self.proc
        if proc is None or proc.poll() is not None or self.kill_sent:
            return True
        self.kill_sent = True
        try:
            proc.kill()
        except OSError:
            return False
        return True

    def check_stop(self):
        """Kills opennmsmodem when it is still running STOP_TIMEOUT_S after stop(). Called by the GUI loop."""
        if self.stopping and time.monotonic() - self.stop_started >= STOP_TIMEOUT_S:
            self.kill()
