"""GUI settings: one dataclass, stored as JSON in the user's configuration folder."""

import ipaddress
import json
import os
import re
import tempfile
from dataclasses import dataclass, asdict, fields

from scale import parse_scale


def config_dir():
    if os.name == "nt":
        base = os.environ.get("APPDATA") or os.path.expanduser("~")
    else:
        base = os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    return os.path.join(base, "opennmsmodem_gui")


SETTINGS_PATH = os.path.join(config_dir(), "settings.json")

# Allowed values of the fields that choose from a fixed set. A stored value outside the set is ignored on load.
ENUM_VALUES = {
    "mode": ("HF", "FM"),
    "hf_bw": ("500", "2300", "2750"),
    "fm_mode": ("narrow", "wide"),
    "compression": ("OFF", "TEXT", "FILES"),
    "audio": ("alsa", "pulse", "wasapi", "null"),
    "ptt": ("vox", "mock", "rts", "dtr", "cm108", "gpio", "rigctld"),
}

# The audio backends this system offers, and the one a new settings file starts with.
AUDIO_CHOICES = ("wasapi", "null") if os.name == "nt" else ("alsa", "pulse", "null")
DEFAULT_AUDIO = AUDIO_CHOICES[0]
# The PTT drivers this system offers (a GPIO chip line exists on Linux only).
PTT_CHOICES = tuple(p for p in ENUM_VALUES["ptt"] if not (os.name == "nt" and p == "gpio"))

# Version of the settings file this program writes. A file without the "schema" key is version 1.
SCHEMA = 9
# A log file larger than this is confirmed before opennmsmodem appends to it.
LOG_WARN_BYTES = 100 * 1024 * 1024


def _migrate_1_to_2(data):
    """Version 1 had no radio_ack; it defaults to "not confirmed", so nothing else changes."""
    return data


def _migrate_2_to_3(data):
    """Versions 2 and 3 differ in settings that are dropped by the last migration, so nothing changes here."""
    return data


def _migrate_3_to_4(data):
    """Version 3 stored the PTT time-out as 30 s by default; version 4 stores 0 for opennmsmodem's default of the mode
    (90 s on HF, above its longest KISS transmission, 30 s on FM). A stored 30 was that default and becomes 0."""
    data = dict(data)
    if data.get("ptt_max_s") == 30:
        data["ptt_max_s"] = 0
    return data


def _migrate_4_to_5(data):
    """Version 4 kept no window position. Version 5 stores it (win_saved, win_x, win_y); the default is no position,
    so the window is centred on the first start."""
    return data


def _migrate_5_to_6(data):
    """Version 5 had no advanced program options (persistence, cpu, host_uid, emulate_version, pidfile,
    registered, offer_level); their defaults leave the program's own defaults in force, so nothing changes."""
    return data


def _migrate_6_to_7(data):
    """Version 6 keyed the radio by VOX only. Version 7 chooses the PTT driver (ptt) and the file of the mock driver
    (ptt_mock_file); the default driver is VOX, so nothing changes."""
    return data


# Keys that earlier versions stored for settings that do not exist any more.
OBSOLETE_KEYS = ("vara_dat",)


def _migrate_7_to_8(data):
    """Version 8 stores no setting for the choice of waveform: the keys of the settings that were dropped are removed."""
    return {key: value for key, value in data.items() if key not in OBSOLETE_KEYS}


def _migrate_8_to_9(data):
    """Version 9 stores the text after the colon of --ptt for every driver in ptt_arg (a device, a USB id, a host and port);
    version 8 kept only the file of the mock driver, in ptt_mock_file, which becomes ptt_arg."""
    data = dict(data)
    old = data.pop("ptt_mock_file", "")
    if "ptt_arg" not in data:
        data["ptt_arg"] = old if data.get("ptt", "vox") == "mock" and isinstance(old, str) else ""
    return data


MIGRATIONS = {1: _migrate_1_to_2, 2: _migrate_2_to_3, 3: _migrate_3_to_4, 4: _migrate_4_to_5, 5: _migrate_5_to_6,
              6: _migrate_6_to_7, 7: _migrate_7_to_8, 8: _migrate_8_to_9}  # MIGRATIONS[v]: v to v + 1

# Characters that never belong in a stored text value: they would split or end a host command.
FORBIDDEN_CHARS = ("\r", "\n", "\0")

# Allowed range of each numeric field, inclusive. The loader and the settings dialog both use this table.
RANGES = {
    "port": (1, 65534),
    "kiss_port": (0, 65535),        # 0 = off
    "retries": (1, 255),
    "drive_db": (-30, 0),
    "tx_buffer_ms": (30, 500),
    "ptt_lead_ms": (0, 1000),
    "ptt_tail_ms": (0, 1000),
    "ptt_max_s": (0, 120),          # 0 = opennmsmodem's default for the mode
    "rt_priority": (0, 99),
    "cpu": (-1, 1023),              # -1 = the audio loop is not pinned to a CPU
    "offer_level": (0, 17),         # 0 = the adaptive choice (registered builds, HF)
    "win_x": (-20000, 20000),       # window position from the last run (used only when win_saved is true)
    "win_y": (-20000, 20000),
}

# Longest text value kept for any field.
MAX_TEXT = 4096

# Text fields that become option values on the opennmsmodem command line. A value that starts with "-" would be read as
# an option, so it is not allowed.
OPTION_TEXT_FIELDS = ("mycall", "digi_call", "modem_path", "record_path", "log_path", "capture", "playback", "pidfile",
                      "ptt_arg")

_LANG_RE = re.compile(r"^([a-z]{2,3})?$")
_VERSION_RE = re.compile(r"^\d{1,3}\.\d{1,3}\.\d{1,3}$")
_UID_RE = re.compile(r"^\d{1,10}$")


def valid_ui_scale(text):
    """True for "auto" (or an empty text) or a scale the window can use: a percentage such as "150%" or a factor such as "1.5"."""
    try:
        parse_scale(text)
    except ValueError:
        return False
    return True


def valid_ui_language(text):
    """True for an empty text (the system language) or a language code such as "en" or "es"."""
    return bool(_LANG_RE.match(text))


def valid_persistence(text):
    """True for an empty text (the program's default) or a finite number from 0 to 1."""
    if text == "":
        return True
    try:
        value = float(text)
    except ValueError:
        return False
    return 0.0 <= value <= 1.0


def valid_version(text):
    """True for an empty text (the program's default) or a version written A.B.C."""
    return text == "" or bool(_VERSION_RE.match(text))


def valid_host_uid(text):
    """True for an empty text (the program's default), "any", or a user number."""
    return text in ("", "any") or bool(_UID_RE.match(text) and int(text) <= 0x7FFFFFFF)


_HOST_NAME_RE = re.compile(r"^[A-Za-z0-9](?:[A-Za-z0-9.-]{0,251})$")


def valid_addr(text):
    """True for an IP address literal or a host name made of letters, digits, dots and hyphens."""
    try:
        ipaddress.ip_address(text)
        return True
    except ValueError:
        return bool(_HOST_NAME_RE.match(text))


def field_ok(key, value):
    """True when value may be used for the field key: in range for a numeric field, within the length limit, a valid
    address for addr, and not option-like for a text field on the command line."""
    if isinstance(value, str) and len(value) > MAX_TEXT:
        return False
    if key in ENUM_VALUES:
        return value in ENUM_VALUES[key]
    if key in RANGES:
        low, high = RANGES[key]
        return low <= value <= high
    if key == "addr":
        return valid_addr(value)
    if key == "ui_scale":
        return valid_ui_scale(value)
    if key == "ui_language":
        return valid_ui_language(value)
    if key == "persistence":
        return valid_persistence(value)
    if key == "emulate_version":
        return valid_version(value)
    if key == "host_uid":
        return valid_host_uid(value)
    if key in OPTION_TEXT_FIELDS:
        return not value.startswith("-")
    return True


def invalid_fields(s):
    """Names of the fields of s that hold a value the GUI must not use (see field_ok)."""
    checked = list(RANGES) + list(ENUM_VALUES) + ["addr", "persistence", "emulate_version", "host_uid"] + list(OPTION_TEXT_FIELDS)
    return [key for key in checked if not field_ok(key, getattr(s, key))]


@dataclass
class Settings:
    schema: int = SCHEMA             # version of the file format (see SCHEMA)

    # Station and mode
    mode: str = "HF"                 # "HF" or "FM"
    mycall: str = "TEST0"
    remote: str = ""
    via: str = ""                    # FM only: digipeaters for CONNECT ... VIA
    hf_bw: str = "2300"              # 500 / 2300 / 2750
    fm_mode: str = "narrow"          # narrow / wide
    retries: int = 15
    compression: str = "TEXT"        # OFF / TEXT / FILES
    listen: bool = False
    chat: bool = False
    cwid: bool = False               # HF only
    ignore_kiss_dcd: bool = False
    drive_db: int = -5

    # Modem process and host ports
    modem_path: str = ""
    confirmed_binary: str = ""       # the opennmsmodem program the user confirmed last; a different one asks again
    autostart: bool = False
    addr: str = "127.0.0.1"
    port: int = 8300
    kiss_port: int = 8100            # 0 = off
    quiet: bool = False
    rt_priority: int = 0
    ui_scale: str = "auto"          # "auto" (from screen dpi) or a percentage such as "150%"
    ui_language: str = ""           # language code such as "en" or "es"; "" = the system language
    win_saved: bool = False          # True once a window position was stored at close
    win_x: int = 0                   # window position at close (top-left corner, screen pixels)
    win_y: int = 0

    # Audio and PTT
    audio: str = DEFAULT_AUDIO       # alsa / pulse (Linux), wasapi (Windows) or null
    capture: str = ""
    playback: str = ""
    radio: bool = False              # real transmitter (VOX)
    radio_ack: bool = False          # the user confirmed radio mode once
    tx_buffer_ms: int = 40
    ptt_lead_ms: int = 0
    ptt_tail_ms: int = 0
    ptt: str = "vox"                 # --ptt: how the radio is keyed: the name of a driver (see ENUM_VALUES)
    ptt_arg: str = ""                # --ptt NAME:ARGUMENT: the text after the colon (a device, a USB id, HOST:PORT, the file of mock)
    ptt_max_s: int = 0               # 0: opennmsmodem's default (90 s HF, 30 s FM)

    # opennmsmodem extras (not in original VARA)
    digi_enabled: bool = False       # FM digipeater (--digi)
    digi_call: str = ""
    record_enabled: bool = False
    record_path: str = os.path.join(config_dir(), "recording.wav")
    log_enabled: bool = False
    log_path: str = os.path.join(config_dir(), "opennmsmodem.log")

    # Advanced program options; an empty text, -1 or 0 leaves the program's own default in force.
    persistence: str = ""            # --persistence: KISS p-persistence, 0 to 1
    cpu: int = -1                    # --cpu: CPU the audio loop is pinned to (-1: not pinned)
    host_uid: str = ""               # --host-uid: local account served by the host ports ("any" or a user number)
    emulate_version: str = ""        # --emulate-version: version of the VERSION answer, A.B.C
    pidfile: str = ""                # --pidfile: file that holds the process ID while the program runs
    registered: bool = False         # --registered: registered speeds (registered builds only)
    offer_level: int = 0             # --offer-level: HF level offered instead of the adaptive choice (0: adaptive)

    def save(self, path=SETTINGS_PATH):
        """Writes the settings atomically: a private temporary file in the same folder, then a rename."""
        directory = os.path.dirname(os.path.abspath(path))
        os.makedirs(directory, mode=0o700, exist_ok=True)
        fd, tmp = tempfile.mkstemp(prefix="settings.", suffix=".tmp", dir=directory)
        try:
            with os.fdopen(fd, "w", encoding="utf-8") as f:
                os.chmod(tmp, 0o600)
                json.dump(asdict(self), f, indent=2)
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp, path)
        except BaseException:
            try:
                os.unlink(tmp)
            except OSError:
                pass
            raise

    @classmethod
    def load(cls, path=SETTINGS_PATH):
        """Reads the settings file. A value is kept only when its type is exactly the type of the default (a bool is not
        accepted for an int field), it is an allowed value, and it passes field_ok. Every other value keeps its default.

        A file of an older version is migrated step by step (MIGRATIONS). What was ignored or reset is listed in
        load_notes as (code, name) pairs: "unknown" for a key that is not a setting, "invalid" for a value that was
        rejected, "newer" for a file written by a newer version. The caller shows them."""
        s = cls()
        s.load_notes = []
        try:
            with open(path, "r", encoding="utf-8") as f:
                data = json.load(f)
        except (OSError, ValueError):
            return s
        if not isinstance(data, dict):
            s.load_notes.append(("format", ""))
            return s
        version = data.get("schema", 1)
        if type(version) is not int or version < 1:
            version = 1
        if version > SCHEMA:
            s.load_notes.append(("newer", ""))
        else:
            while version < SCHEMA:
                data = MIGRATIONS[version](data)
                version += 1
        known = {f.name for f in fields(cls)} - {"schema"}
        for key, value in data.items():
            if key == "schema":
                continue
            if key not in known:
                s.load_notes.append(("unknown", key))
                continue
            if type(value) is not type(getattr(s, key)) or not _accepted(key, value):
                s.load_notes.append(("invalid", key))
                continue
            setattr(s, key, value)
        return s


def _accepted(key, value):
    """True when a stored value may be used for its field (enumerated set, forbidden characters, field_ok)."""
    if key in ENUM_VALUES and value not in ENUM_VALUES[key]:
        return False
    if isinstance(value, str) and any(c in value for c in FORBIDDEN_CHARS):
        return False
    return field_ok(key, value)


def window_origin(saved, x, y, work_w, work_h, w, h):
    """Top-left corner for a window of w x h pixels in a work area of work_w x work_h.

    The stored position (x, y) is used when it is on the desktop: the title bar is not above the top edge and at least
    50 pixels of the window are inside the work area. Otherwise, and on the first start (saved is False), the window is
    centred. Returns (x, y)."""
    if saved and y >= 0 and x > -w + 50 and x < work_w - 50 and y < work_h - 50:
        return x, y
    return max(0, (work_w - w) // 2), max(0, (work_h - h) // 2)


def file_size(path):
    """Size of a file in bytes, or None when there is no such file."""
    try:
        return os.path.getsize(path)
    except (OSError, TypeError):
        return None
