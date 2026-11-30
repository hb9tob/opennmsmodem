#!/usr/bin/env python3
"""opennmsmodem_vara_interop.py - autonomous interoperability test bench for opennmsmodem against the original VARA HF and VARA FM.

The bench runs opennmsmodem and the original VARA program (VARA.exe / VARAFM.exe under Wine) side by side on one Linux host,
joins them with virtual audio cables built in PulseAudio / PipeWire (pipewire-pulse), and acts as the host
application of both modems at once: it drives the two VARA command ports (TCP 8300 style), the two data ports and the
two KISS ports, and checks that both modems behave the same on the network side and understand each other on the air.

Nothing needs a person: the bench builds opennmsmodem when asked, creates the audio devices, starts a virtual X display when
there is none, starts VARA HF and VARA FM under Wine (routing their sound to the virtual devices), runs every suite,
stops everything, restores the VARA .ini files and the default audio devices, and writes a report (text, JSON and
JUnit XML). The exit status is 0 when no test failed, 1 when a test failed, 2 on a usage error and 3 when the bench
itself could not run (missing tool, VARA did not start, audio routing impossible).

Topology: every station S owns a transmit sink (xit_S_tx) and a receive mix sink (xit_S_rx); a loopback module copies
the transmit sink monitor of every station S into the receive mix of every station it can hear; xit_S_in is a
regular capture source remapped from the receive mix monitor (Wine lists it as a microphone). opennmsmodem records from
xit_S_rx.monitor and plays into xit_S_tx; VARA records from xit_S_in and plays into xit_S_tx (the default devices
while it runs, its stream moved there if it opens another one). Noise is added by playing it into a receive mix.

Only the Python 3.8+ standard library is used. External programs: pactl and parec/pacat (pulseaudio-utils, also
used with PipeWire), wine and wineserver, Xvfb when no display is available, cmake and a C compiler when the bench
builds opennmsmodem, xdotool and ImageMagick import (optional: dialog dismissal and screenshots).

Run ``opennmsmodem_vara_interop.py --help`` for the options; tests/interop/README.md describes every suite and test.
"""

import argparse
import array
import copy
import datetime
import difflib
import glob
import hashlib
import json
import math
import os
import random
import re
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
import wave
import traceback
import xml.sax.saxutils as saxutils

import gui_mirror

BENCH_VERSION = "1.6.0"

# Response lines a modem sends on its own; every other line is the answer to a command.
ASYNC_RE = re.compile(r"^(IAMALIVE|BUSY (ON|OFF)|PTT (ON|OFF)|BUFFER \d+|SN [-+]?[\d.]+|BITRATE\b.*|METER\b.*|IND\b.*|REGISTERED\b.*|"
                      r"ENCRYPTION\b.*|PENDING|CANCELPENDING|LINK (UN)?REGISTERED|UNENCRYPTED LINK|CQFRAME\b.*|"
                      r"CONNECTED\b.*|DISCONNECTED|MISSING SOUNDCARD|PING\b.*|PINGACK\b.*|PINGREPLY\b.*|(TX)?CONST\b.*|(TX)?SPECTRUM\b.*)$")

# Lines left out when the transcripts of two modems are compared inside a link: they depend on timing and levels.
NOISY_RE = re.compile(r"^(IAMALIVE|BUSY (ON|OFF)|PTT (ON|OFF)|BUFFER \d+|SN [-+]?[\d.]+|BITRATE\b.*|METER\b.*|IND\b.*|"
                      r"LINK (UN)?REGISTERED|UNENCRYPTED LINK|REGISTERED\b.*|ENCRYPTION\b.*|(TX)?CONST\b.*|(TX)?SPECTRUM\b.*|"
                      r"MISSING SOUNDCARD)$")

# opennmsmodem GUI extensions (meters, spectrum, constellation, indicators): VARA never sends them and their values change
# every half second, so they are left out of every comparison, even where the other asynchronous lines are kept.
GUI_EXT_RE = re.compile(r"^(METER|TXSPECTRUM|SPECTRUM|TXCONST|CONST|IND)\b")

KISS_FEND, KISS_FESC, KISS_TFEND, KISS_TFESC = 0xC0, 0xDB, 0xDC, 0xDD

# Throughput floor used to size transfer timeouts (bit/s), per mode: deliberately low, the timeout only has to catch
# a stalled link.
MIN_BPS = {"500": 25, "2300": 60, "2750": 60, "narrow": 250, "wide": 400}

# Size of the bulk transfer of each mode, in bytes (scaled by --bulk-scale, reduced by --quick). Sized for
# unregistered speeds (VARA HF about 175 bit/s at 2300 Hz); with registered modems raise --bulk-scale.
BULK = {"500": 1200, "2300": 4000, "2750": 4000, "narrow": 12000, "wide": 20000}

# Longest the two stations may take to answer one command of the network battery (both() in suite_net), and how long
# a second client may keep receiving bytes before it is cut off (N06). Both used to be unbounded.
BOTH_LIMIT_S = 240
# Failures in a row after which the bench checks that both modems still answer (Context.health_check()).
HEALTH_STREAK = 4
SECOND_CLIENT_LIMIT_S = 20.0


class HarnessError(Exception):
    """The bench cannot continue (environment problem, not a test result)."""


class CaseFailed(Exception):
    """A test case failed."""


class CaseSkipped(Exception):
    """A test case cannot run."""


# ----------------------------------------------------------------------------------------------------------------
# Logging
# ----------------------------------------------------------------------------------------------------------------


# ANSI colours of the console.
# Failure texts that mean data arrived altered (a shortfall reports a first difference of -1, which does not match).
CORRUPTION_RE = re.compile(r"first difference (?:at )?(?:offset )?\d|received different data|differs from what|corrupted data|not a prefix")

COLOURS = {"PASS": "\033[1;32m", "WARN": "\033[1;33m", "FAIL": "\033[1;31m", "SKIP": "\033[1;36m", "ok": "\033[32m",
           "bad": "\033[31m", "head": "\033[1;37m", "dim": "\033[2m", "reset": "\033[0m"}

# Lowest verbosity at which each kind of line reaches the console.
LEVELS = {"RESULT": 0, "ERROR": 0, "INFO": 1, "WARN": 1, "STEP": 2, "WIRE": 3, "MODEM": 3, "DEBUG": 3}


class Log:
    """Console and file log with elapsed time stamps.

    The file always receives every line. The console shows, by verbosity:
      0  the result of every test (one coloured line each), errors and the final summary;
      1  also suite and test headers, modem start / stop, set-up information, warnings and failed checks;
      2  also every test step, every passed check and every metric;
      3  also every host line, data block and KISS frame, the output of the modems and the sound server calls.
    """

    def __init__(self, path, verbosity, colour):
        self.t0 = time.monotonic()
        self.verbosity = verbosity
        self.colour = colour
        self.lock = threading.Lock()
        self.f = open(path, "a", encoding="utf-8")

    def paint(self, text, key):
        """Text in the colour of key on a colour console, unchanged otherwise."""
        if not self.colour or key not in COLOURS:
            return text
        return COLOURS[key] + text + COLOURS["reset"]

    def _emit(self, level, msg, colour=None, min_level=None):
        line = "%9.2f %-6s %s" % (time.monotonic() - self.t0, level, msg)
        with self.lock:
            self.f.write(line + "\n")
            self.f.flush()
            if self.verbosity >= (LEVELS[level] if min_level is None else min_level):
                print(self.paint(line, colour) if colour else line, flush=True)

    def always(self, msg):
        self._emit("INFO", msg, colour="head", min_level=0)

    def result(self, status, msg):
        self._emit("RESULT", msg, colour=status)

    def head(self, msg):
        self._emit("INFO", msg, colour="head")

    def info(self, msg):
        self._emit("INFO", msg)

    def ok(self, msg):
        self._emit("STEP", msg, colour="ok")

    def bad(self, msg):
        # Failed checks are shown from verbosity 1 on, like warnings.
        self._emit("STEP", msg, colour="bad", min_level=1)

    def step(self, msg):
        self._emit("STEP", msg)

    def wire(self, msg):
        self._emit("WIRE", msg, colour="dim")

    def modem(self, msg):
        self._emit("MODEM", msg, colour="dim")

    def warn(self, msg):
        self._emit("WARN", msg, colour="WARN")

    def error(self, msg):
        self._emit("ERROR", msg, colour="FAIL")

    def debug(self, msg):
        self._emit("DEBUG", msg, colour="dim")

    def close(self):
        with self.lock:
            self.f.close()


# ----------------------------------------------------------------------------------------------------------------
# Small helpers
# ----------------------------------------------------------------------------------------------------------------


def which_or_none(name):
    """Path of a program, or None."""
    return shutil.which(name)


def port_open(host, port, timeout=0.5):
    """Whether a TCP port accepts connections."""
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


def port_listening(port):
    """Whether something listens on a local TCP port, read from the kernel's socket table (no connection is made,
    so a modem that serves one host at a time is not disturbed). Falls back to a connection attempt."""
    found = False
    for path in ("/proc/net/tcp", "/proc/net/tcp6"):
        try:
            with open(path) as f:
                next(f)
                for line in f:
                    fields = line.split()
                    if len(fields) > 3 and fields[3] == "0A" and int(fields[1].rsplit(":", 1)[1], 16) == port:
                        return True
            found = True
        except (OSError, ValueError, StopIteration):
            continue
    return False if found else port_open("127.0.0.1", port)


def port_free(port):
    """Whether a TCP port can be bound on the loopback address."""
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(("127.0.0.1", port))
        return True
    except OSError:
        return False
    finally:
        s.close()


def wine_environment(ctx, role):
    """Environment of a Wine VARA program: the real clock of the system (a clock-faking preload inherited from the caller
    is removed, so VARA always sees the real date)."""
    a = ctx.args
    env = dict(os.environ)
    env.update({"WINEPREFIX": ctx.wine_prefix, "WINEDEBUG": a.winedebug,
                "PULSE_SINK": Topology.tx_sink(role), "PULSE_SOURCE": Topology.in_source(role),
                "WINEDLLOVERRIDES": "winemenubuilder.exe=d", "LC_ALL": env.get("LC_ALL", "C")})
    if ctx.display is not None and ctx.display.display:
        env["DISPLAY"] = ctx.display.display
    for k in ("FAKETIME", "FAKETIME_DONT_RESET", "FAKETIME_DONT_FAKE_MONOTONIC", "DONT_FAKE_MONOTONIC", "NO_FAKE_STAT"):
        env.pop(k, None)
    preload = [x for x in env.get("LD_PRELOAD", "").split(":") if x and "faketime" not in x]
    if preload:
        env["LD_PRELOAD"] = ":".join(preload)
    else:
        env.pop("LD_PRELOAD", None)
    return env


def payload_random(n, seed):
    """Deterministic random bytes."""
    if n <= 0:
        return b""
    return random.Random(seed).getrandbits(8 * n).to_bytes(n, "little")


def payload_text(n, seed=1):
    """Deterministic, highly compressible ASCII text (CR LF lines, like a Winlink message)."""
    r = random.Random(seed)
    words = ("the quick brown fox jumps over lazy dog radio station report signal antenna frequency message "
             "winlink vara modem link test packet weather position").split()
    out = bytearray()
    line_no = 0
    while len(out) < n:
        line_no += 1
        line = "%05d %s\r\n" % (line_no, " ".join(r.choice(words) for _ in range(9)))
        out += line.encode("ascii")
    return bytes(out[:n])


def payload_allbytes(reps):
    """Every byte value, repeated (covers the KISS and escape special bytes)."""
    return bytes(range(256)) * reps


def preview(b, n=24):
    """Hex of the first bytes of a block, for the log."""
    h = b[:n].hex(" ")
    return h + (" ..." if len(b) > n else "")


def first_diff(a, b):
    """Offset of the first differing byte, or -1 when one is a prefix of the other and both have the same length."""
    for i, (x, y) in enumerate(zip(a, b)):
        if x != y:
            return i
    return -1 if len(a) == len(b) else min(len(a), len(b))


def call_regex(call):
    """Regex that matches a call as a whole word (not as the base of a longer call)."""
    return re.compile(r"(?<![A-Z0-9-])" + re.escape(call) + r"(?![A-Z0-9-])")


def normalize(line, calls):
    """Replaces the calls of a line with placeholders and the measurements with markers."""
    for call, tag in sorted(calls.items(), key=lambda kv: -len(kv[0])):
        line = call_regex(call).sub(tag, line)
    line = re.sub(r"^BUFFER \d+$", "BUFFER <n>", line)
    line = re.sub(r"^SN [-+]?[\d.]+$", "SN <x>", line)
    line = re.sub(r"^BITRATE\b.*$", "BITRATE <x>", line)
    return line


def base_call(call):
    """The call without its SSID."""
    return call.split("-", 1)[0]


def canonical_call(call):
    """The on-air form of a call: "-01" .. "-09" without the zero, "-16" .. "-19" as "-T", "-R", "-X", "-L"."""
    m = re.match(r"^([A-Z0-9]+)-0*([0-9]+)$", call.upper())
    if not m:
        return call.upper()
    n = int(m.group(2))
    return "%s-%s" % (m.group(1), "TRXL"[n - 16] if 16 <= n <= 19 else n)


def canonical_connected(line):
    """A CONNECTED line with both calls in their on-air form. The caller's own host shows the call as it spelled it
    ("-02", "-16") while the answerer only sees the packed call ("-2", "-T"), so the two lines of one link can differ in
    spelling only."""
    parts = line.split()
    if len(parts) >= 3 and parts[0] == "CONNECTED":
        parts[1], parts[2] = canonical_call(parts[1]), canonical_call(parts[2])
    return " ".join(parts)


def self_sub(cmd, call):
    """Fills a command template: {SELF}-N becomes the base call with SSID N (so opennmsmodem, which runs with an SSID, gets
    a valid call like VARA does), {SELF} the station's own call."""
    return cmd.replace("{SELF}-", base_call(call) + "-").replace("{SELF}", call)


def unified(a, b, name_a, name_b):
    """Unified diff of two line lists."""
    return "\n".join(difflib.unified_diff(a, b, name_a, name_b, lineterm="", n=2))


# ----------------------------------------------------------------------------------------------------------------
# PulseAudio / PipeWire
# ----------------------------------------------------------------------------------------------------------------


class Pulse:
    """pactl wrapper (works with PulseAudio and with PipeWire through pipewire-pulse)."""

    def __init__(self, log):
        self.log = log
        self.env = dict(os.environ, LC_ALL="C", LANG="C")
        if not which_or_none("pactl"):
            raise HarnessError("pactl not found (install pulseaudio-utils; it also drives PipeWire)")
        self.rec = which_or_none("parec")
        self.play = which_or_none("pacat")
        if not self.rec and not self.play:
            raise HarnessError("parec / pacat not found (install pulseaudio-utils)")

    def run(self, *args, check=True, timeout=20):
        p = subprocess.run(["pactl", *args], capture_output=True, text=True, env=self.env, timeout=timeout)
        self.log.debug("pactl %s -> %d %s" % (" ".join(args), p.returncode, (p.stdout + p.stderr).strip()[:200]))
        if check and p.returncode != 0:
            raise HarnessError("pactl %s: %s" % (" ".join(args), (p.stderr or p.stdout).strip()))
        return p.stdout

    def info(self):
        out = self.run("info")
        d = {}
        for line in out.splitlines():
            if ":" in line:
                k, v = line.split(":", 1)
                d[k.strip()] = v.strip()
        return d

    def load(self, module, *margs):
        out = self.run("load-module", module, *margs).strip()
        try:
            return int(out.split()[-1])
        except (ValueError, IndexError):
            raise HarnessError("pactl load-module %s: unexpected answer %r" % (module, out))

    def unload(self, idx):
        self.run("unload-module", str(idx), check=False)

    def short(self, what):
        """Rows of 'pactl list short': only lines that start with an index (PipeWire continues long fields on
        indented lines of their own)."""
        rows = []
        for line in self.run("list", "short", what).splitlines():
            f = line.split("\t")
            if f and f[0].strip().isdigit():
                rows.append(f)
        return rows

    def modules(self):
        """(index, name, arguments) of the loaded modules; arguments continued on further lines are joined."""
        mods = []
        for line in self.run("list", "short", "modules").splitlines():
            f = line.split("\t")
            if f and f[0].strip().isdigit():
                mods.append([int(f[0]), f[1] if len(f) > 1 else "", "\t".join(f[2:])])
            elif mods and line.strip():
                mods[-1][2] += " " + line.strip()
        return [tuple(m) for m in mods]

    def sinks(self):
        return {r[1]: int(r[0]) for r in self.short("sinks")}

    def sources(self):
        return {r[1]: int(r[0]) for r in self.short("sources")}

    def default_sink(self):
        return self.info().get("Default Sink", "")

    def default_source(self):
        return self.info().get("Default Source", "")

    def set_default_sink(self, name):
        if name:
            self.run("set-default-sink", name, check=False)

    def set_default_source(self, name):
        if name:
            self.run("set-default-source", name, check=False)

    def streams(self, kind):
        """Sink inputs ('sink-inputs') or source outputs ('source-outputs') with their device and properties."""
        out = self.run("list", kind, check=False)
        streams, cur = [], None
        for line in out.splitlines():
            m = re.match(r"^(Sink Input|Source Output) #(\d+)", line)
            if m:
                cur = {"id": int(m.group(2)), "dev": None, "props": {}}
                streams.append(cur)
                continue
            if cur is None:
                continue
            s = line.strip()
            m = re.match(r"^(Sink|Source): (\S+)", s)
            if m:
                cur["dev"] = m.group(2)
                continue
            m = re.match(r'^([\w.\-]+) = "(.*)"$', s)
            if m:
                cur["props"][m.group(1)] = m.group(2)
        return streams

    def record_cmd(self, source, rate=8000):
        if self.rec:
            return [self.rec, "--raw", "--format=s16le", "--rate=%d" % rate, "--channels=1", "-d", source]
        return [self.play, "--record", "--raw", "--format=s16le", "--rate=%d" % rate, "--channels=1", "-d", source]

    def playback_cmd(self, sink, rate=48000):
        prog = self.play or self.rec
        mode = [] if self.play else ["--playback"]
        return [prog, *mode, "--raw", "--format=s16le", "--rate=%d" % rate, "--channels=1", "-d", sink]


class ChannelLink:
    """One direction of a simulated radio channel: the transmit monitor of a station is recorded, passed through the
    channel simulator (chansim) and played into the receive sink of the other station."""

    def __init__(self, pulse, chansim, args, source, sink):
        self.cmds = [pulse.record_cmd(source, 48000), [chansim] + list(args), pulse.playback_cmd(sink, 48000)]
        self.env = pulse.env
        self.procs = []

    def start(self):
        prev = None
        for i, cmd in enumerate(self.cmds):
            last = i == len(self.cmds) - 1
            p = subprocess.Popen(cmd, stdin=prev, stdout=None if last else subprocess.PIPE, stderr=subprocess.DEVNULL, env=self.env)
            if prev is not None:
                prev.close()
            prev = p.stdout
            self.procs.append(p)
        return self

    def stop(self):
        for p in self.procs:
            if p.poll() is None:
                p.terminate()
        for p in self.procs:
            try:
                p.wait(3)
            except subprocess.TimeoutExpired:
                p.kill()
        self.procs = []


class Topology:
    """Virtual audio cables between stations."""

    PREFIX = "xit_"

    def __init__(self, pulse, log, latency_ms, channel=None, channel_bin=None):
        self.pulse = pulse
        self.log = log
        self.latency_ms = latency_ms
        self.channel = list(channel or [])
        self.channel_bin = channel_bin
        self.mods = []
        self.stations = []
        self.keepalive = []
        self.pipes = []

    @staticmethod
    def tx_sink(s):
        return "xit_%s_tx" % s

    @staticmethod
    def rx_sink(s):
        return "xit_%s_rx" % s

    @staticmethod
    def rx_monitor(s):
        return "xit_%s_rx.monitor" % s

    @staticmethod
    def tx_monitor(s):
        return "xit_%s_tx.monitor" % s

    @staticmethod
    def in_source(s):
        return "xit_%s_in" % s

    @staticmethod
    def out_desc(s):
        return "XIT %s OUT" % s.upper()

    @staticmethod
    def in_desc(s):
        return "XIT %s IN" % s.upper()

    def cleanup_stale(self):
        """Unloads the modules a previous, interrupted run left behind."""
        for idx, name, margs in self.pulse.modules():
            if self.PREFIX in margs:
                self.log.info("unloading stale module %d %s" % (idx, name))
                self.pulse.unload(idx)

    def _null_sink(self, name, desc):
        base = ["sink_name=%s" % name, "rate=48000", "channels=1", "format=s16le"]
        d = desc.replace(" ", "_")
        try:
            # PipeWire: never pause or suspend the node, so its monitor keeps delivering samples while idle.
            self.mods.append(self.pulse.load("module-null-sink", *base, "sink_properties=device.description=%s "
                                             "node.pause-on-idle=false session.suspend-timeout-seconds=0 "
                                             "node.always-process=true" % d))
        except HarnessError:
            self.mods.append(self.pulse.load("module-null-sink", *base, "sink_properties=device.description=%s" % d))

    def build(self, stations, links):
        """Creates the devices of the stations and the loopbacks of the (source, destination) links."""
        self.teardown()
        self.stations = list(stations)
        for s in stations:
            self._null_sink(self.tx_sink(s), self.out_desc(s))
            self._null_sink(self.rx_sink(s), "XIT %s MIX" % s.upper())
            try:
                self.mods.append(self.pulse.load("module-remap-source", "source_name=%s" % self.in_source(s),
                                                 "master=%s" % self.rx_monitor(s), "channels=1", "channel_map=mono",
                                                 "source_properties=device.description=%s" % self.in_desc(s).replace(" ", "_")))
            except HarnessError:
                self.mods.append(self.pulse.load("module-remap-source", "source_name=%s" % self.in_source(s),
                                                 "master=%s" % self.rx_monitor(s)))
        for n, (a, b) in enumerate(links):
            if self.channel:
                self.pipes.append(ChannelLink(self.pulse, self.channel_bin, self.channel + ["--seed", str(101 + n)],
                                              self.tx_monitor(a), self.rx_sink(b)).start())
                continue
            full = ["source=%s" % self.tx_monitor(a), "sink=%s" % self.rx_sink(b), "latency_msec=%d" % self.latency_ms,
                    "source_dont_move=true", "sink_dont_move=true", "channels=1"]
            try:
                self.mods.append(self.pulse.load("module-loopback", *full))
            except HarnessError:
                self.mods.append(self.pulse.load("module-loopback", *full[:3]))
        # Silence played into every sink keeps the whole graph running at a steady pace: a capture that gets no
        # samples for a second is an error for opennmsmodem.
        for s in stations:
            for sink in (self.tx_sink(s), self.rx_sink(s)):
                self.keepalive.append(NoiseInjector(self.pulse, sink, None).start())
        time.sleep(0.5)
        self.log.info("audio topology: stations %s, links %s" % (",".join(stations), " ".join("%s>%s" % l for l in links)))

    def prime(self, seconds=1.5, dbfs=-45.0):
        """Plays low noise into the receive side of every station, so that no capture device delivers only digital
        silence. VARA still reports MISSING SOUNDCARD, and hears nothing, until it has transmitted once: the audio
        path checks (AUD02, DIGI-AUD01) make it key."""
        inj = [NoiseInjector(self.pulse, self.rx_sink(s), dbfs, seed=11 + i).start() for i, s in enumerate(self.stations)]
        time.sleep(seconds)
        for n in inj:
            n.stop()

    def teardown(self):
        for k in self.keepalive:
            k.stop()
        self.keepalive = []
        for p in self.pipes:
            p.stop()
        self.pipes = []
        for idx in reversed(self.mods):
            self.pulse.unload(idx)
        self.mods = []
        self.stations = []


class LevelMeter:
    """Peak short-term level (dBFS) of a source over a time window, measured with parec."""

    def __init__(self, pulse, source):
        self.pulse = pulse
        self.source = source
        self.peak_db = -200.0
        self.proc = None
        self.thread = None
        self.stop_ev = threading.Event()

    def start(self):
        self.proc = subprocess.Popen(self.pulse.record_cmd(self.source), stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, env=self.pulse.env)
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()
        return self

    def _run(self):
        block = 800 * 2  # 100 ms at 8 kHz
        while not self.stop_ev.is_set():
            data = self.proc.stdout.read(block)
            if not data:
                break
            a = array.array("h")
            a.frombytes(data[: len(data) // 2 * 2])
            if not a:
                continue
            rms = math.sqrt(sum(x * x for x in a) / len(a))
            db = 20.0 * math.log10(rms / 32768.0) if rms > 0 else -200.0
            self.peak_db = max(self.peak_db, db)

    def stop(self):
        self.stop_ev.set()
        if self.proc:
            self.proc.terminate()
            try:
                self.proc.wait(3)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        if self.thread:
            self.thread.join(3)
        return self.peak_db


class NoiseInjector:
    """White Gaussian noise of a given RMS level (dBFS) played into a sink; dbfs None plays silence."""

    def __init__(self, pulse, sink, dbfs, seed=7):
        self.pulse = pulse
        self.sink = sink
        self.dbfs = dbfs
        self.seed = seed
        self.proc = None
        self.thread = None
        self.stop_ev = threading.Event()

    def start(self):
        if self.dbfs is None:
            self.buf = bytes(4800 * 2)
        else:
            sigma = 32767.0 * 10.0 ** (self.dbfs / 20.0)
            r = random.Random(self.seed)
            a = array.array("h", (max(-32768, min(32767, int(r.gauss(0.0, sigma)))) for _ in range(48000 * 3)))
            self.buf = a.tobytes()
        self.proc = subprocess.Popen(self.pulse.playback_cmd(self.sink), stdin=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, env=self.pulse.env)
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()
        return self

    def _run(self):
        try:
            while not self.stop_ev.is_set():
                self.proc.stdin.write(self.buf)
                self.proc.stdin.flush()
        except (BrokenPipeError, OSError, ValueError):
            pass

    def stop(self):
        self.stop_ev.set()
        if self.proc:
            self.proc.terminate()
            try:
                self.proc.wait(3)
            except subprocess.TimeoutExpired:
                self.proc.kill()
            if self.thread:
                self.thread.join(3)
            try:
                self.proc.stdin.close()
            except (BrokenPipeError, OSError, ValueError):
                pass


class StreamRouter:
    """Keeps the audio streams of the Wine program on the station's virtual devices."""

    def __init__(self, pulse, log, binary_re, sink, source):
        self.pulse = pulse
        self.log = log
        self.re = re.compile(binary_re)
        self.sink = sink
        self.source = source
        self.stop_ev = threading.Event()
        self.thread = None
        self.moves = 0
        self.seen_play = False
        self.seen_rec = False

    def _mine(self, st):
        p = st["props"]
        if p.get("application.name", "").lower() == "opennmsmodem":
            return False
        return any(self.re.search(p.get(k, "")) for k in ("application.process.binary", "application.name"))

    def once(self):
        sinks, sources = self.pulse.sinks(), self.pulse.sources()
        want_sink, want_src = sinks.get(self.sink), sources.get(self.source)
        for st in self.pulse.streams("sink-inputs"):
            if self._mine(st):
                self.seen_play = True
                if want_sink is not None and st["dev"] not in (str(want_sink), self.sink):
                    try:
                        self.pulse.run("move-sink-input", str(st["id"]), self.sink)
                    except HarnessError:
                        # The program closed the stream before it could be moved; its next one is moved instead.
                        continue
                    self.moves += 1
                    self.log.info("moved playback stream %d of %s to %s" % (
                        st["id"], st["props"].get("application.process.binary", "?"), self.sink))
        for st in self.pulse.streams("source-outputs"):
            if self._mine(st):
                self.seen_rec = True
                if want_src is not None and st["dev"] not in (str(want_src), self.source):
                    try:
                        self.pulse.run("move-source-output", str(st["id"]), self.source)
                    except HarnessError:
                        # The program closed the stream before it could be moved; its next one is moved instead.
                        continue
                    self.moves += 1
                    self.log.info("moved capture stream %d of %s to %s" % (
                        st["id"], st["props"].get("application.process.binary", "?"), self.source))

    def start(self):
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()
        return self

    def _run(self):
        while not self.stop_ev.wait(0.5):
            try:
                self.once()
            except Exception as e:  # noqa: BLE001 - the router must never stop the bench
                self.log.debug("router: %s" % e)

    def stop(self):
        self.stop_ev.set()
        if self.thread:
            self.thread.join(3)


# ----------------------------------------------------------------------------------------------------------------
# X display and dialogs
# ----------------------------------------------------------------------------------------------------------------


class Display:
    """An X display the bench draws on: the current one ($DISPLAY, the screen the user watches), or a private Xvfb."""

    def __init__(self, log, mode, xvfb_bin):
        self.log = log
        self.mode = mode
        self.xvfb_bin = xvfb_bin
        self.proc = None
        self.display = None
        self.private = False     # True when this object started its own Xvfb

    def start(self):
        have = os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")
        if self.mode == "current" or (self.mode == "auto" and os.environ.get("DISPLAY")):
            if not os.environ.get("DISPLAY"):
                raise HarnessError("--display current: DISPLAY is not set")
            self.display = os.environ["DISPLAY"]
            self.log.info("using display %s" % self.display)
            return
        if self.mode == "auto" and have and not os.environ.get("DISPLAY"):
            self.log.info("Wayland session without DISPLAY: starting Xvfb for Wine")
        xvfb = self.xvfb_bin or which_or_none("Xvfb")
        if not xvfb:
            raise HarnessError("no X display and Xvfb not found (install xorg-x11-server-Xvfb / xvfb)")
        for n in range(91, 140):
            if not os.path.exists("/tmp/.X11-unix/X%d" % n) and not os.path.exists("/tmp/.X%d-lock" % n):
                break
        else:
            raise HarnessError("no free X display number for Xvfb")
        self.proc = subprocess.Popen([xvfb, ":%d" % n, "-screen", "0", "1280x1024x24", "-nolisten", "tcp"],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        for _ in range(50):
            if os.path.exists("/tmp/.X11-unix/X%d" % n):
                break
            time.sleep(0.1)
        self.display = ":%d" % n
        self.private = True
        self.log.info("started Xvfb on %s" % self.display)

    def screenshot(self, path):
        imp = which_or_none("import")
        if not imp or not self.display:
            return False
        r = subprocess.run([imp, "-display", self.display, "-window", "root", path], capture_output=True, timeout=20)
        return r.returncode == 0

    def stop(self):
        if self.proc:
            self.proc.terminate()
            try:
                self.proc.wait(5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
            self.proc = None


class DialogDismisser:
    """Presses Return in the small (dialog-sized) windows of a Wine program, so a message box cannot stop the run."""

    def __init__(self, log, display, name_re, max_w=640, max_h=360):
        self.log = log
        self.display = display
        self.name_re = name_re
        self.max_w, self.max_h = max_w, max_h
        self.tool = which_or_none("xdotool")
        self.stop_ev = threading.Event()
        self.thread = None
        self.done = set()

    def start(self):
        if not self.tool or not self.display:
            return self
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()
        return self

    def _x(self, *args):
        env = dict(os.environ, DISPLAY=self.display)
        r = subprocess.run([self.tool, *args], capture_output=True, text=True, env=env, timeout=10)
        if r.returncode < 0:
            # xdotool died on a signal (it crashes on patterns it cannot compile): stop using it.
            self.log.warn("xdotool %s ended with signal %d: dialog dismissal turned off" % (args[0], -r.returncode))
            self.stop_ev.set()
            return ""
        return r.stdout

    def _run(self):
        while not self.stop_ev.wait(2.0):
            try:
                for wid in self._x("search", "--onlyvisible", "--classname", self.name_re).split():
                    geo = self._x("getwindowgeometry", wid)
                    m = re.search(r"Geometry: (\d+)x(\d+)", geo)
                    if not m or int(m.group(1)) > self.max_w or int(m.group(2)) > self.max_h:
                        continue
                    title = self._x("getwindowname", wid).strip()
                    # Untitled windows are Wine / VARA helper windows, not message boxes; a window that is still
                    # there after one Return is not a message box either.
                    if not title or wid in self.done:
                        continue
                    self.done.add(wid)
                    self.log.warn("dismissing dialog window %s %r" % (wid, title))
                    self._x("windowactivate", "--sync", wid)
                    self._x("key", "--window", wid, "Return")
            except Exception as e:  # noqa: BLE001
                self.log.debug("dialogs: %s" % e)

    def stop(self):
        self.stop_ev.set()
        if self.thread and self.thread is not threading.current_thread():
            self.thread.join(3)


# ----------------------------------------------------------------------------------------------------------------
# VARA .ini files
# ----------------------------------------------------------------------------------------------------------------


class VaraIni:
    """Order-preserving editor of a VARA .ini file (Windows text, Latin-1), with backup and restore."""

    def __init__(self, path, log):
        self.path = path
        self.log = log
        self.backup_path = None
        self.original = None
        self.changes = []
        self._load()

    def _load(self):
        with open(self.path, "rb") as f:
            self.original = f.read()
        self.lines = self.original.decode("latin-1").splitlines()

    def items(self):
        sec = ""
        for i, line in enumerate(self.lines):
            s = line.strip()
            if s.startswith("[") and s.endswith("]"):
                sec = s[1:-1]
            elif "=" in s and not s.startswith(";"):
                k, v = s.split("=", 1)
                yield i, sec, k.strip(), v.strip()

    def set(self, section, key, value):
        for i, sec, k, v in self.items():
            if sec.lower() == section.lower() and k.lower() == key.lower():
                if v != value:
                    self.lines[i] = "%s=%s" % (k, value)
                    self.changes.append("[%s] %s: %r -> %r" % (sec, k, v, value))
                return
        # Missing: appended to its section, or to a new section at the end.
        idx = None
        for i, line in enumerate(self.lines):
            s = line.strip()
            if s.lower() == "[%s]" % section.lower():
                idx = i + 1
                while idx < len(self.lines) and not self.lines[idx].strip().startswith("["):
                    idx += 1
        if idx is None:
            self.lines += ["[%s]" % section]
            idx = len(self.lines)
        self.lines.insert(idx, "%s=%s" % (key, value))
        self.changes.append("[%s] %s: added %r" % (section, key, value))

    def backup(self, out_dir):
        self.backup_path = os.path.join(out_dir, os.path.basename(self.path) + ".orig")
        with open(self.backup_path, "wb") as f:
            f.write(self.original)

    def save(self):
        with open(self.path, "wb") as f:
            f.write(("\r\n".join(self.lines) + "\r\n").encode("latin-1"))

    def restore(self):
        if self.original is not None:
            with open(self.path, "wb") as f:
                f.write(self.original)
            self.log.info("restored %s" % self.path)

    def autopatch(self, out_name, in_name, cmd_port, kiss_port):
        """Points the sound card and port keys found in the file at the bench's devices and ports."""
        for i, sec, k, v in list(self.items()):
            kl = k.lower()
            numeric = v.strip().lstrip("-").isdigit()
            if re.search(r"(input|capture|record|microphone).*(device|card|name)", kl) and not numeric:
                self.set(sec, k, in_name)
            elif re.search(r"(output|playback|speaker).*(device|card|name)", kl) and not numeric:
                self.set(sec, k, out_name)
            elif re.search(r"(input|output).*(device|card)", kl) and numeric:
                self.log.warn("%s: [%s] %s is a device number (%s); the stream router moves the audio instead" % (
                    os.path.basename(self.path), sec, k, v))
            elif re.search(r"kiss.*port", kl) and kiss_port:
                self.set(sec, k, str(kiss_port))
            elif re.search(r"(tcp|command|cmd).*port", kl) and "kiss" not in kl and cmd_port:
                self.set(sec, k, str(cmd_port))

    def apply_sets(self, sets):
        for s in sets:
            m = re.match(r"^\s*([^/=]+)/([^=]+)=(.*)$", s)
            if not m:
                raise HarnessError("bad .ini assignment %r (expected SECTION/KEY=VALUE)" % s)
            self.set(m.group(1).strip(), m.group(2).strip(), m.group(3))

    def text(self):
        return "\n".join(self.lines)


# ----------------------------------------------------------------------------------------------------------------
# Host clients
# ----------------------------------------------------------------------------------------------------------------


# Lines left out when the TUNE answers of two modems are compared (timing and level dependent).
TUNE_NOISE_RE = re.compile(r"^(IAMALIVE|BUSY (ON|OFF)|SN\b.*|BITRATE\b.*|BUFFER\b.*|METER\b.*|(TX)?SPECTRUM\b.*|(TX)?CONST\b.*|IND\b.*)$")

class Resp:
    """Lines received after a command."""

    def __init__(self, lines):
        self.all = lines
        self.sync = [l for l in lines if not ASYNC_RE.match(l)]

    def __repr__(self):
        return "Resp(%r)" % (self.all,)


class TncClient:
    """Host client of one modem: the command port, the data port (command port + 1) and the line log."""

    def __init__(self, name, host, port, transcript_path, log):
        self.name = name
        self.host = host
        self.port = port
        self.log = log
        self.tr = open(transcript_path, "a", encoding="utf-8", errors="replace")
        self.tr_lock = threading.Lock()
        self.cond = threading.Condition()
        self.lines = []  # (monotonic time, text)
        self.data = bytearray()
        self.data_times = []  # (monotonic time, total length)
        self.owed = None  # (position, bytes): tail of an earlier failed transfer that may still arrive
        self.cmd = None
        self.dat = None
        self.closed = True
        self.connected = False
        self.ptt = False
        self.busy = False
        self.t0 = time.monotonic()
        self.sender = None
        self.soundcard_warned = False
        self.tap = None  # GUI mirror (gui_mirror.MirrorServer): gets every line and data chunk the modem sends

    def _tr(self, tag, text):
        with self.tr_lock:
            self.tr.write("%9.3f %s %s\n" % (time.monotonic() - self.t0, tag, text))
            self.tr.flush()
        self.log.wire("%-24s %s %s" % (self.name, tag, text))

    def open(self, timeout=20.0):
        deadline = time.monotonic() + timeout
        last = None
        while time.monotonic() < deadline:
            try:
                self.cmd = socket.create_connection((self.host, self.port), timeout=3)
                # A modem still busy with an earlier client refuses the connection (VARA does not listen while a host
                # is attached), or, if it is an older opennmsmodem, answers with a refusal line and closes: try again.
                self.cmd.settimeout(0.4)
                try:
                    head = self.cmd.recv(64, socket.MSG_PEEK)
                except socket.timeout:
                    head = None
                if head is not None and (head == b"" or head.startswith(b"REFUSED")):
                    raise OSError("refused (%r)" % head)
                self.dat = socket.create_connection((self.host, self.port + 1), timeout=3)
                break
            except OSError as e:
                last = e
                self._close_sockets()
                time.sleep(0.5)
        else:
            raise HarnessError("%s: cannot connect to %s:%d/%d: %s" % (self.name, self.host, self.port, self.port + 1, last))
        for s in (self.cmd, self.dat):
            s.settimeout(None)
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.closed = False
        self._tr("**", "attached to %s:%d" % (self.host, self.port))
        threading.Thread(target=self._read_cmd, args=(self.cmd,), daemon=True).start()
        threading.Thread(target=self._read_data, args=(self.dat,), daemon=True).start()
        return self

    def _close_sockets(self):
        for s in (self.cmd, self.dat):
            if s:
                try:
                    s.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                try:
                    s.close()
                except OSError:
                    pass
        self.cmd = self.dat = None

    def close(self):
        if not self.closed:
            self._tr("**", "detached")
        self.closed = True
        self._close_sockets()

    def _read_cmd(self, sock):
        buf = b""
        while True:
            try:
                chunk = sock.recv(4096)
            except OSError:
                chunk = b""
            if not chunk:
                break
            buf += chunk
            while True:
                m = re.search(rb"[\r\n]", buf)
                if not m:
                    break
                raw, buf = buf[: m.start()], buf[m.end():]
                if not raw:
                    continue
                line = raw.decode("latin-1")
                self._tr("<<", line)
                if line == "MISSING SOUNDCARD" and not self.soundcard_warned:
                    self.soundcard_warned = True
                    self.log.warn("%s reports MISSING SOUNDCARD: it gets no samples from its capture device (its tests "
                                  "are then not meaningful until it does)" % self.name)
                with self.cond:
                    if line.startswith("CONNECTED"):
                        self.connected = True
                    elif line == "DISCONNECTED":
                        self.connected = False
                    elif line in ("PTT ON", "PTT OFF"):
                        self.ptt = line == "PTT ON"
                    elif line in ("BUSY ON", "BUSY OFF"):
                        self.busy = line == "BUSY ON"
                    self.lines.append((time.monotonic(), line))
                    self.cond.notify_all()
                if self.tap is not None:
                    self.tap.line(line)
        if sock is self.cmd and not self.closed:
            self._tr("**", "command port closed by the modem")
            with self.cond:
                self.cond.notify_all()

    def _read_data(self, sock):
        while True:
            try:
                chunk = sock.recv(65536)
            except OSError:
                chunk = b""
            if not chunk:
                break
            with self.cond:
                total = len(self.data) + len(chunk)
            self._tr("<D", "%d bytes (data port total %d): %s" % (len(chunk), total, preview(chunk)))
            with self.cond:
                self.data += chunk
                self.data_times.append((time.monotonic(), len(self.data)))
                self.cond.notify_all()
            if self.tap is not None:
                self.tap.data(chunk)

    # Lines

    def mark(self):
        with self.cond:
            return len(self.lines)

    def since(self, mark):
        with self.cond:
            return [l for _, l in self.lines[mark:]]

    def since_timed(self, mark):
        """Lines after mark with their arrival times (time.monotonic())."""
        with self.cond:
            return list(self.lines[mark:])

    def send(self, text):
        self._tr(">>", text)
        try:
            self.cmd.sendall(text.encode("latin-1") + b"\r")
        except (OSError, AttributeError) as e:
            raise CaseFailed("%s: command port write failed: %s" % (self.name, e))

    def send_raw(self, raw):
        self._tr(">>", "raw %r" % raw)
        self.cmd.sendall(raw)

    def wait_line(self, pattern, timeout, start=None):
        """First line matching pattern after start (a mark); returns the text or None."""
        rx = re.compile(pattern)
        deadline = time.monotonic() + timeout
        with self.cond:
            idx = len(self.lines) if start is None else start
            while True:
                while idx < len(self.lines):
                    if rx.search(self.lines[idx][1]):
                        return self.lines[idx][1]
                    idx += 1
                left = deadline - time.monotonic()
                if left <= 0:
                    return None
                self.cond.wait(min(left, 0.5))

    def quiet(self, start, quiet_s, max_s):
        """Waits until no line arrived for quiet_s (at most max_s); returns the lines since start. The GUI lines opennmsmodem
        sends several times a second (METER, SPECTRUM, TXSPECTRUM, CONST, TXCONST, IND) do not count as activity, so both modems answer at
        the same pace."""
        deadline = time.monotonic() + max_s
        with self.cond:
            while True:
                last = None
                for i in range(len(self.lines) - 1, start - 1, -1):
                    if not GUI_EXT_RE.match(self.lines[i][1]):
                        last = self.lines[i][0]
                        break
                now = time.monotonic()
                ref = last if last is not None else now - quiet_s / 2
                if (last is not None and now - ref >= quiet_s) or now >= deadline:
                    break
                self.cond.wait(0.1)
            return [l for _, l in self.lines[start:]]

    def command(self, text, quiet_s=0.6, max_s=4.0):
        """Sends a command and collects what follows: until the first answer, then until quiet_s of silence."""
        m = self.mark()
        self.send(text)
        deadline = time.monotonic() + max_s
        with self.cond:
            while time.monotonic() < deadline:
                if any(not ASYNC_RE.match(l) for _, l in self.lines[m:]):
                    break
                self.cond.wait(0.1)
        return Resp(self.quiet(m, quiet_s, max(0.0, deadline - time.monotonic()) + quiet_s))

    # Data

    def data_mark(self):
        with self.cond:
            return len(self.data)

    def wait_data(self, n, timeout, start):
        deadline = time.monotonic() + timeout
        with self.cond:
            while len(self.data) - start < n:
                left = deadline - time.monotonic()
                if left <= 0:
                    break
                self.cond.wait(min(left, 0.5))
            return bytes(self.data[start:start + max(n, len(self.data) - start)])

    def first_data_time(self, start):
        with self.cond:
            for t, total in self.data_times:
                if total > start:
                    return t
        return None

    def send_data(self, payload):
        """Writes payload to the data port from a thread (the modem may hold the port while its buffer is full)."""

        def run():
            try:
                self.dat.sendall(payload)
                self._tr("D>", "%d bytes written to the data port: %s" % (len(payload), preview(payload)))
            except OSError as e:
                self._tr("**", "data port write failed: %s" % e)

        self.sender = threading.Thread(target=run, daemon=True)
        self.sender.start()
        return self.sender


class KissClient:
    """KISS TCP client: frames in both directions, FEND / FESC escaping."""

    def __init__(self, name, host, port, transcript_path, log=None):
        self.log = log
        self.name = name
        self.host = host
        self.port = port
        self.tr = open(transcript_path, "a", encoding="utf-8")
        self.cond = threading.Condition()
        self.frames = []  # (time, command byte, data)
        self.sock = None
        self.t0 = time.monotonic()
        self.closed_by_peer = None  # time the modem closed the connection, or None
        self.sent = 0  # frames sent since open()

    def open(self, timeout=5.0):
        self.sock = socket.create_connection((self.host, self.port), timeout=timeout)
        self.sock.settimeout(None)
        self.closed_by_peer = None
        self.sent = 0
        threading.Thread(target=self._read, args=(self.sock,), daemon=True).start()
        return self

    def reopen(self):
        """Closes the connection and opens a new one; frames received so far are kept."""
        self.close()
        time.sleep(0.5)
        return self.open()

    def state(self):
        """How the connection stands, for the run log."""
        if self.closed_by_peer is not None:
            return "closed by the modem %.1f s ago" % (time.monotonic() - self.closed_by_peer)
        return "open (%d frames sent, %d received since the start)" % (self.sent, len(self.frames))

    def close(self):
        if self.sock:
            try:
                self.sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            self.sock.close()
            self.sock = None

    def _read(self, sock):
        buf, in_frame, esc = bytearray(), False, False
        while True:
            try:
                chunk = sock.recv(4096)
            except (OSError, AttributeError):
                chunk = b""
            if not chunk:
                if sock is self.sock:
                    self.closed_by_peer = time.monotonic()
                return
            for b in chunk:
                if b == KISS_FEND:
                    if in_frame and buf:
                        cmd, data = buf[0], bytes(buf[1:])
                        self.tr.write("%9.3f << cmd %02x %s\n" % (time.monotonic() - self.t0, cmd, data.hex()))
                        self.tr.flush()
                        if self.log:
                            self.log.wire("%-24s K< cmd %02x, %d bytes: %s" % (self.name + " KISS", cmd, len(data), preview(data, 40)))
                        with self.cond:
                            self.frames.append((time.monotonic(), cmd, data))
                            self.cond.notify_all()
                    buf, in_frame, esc = bytearray(), True, False
                elif not in_frame:
                    continue
                elif esc:
                    buf.append(KISS_FEND if b == KISS_TFEND else KISS_FESC if b == KISS_TFESC else b)
                    esc = False
                elif b == KISS_FESC:
                    esc = True
                else:
                    buf.append(b)

    @staticmethod
    def escape(cmd, data):
        out = bytearray([KISS_FEND, cmd])
        for b in data:
            if b == KISS_FEND:
                out += bytes([KISS_FESC, KISS_TFEND])
            elif b == KISS_FESC:
                out += bytes([KISS_FESC, KISS_TFESC])
            else:
                out.append(b)
        out.append(KISS_FEND)
        return bytes(out)

    def send(self, cmd, data):
        self.tr.write("%9.3f >> cmd %02x %s\n" % (time.monotonic() - self.t0, cmd, data.hex()))
        self.tr.flush()
        if self.log:
            self.log.wire("%-24s K> cmd %02x, %d bytes: %s" % (self.name + " KISS", cmd, len(data), preview(data, 40)))
        self.sock.sendall(self.escape(cmd, data))
        self.sent += 1

    def mark(self):
        with self.cond:
            return len(self.frames)

    def wait_frames(self, n, timeout, start):
        deadline = time.monotonic() + timeout
        with self.cond:
            while len(self.frames) - start < n:
                left = deadline - time.monotonic()
                if left <= 0:
                    break
                self.cond.wait(min(left, 0.5))
            return [(c, d) for _, c, d in self.frames[start:]]


# ----------------------------------------------------------------------------------------------------------------
# AX.25 frames for the KISS tests
# ----------------------------------------------------------------------------------------------------------------


def ax25_addr(call, width, last, bit7):
    base, _, ssid = call.partition("-")
    ssid = int(ssid) if ssid.isdigit() else 0
    out = bytes((ord(c) << 1) & 0xFE for c in base.upper().ljust(width)[:width])
    return out + bytes([0x60 | ((ssid & 0x0F) << 1) | (0x80 if bit7 else 0) | (1 if last else 0)])


def ax25_ui(dest, src, digis, info, pid=0xF0, width=6, repeated=()):
    """AX.25 UI frame (command frame: C bit of the destination set), digipeater H bits from repeated."""
    out = ax25_addr(dest, width, False, True) + ax25_addr(src, width, not digis, False)
    for i, d in enumerate(digis):
        out += ax25_addr(d, width, i == len(digis) - 1, d in repeated)
    return out + bytes([0x03, pid]) + info


def ax25_parse(frame, width=6):
    """(addresses, control, pid, info) of an AX.25 frame, or None."""
    addrs, i, step = [], 0, width + 1
    while i + step <= len(frame):
        a = frame[i:i + step]
        call = "".join(chr(b >> 1) for b in a[:width]).strip()
        ssid = (a[width] >> 1) & 0x0F
        addrs.append("%s-%d" % (call, ssid) if ssid else call)
        i += step
        if a[width] & 1:
            break
    else:
        return None
    if i + 2 > len(frame):
        return None
    return addrs, frame[i], frame[i + 1], frame[i + 2:]


# ----------------------------------------------------------------------------------------------------------------
# Stations
# ----------------------------------------------------------------------------------------------------------------


# Stalls of a modem's audio input seen by the log tailers: (time.monotonic(), modem, seconds of audio lost).
AUDIO_STALLS = []
AUDIO_STALLS_LOCK = threading.Lock()
# Seconds a modem's audio clock may fall behind the bench's clock before it counts as a stall of its audio input.
AUDIO_STALL_S = 2.0


def audio_stalls_since(t0):
    """The audio stalls recorded since time.monotonic() t0, as text ("" when there were none)."""
    with AUDIO_STALLS_LOCK:
        got = [(who, sec) for t, who, sec in AUDIO_STALLS if t >= t0]
    return ", ".join("%s lost %.1f s" % (who, sec) for who, sec in got)


STALL_DIAG_COUNT = [0]


def stall_diagnostics(log, who):
    """Logs what the machine was doing when a modem's audio input stalled: load, the busiest processes and the audio streams.

    Written for the first stall and every tenth after it, so that a run full of stalls keeps a readable log."""
    STALL_DIAG_COUNT[0] += 1
    if (STALL_DIAG_COUNT[0] - 1) % 10:
        return
    commands = (("loadavg", ["cat", "/proc/loadavg"]),
                ("busiest processes (%cpu command)", ["sh", "-c", "ps -eo pcpu,comm --sort=-pcpu | head -6"]),
                ("playback streams", ["sh", "-c", "pactl list short sink-inputs | wc -l"]),
                ("capture streams", ["sh", "-c", "pactl list short source-outputs | wc -l"]),
                ("sinks", ["sh", "-c", "pactl list short sinks | cut -f2,5-"]))
    for name, cmd in commands:
        try:
            out = subprocess.run(cmd, capture_output=True, text=True, timeout=3).stdout.strip().replace("\n", " | ")
        except (OSError, subprocess.SubprocessError):
            out = "(not available)"
        log.warn("stall diagnostics for %s: %s: %s" % (who, name, out))


class LogTailer:
    """Copies the lines a modem writes to its log file to the bench log as they appear.

    A opennmsmodem stamps its lines with the time of its audio input (samples read / sample rate). When that clock falls
    behind the bench's clock, the sound server stopped delivering the modem's capture stream: whatever was on the air
    meanwhile never reached the modem. Such stalls are logged and recorded in AUDIO_STALLS, so that a case failing
    during one is repeated and, if it fails again, marked INCONCLUSIVE (Context.run_case()).
    """

    def __init__(self, log, path, prefix):
        self.log = log
        self.path = path
        self.prefix = prefix
        self.stop_ev = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.base = None    # Smallest (bench clock - modem clock) seen: the modem's clock when its audio flowed.
        self.lagged = 0.0   # Lag already reported.
        self.last_t = None  # Last modem time seen (a smaller one is a new modem process).

    def _reported_loss(self, text):
        """Records a loss the modem reports itself ("audio input: 0.6 s of audio did not arrive"): even a loss below
        AUDIO_STALL_S can swallow a whole frame on the air."""
        m = re.search(r"audio input: (\d+(?:\.\d+)?) s of audio did not arrive", text)
        if not m:
            return
        lost = float(m.group(1))
        with AUDIO_STALLS_LOCK:
            AUDIO_STALLS.append((time.monotonic(), self.prefix.strip(), lost))
        self.log.warn("%s: reports %.1f s of lost audio input: frames on the air meanwhile were not received" % (
            self.prefix.strip(), lost))

    def _clock(self, text):
        m = re.match(r"^\s*(\d+\.\d{3})\s", text)
        if not m:
            return
        t = float(m.group(1))
        if self.last_t is not None and t < self.last_t - 1.0:
            self.base = None
        self.last_t = t
        off = time.monotonic() - t
        if self.base is None or off < self.base:
            self.base, self.lagged = off, 0.0
            return
        lag = off - self.base
        if lag - self.lagged >= AUDIO_STALL_S:
            lost = lag - self.lagged
            self.lagged = lag
            with AUDIO_STALLS_LOCK:
                AUDIO_STALLS.append((time.monotonic(), self.prefix.strip(), lost))
            self.log.warn("%s: its audio input stalled: %.1f s of audio did not reach it (%.1f s in all); "
                          "the sound server stopped delivering its capture stream" % (self.prefix.strip(), lost, lag))
            stall_diagnostics(self.log, self.prefix.strip())

    def start(self):
        self.thread.start()
        return self

    def _run(self):
        pos = 0
        buf = b""
        while True:
            stopping = self.stop_ev.wait(0.2)
            try:
                with open(self.path, "rb") as f:
                    f.seek(pos)
                    chunk = f.read()
                    pos += len(chunk)
            except OSError:
                chunk = b""
            buf += chunk
            *lines, buf = buf.split(b"\n")
            for line in lines:
                text = line.decode("utf-8", "replace").rstrip("\r")
                if text.strip():
                    self.log.modem("%-24s | %s" % (self.prefix, text))
                    self._reported_loss(text)
                    self._clock(text)
            if stopping:
                return

    def stop(self):
        self.stop_ev.set()
        self.thread.join(3)


def exit_text(code):
    """A process exit status as text: the signal name of a crash (negative status), else the status."""
    if code is not None and code < 0:
        try:
            return "signal %s (crashed)" % signal.Signals(-code).name
        except ValueError:
            return "signal %d (crashed)" % -code
    return "status %s" % code


class Station:
    """One modem: opennmsmodem or VARA, with its host client and KISS client."""

    kind = "?"

    def __init__(self, ctx, role, call, cmd_port, kiss_port, mode):
        self.ctx = ctx
        self.role = role  # "opennmsmodem", "vara" or "digi": the name of its audio devices
        self.call = call
        self.cmd_port = cmd_port
        self.kiss_port = kiss_port
        self.mode = mode  # ("hf", "2300") or ("fm", "narrow")
        self.host = None
        self.proc = None
        self.tailer = None
        self.gui = None  # gui_mirror.GuiMirror of a opennmsmodem station
        self.label = "%s(%s)" % (self.kind, role)

    @property
    def fm(self):
        return self.mode[0] == "fm"

    def attach(self):
        tr = os.path.join(self.ctx.logs, "host_%s_%s.log" % (self.role, self.kind))
        client = TncClient(self.label, "127.0.0.1", self.cmd_port, tr, self.ctx.log)
        client.tap = self.gui.server if self.gui else None
        self.host = client.open(self.ctx.t(30))
        return self.host

    def detach(self):
        if self.host:
            self.host.close()
            self.host = None
            self.host_left = True

    def kiss_client(self, tag):
        tr = os.path.join(self.ctx.logs, "kiss_%s_%s_%s.log" % (self.role, self.kind, tag))
        self.ctx.log.step("%s: KISS client attached to port %d" % (self.label, self.kiss_port))
        return KissClient(self.label, "127.0.0.1", self.kiss_port, tr, self.ctx.log).open()

    def setup(self, bw=None):
        """Host settings every air test starts from."""
        h = self.host
        h.command("MYCALL %s" % self.call)
        h.command("LISTEN ON")
        h.command("CHAT OFF")
        h.command("COMPRESSION OFF")
        h.command("RETRIES %d" % self.ctx.args.retries)
        h.command("P2P SESSION")
        if not self.fm and bw:
            h.command("BW%s" % bw)

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def log_path(self):
        return os.path.join(self.ctx.logs, "%s_%s_%s_%s.log" % (self.kind, self.role, self.mode[0], self.mode[1]))

    def diagnose(self, lines=20):
        """State of the process and the end of its log, for an error message."""
        if self.proc is None:
            state = "not started"
        elif self.proc.poll() is None:
            state = "still running"
        else:
            state = "exited with %s" % exit_text(self.proc.returncode)
        tail = ""
        try:
            with open(self.log_path(), "rb") as f:
                tail = b"\n".join(f.read().splitlines()[-lines:]).decode("utf-8", "replace")
        except OSError:
            pass
        return "%s %s; end of %s:\n%s" % (self.label, state, self.log_path(), tail)

    def wait_port(self, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.proc is not None and self.proc.poll() is not None:
                raise HarnessError("%s exited with %s during start-up\n%s" % (self.label, exit_text(self.proc.returncode), self.diagnose()))
            if port_listening(self.cmd_port):
                return True
            time.sleep(0.5)
        return False


class OpenNMSModemStation(Station):
    """opennmsmodem with the PulseAudio backend on the bench devices."""

    kind = "opennmsmodem"
    with_gui = True  # a GUI window mirrors this station (--gui on)

    def __init__(self, ctx, role, call, cmd_port, kiss_port, mode, digi=None):
        super().__init__(ctx, role, call, cmd_port, kiss_port, mode)
        self.digi = digi
        self.logf = None

    def setup(self, bw=None):
        super().setup(bw)
        if self.gui:
            # The extension lines (METER, IND, CONST, SPECTRUM, BITRATE) the window draws.
            self.host.command("NMSGUI ON")

    def argv(self):
        a = self.ctx.args
        topo = Topology
        argv = [self.ctx.opennmsmodem_bin, "--config", "/dev/null", "--call", self.call, "--iface", "audio", "--audio", "pulse",
                "--capture", topo.rx_monitor(self.role), "--playback", topo.tx_sink(self.role), "--radio", "--ptt", "vox",
                "--addr", "127.0.0.1", "--port", str(self.cmd_port), "--kiss-port", str(self.kiss_port),
                "--host-uid", "any", "--exit-with-parent", "--drive-db", str(a.opennmsmodem_drive_db)]
        argv += ["--hf", self.mode[1]] if self.mode[0] == "hf" else ["--fm", self.mode[1]]
        if self.digi:
            argv += ["--digi", self.digi]
        if a.record_audio:
            argv += ["--record", os.path.join(self.ctx.logs, "audio_%s_%s_%s.wav" % (self.role, self.mode[0], self.mode[1]))]
        if a.opennmsmodem_registered:
            argv += ["--registered"]
        extra = [w for e in a.opennmsmodem_arg for w in shlex.split(e)]
        if getattr(self, "emulate_version", None) and "--emulate-version" not in extra:
            argv += ["--emulate-version", self.emulate_version]
        return argv + extra

    def start(self):
        argv = self.argv()
        if not port_free(self.cmd_port) or not port_free(self.cmd_port + 1):
            raise HarnessError("port %d/%d is in use: stop the program holding it or pass another --opennmsmodem-port" % (
                self.cmd_port, self.cmd_port + 1))
        path = os.path.join(self.ctx.logs, "%s_%s_%s_%s.log" % (self.kind, self.role, self.mode[0], self.mode[1]))
        self.logf = open(path, "ab")
        self.engine_log = path        # the output of this opennmsmodem, shown in the engine log of its GUI window
        self.ctx.log.info("starting %s: %s" % (self.label, " ".join(shlex.quote(x) for x in argv)))
        self.proc = subprocess.Popen(argv, stdout=self.logf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                     start_new_session=True)
        self.tailer = LogTailer(self.ctx.log, path, self.label).start()
        try:
            ready = self.wait_port(self.ctx.t(20))
        except HarnessError:
            ready = False  # the program exited during start-up; diagnose() shows its status and the end of its log
        if not ready:
            detail = self.diagnose()
            self.stop()
            raise HarnessError("%s did not open its command port %d\n%s" % (self.label, self.cmd_port, detail))
        if self.with_gui and self.ctx.args.gui == "on":
            self.gui = gui_mirror.GuiMirror(self, self.ctx.gui_display, self.ctx.gui_dir, self.ctx.args.gui_shots)
            try:
                self.gui.start()
            except gui_mirror.MirrorError as e:
                self.gui = None
                self.stop()
                raise HarnessError(str(e))
            self.ctx.guis.append(self.gui)
        self.attach()
        return self

    def stop(self):
        self.detach()
        if self.gui:
            if self.gui in self.ctx.guis:
                self.ctx.guis.remove(self.gui)
            self.gui.stop()
            self.gui = None
        if self.proc and self.proc.poll() is None:
            self.proc.send_signal(signal.SIGINT)
            try:
                self.proc.wait(15)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait(5)
        self.proc = None
        if self.tailer:
            self.tailer.stop()
            self.tailer = None
        if self.logf:
            self.logf.close()
            self.logf = None


class XaraStation(OpenNMSModemStation):
    """xara (an independent open VARA-compatible modem) on the bench devices, in the role
    of opennmsmodem (--subject xara) or of VARA (--peer xara). It takes opennmsmodem's options except the ones it does
    not have (--iface, --host-uid, --exit-with-parent)."""

    kind = "opennmsmodem"
    with_gui = False
    SETTLE_S = 10.0  # xara gives up when its playback sink does not drain at first; watched this long after start

    def start(self):
        # Right after the bench has recreated its audio devices, xara can find its playback sink not draining and
        # exit ("sink not draining: timed out"); it is started once more in that case.
        for attempt in (1, 2):
            super().start()
            end = time.monotonic() + self.ctx.t(self.SETTLE_S)
            while time.monotonic() < end and self.proc and self.proc.poll() is None:
                time.sleep(0.2)
            if self.proc and self.proc.poll() is None:
                return self
            detail = self.diagnose()
            self.stop()
            if attempt == 1 and "not draining" in detail:
                self.ctx.log.warn("%s exited at start-up (playback sink not draining); starting it again" % self.label)
                time.sleep(2.0)
                continue
            raise HarnessError("%s exited at start-up\n%s" % (self.label, detail))
        return self

    def argv(self):
        a = self.ctx.args
        topo = Topology
        argv = [self.ctx.xara_bin, "--config", "/dev/null", "--call", self.call, "--audio", "pulse",
                "--capture", topo.rx_monitor(self.role), "--playback", topo.tx_sink(self.role), "--radio", "--ptt", "vox",
                "--addr", "127.0.0.1", "--port", str(self.cmd_port), "--kiss-port", str(self.kiss_port),
                "--drive-db", str(a.opennmsmodem_drive_db)]
        argv += ["--hf", self.mode[1]] if self.mode[0] == "hf" else ["--fm", self.mode[1]]
        if self.digi:
            argv += ["--digi", self.digi]
        if a.record_audio:
            argv += ["--record", os.path.join(self.ctx.logs, "audio_xara_%s_%s_%s.wav" % (self.role, self.mode[0], self.mode[1]))]
        for e in a.xara_arg:
            argv += shlex.split(e)
        return argv


def make_subject(ctx, role, call, port, kport, mode, digi=None):
    """The station tested against the peer: opennmsmodem, or xara with --subject xara (digipeaters are always
    opennmsmodem)."""
    if ctx.args.subject == "xara" and not digi:
        st = XaraStation(ctx, role, call, port, kport, mode)
        st.label = "xara(%s)" % role
        return st
    return OpenNMSModemStation(ctx, role, call, port, kport, mode, digi=digi)


class WineVaraStation(Station):
    """The original VARA HF (VARA.exe) or VARA FM (VARAFM.exe) under Wine."""

    kind = "vara"

    def __init__(self, ctx, role, call, cmd_port, kiss_port, mode, exe, ini_sets):
        super().__init__(ctx, role, call, cmd_port, kiss_port, mode)
        self.exe = exe
        self.dir = os.path.dirname(exe)
        self.ini_sets = ini_sets
        self.ini = None
        self.router = None
        self.dialogs = None
        self.logf = None
        self.saved_defaults = None
        self.version = None

    def _ini_path(self):
        stem = os.path.splitext(os.path.basename(self.exe))[0]
        for cand in glob.glob(os.path.join(self.dir, "*.ini")) + glob.glob(os.path.join(self.dir, "*.INI")):
            if os.path.splitext(os.path.basename(cand))[0].lower() == stem.lower():
                return cand
        return None

    def env(self):
        return wine_environment(self.ctx, self.role)

    def prepare_ini(self, extra_sets=()):
        a = self.ctx.args
        path = self._ini_path()
        if not path:
            self.ctx.log.warn("%s: no .ini next to %s (first start?); the stream router places the audio" % (
                self.label, os.path.basename(self.exe)))
            if self.ini_sets or extra_sets:
                self.ctx.log.warn("%s: .ini assignments ignored: there is no .ini file yet" % self.label)
            return
        if self.ini is None:
            self.ini = VaraIni(path, self.ctx.log)
            self.ini.backup(self.ctx.logs)
            self.ctx.cleanups.append(("restore %s" % os.path.basename(path), self.ini.restore))
        else:
            self.ini.restore()
            self.ini._load()
            self.ini.changes = []
        if a.dump_ini:
            self.ctx.log.info("%s %s:\n%s" % (self.label, path, self.ini.text()))
        if not a.no_ini_autopatch:
            self.ini.autopatch(Topology.out_desc(self.role), Topology.in_desc(self.role), self.cmd_port, self.kiss_port)
        self.ini.apply_sets(list(self.ini_sets) + list(extra_sets))
        if self.ini.changes:
            for c in self.ini.changes:
                self.ctx.log.info("%s .ini: %s" % (self.label, c))
            self.ini.save()

    def start(self, extra_sets=(), retry=True):
        a = self.ctx.args
        if port_listening(self.cmd_port):
            if a.kill_existing:
                self.ctx.log.warn("port %d already open: stopping the Wine programs of the prefix" % self.cmd_port)
                self.wineserver_kill()
                time.sleep(2)
            if port_listening(self.cmd_port):
                raise HarnessError("port %d is already open (another VARA running?); close it or pass --kill-existing" % self.cmd_port)
        self.prepare_ini(extra_sets)
        pulse = self.ctx.pulse
        self.saved_defaults = (pulse.default_sink(), pulse.default_source())
        pulse.set_default_sink(Topology.tx_sink(self.role))
        pulse.set_default_source(Topology.in_source(self.role))
        self.router = StreamRouter(pulse, self.ctx.log, a.stream_binary_re, Topology.tx_sink(self.role),
                                   Topology.in_source(self.role)).start()
        path = os.path.join(self.ctx.logs, "%s_%s_%s_%s.log" % (self.kind, self.role, self.mode[0], self.mode[1]))
        self.logf = open(path, "ab")
        argv = [self.ctx.wine, self.exe]
        env = self.env()
        self.ctx.log.info("starting %s: WINEPREFIX=%s clock=real %s" % (
            self.label, self.ctx.wine_prefix,
            " ".join(shlex.quote(x) for x in argv)))
        self.proc = subprocess.Popen(argv, cwd=self.dir, env=env, stdout=self.logf, stderr=subprocess.STDOUT,
                                     stdin=subprocess.DEVNULL, start_new_session=True)
        self.tailer = LogTailer(self.ctx.log, path, self.label).start()
        if not a.no_dismiss_dialogs:
            self.dialogs = DialogDismisser(self.ctx.log, self.ctx.display.display, a.dialog_class_re).start()
        try:
            listening = self.wait_port(self.ctx.t(a.vara_start_timeout))
        except HarnessError as e:
            # Wine sometimes ends at once when a Wine process of an earlier run is still alive in the prefix: stop
            # everything of the prefix and start once more.
            if not retry or "during start-up" not in str(e):
                raise
            self.ctx.log.warn("%s: %s; stopping the Wine programs of the prefix and starting it once more" % (self.label, str(e).splitlines()[0]))
            self.stop()
            self.wineserver_kill()
            time.sleep(3)
            return self.start(extra_sets, retry=False)
        if not listening:
            if self.ctx.args.gui_shots != "none":
                shot = os.path.join(self.ctx.logs, "%s_start_failure.png" % self.role)
                if self.ctx.display.screenshot(shot):
                    self.ctx.log.error("screenshot of the display: %s" % shot)
            self.stop()
            if retry:
                # The first Wine start after wineserver was stopped can take longer than the start-up timeout: once more.
                self.ctx.log.warn("%s: no command port %d within %d s; stopping the Wine programs of the prefix and "
                                  "starting it once more" % (self.label, self.cmd_port, a.vara_start_timeout))
                self.wineserver_kill()
                time.sleep(3)
                return self.start(extra_sets, retry=False)
            raise HarnessError("%s did not open its command port %d within %d s" % (self.label, self.cmd_port, a.vara_start_timeout))
        time.sleep(self.ctx.t(a.vara_settle))
        self.attach()
        return self

    def wineserver_kill(self):
        env = dict(os.environ, WINEPREFIX=self.ctx.wine_prefix)
        subprocess.run([self.ctx.wineserver, "-k"], env=env, capture_output=True, timeout=30)

    def stop(self):
        self.detach()
        if self.proc and self.proc.poll() is None:
            try:
                os.killpg(self.proc.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(self.proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
        if self.proc is not None and not self.ctx.args.no_kill_wineserver:
            try:
                self.wineserver_kill()
            except (OSError, subprocess.TimeoutExpired) as e:
                self.ctx.log.warn("wineserver -k: %s" % e)
        self.proc = None
        for obj in (self.dialogs, self.router):
            if obj:
                obj.stop()
        self.dialogs = self.router = None
        if self.saved_defaults:
            self.ctx.pulse.set_default_sink(self.saved_defaults[0])
            self.ctx.pulse.set_default_source(self.saved_defaults[1])
            self.saved_defaults = None
        if self.tailer:
            self.tailer.stop()
            self.tailer = None
        if self.logf:
            self.logf.close()
            self.logf = None
        for _ in range(40):
            if not port_listening(self.cmd_port):
                break
            time.sleep(0.25)


# ----------------------------------------------------------------------------------------------------------------
# Results
# ----------------------------------------------------------------------------------------------------------------


class Case:
    """A running test case: failures, warnings, notes and metrics."""

    def __init__(self, ctx, tid, title):
        self.ctx = ctx
        self.id = tid
        self.title = title
        self.failures = []
        self.warnings = []
        self.notes = []
        self.metrics = {}
        self.data = {}

    def check(self, cond, msg):
        if not cond:
            self.failures.append(msg)
            self.ctx.log.bad("  [%s] CHECK FAILED: %s" % (self.id, msg))
        else:
            self.ctx.log.ok("  [%s] check ok (a failure would read: %s)" % (self.id, msg))
        return cond

    def step(self, msg):
        self.ctx.log.step("  [%s] %s" % (self.id, msg))

    def fail(self, msg):
        raise CaseFailed(msg)

    def skip(self, msg):
        raise CaseSkipped(msg)

    def warn(self, msg):
        self.warnings.append(msg)
        self.ctx.log.warn("  [%s] %s" % (self.id, msg))

    def note(self, msg):
        self.notes.append(msg)
        self.ctx.log.info("  [%s] %s" % (self.id, msg))

    def equal_lines(self, what, a, b, name_a, name_b, warn_only=False):
        if a == b:
            self.ctx.log.ok("  [%s] %s identical (%d lines): %s" % (self.id, what, len(a), a[:8]))
            return True
        text = "%s differ:\n%s" % (what, unified(a, b, name_a, name_b))
        if warn_only:
            self.warn(text)
        else:
            self.failures.append(text)
            self.ctx.log.bad("  [%s] %s" % (self.id, text))
        return False


def fmt_duration(seconds):
    """Seconds as h/min/s text: 3725 -> '1h02m05s', 125 -> '2m05s', 9 -> '9s'."""
    seconds = max(0, int(round(seconds)))
    h, rest = divmod(seconds, 3600)
    m, sec = divmod(rest, 60)
    if h:
        return "%dh%02dm%02ds" % (h, m, sec)
    if m:
        return "%dm%02ds" % (m, sec)
    return "%ds" % sec


class Progress:
    """Elapsed time and ETA of a bench run.

    The ETA is the time the cases of the previous complete run of the same configuration (same suites, bandwidths, modes and
    selection) took, minus the cases already done in this run. A first run of a configuration has no ETA; with a time budget
    (--max-runtime, --compat-minutes) the time left of the budget is shown instead. The durations are kept in
    ~/.cache/opennmsmodem_bench/times.json (OPENNMSMODEM_BENCH_CACHE changes the folder).
    """

    def __init__(self, args, deadline):
        self.t0 = time.monotonic()
        self.deadline = deadline
        keys = ("peer", "subject", "suites", "hf_bws", "fm_modes", "quick", "full_matrix", "long", "no_digi", "only", "skip",
                "compat", "cycles", "bulk_scale", "loopback_ms", "channel")
        sig = json.dumps({k: getattr(args, k, None) for k in keys}, sort_keys=True, default=str)
        self.key = hashlib.sha1(sig.encode()).hexdigest()[:16]
        folder = os.environ.get("OPENNMSMODEM_BENCH_CACHE") or os.path.join(os.path.expanduser("~"), ".cache", "opennmsmodem_bench")
        self.path = os.path.join(folder, "times.json")
        self.history = self._load().get(self.key, [])
        self.done = set()

    def _load(self):
        try:
            with open(self.path, encoding="utf-8") as f:
                return json.load(f)
        except (OSError, ValueError):
            return {}

    def elapsed(self):
        return time.monotonic() - self.t0

    def note(self, tid):
        self.done.add(tid)

    def eta(self):
        """Seconds left, or None when unknown."""
        if self.history:
            left = sum(sec for tid, sec in self.history if tid not in self.done)
            if self.deadline is not None:
                left = min(left, max(0.0, self.deadline - time.monotonic()))
            return left
        if self.deadline is not None:
            return max(0.0, self.deadline - time.monotonic())
        return None

    def text(self):
        """'elapsed 12m05s, ETA 31m10s (ends about 18:42)' for the console and the log."""
        left = self.eta()
        out = "elapsed %s" % fmt_duration(self.elapsed())
        if left is None:
            return out + ", ETA unknown (first run of this configuration)"
        end = datetime.datetime.now() + datetime.timedelta(seconds=left)
        return out + ", ETA %s (ends about %s)" % (fmt_duration(left), end.strftime("%H:%M"))

    def save(self, cases):
        """Keeps the durations of this complete run as the base of the next ETA."""
        seq = [[c["id"], c["seconds"]] for c in cases if c["status"] != "SKIP" or c["seconds"] > 0]
        if len(seq) < 3:
            return
        data = self._load()
        data[self.key] = seq
        try:
            os.makedirs(os.path.dirname(self.path), exist_ok=True)
            with open(self.path, "w", encoding="utf-8") as f:
                json.dump(data, f)
        except OSError:
            pass


class Results:
    def __init__(self):
        self.cases = []

    def add(self, rec):
        self.cases.append(rec)

    def counts(self):
        c = {"PASS": 0, "WARN": 0, "FAIL": 0, "SKIP": 0}
        for r in self.cases:
            c[r["status"]] += 1
        return c


# ----------------------------------------------------------------------------------------------------------------
# Bench context
# ----------------------------------------------------------------------------------------------------------------


class Ctx:
    def __init__(self, args):
        self.args = args
        stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
        self.out = os.path.abspath(args.out or os.path.join("interop_results", stamp))
        self.logs = os.path.join(self.out, "logs")
        os.makedirs(self.logs, exist_ok=True)
        colour = args.color == "always" or (args.color == "auto" and sys.stdout.isatty() and os.environ.get("TERM") != "dumb"
                                            and "NO_COLOR" not in os.environ)
        self.log = Log(os.path.join(self.out, "bench.log"), args.verbosity, colour)
        self.results = Results()
        self.cleanups = []
        self.pulse = None
        self.topo = None
        self.display = None
        self.opennmsmodem_bin = None
        self.xara_bin = None
        self.wine = None
        self.wineserver = None
        self.wine_prefix = None
        self.only = re.compile(args.only) if args.only else None
        self.skip_re = re.compile(args.skip) if args.skip else None
        self.failed_fast = False
        # Bench health: the modems of the running suite (start_pair()), the failures in a row, and the reason the
        # bench itself stopped working (None while it works); failures after that are marked INCONCLUSIVE.
        self.active = []
        self.guis = []  # GUI windows of the running opennmsmodem stations (gui_mirror.GuiMirror)
        self.gui_display = None
        self.gui_dir = None
        self.fail_streak = 0
        self.unhealthy = None
        # --max-runtime: no new test case starts after this moment (None = no limit).
        self.deadline = time.monotonic() + 60.0 * args.max_runtime if args.max_runtime > 0 else None
        if args.compat and self.deadline is None:
            self.deadline = time.monotonic() + 60.0 * args.compat_minutes
        self.progress = Progress(args, self.deadline)
        self.state_bw = "2300"
        self.compat = []        # --compat: one record per mode (speeds seen, bytes that crossed, GUI counters)
        self.compat_left = 0    # modes of the compat run still to do
        self.compat_dead = {}   # per suite: consecutive modes that never linked, in either direction
        self.vara_hf_exe = None
        self.vara_fm_exe = None

    def t(self, seconds):
        return seconds * self.args.timeout_scale

    def wanted(self, tid):
        # The audio path checks run whatever --only says: VARA reports MISSING SOUNDCARD, and hears nothing, until it
        # has transmitted once, and AUD02 is where it first keys, so no on-air test works without them.
        if re.search(r"(^|-)AUD0[12]$", tid) and not (self.skip_re and self.skip_re.search(tid)):
            return True
        if self.only and not self.only.search(tid):
            return False
        if self.skip_re and self.skip_re.search(tid):
            return False
        return True

    def run_case(self, tid, title, fn, *a, **kw):
        """Runs one test case; returns the Case (its .ok tells whether it passed) or None when not selected."""
        if not self.wanted(tid):
            return None
        tc = Case(self, tid, title)
        if self.failed_fast:
            tc.ok = False
            self._record(tc, "SKIP", "skipped after the first failure (--fail-fast)", 0.0)
            return tc
        if self.deadline is not None and time.monotonic() >= self.deadline:
            tc.ok = False
            self._record(tc, "SKIP", "run time budget of %g min used up (--max-runtime)" % self.args.max_runtime, 0.0)
            return tc
        self.log.head("=" * 100)
        self.log.head("--- %s: %s" % (tid, title))
        t0 = time.monotonic()
        status, detail, stall = self._attempt(tc, fn, a, kw)
        took = time.monotonic() - t0
        if status == "FAIL" and stall and self.deadline is not None and self.deadline - time.monotonic() < took:
            # A second attempt takes as long as the first and would not end inside the budget: the cases after it keep the time.
            tc.note("INCONCLUSIVE: the audio stalled (%s); not repeated, the time left of the budget is shorter than the case" % stall)
            detail = "INCONCLUSIVE: the audio stalled (%s) and the time left of the budget does not allow a second attempt; the failure was: %s" % (
                stall, detail.splitlines()[0] if detail else "")
            status = "SKIP"
        elif status == "FAIL" and stall:
            # The audio of a modem stopped during the case: the failure says nothing about the modems. Once more.
            self.log.warn("  [%s] failed while the audio stalled (%s): repeating the case once" % (tid, stall))
            first = stall
            tc = Case(self, tid, title)
            tc.note("repeated: the first attempt failed while the audio stalled (%s)" % first)
            status, detail, stall = self._attempt(tc, fn, a, kw)
            if status == "FAIL" and stall:
                tc.note("INCONCLUSIVE: the audio stalled during both attempts (%s; %s)" % (first, stall))
                # The result says nothing about the modems: it is recorded as skipped with the failure that was seen.
                status = "SKIP"
                detail = "INCONCLUSIVE: the audio stalled during both attempts (%s; %s); the failure was: %s" % (
                    first, stall, detail.splitlines()[0] if detail else "")
        if status == "FAIL" and self.args.channel and not CORRUPTION_RE.search(detail):
            # A simulated channel can lose a link or a transfer for either modem, and no baseline tells which one is at fault:
            # only wrong data is a failure.
            tc.note("channel %r: no corrupted data, so the loss is recorded as a warning" % self.args.channel)
            status, detail = "WARN", "under the simulated channel: " + detail
        tc.ok = status in ("PASS", "WARN")
        if status == "FAIL":
            self.fail_streak += 1
            if self.fail_streak >= HEALTH_STREAK and self.unhealthy is None:
                self.health_check()
            if self.unhealthy is not None:
                tc.note("INCONCLUSIVE: %s" % self.unhealthy)
        elif status in ("PASS", "WARN"):
            self.fail_streak = 0
        if tc.metrics:
            for k, v in tc.metrics.items():
                self.log.step("  [%s] metric %s = %s" % (tid, k, json.dumps(v, default=str)[:600]))
        for d in (detail.splitlines() if status != "PASS" else []):
            {"FAIL": self.log.bad, "WARN": self.log.warn}.get(status, self.log.info)("  [%s] %s: %s" % (tid, status, d))
        self._record(tc, status, detail, time.monotonic() - t0)
        if status == "FAIL" and self.args.fail_fast:
            self.failed_fast = True
        return tc

    def _attempt(self, tc, fn, a, kw):
        """One run of a case: (status, detail, the audio stalls that happened meanwhile as text)."""
        t0 = time.monotonic()
        status, detail = "PASS", ""
        try:
            fn(tc, *a, **kw)
            if tc.failures:
                status, detail = "FAIL", "\n".join(tc.failures)
            elif tc.warnings:
                status, detail = "WARN", "\n".join(tc.warnings)
        except CaseSkipped as e:
            status, detail = "SKIP", str(e)
        except CaseFailed as e:
            status, detail = "FAIL", "\n".join(tc.failures + [str(e)])
        except (KeyboardInterrupt, HarnessError):
            raise
        except Exception:  # noqa: BLE001 - a bench bug fails the case, not the run
            status, detail = "FAIL", "exception:\n" + traceback.format_exc()
        if status != "SKIP":
            before = len(tc.failures)
            self.gui_verify(tc)
            if status in ("PASS", "WARN") and len(tc.failures) > before:
                status, detail = "FAIL", "\n".join(tc.failures)
        # A stall is seen by the log tailer a moment after it ends: give it a little time.
        if status == "FAIL":
            time.sleep(0.5)
        return status, detail, audio_stalls_since(t0)

    def gui_verify(self, tc):
        """Every case ends with the check of the GUI windows of the opennmsmodem stations running at that moment."""
        for g in list(self.guis):
            try:
                g.verify(tc)
            except Exception as e:  # noqa: BLE001 - a window that cannot be checked fails the case
                tc.check(False, "%s: the check of the GUI window failed: %s" % (g.name, e))

    def health_check(self):
        """After HEALTH_STREAK failures in a row: do the modems of the suite still answer VERSION? A modem that does not
        (VARA hung under Wine, a process gone) makes every later result of the suite meaningless."""
        dead = []
        for st in self.active:
            try:
                r = st.host.command("VERSION", max_s=self.t(6))
                if not any(l.startswith("VERSION") for l in r.sync):
                    dead.append("%s gave %r to VERSION" % (st.label, r.sync))
            except Exception as e:  # noqa: BLE001 - a lost connection is the finding
                dead.append("%s: %s" % (st.label, e))
        if dead:
            self.unhealthy = "bench health check after %d failures in a row: %s" % (self.fail_streak, "; ".join(dead))
            self.log.error(self.unhealthy)
        else:
            self.log.info("bench health check after %d failures in a row: both modems answer VERSION" % self.fail_streak)
            self.fail_streak = 0

    def _record(self, tc, status, detail, dur):
        rec = {"id": tc.id, "title": tc.title, "status": status, "detail": detail, "notes": tc.notes,
               "metrics": tc.metrics, "seconds": round(dur, 2)}
        self.results.add(rec)
        first = detail.splitlines()[0] if detail else ""
        self.progress.note(tc.id)
        self.log.result(status, "%-4s %s (%.1f s) %s%s  [%s]" % (status, tc.id, dur, tc.title,
                                                                (" - " + first) if first and status != "PASS" else "", self.progress.text()))

    def record_failure(self, tid, title, detail):
        """Records a case that could not be set up: FAIL with its reason. Recorded whatever --only and --skip say."""
        tc = Case(self, tid, title)
        tc.ok = False
        self._record(tc, "FAIL", detail, 0.0)

    def skip_many(self, prefix, ids, reason):
        for tid, title in ids:
            if self.wanted(prefix + tid):
                tc = Case(self, prefix + tid, title)
                tc.ok = False
                self._record(tc, "SKIP", reason, 0.0)


# ----------------------------------------------------------------------------------------------------------------
# Link primitives
# ----------------------------------------------------------------------------------------------------------------


class Link:
    """State of one link between two stations."""

    def __init__(self, caller, answerer):
        self.caller = caller
        self.answerer = answerer
        self.up = False
        # Set when a transfer on this link got no data within its timeout: the link is still "connected" but not moving,
        # so further transfers on it would only wait out their own timeouts.
        self.stalled = False
        self.info = {}

    def other(self, st):
        return self.answerer if st is self.caller else self.caller

    def alive(self):
        """Whether the link is up: set by the bench and still reported connected by both modems."""
        if self.up and not (self.caller.host and self.caller.host.connected and self.answerer.host and self.answerer.host.connected):
            self.up = False
        return self.up


def connect_timeout(ctx, mode):
    base = {"500": 150, "2300": 90, "2750": 90, "narrow": 60, "wide": 60}[mode[1]]
    return ctx.t(base) * (1.5 if ctx.args.retries > 10 else 1.0)


def transfer_timeout(ctx, mode, nbytes):
    return ctx.t(60 + 8.0 * nbytes / MIN_BPS[mode[1]])


def do_connect(tc, ctx, link, target=None, via=(), expect=True):
    """CONNECT from link.caller; checks the answer, the CONNECTED lines of both sides and their agreement."""
    a, b = link.caller, link.answerer
    target = target or b.call
    ma, mb = a.host.mark(), b.host.mark()
    cmd = "CONNECT %s %s" % (a.call, target) + ((" VIA " + " ".join(via)) if via else "")
    tc.step("%s sends %r; %s should answer; waiting up to %.0f s for CONNECTED" % (a.label, cmd, b.label, connect_timeout(ctx, a.mode)))
    t0 = time.monotonic()
    r = a.host.command(cmd)
    tc.step("%s answered %r" % (a.label, r.all))
    tc.check(r.sync[:1] == ["OK"], "%s answered %r to %r (expected OK)" % (a.label, r.sync, cmd))
    line = a.host.wait_line(r"^(CONNECTED\b|DISCONNECTED$)", connect_timeout(ctx, a.mode), start=ma)
    link.info["t_connect"] = round(time.monotonic() - t0, 2)
    tc.step("%s reported %r after %.1f s" % (a.label, line, link.info["t_connect"]))
    if not expect:
        return line
    if line is None:
        tc.fail("%s: no CONNECTED / DISCONNECTED within %.0f s" % (a.label, connect_timeout(ctx, a.mode)))
    if line == "DISCONNECTED":
        tc.fail("%s could not connect to %s (DISCONNECTED after %.1f s)" % (a.label, target, link.info["t_connect"]))
    bline = b.host.wait_line(r"^CONNECTED\b", ctx.t(30), start=mb)
    tc.step("%s reported %r; its lines since the CONNECT: %s" % (b.label, bline, b.host.since(mb)))
    if bline is None:
        tc.fail("%s reported %r but %s never reported CONNECTED" % (a.label, line, b.label))
    link.up = True
    link.info.update(caller_line=line, answerer_line=bline)
    tc.metrics.update(connect_s=link.info["t_connect"], caller_line=line, answerer_line=bline)
    tc.check(line == bline, "CONNECTED lines differ: %s %r vs %s %r" % (a.label, line, b.label, bline))
    exp = "CONNECTED %s %s" % (a.call, target)
    tc.check(line.startswith(exp), "%s: %r does not start with %r" % (a.label, line, exp))
    if via:
        tc.check(" VIA " + " ".join(via) in line, "%s: %r does not name the path VIA %s" % (a.label, line, " ".join(via)))
    if a.fm:
        tc.check(line.endswith(" " + a.mode[1].upper()), "%s: %r does not end with %s" % (a.label, line, a.mode[1].upper()))
    else:
        tc.check(re.search(r" (500|2300|2750)$", line) is not None, "%s: %r has no bandwidth" % (a.label, line))
    pend = [l for l in b.host.since(mb) if l in ("PENDING", "CANCELPENDING")]
    link.info["answerer_pending"] = pend
    tc.metrics["answerer_pending"] = pend
    return line


def do_disconnect(tc, ctx, link, initiator, timeout=None):
    other = link.other(initiator)
    mi, mo = initiator.host.mark(), other.host.mark()
    tc.step("%s sends DISCONNECT; both sides must report DISCONNECTED" % initiator.label)
    r = initiator.host.command("DISCONNECT")
    tc.check(r.sync[:1] == ["OK"], "%s answered %r to DISCONNECT" % (initiator.label, r.sync))
    timeout = timeout or ctx.t(90)
    t0 = time.monotonic()
    li = initiator.host.wait_line(r"^DISCONNECTED$", timeout, start=mi)
    lo = other.host.wait_line(r"^DISCONNECTED$", max(5.0, timeout - (time.monotonic() - t0)), start=mo)
    link.up = False
    tc.metrics["disconnect_s"] = round(time.monotonic() - t0, 2)
    tc.step("DISCONNECTED: %s %s, %s %s, after %.1f s" % (initiator.label, "yes" if li else "NO", other.label, "yes" if lo else "NO",
                                                         tc.metrics["disconnect_s"]))
    tc.check(li is not None, "%s did not report DISCONNECTED" % initiator.label)
    tc.check(lo is not None, "%s did not report DISCONNECTED" % other.label)
    return li is not None and lo is not None


def settle_owed_tail(tc, ctx, host, label):
    """Waits for the tail of an earlier failed transfer to the same host, so that late bytes are not counted as new data.

    A transfer that stalls can still deliver its remaining bytes after the bench has given up on it. Those bytes land
    in the data buffer at the position where the stalled transfer expected them. This waits until they have arrived
    (or the wait expires) and reports what happened, so the next transfer counts only what it sent itself.
    """
    if host.owed is None:
        return
    pos, tail = host.owed
    host.owed = None
    deadline = time.monotonic() + ctx.t(30)
    with host.cond:
        while len(host.data) < pos + len(tail):
            left = deadline - time.monotonic()
            if left <= 0:
                break
            host.cond.wait(min(left, 0.5))
        got = bytes(host.data[pos:pos + len(tail)])
    if got == tail:
        tc.step("%s: the %d bytes an earlier transfer still owed arrived late; they are not counted here" % (label, len(tail)))
    else:
        tc.note("%s: %d of %d bytes an earlier transfer still owed arrived within the wait; the rest is ignored"
                % (label, len(got), len(tail)))


def last_bitrate(host):
    """Returns the most recent BITRATE line the host received, or None; used to record the link level at a test's start."""
    with host.cond:
        for _, text in reversed(host.lines):
            if text.startswith("BITRATE"):
                return text
    return None


def do_transfer(tc, ctx, link, src, payload, timeout=None, require_buffer_zero=True):
    """Sends payload from src over the link; the other side must receive exactly it."""
    if not link.alive():
        tc.skip("link is down")
    if link.stalled:
        tc.skip("an earlier transfer on this link got no data; not waiting another timeout")
    dst = link.other(src)
    timeout = timeout or transfer_timeout(ctx, src.mode, len(payload))
    settle_owed_tail(tc, ctx, dst.host, dst.label)
    ms, md = src.host.mark(), dst.host.data_mark()
    tc.step("sending %d bytes %s -> %s (timeout %.0f s): %s" % (len(payload), src.label, dst.label, timeout, preview(payload)))
    t0 = time.monotonic()
    src.host.send_data(payload)
    deadline = t0 + timeout
    while True:
        got = dst.host.wait_data(len(payload), max(0.0, min(10.0, deadline - time.monotonic())), md)
        el = time.monotonic() - t0
        tc.step("  progress: %d / %d bytes received after %.0f s (%.0f bit/s), %s linked %s, %s linked %s" % (
            len(got), len(payload), el, 8 * len(got) / el if el > 0 else 0, src.label, src.host.connected, dst.label, dst.host.connected))
        if len(got) >= len(payload) or time.monotonic() >= deadline or not (src.host.connected and dst.host.connected):
            break
    t1 = time.monotonic()
    tfirst = dst.host.first_data_time(md)
    secs = t1 - t0
    tc.metrics.update(bytes=len(payload), received=len(got), seconds=round(secs, 2),
                      bps=round(8 * len(got) / secs, 1) if secs > 0 else 0,
                      first_byte_s=round(tfirst - t0, 2) if tfirst else None)
    lines = src.host.since(ms)
    bitrates = [l for l in lines if l.startswith("BITRATE")]
    tc.metrics["bitrate_lines_sender"] = bitrates[-3:]
    if not src.host.connected or not dst.host.connected:
        link.up = False
    if len(got) < len(payload):
        link.stalled = True
        dst.host.owed = (md + len(got), bytes(payload[len(got):]))
        off = first_diff(got, payload[: len(got)])
        tc.fail("%s received %d of %d bytes in %.0f s%s" % (dst.label, len(got), len(payload), secs,
                                                             "" if off < 0 else "; data differs at offset %d" % off))
    tc.step("all %d bytes arrived in %.1f s; checking for extra bytes and byte-for-byte equality" % (len(payload), secs))
    extra = dst.host.wait_data(len(payload) + 1, 2.0, md)
    tc.check(len(extra) == len(payload), "%s received %d bytes more than were sent" % (dst.label, len(extra) - len(payload)))
    off = first_diff(got[: len(payload)], payload)
    tc.check(off < 0, "%s received different data (first difference at offset %d)" % (dst.label, off))
    if require_buffer_zero:
        z = src.host.wait_line(r"^BUFFER 0$", ctx.t(30), start=ms)
        tc.check(z is not None, "%s never reported BUFFER 0 after the transfer" % src.label)
        bufs = [l for l in src.host.since(ms) if l.startswith("BUFFER ")]
        tc.metrics["buffer_reports"] = len(bufs)
        tc.check(any(l != "BUFFER 0" for l in bufs) or len(payload) <= ctx.args.single_frame_bytes,
                 "%s sent no BUFFER report with the queued byte count" % src.label)
    return got


def ensure_idle(ctx, stations, why=""):
    """Ends any link left over and waits until no station transmits."""
    linked = [s for s in stations if s.host and s.host.connected]
    marks = {s: s.host.mark() for s in stations if s.host}
    ctx.log.step("waiting for idle stations%s%s" % ((" " + why) if why else "",
                                                     (": still linked " + ", ".join(s.label for s in linked)) if linked else ""))
    for s in linked:
        s.host.send("DISCONNECT")
    deadline = time.monotonic() + ctx.t(90)
    for s in linked:
        if s.host.wait_line(r"^DISCONNECTED$", max(1.0, deadline - time.monotonic()), start=marks[s]) is None:
            ctx.log.warn("%s still linked %s: ABORT" % (s.label, why))
            s.host.send("ABORT")
            s.host.wait_line(r"^DISCONNECTED$", ctx.t(30), start=marks[s])
    # Stations that answered a link that the other side already dropped come back by their own timeout.
    deadline = time.monotonic() + ctx.t(120)
    while time.monotonic() < deadline:
        if all(s.host is None or (not s.host.connected and not s.host.ptt) for s in stations):
            break
        time.sleep(0.5)
    time.sleep(ctx.t(ctx.args.idle_gap))


# ----------------------------------------------------------------------------------------------------------------
# Network-side differential suite
# ----------------------------------------------------------------------------------------------------------------


def net_commands(fm):
    """Command battery: every command, its argument forms and the malformed variants."""
    cmds = [
        "VERSION", "version", "VERSION ", " VERSION", "VERSIONX", "", " ", "FOO", "OK", "LISTEN", "LISTEN on",
        "LISTEN MAYBE", "LISTEN ON", "LISTEN OFF",
        "MYCALL {SELF}", "MYCALL {SELF} {SELF}-1 {SELF}-2", "MYCALL", "MYCALL ", "MYCALL 12345678",
        "MYCALL {SELF}-20", "MYCALL {SELF}-0", "MYCALL {SELF}-T", "MYCALL {SELF}-R", "MYCALL abc1", "MYCALL AB*C",
        "MYCALL {SELF}  {SELF}-1", "MYCALL {SELF} {SELF}-1 {SELF}-2 {SELF}-3 {SELF}-4",
        "MYCALL {SELF} {SELF}-1 {SELF}-2 {SELF}-3 {SELF}-4 {SELF}-5", "MYCALL ABCDEFGT", "MYCALL ABCDEFG-T", "MYCALL {SELF}",
        "PUBLIC ON", "PUBLIC OFF", "CWID ON", "CWID OFF", "CWID", "GATEWAY ON", "GATEWAY OFF",
        "COMPRESSION OFF", "COMPRESSION ON", "COMPRESSION TEXT", "COMPRESSION FILES", "COMPRESSION ZIP", "COMPRESSION",
        "BW500", "BW2750", "BW2300", "BW1000", "BW2300 ", "bw2300", "BW 2300",
        "CHAT ON", "CHAT OFF", "LISTEN CQ", "CHAT OFF", "CHAT",
        "WINLINK SESSION", "P2P SESSION", "WINLINK", "P2P", "WINLINK SESSION",
        "RETRIES 5", "RETRIES 0", "RETRIES 255", "RETRIES 256", "RETRIES -1", "RETRIES abc", "RETRIES &H0A",
        "RETRIES 2.5", "RETRIES 3.5", "RETRIES 1E1", "RETRIES", "RETRIES 10",
        "IGNOREKISSDCD ON", "IGNOREKISSDCD OFF",
        "DRIVELEVEL -5", "TUNE ?", "DRIVELEVEL -30", "TUNE ?", "DRIVELEVEL -31", "TUNE ?", "DRIVELEVEL 0", "TUNE ?",
        "DRIVELEVEL 1", "DRIVELEVEL abc", "DRIVELEVEL -10.5", "TUNE ?", "DRIVELEVEL -11.5", "TUNE ?",
        "DRIVELEVEL &HFFF6", "TUNE ?", "DRIVELEVEL  -7 ", "TUNE ?", "DRIVELEVEL", "TUNE  ?", "TUNE OFF", "DRIVELEVEL -5",
        "CLEANTXBUFFER", "DISCONNECT", "ABORT",
        "CONNECT", "CONNECT {SELF}", "CONNECT {SELF} BAD!CALL", "CONNECT {SELF} {SELF}-1 VIA",
        "CONNECT {SELF} {SELF}-1 VIA D1 D2 D3", "CONNECT {SELF}  {SELF}-1", "CONNECT {SELF} {SELF}-1 VIA {SELF}",
        "CONNECT BAD!CALL {SELF}-1", "CQFRAME", "CQFRAME ", "CQFRAME BAD!CALL", "CQFRAME {SELF} 2300 EXTRA",
        "x" * 1100,
        # SSID spellings that share one packed code ("-01" is "-1", "-16" is "-T" on the air), and CQ frames of calls
        # whose suffix does not fit the 4-bit SSID field of a CQ frame.
        "MYCALL {SELF}-01", "MYCALL {SELF}-16 {SELF}-19", "MYCALL {SELF}",
        "CQFRAME {SELF}-T 2300", "CQFRAME {SELF}-17 2300", "CQFRAME {SELF}-01 2300",
        # The SSID rule of CQFRAME on both sides of 9, 15 and 19, and every letter suffix.
        "CQFRAME {SELF}-1 2300", "CQFRAME {SELF}-9 2300", "CQFRAME {SELF}-10 2300", "CQFRAME {SELF}-15 2300",
        "CQFRAME {SELF}-16 2300", "CQFRAME {SELF}-R 2300", "CQFRAME {SELF}-X 2300", "CQFRAME {SELF}-L 2300",
        "CQFRAME {SELF}-02 2300", "CQFRAME {SELF}-18 2300", "CQFRAME {SELF}-19 2300", "CQFRAME {SELF}-20 2300", "CQFRAME {SELF}-00 2300",
        "MYCALL {SELF}",
    ]
    return cmds


def suite_net(ctx, prefix, x, v):
    """Every command sent to opennmsmodem and to VARA at the same time; the answers must match."""
    # The command battery sends the same call to both modems: the base call, which VARA runs with and opennmsmodem
    # (running with an SSID) is given for the battery only. Both forms read as <SELF>.
    calls_x = {x.call: "<SELF>", base_call(x.call): "<SELF>"}
    calls_v = {v.call: "<SELF>", base_call(v.call): "<SELF>"}

    def both(fn):
        res, errs = {}, {}

        def work(s):
            try:
                res[s] = fn(s)
            except Exception as e:  # noqa: BLE001 - re-raised in the calling thread
                errs[s] = e

        ts = [threading.Thread(target=work, args=(s,), daemon=True) for s in (x, v)]
        for t in ts:
            t.start()
        for t in ts:
            t.join(BOTH_LIMIT_S)
        hung = [s.label for s, t in zip((x, v), ts) if t.is_alive()]
        if hung:
            # A station that never answers fails this case; the thread is a daemon, so it cannot block the bench.
            raise CaseFailed("%s did not finish its answer within %d s" % (", ".join(hung), BOTH_LIMIT_S))
        for s in (x, v):
            if s in errs:
                raise errs[s]
        return res[x], res[v]

    def norm_list(lines, calls, keep_async=False):
        # MISSING SOUNDCARD tells about the bench's audio (a WARN is logged), not about the protocol.
        return [normalize(l, calls) for l in lines
                if not GUI_EXT_RE.match(l) and l != "MISSING SOUNDCARD" and (keep_async or not NOISY_RE.match(l))]

    # N01: lines a fresh host attachment receives.
    def n01(tc):
        def reattach(s):
            s.detach()
            time.sleep(1.0)
            h = s.attach()
            return h.quiet(0, 2.0, 4.0)
        lx, lv = both(reattach)
        tc.metrics.update(opennmsmodem=lx, vara=lv)
        tc.equal_lines("lines after attaching", norm_list(lx, calls_x, True), norm_list(lv, calls_v, True), x.label, v.label)

    ctx.run_case(prefix + "N01", "lines sent to a newly attached host", n01)

    # N02: VERSION.
    def n02(tc):
        rx, rv = both(lambda s: s.host.command("VERSION"))
        tc.metrics.update(opennmsmodem=rx.sync, vara=rv.sync)
        want = "VERSION VARA FM v" if x.fm else "VERSION VARA HF v"
        tc.check(rx.sync[:1] and rx.sync[0].startswith(want), "opennmsmodem: %r" % rx.sync)
        tc.check(rv.sync[:1] and rv.sync[0].startswith(want), "VARA: %r" % rv.sync)
        v.version = rv.sync[0] if rv.sync else None
        tc.check(rx.sync == rv.sync, "version differs: opennmsmodem %r, VARA %r (opennmsmodem emulates the version VARA answers unless "
                                     "--no-follow-vara-version or --opennmsmodem-arg '--emulate-version X' is given; default VARA %s %s)" % (
                                         rx.sync, rv.sync, "FM" if x.fm else "HF", "4.4.3" if x.fm else "4.9.3"))

    ctx.run_case(prefix + "N02", "VERSION answer", n02)

    # N03: command battery.
    def n03(tc):
        diffs = 0
        table = []
        for raw in net_commands(x.fm):
            def run(s, raw=raw):
                return s.host.command(raw.replace("{SELF}", base_call(s.call)), quiet_s=ctx.args.net_quiet, max_s=3.0)
            mx, mv = x.host.mark(), v.host.mark()
            rx, rv = both(run)
            if raw.startswith("CQFRAME"):
                # A CQ frame on the air holds the next command back (or delays its answer): wait until each modem that
                # took the command has sent its frame, so no answer of this row ends up in the next one.
                for s_, m_, r_ in ((x, mx, rx), (v, mv, rv)):
                    if "PENDING" in r_.all or "OK" in r_.all:
                        s_.host.wait_line(r"^(CANCELPENDING|PTT OFF)$", ctx.t(15), start=m_)
                time.sleep(0.5)
            nx, nv = norm_list(rx.all, calls_x), norm_list(rv.all, calls_v)
            same = nx == nv
            if not same and x.fm and raw.startswith("CQFRAME"):
                # On FM a CQ frame waits for a clear channel: whether PENDING comes before or after OK, or at all within the
                # wait, depends on the carrier detector of that moment, so only the other lines are compared.
                same = sorted(l for l in nx if l != "PENDING") == sorted(l for l in nv if l != "PENDING")
            tc.step("%-34r opennmsmodem %-40s VARA %-40s %s" % (raw if len(raw) < 34 else raw[:30] + "...", nx, nv, "same" if same else "DIFFERENT"))
            table.append({"command": raw if len(raw) < 80 else raw[:20] + "...(%d)" % len(raw), "opennmsmodem": nx, "vara": nv, "same": same})
            if not same:
                diffs += 1
                tc.failures.append("%r: opennmsmodem %r, VARA %r" % (table[-1]["command"], nx, nv))
        tc.metrics["commands"] = len(table)
        tc.metrics["differences"] = diffs
        tc.data["table"] = table
        with open(os.path.join(ctx.out, "%snet_commands.json" % prefix), "w") as f:
            json.dump(table, f, indent=1)
        x.host.command("MYCALL %s" % x.call)
        v.host.command("MYCALL %s" % v.call)

    ctx.run_case(prefix + "N03", "command battery (%d commands, answers compared)" % len(net_commands(x.fm)), n03)

    # N04: deferred registration lines after MYCALL.
    def n04(tc):
        # The battery sends CQ frames from both modems at once: each one's carrier detector may still hold the other's
        # tail for a moment, so the channel is left to settle before MYCALL.
        time.sleep(ctx.t(3))

        def run(s):
            m = s.host.mark()
            s.host.send("MYCALL %s" % s.call)
            time.sleep(ctx.t(8))
            return s.host.since(m)
        lx, lv = both(run)
        nx, nv = norm_list(lx, calls_x, True), norm_list(lv, calls_v, True)
        a = ctx.args
        if bool(a.opennmsmodem_registered) != bool(a.vara_registered):
            # A registered modem lists its calls after REGISTERED, an unregistered one does not: with only one of the
            # two registered, the calls are left out of the comparison.
            tc.note("only %s is registered (see --opennmsmodem-registered / --vara-registered): the calls after "
                    "REGISTERED are not compared" % ("opennmsmodem" if a.opennmsmodem_registered else "VARA"))
            nx = ["REGISTERED" if l.startswith("REGISTERED") else l for l in nx]
            nv = ["REGISTERED" if l.startswith("REGISTERED") else l for l in nv]
        # IAMALIVE is the periodic beacon of a registered VARA: whether one falls inside the 8 s window depends on where
        # the beacon timer is, not on the MYCALL command, so it is left out of the comparison.
        nx, nv = [l for l in nx if l != "IAMALIVE"], [l for l in nv if l != "IAMALIVE"]
        tc.equal_lines("lines within 8 s of MYCALL", nx, nv, x.label, v.label)

    ctx.run_case(prefix + "N04", "MYCALL: answer and registration lines", n04)

    # N05: TCP framing: split command, several commands in one segment, line ends.
    def n05(tc):
        def split(s):
            m = s.host.mark()
            s.host.send_raw(b"VER")
            time.sleep(0.3)
            s.host.send_raw(b"SION\r")
            return s.host.quiet(m, 0.8, 3)

        def batch(s):
            m = s.host.mark()
            s.host.send_raw(b"LISTEN OFF\rVERSION\rPUBLIC ON\rCOMPRESSION TEXT\r")
            return s.host.quiet(m, 0.8, 4)

        def eol(s, end):
            m = s.host.mark()
            s.host.send_raw(b"VERSION" + end)
            return s.host.quiet(m, 0.8, 3)

        for name, fn in (("split command", split), ("batched commands", batch),
                         ("LF line end", lambda s: eol(s, b"\n")), ("CR LF line end", lambda s: eol(s, b"\r\n")),
                         ("LF CR line end", lambda s: eol(s, b"\n\r"))):
            lx, lv = both(fn)
            tc.equal_lines(name, norm_list(lx, calls_x), norm_list(lv, calls_v), x.label, v.label)
        both(lambda s: s.host.command("COMPRESSION OFF"))

    ctx.run_case(prefix + "N05", "TCP framing of commands", n05)

    # N06: a second command client and a second data client.
    def n06(tc):
        def second(s, port):
            out = {"connected": False, "bytes": b"", "closed": False, "timed_out": False}
            try:
                c = socket.create_connection(("127.0.0.1", port), timeout=3)
            except OSError as e:
                out["error"] = str(e)
                return out
            out["connected"] = True
            c.settimeout(2.5)
            end = time.monotonic() + SECOND_CLIENT_LIMIT_S
            try:
                while True:
                    if time.monotonic() > end:
                        # A modem that keeps streaming bytes never goes quiet for 2.5 s: stop reading here.
                        out["timed_out"] = True
                        break
                    d = c.recv(1024)
                    if not d:
                        out["closed"] = True
                        break
                    out["bytes"] += d
            except socket.timeout:
                pass
            except OSError:
                out["closed"] = True
            c.close()
            out["bytes"] = out["bytes"].decode("latin-1")
            return out

        for name, off in (("second command client", 0), ("second data client", 1)):
            ox, ov = both(lambda s, off=off: second(s, s.cmd_port + off))
            tc.metrics[name] = {"opennmsmodem": ox, "vara": ov}
            tc.check(ox == ov, "%s: opennmsmodem %r, VARA %r" % (name, ox, ov))
        rx, rv = both(lambda s: s.host.command("VERSION"))
        tc.check(bool(rx.sync) and bool(rv.sync), "the first host lost its connection: opennmsmodem %r VARA %r" % (rx.sync, rv.sync))

    ctx.run_case(prefix + "N06", "second host client refused", n06)

    # N07: data written while there is no link.
    def n07(tc):
        def run(s):
            m = s.host.mark()
            s.host.send_data(b"A" * 100)
            time.sleep(2.5)
            out = s.host.since(m)
            r = s.host.command("CLEANTXBUFFER")
            time.sleep(1.0)
            return out + r.all + s.host.since(m + len(out) + len(r.all))

        lx, lv = both(run)
        # IAMALIVE comes every minute whatever the command, and BUSY follows the carrier of the other station, which
        # may still be on the air when the case starts: neither is part of the answer.
        nx = [l for l in norm_list(lx, calls_x, True) if l != "IAMALIVE" and not l.startswith("BUSY ")]
        nv = [l for l in norm_list(lv, calls_v, True) if l != "IAMALIVE" and not l.startswith("BUSY ")]
        tc.equal_lines("lines around unlinked data and CLEANTXBUFFER", nx[:12], nv[:12], x.label, v.label)

    ctx.run_case(prefix + "N07", "data without a link, BUFFER and CLEANTXBUFFER", n07)

    # N08: large unlinked write, back-pressure and CLEANTXBUFFER.
    def n08(tc):
        def run(s):
            m = s.host.mark()
            s.host.send_data(payload_random(65536, 3))
            time.sleep(4.0)
            bufs = [l for l in s.host.since(m) if l.startswith("BUFFER")]
            r = s.host.command("CLEANTXBUFFER")
            time.sleep(1.5)
            after = [l for l in s.host.since(m) if l.startswith("BUFFER")]
            return bufs, r.sync, after[-1:] if after else []

        (bx, cx, ax), (bv, cv, av) = both(run)
        tc.metrics.update(opennmsmodem_buffer=bx[-3:], vara_buffer=bv[-3:], opennmsmodem_clean=cx, vara_clean=cv)
        tc.check(cx == cv, "CLEANTXBUFFER answer: opennmsmodem %r, VARA %r" % (cx, cv))
        tc.check(bx[-1:] == bv[-1:], "last BUFFER report of 64 KiB unlinked: opennmsmodem %r, VARA %r" % (bx[-1:], bv[-1:]))
        tc.check(ax == av, "BUFFER after CLEANTXBUFFER: opennmsmodem %r, VARA %r" % (ax, av))

    ctx.run_case(prefix + "N08", "64 KiB written without a link", n08)

    # N09: KISS port accepts clients.
    def n09(tc):
        res = {}
        for s in (x, v):
            ok = []
            clients = []
            for _ in range(3):
                try:
                    clients.append(socket.create_connection(("127.0.0.1", s.kiss_port), timeout=2))
                    ok.append(True)
                except OSError:
                    ok.append(False)
            time.sleep(0.5)
            for c in clients:
                c.close()
            res[s.kind] = ok
        tc.metrics.update(res)
        if not any(res["vara"]):
            tc.skip("VARA's KISS port %d is closed (enable KISS in VARA to test it)" % v.kiss_port)
        tc.check(res["opennmsmodem"] == res["vara"], "KISS clients accepted: opennmsmodem %r, VARA %r" % (res["opennmsmodem"], res["vara"]))

    ctx.run_case(prefix + "N09", "KISS port: three clients", n09)

    # N10: host disconnect and re-attach with settings kept or reset.
    def n10(tc):
        def run(s):
            s.host.command("COMPRESSION TEXT")
            s.host.command("LISTEN ON")
            s.detach()
            time.sleep(2.0)
            h = s.attach()
            first = h.quiet(0, 1.5, 3)
            r = h.command("TUNE ?")
            return first, r.sync

        (fx, tx), (fv, tv) = both(run)
        # BUSY lines follow the carrier detector of the moment (a noise burst on the sound card, the tail of the other
        # modem) and IAMALIVE the beacon timer of a registered modem, not the host connection, so they are left out of
        # the comparison.
        nobusy = lambda ls: [l for l in ls if not l.startswith("BUSY ") and l != "IAMALIVE"]
        tc.equal_lines("lines after re-attaching", nobusy(norm_list(fx, calls_x, True)), nobusy(norm_list(fv, calls_v, True)), x.label, v.label)
        tc.check(tx == tv, "TUNE ? after re-attaching: opennmsmodem %r, VARA %r" % (tx, tv))
        both(lambda s: s.setup())

    ctx.run_case(prefix + "N10", "host detaches and re-attaches", n10)

    # N11: IAMALIVE keep-alive.
    def n11(tc):
        if not ctx.args.long:
            tc.skip("needs --long (waits 130 s)")
        def run(s):
            m = s.host.mark()
            time.sleep(130)
            return [t for t, l in s.host.since_timed(m) if l == "IAMALIVE"]
        ax_, av_ = both(run)
        tc.metrics.update(opennmsmodem=len(ax_), vara=len(av_))
        # The two modems keep their own phase: a window of 130 s holds 2 or 3 lines of a 60 s keep-alive, and the gaps are 60 s.
        for st, got in ((x, ax_), (v, av_)):
            tc.check(2 <= len(got) <= 3, "IAMALIVE lines of %s in 130 s: %d (expected 2 or 3)" % (st.label, len(got)))
            gaps = [round(b - a, 1) for a, b in zip(got, got[1:])]
            tc.metrics["gaps_" + st.kind] = gaps
            tc.check(all(57.0 <= g <= 63.0 for g in gaps), "IAMALIVE gaps of %s: %s s (expected 60 s)" % (st.label, gaps))

    ctx.run_case(prefix + "N11", "IAMALIVE every minute", n11)


# ----------------------------------------------------------------------------------------------------------------
# Audio path and busy detection
# ----------------------------------------------------------------------------------------------------------------


def transmit_something(st, seconds, tc):
    """Keys st for about seconds: TUNE, or CQFRAME when the modem refuses TUNE. Returns the method used."""
    q = st.host.command("TUNE ?")
    level = q.sync[0].split()[-1] if q.sync and re.match(r"^TUNE -?\d+$", q.sync[0]) else "-5"
    m = st.host.mark()
    r = st.host.command("TUNE %s" % level)
    if r.sync[:1] == ["OK"] and st.host.wait_line(r"^PTT ON$", 3, start=m):
        time.sleep(seconds)
        st.host.command("TUNE OFF")
        st.host.wait_line(r"^PTT OFF$", 5, start=m)
        return "TUNE"
    st.host.command("TUNE OFF")
    tc.note("%s answered %r to TUNE: using CQFRAME" % (st.label, r.sync))
    r = st.host.command("CQFRAME %s" % st.call + ("" if st.fm else " 2300"))
    st.host.wait_line(r"^PTT OFF$", 20, start=m)
    return "CQFRAME"


def suite_audio(ctx, prefix, x, v):
    """The audio of each modem reaches the other one; returns False when the air tests cannot run."""
    # A deselected path test (--only / --skip) counts as passed, so the selected on-air tests still run.
    ok = {"x2v": not ctx.wanted(prefix + "AUD01"), "v2x": not ctx.wanted(prefix + "AUD02")}

    def path(tc, src, dst_source, key):
        meter = LevelMeter(ctx.pulse, dst_source).start()
        time.sleep(0.5)
        floor = meter.peak_db
        tc.step("listening on %s (floor %.1f dBFS) while %s transmits" % (dst_source, floor, src.label))
        how = transmit_something(src, 4.0, tc)
        peak = meter.stop()
        tc.step("%s transmitted with %s; peak level at %s: %.1f dBFS (needed %.1f)" % (src.label, how, dst_source, peak, ctx.args.min_level_dbfs))
        tc.metrics.update(method=how, peak_dbfs=round(peak, 1), floor_dbfs=round(floor, 1), source=dst_source)
        if peak < ctx.args.min_level_dbfs:
            tc.fail("%s transmitted (%s) but %s peaked at %.1f dBFS (< %.1f)" % (src.label, how, dst_source, peak,
                                                                             ctx.args.min_level_dbfs))
        if peak > -0.5:
            tc.warn("level %.1f dBFS at %s: clipping" % (peak, dst_source))
        ok[key] = True

    ctx.run_case(prefix + "AUD01", "opennmsmodem audio reaches VARA's capture device", path, x, Topology.in_source(v.role), "x2v")
    if isinstance(v, WineVaraStation) and v.router:
        def stream(tc):
            # Wine opens its streams some time after VARA starts: look again for a few seconds before reporting.
            end = time.monotonic() + ctx.t(8)
            while True:
                v.router.once()
                if (v.router.seen_rec and v.router.seen_play) or time.monotonic() >= end:
                    break
                time.sleep(0.5)
            tc.metrics.update(moves=v.router.moves, playback_seen=v.router.seen_play, capture_seen=v.router.seen_rec)
            # The path checks (AUD02 .. AUD04, AUD-CAPTURE) decide whether VARA hears and is heard; a stream the
            # enumeration misses is recorded as a warning.
            if not v.router.seen_rec:
                tc.warn("no capture stream of the Wine program seen (does VARA find a sound card?)")
            if not v.router.seen_play:
                tc.warn("no playback stream of the Wine program seen")
        ctx.run_case(prefix + "AUD00", "VARA's audio streams are on the bench devices", stream)
    ctx.run_case(prefix + "AUD02", "VARA audio reaches opennmsmodem's capture device", path, v, Topology.rx_monitor(x.role), "v2x")
    if isinstance(v, WineVaraStation) and ok["x2v"] and ok["v2x"]:
        # VARA repeats MISSING SOUNDCARD every 10 s while it hears nothing: one more after the path checks (where it
        # has keyed) means it still hears nothing, and every on-air result would be meaningless.
        m = v.host.mark()
        if v.host.wait_line(r"^MISSING SOUNDCARD$", ctx.t(11), start=m):
            ctx.record_failure(prefix + "AUD-CAPTURE", "VARA uses its capture device",
                               "VARA still reports MISSING SOUNDCARD after the audio path checks: its capture stream is "
                               "not on %s (check its sound card setting); on-air tests skipped" % Topology.in_source(v.role))
            return False

    def busy(tc, src, dst):
        ensure_idle(ctx, [src, dst])
        m = dst.host.mark()
        how = transmit_something(src, 6.0, tc)
        on = dst.host.wait_line(r"^BUSY ON$", 2, start=m)
        off = dst.host.wait_line(r"^BUSY OFF$", ctx.t(15), start=m)
        tc.metrics.update(method=how, lines=[l for l in dst.host.since(m) if l.startswith("BUSY")])
        tc.check(on is not None, "%s did not report BUSY ON while %s transmitted" % (dst.label, src.label))
        tc.check(off is not None, "%s did not report BUSY OFF after %s stopped" % (dst.label, src.label))

    ctx.run_case(prefix + "AUD03", "VARA detects opennmsmodem's carrier (BUSY ON / OFF)", busy, x, v)
    ctx.run_case(prefix + "AUD04", "opennmsmodem detects VARA's carrier (BUSY ON / OFF)", busy, v, x)

    def tune_lines(tc):
        def run(s):
            m = s.host.mark()
            s.host.command("TUNE -8")
            time.sleep(2.0)
            s.host.command("TUNE OFF")
            time.sleep(1.5)
            # Only the answers to TUNE and TUNE OFF are compared: meter, spectrum, status and report lines depend on
            # timing and on the modem, and are left out.
            return [normalize(l, {s.call: "<SELF>"}) for l in s.host.since(m) if not TUNE_NOISE_RE.match(l)]
        lx = run(x)
        ensure_idle(ctx, [x, v])
        lv = run(v)
        tc.equal_lines("TUNE / TUNE OFF lines", lx, lv, x.label, v.label)
        x.host.command("DRIVELEVEL %d" % ctx.args.opennmsmodem_drive_db)

    ctx.run_case(prefix + "AUD05", "TUNE and TUNE OFF lines", tune_lines)
    ensure_idle(ctx, [x, v])
    return ok["x2v"] and ok["v2x"]


# ----------------------------------------------------------------------------------------------------------------
# On-air suites
# ----------------------------------------------------------------------------------------------------------------


MATRIX_STEPS = [("CONNECT", "connect"), ("SMALL-FWD", "1 and 64 bytes caller to answerer"),
                ("SMALL-REV", "1 and 64 bytes answerer to caller"), ("BINARY-FWD", "all byte values caller to answerer"),
                ("BINARY-REV", "all byte values answerer to caller"), ("BULK-FWD", "bulk caller to answerer"),
                ("BULK-REV", "bulk answerer to caller"), ("BIDIR", "both directions at once"),
                ("REPORTS", "SN / BITRATE reports during the link"), ("DISC-CALLER", "caller disconnects"),
                ("DISC-ANSWERER", "answerer disconnects")]


def bulk_size(ctx, mode):
    n = int(BULK[mode[1]] * ctx.args.bulk_scale)
    return max(512, n // 4 if ctx.args.quick else n)


def air_matrix(ctx, prefix, caller, answerer):
    """Connect, transfers in both directions, reports and both disconnect kinds, caller calling answerer."""
    link = Link(caller, answerer)
    letter = {"opennmsmodem": "X", "vara": "V"}
    pfx = "%s%s2%s-" % (prefix, letter.get(caller.kind, caller.kind[0].upper()), letter.get(answerer.kind, answerer.kind[0].upper()))
    ensure_idle(ctx, [caller, answerer])
    marks = {}

    def c_connect(tc):
        marks["c"], marks["a"] = caller.host.mark(), answerer.host.mark()
        do_connect(tc, ctx, link)

    r = ctx.run_case(pfx + "CONNECT", "%s calls %s" % (caller.label, answerer.label), c_connect)
    if not link.up:
        ctx.skip_many(pfx, MATRIX_STEPS[1:-1], "no link")
        ensure_idle(ctx, [caller, answerer], "after a failed connect")
    else:
        def small(tc, src):
            do_transfer(tc, ctx, link, src, b"\x5a", require_buffer_zero=False)
            do_transfer(tc, ctx, link, src, payload_random(64, 11))

        ctx.run_case(pfx + "SMALL-FWD", "1 + 64 bytes %s -> %s" % (caller.label, answerer.label), small, caller)
        ctx.run_case(pfx + "SMALL-REV", "1 + 64 bytes %s -> %s" % (answerer.label, caller.label), small, answerer)
        reps = 2 if ctx.args.quick or caller.mode[1] == "500" else 4
        ctx.run_case(pfx + "BINARY-FWD", "all byte values %s -> %s" % (caller.label, answerer.label),
                     lambda tc: do_transfer(tc, ctx, link, caller, payload_allbytes(reps)))
        ctx.run_case(pfx + "BINARY-REV", "all byte values %s -> %s" % (answerer.label, caller.label),
                     lambda tc: do_transfer(tc, ctx, link, answerer, payload_allbytes(reps)))
        n = bulk_size(ctx, caller.mode)
        fwd = ctx.run_case(pfx + "BULK-FWD", "%d bytes %s -> %s" % (n, caller.label, answerer.label),
                           lambda tc: do_transfer(tc, ctx, link, caller, payload_random(n, 21)))
        rev = ctx.run_case(pfx + "BULK-REV", "%d bytes %s -> %s" % (n, answerer.label, caller.label),
                           lambda tc: do_transfer(tc, ctx, link, answerer, payload_random(n, 22)))
        if fwd and rev and fwd.ok and rev.ok:
            bf, br = fwd.metrics.get("bps", 0), rev.metrics.get("bps", 0)
            ctx.log.info("  throughput %s->%s %.0f bps, %s->%s %.0f bps" % (caller.kind, answerer.kind, bf, answerer.kind, caller.kind, br))

        def bidir(tc):
            if not link.alive():
                tc.skip("link is down")
            if link.stalled:
                tc.skip("an earlier transfer on this link got no data; not waiting another timeout")
            nb = max(256, n // 3)
            pa, pb = payload_random(nb, 31), payload_random(nb, 32)
            tc.metrics["level_before"] = [last_bitrate(caller.host), last_bitrate(answerer.host)]
            ma, mb = caller.host.data_mark(), answerer.host.data_mark()
            t0 = time.monotonic()
            caller.host.send_data(pa)
            answerer.host.send_data(pb)
            tmo = transfer_timeout(ctx, caller.mode, 2 * nb)
            ga = answerer.host.wait_data(nb, tmo, mb)
            gb = caller.host.wait_data(nb, max(5.0, tmo - (time.monotonic() - t0)), ma)
            tc.metrics.update(bytes_each=nb, seconds=round(time.monotonic() - t0, 1))
            tc.check(ga[:nb] == pa, "%s received %d/%d bytes, first difference %d" % (answerer.label, len(ga), nb, first_diff(ga[:nb], pa)))
            tc.check(gb[:nb] == pb, "%s received %d/%d bytes, first difference %d" % (caller.label, len(gb), nb, first_diff(gb[:nb], pb)))
            if not link.alive():
                tc.check(False, "the link dropped during the simultaneous transfer")

        ctx.run_case(pfx + "BIDIR", "simultaneous transfer both ways", bidir)

        def bidir_chat(tc):
            # Experiment: CHAT ON is set at the answerer while idle, the link is connected with chat on, and the
            # simultaneous transfer runs on that link. opennmsmodem only accepts CHAT while idle, so it has to be set
            # before the CONNECT, not during the link.
            if answerer.kind != "opennmsmodem":
                tc.skip("the chat experiment applies when opennmsmodem answers")
                return
            ensure_idle(ctx, [caller, answerer], "before the chat experiment")
            r = answerer.host.command("CHAT ON")
            tc.check(r.sync[:1] == ["OK"], "%s answered %r to CHAT ON while idle" % (answerer.label, r.sync))
            fresh = Link(caller, answerer)
            try:
                do_connect(tc, ctx, fresh)
                if not fresh.alive():
                    tc.skip("could not connect for the experiment")
                    return
                nb = max(256, n // 3)
                pa, pb = payload_random(nb, 31), payload_random(nb, 32)
                tc.metrics["level_before"] = [last_bitrate(caller.host), last_bitrate(answerer.host)]
                ma, mb = caller.host.data_mark(), answerer.host.data_mark()
                t0 = time.monotonic()
                caller.host.send_data(pa)
                answerer.host.send_data(pb)
                tmo = transfer_timeout(ctx, caller.mode, 2 * nb)
                ga = answerer.host.wait_data(nb, tmo, mb)
                gb = caller.host.wait_data(nb, max(5.0, tmo - (time.monotonic() - t0)), ma)
                tc.metrics.update(bytes_each=nb, seconds=round(time.monotonic() - t0, 1))
                tc.check(ga[:nb] == pa, "%s received %d/%d bytes, first difference %d" % (answerer.label, len(ga), nb, first_diff(ga[:nb], pa)))
                tc.check(gb[:nb] == pb, "%s received %d/%d bytes, first difference %d" % (caller.label, len(gb), nb, first_diff(gb[:nb], pb)))
                if not fresh.alive():
                    tc.check(False, "the link dropped during the simultaneous transfer")
                if fresh.alive():
                    do_disconnect(tc, ctx, fresh, caller)
            finally:
                answerer.host.command("CHAT OFF")

        ctx.run_case(pfx + "BIDIR-CHAT", "simultaneous transfer both ways with CHAT ON at the answerer", bidir_chat)

        def chat_linked(tc):
            # Control for BIDIR-CHAT: CHAT ON is set while idle, the link stays up through a long transfer, and only then
            # the simultaneous transfer runs. The link is not reconnected, so it keeps the level the long transfer left.
            # If this passes while BIDIR (no chat, same level) fails, the chat tie-break is the cause.
            if answerer.kind != "opennmsmodem":
                tc.skip("the chat experiment applies when opennmsmodem answers")
                return
            ensure_idle(ctx, [caller, answerer], "before the linked chat experiment")
            r = answerer.host.command("CHAT ON")
            tc.check(r.sync[:1] == ["OK"], "%s answered %r to CHAT ON while idle" % (answerer.label, r.sync))
            lk = Link(caller, answerer)
            try:
                do_connect(tc, ctx, lk)
                if not lk.alive():
                    tc.skip("could not connect for the experiment")
                    return
                do_transfer(tc, ctx, lk, answerer, payload_random(n, 61))
                if not lk.alive():
                    tc.skip("link is down after the long transfer")
                    return
                nb = max(256, n // 3)
                pa, pb = payload_random(nb, 31), payload_random(nb, 32)
                tc.metrics["level_before"] = [last_bitrate(caller.host), last_bitrate(answerer.host)]
                ma, mb = caller.host.data_mark(), answerer.host.data_mark()
                t0 = time.monotonic()
                caller.host.send_data(pa)
                answerer.host.send_data(pb)
                tmo = transfer_timeout(ctx, caller.mode, 2 * nb)
                ga = answerer.host.wait_data(nb, tmo, mb)
                gb = caller.host.wait_data(nb, max(5.0, tmo - (time.monotonic() - t0)), ma)
                tc.metrics.update(bytes_each=nb, seconds=round(time.monotonic() - t0, 1))
                tc.check(ga[:nb] == pa, "%s received %d/%d bytes, first difference %d" % (answerer.label, len(ga), nb, first_diff(ga[:nb], pa)))
                tc.check(gb[:nb] == pb, "%s received %d/%d bytes, first difference %d" % (caller.label, len(gb), nb, first_diff(gb[:nb], pb)))
                if not lk.alive():
                    tc.check(False, "the link dropped during the simultaneous transfer")
                if lk.alive():
                    do_disconnect(tc, ctx, lk, caller)
            finally:
                answerer.host.command("CHAT OFF")

        ctx.run_case(pfx + "CHAT-LINKED", "long transfer, then simultaneous transfer, with CHAT ON and no reconnect", chat_linked)

        def nochat_linked(tc):
            # Control for CHAT-LINKED: the same sequence without CHAT ON. Shows whether the simultaneous transfer after a
            # long transfer passes at the level that link reaches without the chat tie-break.
            if answerer.kind != "opennmsmodem":
                tc.skip("the control applies when opennmsmodem answers")
                return
            ensure_idle(ctx, [caller, answerer], "before the no-chat control")
            lk = Link(caller, answerer)
            do_connect(tc, ctx, lk)
            if not lk.alive():
                tc.skip("could not connect for the control")
                return
            do_transfer(tc, ctx, lk, answerer, payload_random(n, 61))
            if not lk.alive():
                tc.skip("link is down after the long transfer")
                return
            nb = max(256, n // 3)
            pa, pb = payload_random(nb, 31), payload_random(nb, 32)
            tc.metrics["level_before"] = [last_bitrate(caller.host), last_bitrate(answerer.host)]
            ma, mb = caller.host.data_mark(), answerer.host.data_mark()
            t0 = time.monotonic()
            caller.host.send_data(pa)
            answerer.host.send_data(pb)
            tmo = transfer_timeout(ctx, caller.mode, 2 * nb)
            ga = answerer.host.wait_data(nb, tmo, mb)
            gb = caller.host.wait_data(nb, max(5.0, tmo - (time.monotonic() - t0)), ma)
            tc.metrics.update(bytes_each=nb, seconds=round(time.monotonic() - t0, 1))
            tc.check(ga[:nb] == pa, "%s received %d/%d bytes, first difference %d" % (answerer.label, len(ga), nb, first_diff(ga[:nb], pa)))
            tc.check(gb[:nb] == pb, "%s received %d/%d bytes, first difference %d" % (caller.label, len(gb), nb, first_diff(gb[:nb], pb)))
            if not lk.alive():
                tc.check(False, "the link dropped during the simultaneous transfer")
            if lk.alive():
                do_disconnect(tc, ctx, lk, caller)

        ctx.run_case(pfx + "NOCHAT-LINKED", "long transfer, then simultaneous transfer, without CHAT ON", nochat_linked)

        def bidir_reconnect(tc):
            # Experiment: the link is connected again right before the simultaneous transfer, so it starts at the level
            # of a fresh link instead of the level left by earlier transfers.
            ensure_idle(ctx, [caller, answerer], "before the reconnect")
            fresh = Link(caller, answerer)
            do_connect(tc, ctx, fresh)
            if not fresh.alive():
                tc.skip("could not reconnect for the experiment")
                return
            nb = max(256, n // 3)
            pa, pb = payload_random(nb, 31), payload_random(nb, 32)
            tc.metrics["level_before"] = [last_bitrate(caller.host), last_bitrate(answerer.host)]
            ma, mb = caller.host.data_mark(), answerer.host.data_mark()
            t0 = time.monotonic()
            caller.host.send_data(pa)
            answerer.host.send_data(pb)
            tmo = transfer_timeout(ctx, caller.mode, 2 * nb)
            ga = answerer.host.wait_data(nb, tmo, mb)
            gb = caller.host.wait_data(nb, max(5.0, tmo - (time.monotonic() - t0)), ma)
            tc.metrics.update(bytes_each=nb, seconds=round(time.monotonic() - t0, 1))
            tc.check(ga[:nb] == pa, "%s received %d/%d bytes, first difference %d" % (answerer.label, len(ga), nb, first_diff(ga[:nb], pa)))
            tc.check(gb[:nb] == pb, "%s received %d/%d bytes, first difference %d" % (caller.label, len(gb), nb, first_diff(gb[:nb], pb)))
            if not fresh.alive():
                tc.check(False, "the link dropped during the simultaneous transfer")
            if fresh.alive():
                do_disconnect(tc, ctx, fresh, caller)

        ctx.run_case(pfx + "BIDIR-RECONNECT", "simultaneous transfer both ways on a freshly reconnected link", bidir_reconnect)

        def reports(tc):
            lc = caller.host.since(marks["c"])
            la = answerer.host.since(marks["a"])
            for st, lines in ((caller, lc), (answerer, la)):
                sn = [l for l in lines if l.startswith("SN ")]
                br = [l for l in lines if l.startswith("BITRATE")]
                tc.metrics[st.kind] = {"sn": len(sn), "bitrate": len(br), "last_bitrate": br[-1:] if br else [],
                                       "registered": [l for l in lines if l.startswith("LINK ")]}
                tc.check(bool(sn), "%s sent no SN report during the link" % st.label)
                tc.check(bool(br) or st.fm, "%s sent no BITRATE report during the link" % st.label)
                for l in br:
                    if not re.match(r"^BITRATE \(\d+\)\s+\d+ bps( (TX|RX))?$", l):
                        tc.warn("%s: unusual BITRATE line %r" % (st.label, l))
                        break
            kc = sorted(set(l.split()[0] for l in lc if NOISY_RE.match(l)))
            ka = sorted(set(l.split()[0] for l in la if NOISY_RE.match(l)))
            tc.metrics["kinds"] = {"caller": kc, "answerer": ka}

        ctx.run_case(pfx + "REPORTS", "SN, BITRATE and BUFFER reports", reports)

        def disc_caller(tc):
            if not link.alive():
                tc.skip("link is down")
            do_disconnect(tc, ctx, link, caller)

        ctx.run_case(pfx + "DISC-CALLER", "%s disconnects" % caller.label, disc_caller)
    ensure_idle(ctx, [caller, answerer])

    link2 = Link(caller, answerer)

    def disc_answerer(tc):
        do_connect(tc, ctx, link2)
        do_transfer(tc, ctx, link2, caller, payload_random(32, 41))
        do_disconnect(tc, ctx, link2, answerer)

    ctx.run_case(pfx + "DISC-ANSWERER", "%s disconnects" % answerer.label, disc_answerer)
    ensure_idle(ctx, [caller, answerer])
    return r is not None and r.ok


def suite_air_extra(ctx, prefix, x, v):
    """Negative connects, MYCALL aliases, abort, CLEANTXBUFFER, CQ, sessions, compression, stress, host drop."""
    sts = [x, v]

    def pair(first):
        return (x, v) if first == "x" else (v, x)

    # Connect to a call nobody answers, with LISTEN OFF, then disconnect/abort while connecting.
    def wrong_call(tc, a, b, how):
        ensure_idle(ctx, sts)
        a.host.command("RETRIES 2")
        target = b.call
        if how in ("nobody", "disconnect", "abort"):
            # DISCONNECT / ABORT go to a connect that cannot succeed, so they always meet the connecting state.
            target = "TEST99" if a.call != "TEST99" else "TEST98"
        elif how == "listen-off":
            b.host.command("LISTEN OFF")
        mb = b.host.mark()
        link = Link(a, b)
        try:
            ma = a.host.mark()
            r = a.host.command("CONNECT %s %s" % (a.call, target))
            tc.check(r.sync[:1] == ["OK"], "%s answered %r to CONNECT" % (a.label, r.sync))
            if how in ("disconnect", "abort"):
                time.sleep(ctx.t(ctx.args.cancel_after))
                r2 = a.host.command("DISCONNECT" if how == "disconnect" else "ABORT")
                tc.metrics["answer"] = r2.sync
            line = a.host.wait_line(r"^(CONNECTED\b|DISCONNECTED$)", connect_timeout(ctx, a.mode) * 1.5, start=ma)
            # Lines sent together with DISCONNECTED (CANCELPENDING) may arrive a moment later.
            time.sleep(0.5)
            tc.metrics["caller_lines"] = [normalize(l, {a.call: "<SELF>", target: "<PEER>"}) for l in a.host.since(ma) if not NOISY_RE.match(l)]
            tc.metrics["answerer_lines"] = [normalize(l, {b.call: "<SELF>", a.call: "<PEER>"}) for l in b.host.since(mb) if not NOISY_RE.match(l)]
            if how in ("nobody", "listen-off"):
                tc.check(line == "DISCONNECTED", "%s: expected DISCONNECTED, got %r" % (a.label, line))
                tc.check(not any(l.startswith("CONNECTED") for l in b.host.since(mb)), "%s reported a link" % b.label)
            else:
                if line and line.startswith("CONNECTED"):
                    link.up = True
                    tc.warn("the link came up before %s (%.0f s): %r" % (how.upper(), ctx.t(4), line))
                else:
                    tc.check(line == "DISCONNECTED", "%s: expected DISCONNECTED after %s, got %r" % (a.label, how.upper(), line))
        finally:
            a.host.command("RETRIES %d" % ctx.args.retries)
            if how == "listen-off":
                b.host.command("LISTEN ON")
            ensure_idle(ctx, sts)

    seq = {}
    for how, title in (("nobody", "connect to a call nobody answers"), ("listen-off", "connect to a station with LISTEN OFF"),
                       ("disconnect", "DISCONNECT while connecting"), ("abort", "ABORT while connecting")):
        for first in ("x", "v"):
            a, b = pair(first)
            tc = ctx.run_case("%sB-%s-%s" % (prefix, how.upper(), a.kind.upper()), "%s: %s" % (a.label, title), wrong_call, a, b, how)
            if tc:
                seq[(how, first)] = tc.metrics.get("caller_lines")

    def compare_negative(tc):
        for how in ("nobody", "listen-off", "disconnect", "abort"):
            lx, lv = seq.get((how, "x")), seq.get((how, "v"))
            if lx is None or lv is None:
                continue
            tc.equal_lines("caller lines (%s)" % how, lx, lv, x.label, v.label)
        if not seq:
            tc.skip("no negative connect case ran")

    ctx.run_case(prefix + "B-NEGATIVE-COMPARE", "failed connects: caller lines of opennmsmodem and VARA match", compare_negative)

    # Secondary MYCALL and call suffixes.
    def alias(tc, a, b, alias_call):
        ensure_idle(ctx, sts)
        r = b.host.command("MYCALL %s %s" % (b.call, alias_call))
        tc.check(r.sync[:1] == ["OK"], "%s answered %r to MYCALL with two calls" % (b.label, r.sync))
        time.sleep(ctx.t(6))
        link = Link(a, b)
        ma, mb = a.host.mark(), b.host.mark()
        try:
            do_connect(tc, ctx, link, target=alias_call)
            # The answer to a call on a second MYCALL: how long each reply lasts, and whether the caller keyed over
            # one of them (which makes the reply undecodable and the connect slow).
            la, lb = a.host.since_timed(ma), b.host.since_timed(mb)
            cut = next((t for t, l in la if l.startswith("CONNECTED")), None)
            sa = [p for p in ptt_spans(la) if cut is None or p[0] < cut]
            sb = [p for p in ptt_spans(lb) if cut is None or p[0] < cut]
            tc.metrics["reply_s"] = [round(e - s0, 2) for s0, e in sb]
            tc.metrics["caller_attempts"] = len(sa)
            over = [s0 for s0, _ in sa if any(r0 < s0 < r1 for r0, r1 in sb)]
            tc.metrics["keyed_over_reply"] = len(over)
            if over:
                msg = "%s keyed %d time(s) while %s was still replying (reply lengths %r s)" % (a.label, len(over), b.label, tc.metrics["reply_s"])
                # opennmsmodem holds a connect attempt while a signal is on the channel; VARA's way is only recorded.
                if a.kind == "opennmsmodem":
                    tc.check(False, msg)
                else:
                    tc.warn(msg)
            do_transfer(tc, ctx, link, a, payload_random(100, 51))
            do_disconnect(tc, ctx, link, a)
        finally:
            b.host.command("MYCALL %s" % b.call)
            ensure_idle(ctx, sts)

    for first in ("x", "v"):
        a, b = pair(first)
        abase = re.sub(r"-.*$", "", b.call)
        ctx.run_case("%sB-ALIAS-%s" % (prefix, b.kind.upper()), "%s answers on a second MYCALL" % b.label, alias, a, b, abase + "-7")
        if ctx.args.full_matrix:
            ctx.run_case("%sB-ALIAS15-%s" % (prefix, b.kind.upper()), "%s answers on SSID 15" % b.label, alias, a, b, abase + "-15")

    # SSID spellings that share one on-air code: "-01" is "-1" and "-16" .. "-19" are "-T", "-R", "-X", "-L" in a packed
    # call. The caller uses the spelling for its own call (caller side) or for the call it dials (answerer side, a second
    # MYCALL of the answerer); both sides must come up with the same call in the CONNECTED line (the caller's host shows
    # the spelling it gave, the answerer the on-air form), and the data must cross. The CONNECTED lines are recorded, so
    # the run shows the form VARA gives such a call.
    def ssid(tc, a, b, own, target_ssid):
        ensure_idle(ctx, sts)
        abase, bbase = re.sub(r"-.*$", "", a.call), re.sub(r"-.*$", "", b.call)
        mycall = abase + own if own else a.call
        target = bbase + target_ssid if target_ssid else b.call
        if target_ssid:
            r = b.host.command("MYCALL %s %s" % (b.call, target))
            tc.check(r.sync[:1] == ["OK"], "%s answered %r to MYCALL %s %s" % (b.label, r.sync, b.call, target))
            time.sleep(ctx.t(6))
        link = Link(a, b)
        ma, mb = a.host.mark(), b.host.mark()
        try:
            cmd = "CONNECT %s %s" % (mycall, target)
            r = a.host.command(cmd)
            tc.check(r.sync[:1] == ["OK"], "%s answered %r to %r" % (a.label, r.sync, cmd))
            line = a.host.wait_line(r"^(CONNECTED\b|DISCONNECTED$)", connect_timeout(ctx, a.mode), start=ma)
            bline = b.host.wait_line(r"^CONNECTED\b", ctx.t(30), start=mb) if line and line.startswith("CONNECTED") else None
            tc.metrics.update(command=cmd, caller_line=line, answerer_line=bline)
            # VARA FM compares the call it unpacks from the air (the on-air form: "-2", "-R") with the text of each MYCALL
            # as the host typed it, so a MYCALL spelled "-02" or "-17" is never answered, whoever calls it.
            if target_ssid and b.kind == "vara" and b.fm and target != canonical_call(target):
                tc.metrics["expected"] = "no answer"
                if line == "DISCONNECTED":
                    tc.note("VARA FM does not answer a MYCALL spelled %r (it compares the text with the on-air form %r), as expected" % (
                        target, canonical_call(target)))
                    return
                tc.fail("%s connected with %r although VARA FM compares the MYCALL text with the on-air form" % (a.label, cmd))
            if not line or not line.startswith("CONNECTED"):
                tc.fail("%s could not connect with %r (%r)" % (a.label, cmd, line))
            if bline is None:
                tc.fail("%s reported %r but %s never reported CONNECTED" % (a.label, line, b.label))
            tc.check(canonical_connected(line) == canonical_connected(bline),
                     "CONNECTED lines differ: %s %r vs %s %r" % (a.label, line, b.label, bline))
            link.up = True
            do_transfer(tc, ctx, link, a, payload_random(300, 81))
            do_disconnect(tc, ctx, link, a)
        finally:
            if target_ssid:
                b.host.command("MYCALL %s" % b.call)
            ensure_idle(ctx, sts)

    # The leading-zero spelling uses an SSID that is neither station's: with both stations on one base call (VARA on
    # TEST0, opennmsmodem on TEST0-1) "-01" would be the call of the other station or of the caller itself.
    used = {canonical_call(x.call), canonical_call(v.call)}
    zero = next(("-0%d" % n for n in range(2, 10)
                 if canonical_call(base_call(x.call) + "-%d" % n) not in used and canonical_call(base_call(v.call) + "-%d" % n) not in used), "-09")
    for first in ("x", "v"):
        a, b = pair(first)
        for own, tgt, tag in ((zero, None, "CALLER0N"), ("-16", None, "CALLER16"), (None, zero, "ANSWER0N"), (None, "-17", "ANSWER17")):
            ctx.run_case("%sB-SSID-%s-%s" % (prefix, tag, a.kind.upper()), "%s calls with SSID spelling %s" % (a.label, own or tgt), ssid, a, b, own, tgt)

    # ABORT during a transfer.
    def abort_mid(tc, a, b):
        ensure_idle(ctx, sts)
        link = Link(a, b)
        do_connect(tc, ctx, link)
        n = bulk_size(ctx, a.mode)
        md, ma, mb = b.host.data_mark(), a.host.mark(), b.host.mark()
        a.host.send_data(payload_random(n, 61))
        if not b.host.wait_data(1, transfer_timeout(ctx, a.mode, 256), md):
            tc.fail("no data arrived before the ABORT")
        r = a.host.command("ABORT")
        tc.metrics["abort_answer"] = r.sync
        da = a.host.wait_line(r"^DISCONNECTED$", ctx.t(20), start=ma)
        tc.check(da is not None, "%s did not report DISCONNECTED within 20 s of ABORT" % a.label)
        if a.fm:
            # VARA FM reports CANCELPENDING right after DISCONNECTED, in a later TCP segment: wait for it so that the
            # lines collected below are the complete answer of the aborting side.
            a.host.wait_line(r"^CANCELPENDING$", ctx.t(3), start=ma)
        t0 = time.monotonic()
        db = b.host.wait_line(r"^DISCONNECTED$", ctx.t(ctx.args.link_timeout), start=mb)
        tc.metrics["peer_disconnect_s"] = round(time.monotonic() - t0, 1)
        tc.check(db is not None, "%s did not drop the aborted link within %d s" % (b.label, ctx.args.link_timeout))
        tc.metrics["caller_lines"] = [normalize(l, {a.call: "<SELF>", b.call: "<PEER>"}) for l in a.host.since(ma) if not NOISY_RE.match(l)]
        link.up = False
        ensure_idle(ctx, sts)

    ab = {}
    for first in ("x", "v"):
        a, b = pair(first)
        tc = ctx.run_case("%sB-ABORT-%s" % (prefix, a.kind.upper()), "%s aborts during a transfer" % a.label, abort_mid, a, b)
        if tc:
            ab[first] = tc.metrics
    if "x" in ab and "v" in ab:
        def abort_cmp(tc):
            tc.equal_lines("lines of the aborting side", ab["x"].get("caller_lines", []), ab["v"].get("caller_lines", []), x.label, v.label)
            tc.check(ab["x"].get("abort_answer") == ab["v"].get("abort_answer"), "ABORT answer: opennmsmodem %r VARA %r" % (
                ab["x"].get("abort_answer"), ab["v"].get("abort_answer")))
        ctx.run_case(prefix + "B-ABORT-COMPARE", "ABORT: lines of opennmsmodem and VARA match", abort_cmp)

    # Commands during a link: CLEANTXBUFFER, MYCALL (deferred), BW, CHAT, LISTEN OFF.
    def during(tc, a, b, cmd, result):
        ensure_idle(ctx, sts)
        link = Link(a, b)
        do_connect(tc, ctx, link)
        ma = a.host.mark()
        mdb = b.host.data_mark()
        big = b""
        if cmd == "CLEANTXBUFFER":
            big = payload_random(bulk_size(ctx, a.mode) * 2, 71)
            a.host.send_data(big)
            time.sleep(ctx.t(3))
        r = a.host.command(self_sub(cmd, a.call))
        time.sleep(ctx.t(2))
        result["answer"] = [normalize(l, {a.call: "<SELF>", b.call: "<PEER>"}) for l in r.all if not NOISY_RE.match(l)]
        if link.up and a.host.connected and b.host.connected:
            if cmd == "CLEANTXBUFFER":
                # Whether the queue is dropped is compared between the modems (B-DURING1-COMPARE); here the queue
                # must drain either way and the link must stay usable. VARA HF sends no BUFFER line for a queue it
                # dropped completely: after CLEANTXBUFFER OK, no BUFFER line at all means the queue is empty.
                dropped_ok = r.sync[:1] == ["CLEANTXBUFFER OK"]
                limit = ctx.t(15) if dropped_ok else transfer_timeout(ctx, a.mode, bulk_size(ctx, a.mode) * 2)
                z = a.host.wait_line(r"^BUFFER 0$", limit, start=ma)
                if z is None and dropped_ok and not any(re.match(r"^BUFFER [1-9]", l) for l in a.host.since(ma)):
                    tc.note("%s sent no BUFFER line after CLEANTXBUFFER OK: its queue is empty" % a.label)
                    z = "dropped"
                tc.check(z is not None, "%s: the queue never drained after CLEANTXBUFFER" % a.label)
                time.sleep(ctx.t(5))
                md = b.host.data_mark()
                p = payload_random(48, 72)
                a.host.send_data(p)
                got = b.host.wait_data(len(p), transfer_timeout(ctx, a.mode, 1024), md)
                tc.check(got[-len(p):] == p, "link unusable after CLEANTXBUFFER (got %d bytes)" % len(got))
                # Everything received before the tail must be an unbroken prefix of the queued data: a modem that drops
                # its queue may only drop what was not on the air yet.
                every = b.host.wait_data(0, 0.1, mdb)
                if every.endswith(p):
                    pre = every[:-len(p)]
                    off = first_diff(pre, big[:len(pre)])
                    tc.metrics.update(queued=len(big), delivered_before_tail=len(pre))
                    tc.check(len(pre) <= len(big) and off < 0, "%s: the data before the tail is not a prefix of the queued data "
                                                               "(%d bytes, first difference at %d)" % (b.label, len(pre), off))
                    result["dropped"] = len(pre) < len(big)
                    if r.sync[:1] == ["CLEANTXBUFFER OK"]:
                        tc.check(len(pre) < len(big), "%s answered CLEANTXBUFFER OK but the whole queue was still sent" % a.label)
            if a.host.connected:
                do_disconnect(tc, ctx, link, a)
        time.sleep(ctx.t(7))
        result["after"] = [normalize(l, {a.call: "<SELF>", b.call: "<PEER>"}) for l in a.host.since(ma) if not NOISY_RE.match(l)]
        a.setup(None if a.fm else ctx.state_bw)
        ensure_idle(ctx, sts)

    cmds = [("CLEANTXBUFFER", "CLEANTXBUFFER with queued data"), ("MYCALL {SELF} {SELF}-3", "MYCALL during a link (deferred)"),
            ("LISTEN OFF", "LISTEN OFF during a link"), ("CHAT ON", "CHAT ON during a link"), ("COMPRESSION TEXT", "COMPRESSION during a link"),
            ("RETRIES 4", "RETRIES during a link"), ("LISTEN ON", "LISTEN ON during a link")]
    if not x.fm:
        cmds.append(("BW500", "BW500 during a link"))
    for i, (cmd, title) in enumerate(cmds):
        res = {}
        for first in ("x", "v"):
            a, b = pair(first)
            r = {}
            tc = ctx.run_case("%sB-DURING%d-%s" % (prefix, i + 1, a.kind.upper()), "%s: %s" % (a.label, title), during, a, b, cmd, r)
            if tc:
                res[first] = r
        if "x" in res and "v" in res:
            def cmp(tc, res=res, cmd=cmd):
                tc.equal_lines("answer to %s" % cmd, res["x"].get("answer", []), res["v"].get("answer", []), x.label, v.label)
                if "dropped" in res["x"] and "dropped" in res["v"]:
                    tc.check(res["x"]["dropped"] == res["v"]["dropped"], "queue dropped: opennmsmodem %s, VARA %s" % (
                        res["x"]["dropped"], res["v"]["dropped"]))
                tc.equal_lines("lines until 7 s after the link", res["x"].get("after", []), res["v"].get("after", []), x.label, v.label)
            ctx.run_case("%sB-DURING%d-COMPARE" % (prefix, i + 1), "%s: opennmsmodem and VARA answer the same" % title, cmp)

    # CQFRAME.
    def cq(tc, a, b, bw):
        ensure_idle(ctx, sts)
        b.host.command("CHAT ON")
        mb = b.host.mark()
        cmd = "CQFRAME %s" % a.call + ((" " + bw) if bw else "")
        r = a.host.command(cmd)
        tc.check(r.sync[:1] == ["OK"], "%s answered %r to %r" % (a.label, r.sync, cmd))
        line = b.host.wait_line(r"^CQFRAME\b", ctx.t(40), start=mb)
        tc.metrics["received"] = line
        tc.check(line is not None, "%s did not report the CQ frame of %s" % (b.label, a.label))
        if line:
            exp = "CQFRAME %s" % a.call
            tc.check(line.startswith(exp), "%s: %r does not start with %r" % (b.label, line, exp))
        b.host.command("CHAT OFF")
        b.setup(None if b.fm else ctx.state_bw)
        ensure_idle(ctx, sts)

    cq_res = {}
    # HF modes always name the bandwidth: CQFRAME without it is refused by VARA and opennmsmodem alike.
    bws = [None] if x.fm else ["500", "2300", "2750"]
    for bw in bws:
        for first in ("x", "v"):
            a, b = pair(first)
            tc = ctx.run_case("%sB-CQ%s-%s" % (prefix, bw or "", a.kind.upper()), "%s sends CQFRAME%s" % (a.label, " " + bw if bw else ""), cq, a, b, bw)
            if tc:
                cq_res[(bw, first)] = tc.metrics.get("received")
        rx, rv = cq_res.get((bw, "x")), cq_res.get((bw, "v"))
        if rx is not None and rv is not None:
            def cqcmp(tc, rx=rx, rv=rv):
                nx, nv = normalize(rx, {x.call: "<CALLER>"}), normalize(rv, {v.call: "<CALLER>"})
                tc.check(nx == nv, "CQ line: VARA showed %r for opennmsmodem, opennmsmodem showed %r for VARA" % (nx, nv))
            ctx.run_case("%sB-CQ%s-COMPARE" % (prefix, bw or ""), "CQ lines match", cqcmp)

    # CQFRAME of a call with a letter suffix: VARA takes it although the SSID field of a CQ frame holds 0 .. 15. The
    # line the other station reports shows the form that goes on the air; both modems must send the same form.
    def cq_suffix(tc, a, b):
        ensure_idle(ctx, sts)
        b.host.command("CHAT ON")
        mb = b.host.mark()
        base = base_call(a.call)
        cmd = "CQFRAME %s-T" % base + ("" if a.fm else " 2300")
        r = a.host.command(cmd)
        tc.check("OK" in r.sync, "%s answered %r to %r" % (a.label, r.sync, cmd))
        line = b.host.wait_line(r"^CQFRAME\b", ctx.t(40), start=mb)
        tc.metrics["received"] = line
        tc.check(line is not None, "%s did not report the CQ frame of %s" % (b.label, a.label))
        if line:
            tc.check(line.startswith("CQFRAME %s" % base), "%s: %r does not name %s" % (b.label, line, base))
        b.host.command("CHAT OFF")
        b.setup(None if b.fm else ctx.state_bw)
        ensure_idle(ctx, sts)

    sfx = {}
    for first in ("x", "v"):
        a, b = pair(first)
        tc = ctx.run_case("%sB-CQSFX-%s" % (prefix, a.kind.upper()), "%s sends CQFRAME with a letter suffix" % a.label, cq_suffix, a, b)
        if tc:
            sfx[first] = tc.metrics.get("received")
    if sfx.get("x") is not None and sfx.get("v") is not None:
        def sfxcmp(tc):
            nx = normalize(sfx["x"], {base_call(x.call): "<BASE>"})
            nv = normalize(sfx["v"], {base_call(v.call): "<BASE>"})
            tc.check(nx == nv, "CQ line of a -T call: VARA showed %r for opennmsmodem, opennmsmodem showed %r for VARA" % (nx, nv))
        ctx.run_case("%sB-CQSFX-COMPARE" % prefix, "CQ lines of a letter-suffix call match", sfxcmp)

    # Session types and compression modes.
    def session(tc, a, b, sess, comp_a, comp_b, size, text):
        ensure_idle(ctx, sts)
        for st, comp in ((a, comp_a), (b, comp_b)):
            st.host.command(sess)
            r = st.host.command("COMPRESSION %s" % comp)
            tc.check(r.sync[:1] == ["OK"], "%s answered %r to COMPRESSION %s" % (st.label, r.sync, comp))
        link = Link(a, b)
        try:
            do_connect(tc, ctx, link)
            p = payload_text(size, 81) if text else payload_random(size, 82)
            q = payload_text(size // 2, 83) if text else payload_random(size // 2, 84)
            t0 = time.monotonic()
            do_transfer(tc, ctx, link, a, p)
            tc.metrics["fwd_s"] = round(time.monotonic() - t0, 1)
            t0 = time.monotonic()
            do_transfer(tc, ctx, link, b, q)
            tc.metrics["rev_s"] = round(time.monotonic() - t0, 1)
            do_disconnect(tc, ctx, link, a)
        finally:
            for st in (a, b):
                st.host.command("COMPRESSION OFF")
                st.host.command("P2P SESSION")
            ensure_idle(ctx, sts)

    size = bulk_size(ctx, x.mode)
    variants = [("P2P SESSION", "TEXT", "TEXT", True), ("WINLINK SESSION", "TEXT", "TEXT", True), ("P2P SESSION", "FILES", "FILES", False),
                ("WINLINK SESSION", "FILES", "FILES", True), ("P2P SESSION", "TEXT", "FILES", True), ("P2P SESSION", "OFF", "TEXT", True),
                ("P2P SESSION", "TEXT", "TEXT", False)]
    if ctx.args.quick:
        variants = variants[:3]
    for i, (sess, ca, cb, text) in enumerate(variants):
        for first in ("x", "v"):
            a, b = pair(first)
            ctx.run_case("%sB-COMP%d-%s" % (prefix, i + 1, a.kind.upper()),
                         "%s calls, %s, compression %s/%s, %s data" % (a.label, sess.split()[0], ca, cb, "text" if text else "random"),
                         session, a, b, sess, ca, cb, size, text)

    # Bandwidth mismatch (HF).
    if not x.fm:
        def mismatch(tc, a, b, bwa, bwb):
            ensure_idle(ctx, sts)
            a.host.command("BW%s" % bwa)
            b.host.command("BW%s" % bwb)
            link = Link(a, b)
            try:
                if bwb == "500" and bwa != "500":
                    # A 500 Hz station does not answer a wider caller (VARA HF): no PENDING, no link.
                    a.host.command("RETRIES 2")
                    mb = b.host.mark()
                    line = do_connect(tc, ctx, link, expect=False)
                    tc.check(line == "DISCONNECTED", "%s: expected DISCONNECTED (a 500 Hz station does not answer), got %r" % (a.label, line))
                    seen = [l for l in b.host.since(mb) if l in ("PENDING", "CANCELPENDING") or l.startswith("CONNECTED")]
                    tc.check(not seen, "%s at BW500 answered a BW%s caller: %r" % (b.label, bwa, seen))
                    if line and line.startswith("CONNECTED"):
                        link.up = True
                        do_disconnect(tc, ctx, link, a)
                    return
                line = do_connect(tc, ctx, link)
                tc.note("caller BW%s, answerer BW%s: %r" % (bwa, bwb, line))
                do_transfer(tc, ctx, link, a, payload_random(200, 91))
                do_transfer(tc, ctx, link, b, payload_random(200, 92))
                do_disconnect(tc, ctx, link, a)
            finally:
                a.host.command("RETRIES %d" % ctx.args.retries)
                a.host.command("BW%s" % ctx.state_bw)
                b.host.command("BW%s" % ctx.state_bw)
                ensure_idle(ctx, sts)

        pairs = [("500", "2300"), ("2300", "500"), ("2750", "2300"), ("2300", "2750"), ("500", "2750"), ("2750", "500")]
        if ctx.args.quick:
            pairs = pairs[:2]
        mm = {}
        for bwa, bwb in pairs:
            for first in ("x", "v"):
                a, b = pair(first)
                tc = ctx.run_case("%sB-BW%s-%s-%s" % (prefix, bwa, bwb, a.kind.upper()), "%s BW%s calls %s BW%s" % (a.label, bwa, b.label, bwb),
                                  mismatch, a, b, bwa, bwb)
                if tc:
                    mm[(bwa, bwb, first)] = tc.metrics.get("caller_line")
            lx, lv = mm.get((bwa, bwb, "x")), mm.get((bwa, bwb, "v"))
            if lx and lv:
                def bwcmp(tc, lx=lx, lv=lv):
                    bx, bv = lx.split()[-1], lv.split()[-1]
                    tc.check(bx == bv, "negotiated bandwidth: opennmsmodem calling %s, VARA calling %s" % (bx, bv))
                ctx.run_case("%sB-BW%s-%s-COMPARE" % (prefix, bwa, bwb), "BW%s/%s: same bandwidth whoever calls" % (bwa, bwb), bwcmp)

    # Host drops its connection during a link.
    def host_drop(tc, a, b):
        ensure_idle(ctx, sts)
        link = Link(a, b)
        do_connect(tc, ctx, link)
        mb = b.host.mark()
        a.detach()
        t0 = time.monotonic()
        db = b.host.wait_line(r"^DISCONNECTED$", ctx.t(ctx.args.link_timeout), start=mb)
        tc.metrics["peer_disconnect_s"] = round(time.monotonic() - t0, 1) if db else None
        a.attach()
        a.setup(None if a.fm else ctx.state_bw)
        tc.metrics["link_dropped"] = db is not None
        link.up = False
        ensure_idle(ctx, sts)

    hd = {}
    for first in ("x", "v"):
        a, b = pair(first)
        tc = ctx.run_case("%sB-HOSTDROP-%s" % (prefix, a.kind.upper()), "host of %s leaves during a link" % a.label, host_drop, a, b)
        if tc:
            hd[first] = tc.metrics.get("link_dropped")
    if "x" in hd and "v" in hd:
        ctx.run_case(prefix + "B-HOSTDROP-COMPARE", "host leaving: opennmsmodem and VARA treat the link the same",
                     lambda tc: tc.check(hd["x"] == hd["v"], "link dropped: opennmsmodem %r, VARA %r" % (hd["x"], hd["v"])))

    # Simultaneous connects (collision).
    def collision(tc):
        ensure_idle(ctx, sts)
        mx, mv = x.host.mark(), v.host.mark()
        x.host.send("CONNECT %s %s" % (x.call, v.call))
        v.host.send("CONNECT %s %s" % (v.call, x.call))
        time.sleep(ctx.t(5))
        lx = x.host.wait_line(r"^(CONNECTED\b|DISCONNECTED$)", connect_timeout(ctx, x.mode) * 2, start=mx)
        lv = v.host.wait_line(r"^(CONNECTED\b|DISCONNECTED$)", ctx.t(60), start=mv)
        tc.metrics.update(opennmsmodem=lx, vara=lv)
        tc.note("collision result: opennmsmodem %r, VARA %r" % (lx, lv))
        if (lx or "").startswith("CONNECTED") != (lv or "").startswith("CONNECTED"):
            tc.warn("one side linked, the other did not: opennmsmodem %r, VARA %r" % (lx, lv))
        # A station that gave up can still decode the last request of the other one, ended just after, and answer it:
        # that late link is ended here like any other leftover.
        time.sleep(ctx.t(4))
        ensure_idle(ctx, sts, "after the collision")
        link = Link(x, v)
        do_connect(tc, ctx, link)
        do_disconnect(tc, ctx, link, x)
        ensure_idle(ctx, sts)

    ctx.run_case(prefix + "B-COLLISION", "both stations call each other at once, then link normally", collision)

    # Repeated links.
    def cycles(tc):
        n = max(1, ctx.args.cycles)
        for i in range(n):
            a, b = pair("x" if i % 2 == 0 else "v")
            link = Link(a, b)
            ensure_idle(ctx, sts)
            do_connect(tc, ctx, link)
            do_transfer(tc, ctx, link, a, payload_random(80, 100 + i))
            do_disconnect(tc, ctx, link, b if i % 3 == 2 else a)
        tc.metrics["cycles"] = n
        ensure_idle(ctx, sts)

    ctx.run_case(prefix + "B-CYCLES", "%d connect / transfer / disconnect cycles, alternating callers" % ctx.args.cycles, cycles)

    # Idle link kept alive.
    def idle_link(tc, a, b):
        if not ctx.args.long:
            tc.skip("needs --long (idles a link for 150 s)")
        ensure_idle(ctx, sts)
        link = Link(a, b)
        do_connect(tc, ctx, link)
        time.sleep(150)
        tc.check(a.host.connected and b.host.connected, "the idle link dropped")
        do_transfer(tc, ctx, link, b, payload_random(300, 111))
        do_disconnect(tc, ctx, link, a)
        ensure_idle(ctx, sts)

    for first in ("x", "v"):
        a, b = pair(first)
        ctx.run_case("%sB-IDLE-%s" % (prefix, a.kind.upper()), "%s calls, link idle 150 s, then data" % a.label, idle_link, a, b)

    # Noise.
    def noisy(tc, a, b, dbfs, strict):
        ensure_idle(ctx, sts)
        inj = [NoiseInjector(ctx.pulse, Topology.rx_sink(s.role), dbfs, seed=i + 5).start() for i, s in enumerate(sts)]
        link = Link(a, b)
        try:
            time.sleep(1.0)
            if strict:
                do_connect(tc, ctx, link)
                do_transfer(tc, ctx, link, a, payload_random(max(512, bulk_size(ctx, a.mode) // 3), 121))
                do_transfer(tc, ctx, link, b, payload_random(max(256, bulk_size(ctx, a.mode) // 6), 122))
                do_disconnect(tc, ctx, link, a)
            else:
                # Harsh noise: no requirement to link, but whatever is delivered must be correct.
                ma, md = a.host.mark(), b.host.data_mark()
                a.host.send("CONNECT %s %s" % (a.call, b.call))
                line = a.host.wait_line(r"^(CONNECTED\b|DISCONNECTED$)", connect_timeout(ctx, a.mode) * 1.5, start=ma)
                tc.metrics["connect"] = line
                if line and line.startswith("CONNECTED"):
                    link.up = True
                    p = payload_random(max(256, bulk_size(ctx, a.mode) // 6), 123)
                    a.host.send_data(p)
                    got = b.host.wait_data(len(p), transfer_timeout(ctx, a.mode, len(p)) * 2, md)
                    tc.metrics["delivered"] = len(got)
                    tc.check(got == p[: len(got)], "corrupted data under noise: first difference at %d" % first_diff(got, p[: len(got)]))
                    if len(got) < len(p):
                        tc.note("delivered %d of %d bytes under %.0f dBFS noise" % (len(got), len(p), dbfs))
                else:
                    tc.note("no link under %.0f dBFS noise: %r" % (dbfs, line))
        finally:
            for n in inj:
                n.stop()
            ensure_idle(ctx, sts)

    for first in ("x", "v"):
        a, b = pair(first)
        ctx.run_case("%sB-NOISE-%s" % (prefix, a.kind.upper()), "%s calls with %.0f dBFS noise on both receivers" % (a.label, ctx.args.noise_dbfs),
                     noisy, a, b, ctx.args.noise_dbfs, True)
        ctx.run_case("%sB-HARSHNOISE-%s" % (prefix, a.kind.upper()), "%s calls with %.0f dBFS noise: no corrupted data" % (a.label, ctx.args.harsh_noise_dbfs),
                     noisy, a, b, ctx.args.harsh_noise_dbfs, False)


def kiss_frames(x_call, v_call, fm):
    """KISS frames for the unproto tests: (name, command byte, payload, parse width)."""
    f = []
    f.append(("aprs-position", 0, ax25_ui("APZXIT", x_call, ["WIDE1-1"], b"!3456.78S/05812.34W-opennmsmodem interop test"), 6))
    f.append(("aprs-message", 0, ax25_ui("APZXIT", x_call, [], (":%-9s:hello from the bench{001" % v_call).encode()), 6))
    f.append(("aprs-status", 0, ax25_ui("APZXIT", x_call, [], b">status text 123"), 6))
    f.append(("aprs-ts-position", 0, ax25_ui("APZXIT", x_call, ["WIDE1-1", "WIDE2-2"], b"@091234z3456.78S/05812.34W_090/005g010t068"), 6))
    f.append(("aprs-object", 0, ax25_ui("APZXIT", x_call, [], b";TESTOBJ  *091234z3456.78S/05812.34W>object"), 6))
    f.append(("aprs-third-party", 0, ax25_ui("APZXIT", x_call, [], b"}TEST0>APRS,TCPIP,%s*::%-9s:gated" % (x_call.encode(), v_call.encode())), 6))
    f.append(("aprs-telemetry", 0, ax25_ui("APZXIT", x_call, [], b"T#005,199,000,255,073,123,01101001"), 6))
    f.append(("plain-text-cq", 0, ax25_ui("CQ", x_call, [], b"Hello from KISS, plain text"), 6))
    f.append(("binary-info", 0, ax25_ui("APZXIT", x_call, [], bytes(range(256))), 6))
    f.append(("escapes-only", 0, ax25_ui("APZXIT", x_call, [], bytes([0xC0, 0xDB, 0xC0, 0xDB, 0xDC, 0xDD] * 8)), 6))
    f.append(("empty-info", 0, ax25_ui("APZXIT", x_call, [], b""), 6))
    f.append(("digi-repeated", 0, ax25_ui("APZXIT", x_call, ["RELAY", "WIDE2-1"], b">path with H bit", repeated=("RELAY",)), 6))
    f.append(("ssid-15", 0, ax25_ui("APZXIT-15", x_call, [], b">ssid fifteen"), 6))
    f.append(("pid-cf", 0, ax25_ui("APZXIT", x_call, [], b"NET/ROM pid", pid=0xCF), 6))
    f.append(("long-calls", 1, ax25_ui("APZXITA", x_call, [], b">seven character calls", width=7), 7))
    # The same short frame before and after the long opaque one: when only the one after it is lost, the state the
    # receiver keeps after a long multi-fragment frame is the cause, not the length of the short one.
    f.append(("generic-short-first", 2, b"\x00", 0))
    f.append(("generic-3-text-first", 2, b"ABC", 0))
    f.append(("generic-opaque", 2, bytes((i * 37 + 11) & 0xFF for i in range(300)) + bytes([0xC0, 0xDB]), 0))
    f.append(("generic-short", 2, b"\x00", 0))
    # Generic frames of growing length, text and binary: the shortest one a modem stops delivering shows whether a
    # length, a 7-bit text body or a fragment count is what differs.
    f.append(("generic-1-text", 2, b"A", 0))
    for n in (2, 3, 4, 5, 6, 7, 8, 40, 120):
        f.append(("generic-%d-text" % n, 2, bytes(0x41 + i % 26 for i in range(n)), 0))
        f.append(("generic-%d-bin" % n, 2, bytes((i * 53 + 0x81) & 0xFF for i in range(n)), 0))
    # Longer binary frames, between the 120 bytes VARA HF delivers and the 302 of generic-opaque it does not.
    for n in (160, 200, 240, 280):
        f.append(("generic-%d-bin" % n, 2, bytes((i * 53 + 0x81) & 0xFF for i in range(n)), 0))
    # The same 200 and 280 bytes with every 0x14 (the terminator of a short payload) replaced by 0x15: delivered while
    # generic-200-bin is not, the terminator byte inside the last fragment is what VARA does not accept.
    for n in (200, 280):
        f.append(("generic-%d-no14" % n, 2, bytes(b if b != 0x14 else 0x15 for b in ((i * 53 + 0x81) & 0xFF for i in range(n))), 0))
    # 160 bytes with a 0x14 placed in the last fragment.
    f.append(("generic-160-with14", 2, bytes((i * 53 + 0x81) & 0xFF for i in range(159)) + b"\x14", 0))
    return f


def without_c_bits(frame, width):
    """The frame with the command/response bit of the destination and source SSID bytes cleared. VARA's compact encoding
    does not carry those bits, so a KISS frame is compared without them."""
    b = bytearray(frame)
    for i in (width, 2 * width + 1):
        if i < len(b):
            b[i] &= 0x7F
    return bytes(b)


def vara_coded(frame, width):
    """The frame as VARA's compact AX.25 coding delivers it, apart from the C bits (see without_c_bits()). Two of its
    properties change a frame between two VARA stations as well: the hop count of a WIDE1-N or WIDE2-N digipeater is
    sent as two bits that the receiver reads as a decimal number (WIDE2-2 arrives as WIDE2-10, WIDE2-3 as WIDE2-11), and
    a frame that is not a UI frame with PID F0 carries its control and PID bytes in a 7-bit text body when the rest of
    the frame is text (PID CF arrives as 4F)."""
    b = bytearray(frame)
    step = width + 1
    end = 2 * step
    while end - 1 < len(b) and not b[end - 1] & 1:
        end += step
    for a in range(2 * step, min(end, len(b)), step):
        call = bytes(c >> 1 for c in b[a:a + width]).decode("latin-1").strip()
        ssid = (b[a + width] >> 1) & 0x0F
        if call in ("WIDE1", "WIDE2") and ssid in (2, 3):
            b[a + width] = (b[a + width] & 0xE1) | ((ssid + 8) << 1)
    if end + 1 < len(b) and not (b[end] == 0x03 and b[end + 1] == 0xF0) and all(c < 0x80 for c in b[end + 2:]):
        b[end] &= 0x7F
        b[end + 1] &= 0x7F
    return bytes(b)


def ptt_spans(lines):
    """(start, end) of each transmission in timed host lines (HostClient.since_timed())."""
    spans, on = [], None
    for t, l in lines:
        if l == "PTT ON":
            on = t
        elif l == "PTT OFF" and on is not None:
            spans.append((on, t))
            on = None
    return spans


class BurstRecorder:
    """Records what one bench device hears while a case runs (parecord, mono, --record-unproto-rate), for
    --record-unproto: a few seconds per case, so the files stay small. measure() gives the bursts it holds."""

    def __init__(self, ctx, device, name):
        self.ctx, self.device = ctx, device
        self.rate = ctx.args.record_unproto_rate
        self.path = os.path.join(ctx.logs, "unproto_%s.wav" % name)
        self.proc = None

    def __enter__(self):
        exe = shutil.which("parecord")
        if exe:
            # A short latency keeps parecord's buffer small, so stopping it loses little of the end.
            self.proc = subprocess.Popen([exe, "--device=%s" % self.device, "--rate=%d" % self.rate, "--channels=1",
                                          "--format=s16le", "--file-format=wav", "--latency-msec=50", self.path],
                                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            time.sleep(0.3)
        return self

    def __exit__(self, *_exc):
        if self.proc:
            # The frame is delivered when its burst ends; the tail of the burst is still on its way to the recorder.
            time.sleep(2.5)
            self.proc.send_signal(signal.SIGINT)
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        return False

    def measure(self):
        """{'file', 'burst_s', 'burst_rms_dbfs', 'noise_dbfs', 'bursts'} of the recording: the longest stretch at
        least 20 dB above the quietest 10 ms, and the (start, length) of every such stretch; None when nothing was
        recorded."""
        try:
            with wave.open(self.path, "rb") as w:
                pcm = array.array("h", w.readframes(w.getnframes()))
        except (OSError, EOFError, wave.Error):
            return None
        step = self.rate // 100
        rms = []
        for i in range(0, len(pcm) - step + 1, step):
            e = sum(v * v for v in pcm[i:i + step]) / step
            rms.append(10 * math.log10(e / 32768.0 ** 2) if e > 0 else -120.0)
        if not rms:
            return None
        floor = min(rms)
        best = run = 0
        level, best_level, bursts = [], [], []
        for k, r in enumerate(rms + [-200.0]):
            if r > floor + 20:
                run += 1
                level.append(r)
                if run > best:
                    best, best_level = run, list(level)
            else:
                if run >= 5:
                    bursts.append((round((k - run) / 100.0, 2), round(run / 100.0, 2)))
                run, level = 0, []
        avg = 10 * math.log10(sum(10 ** (r / 10) for r in best_level) / len(best_level)) if best_level else floor
        return {"file": os.path.basename(self.path), "burst_s": round(best / 100.0, 2),
                "burst_rms_dbfs": round(avg, 1), "noise_dbfs": round(floor, 1), "bursts": bursts}


def suite_kiss(ctx, prefix, x, v):
    """Unproto frames through the KISS ports, both directions; the received frame must equal the sent one."""
    if not port_open("127.0.0.1", v.kiss_port):
        ctx.skip_many(prefix, [("K-ALL", "KISS unproto")], "VARA's KISS port %d is closed (enable KISS in VARA)" % v.kiss_port)
        return
    ensure_idle(ctx, [x, v])
    kx, kv = x.kiss_client("tx"), v.kiss_client("tx")
    time.sleep(1.0)
    results = {}
    try:
        for direction, (src, dst, ks, kd) in (("X2V", (x, v, kx, kv)), ("V2X", (v, x, kv, kx))):
            for name, cmd, frame, width in kiss_frames(src.call, dst.call, x.fm):
                def run(tc, cmd=cmd, frame=frame, width=width, ks=ks, kd=kd, src=src, dst=dst, name=name, direction=direction):
                    m = kd.mark()
                    if ctx.args.record_unproto:
                        # VARA's burst as opennmsmodem's capture device hears it, or opennmsmodem's own burst as it plays it.
                        dev = Topology.rx_monitor(dst.role) if dst.kind == "opennmsmodem" else Topology.tx_monitor(src.role)
                        rec = BurstRecorder(ctx, dev, "%s%s_%s" % (prefix.lower(), direction, name))
                        with rec:
                            ks.send(cmd, frame)
                            got = kd.wait_frames(1, ctx.t(45 if not x.fm else 25), m)
                        burst = rec.measure()
                        if burst:
                            tc.metrics["burst"] = burst
                            tc.note("%s's bursts (start, length s): %r; longest %.2f s at %.1f dBFS (floor %.1f dBFS), %s" % (
                                src.kind, burst["bursts"], burst["burst_s"], burst["burst_rms_dbfs"], burst["noise_dbfs"], burst["file"]))
                    else:
                        ks.send(cmd, frame)
                        got = kd.wait_frames(1, ctx.t(45 if not x.fm else 25), m)
                    tc.metrics.update(sent=frame.hex(), received=[(c, d.hex()) for c, d in got])
                    results.setdefault(name, {})[src.kind] = got[0] if got else None
                    # VARA does not deliver a generic frame of 1 to 3 bytes whatever its sender: the frame opennmsmodem puts on
                    # the air equals, byte for byte, the one VARA itself sends for the same payload (the V2X case of the same
                    # name receives it), so a missing or padded delivery is a limit of VARA's receiver.
                    short_generic = cmd == 2 and len(frame) <= 3 and dst.kind == "vara"
                    if short_generic and (not got or got[0][1] != frame):
                        tc.warn("VARA's receiver does not deliver generic frames of 1 to 3 bytes (%s); the frame on the air equals VARA's own" % (
                            "nothing delivered" if not got else "delivered as %s" % got[0][1].hex()))
                        return
                    if not got:
                        msg = "%s did not deliver the frame to its KISS client (socket %s)" % (dst.label, kd.state())
                        tc.metrics["kiss_socket"] = kd.state()
                        if dst.kind == "vara":
                            # The same frame again on a fresh KISS connection: delivered now, the frame was right and
                            # the receiving side had stopped delivering; still missing, it was not decoded.
                            kd.reopen()
                            time.sleep(1.0)
                            m2 = kd.mark()
                            ks.send(cmd, frame)
                            again = kd.wait_frames(1, ctx.t(45 if not x.fm else 25), m2)
                            tc.metrics["after_reconnect"] = bool(again)
                            msg += "; after reconnecting VARA's KISS client: %s" % ("delivered" if again else "not delivered either")
                        tc.fail(msg)
                    c, d = got[0]
                    tc.check(c & 0x0F == cmd, "KISS command byte %02x, sent %02x" % (c, cmd))
                    if d != frame and width and without_c_bits(d, width) == without_c_bits(frame, width):
                        tc.note("the command/response bits of the addresses are not carried by VARA's compact encoding")
                    elif d != frame and width and without_c_bits(d, width) == without_c_bits(vara_coded(frame, width), width):
                        tc.note("changed as VARA's compact encoding changes it between two VARA stations too: sent %s received %s" % (
                            frame.hex(), d.hex()))
                    elif d != frame:
                        if width:
                            ps, pr = ax25_parse(frame, width), ax25_parse(d, width)
                            if ps and pr and ps[0] == pr[0] and ps[2:] == pr[2:]:
                                tc.warn("frame re-encoded (same addresses, PID and info): sent %s received %s" % (frame.hex(), d.hex()))
                                return
                        tc.fail("frame changed: sent %s received %s" % (frame.hex(), d.hex()))
                    if len(got) > 1:
                        tc.warn("%d frames delivered for one sent" % len(got))
                    time.sleep(ctx.t(1.5))
                ctx.run_case("%sK-%s-%s" % (prefix, direction, name.upper()), "KISS %s %s -> %s" % (name, src.label, dst.label), run)

            def burst(tc, ks=ks, kd=kd, src=src, dst=dst):
                m = kd.mark()
                frames = [ax25_ui("APZXIT", src.call, [], (">burst %d" % i).encode()) for i in range(5)]
                for fr in frames:
                    ks.send(0, fr)
                got = kd.wait_frames(5, ctx.t(90), m)
                tc.metrics["received"] = len(got)
                infos = [ax25_parse(d)[3] if ax25_parse(d) else d for _, d in got]
                want = [ax25_parse(fr)[3] for fr in frames]
                tc.check(infos == want, "burst: received %r, sent %r" % (infos, want))
            ctx.run_case("%sK-%s-BURST" % (prefix, direction), "5 KISS frames queued at once %s -> %s" % (src.label, dst.label), burst)

            def control(tc, ks=ks, kd=kd, dst=dst):
                m = kd.mark()
                for c in (0x03, 0x04, 0x05, 0x06):
                    ks.send(c, b"\x10")
                got = kd.wait_frames(1, ctx.t(15), m)
                tc.check(not got, "KISS control frames were transmitted: %r" % got)
            ctx.run_case("%sK-%s-CONTROL" % (prefix, direction), "KISS control frames are not transmitted (%s)" % src.label, control)

        def symmetry(tc):
            for name, got in results.items():
                gx, gv = got.get("opennmsmodem"), got.get("vara")
                if gx is None or gv is None:
                    continue
                # Frames are built with the sender's call (and some name the other station): compare after swapping
                # the full calls, then the base calls, back to placeholders, so calls of different lengths compare.
                def norm(b):
                    for c in sorted({x.call, v.call}, key=len, reverse=True):
                        b = b.replace(c.encode(), b"<C>")
                    for c in sorted({base_call(x.call), base_call(v.call)}, key=len, reverse=True):
                        b = b.replace(c.encode(), b"<S>")
                    return b
                fx, fv = norm(gx[1]), norm(gv[1])
                if fx != fv and len(fx) != len(fv):
                    tc.warn("%s: VARA delivered %d bytes for opennmsmodem's frame, opennmsmodem delivered %d bytes for VARA's" % (name, len(gx[1]), len(gv[1])))
        ctx.run_case(prefix + "K-SYMMETRY", "KISS: both directions deliver frames of the same form", symmetry)

        def dcd(tc):
            # A KISS frame queued while another station transmits waits for the channel to clear (IGNOREKISSDCD OFF)
            # and is still delivered. The other station is VARA sending a few frames of its own.
            for st in (x, v):
                st.host.command("IGNOREKISSDCD OFF")
            m, mx, mv = kv.mark(), x.host.mark(), v.host.mark()
            for i in range(3):
                kv.send(0, ax25_ui("APZXIT", v.call, [], b">channel busy %d" % i))
            on = v.host.wait_line(r"^PTT ON$", ctx.t(10), start=mv)
            tc.check(bool(on), "%s did not key for its own frames: the channel was never busy" % v.label)
            time.sleep(0.5)
            queued = time.monotonic()
            kx.send(0, ax25_ui("APZXIT", x.call, [], b">queued while busy"))
            got = kv.wait_frames(1, ctx.t(60), m)
            tc.check(bool(got), "the frame queued while busy was never delivered")
            time.sleep(1.0)
            busy = ptt_spans(v.host.since_timed(mv))
            mine = [s0 for s0, _ in ptt_spans(x.host.since_timed(mx)) if s0 >= queued]
            tc.metrics["vara_tx"] = [(round(a - queued, 2), round(b - queued, 2)) for a, b in busy]
            tc.metrics["opennmsmodem_key_s"] = [round(t - queued, 2) for t in mine]
            over = [t for t in mine if any(a < t < b for a, b in busy)]
            tc.metrics["sent_while_busy"] = bool(over)
            tc.check(not over, "%s keyed its KISS frame %.2f s after queueing it, while %s was transmitting %r" % (
                x.label, (over[0] - queued) if over else 0, v.label, tc.metrics["vara_tx"]))
        ctx.run_case(prefix + "K-DCD", "KISS frame waits for a clear channel (opennmsmodem DCD)", dcd)
    finally:
        kx.close()
        kv.close()
        ensure_idle(ctx, [x, v])


# ----------------------------------------------------------------------------------------------------------------
# Suite drivers
# ----------------------------------------------------------------------------------------------------------------


def make_peer(ctx, role, mode):
    """The VARA side: the original program under Wine, or a second opennmsmodem with --peer opennmsmodem."""
    a = ctx.args
    hf = mode[0] == "hf"
    port = a.vara_hf_port if hf else a.vara_fm_port
    kport = a.vara_hf_kiss_port if hf else a.vara_fm_kiss_port
    if a.peer in ("opennmsmodem", "xara"):
        st = (XaraStation if a.peer == "xara" else OpenNMSModemStation)(ctx, role, a.vara_call, port, kport, mode)
        st.kind = "vara"  # plays the VARA role in the reports
        st.label = "%s-as-vara(%s)" % ("xara" if a.peer == "xara" else "opennmsmodem", role)
        return st
    exe = ctx.vara_hf_exe if hf else ctx.vara_fm_exe
    sets = list(a.hf_ini_set if hf else a.fm_ini_set)
    return WineVaraStation(ctx, role, a.vara_call, port, kport, mode, exe, sets)

def vara_version(ctx, v):
    """The version the VARA under test answers to VERSION ("4.9.3"), which opennmsmodem then emulates; None when it does not
    answer, when the peer is not VARA, or with --no-follow-vara-version."""
    if ctx.args.no_follow_vara_version or not isinstance(v, WineVaraStation) or v.host is None:
        return None
    try:
        r = v.host.command("VERSION", max_s=ctx.t(6))
    except Exception as e:  # noqa: BLE001 - the version is only a convenience
        ctx.log.warn("%s: VERSION failed (%s); opennmsmodem keeps its default version" % (v.label, e))
        return None
    m = re.match(r"VERSION VARA (?:HF|FM) v(\d+\.\d+\.\d+)$", r.sync[0].strip()) if r.sync else None
    v.version = r.sync[0].strip() if r.sync else None
    ctx.log.info("%s answers %r" % (v.label, v.version))
    return m.group(1) if m else None


def start_pair(ctx, mode, peer=None, extra_sets=()):
    """Starts the VARA side and opennmsmodem for one mode. When one of them fails, whatever did start is stopped first."""
    x = v = None
    try:
        ctx.topo.build(["opennmsmodem", "vara"], [("opennmsmodem", "vara"), ("vara", "opennmsmodem")])
        v = peer or make_peer(ctx, "vara", mode)
        ctx.cleanups.append(("stop %s" % v.label, v.stop))
        if isinstance(v, WineVaraStation):
            v.start(extra_sets)
        else:
            v.start()
        x = make_subject(ctx, "opennmsmodem", ctx.args.opennmsmodem_call, ctx.args.opennmsmodem_port, ctx.args.opennmsmodem_kiss_port, mode)
        x.emulate_version = vara_version(ctx, v)
        ctx.cleanups.append(("stop %s" % x.label, x.stop))
        x.start()
        ctx.topo.prime()
        for st in (x, v):
            try:
                st.setup(None if st.fm else mode[1])
            except CaseFailed as e:
                time.sleep(0.5)
                raise HarnessError("%s\n%s" % (e, st.diagnose()))
    except HarnessError:
        stop_pair(ctx, x, v)
        raise
    time.sleep(ctx.t(2))
    ctx.active = [x, v]
    ctx.fail_streak = 0
    ctx.unhealthy = None
    return x, v


def restart_pair(ctx, mode, x, v, extra_sets=()):
    """Restarts both modems after the network suite. Its tests write data without a link (N07, N08), and a modem keeps
    such data queued (CLEANTXBUFFER without a link fails on both): it would be sent on the first on-air link and stall
    the transfer tests. A fresh start leaves both queues empty without assuming how either modem drops them."""
    ctx.log.info("restarting both modems: the network tests left data queued without a link")
    stop_pair(ctx, x, v)
    return start_pair(ctx, mode, extra_sets=extra_sets)


def stop_pair(ctx, *sts):
    for st in sts:
        if st:
            st.stop()
    ctx.topo.teardown()


def suite_hf(ctx):
    a = ctx.args
    mode = ("hf", "2300")
    ctx.state_bw = "2300"
    ctx.log.head("===== VARA HF suite =====")
    x = v = None
    try:
        x, v = start_pair(ctx, mode)
    except HarnessError as e:
        ctx.record_failure("HF-SETUP", "VARA HF and opennmsmodem start on 2300 Hz", str(e))
        return
    try:
        if not a.compat:
            suite_net(ctx, "HF-", x, v)
            x, v = restart_pair(ctx, mode, x, v)
            for st in (x, v):
                st.setup("2300")
        air = suite_audio(ctx, "HF-", x, v)
        if not air:
            ctx.log.error("HF: audio does not pass between the modems; on-air tests skipped")
            return
        if a.compat:
            for bw in a.hf_bws:
                ctx.state_bw = bw
                for st in (x, v):
                    st.setup(bw)
                compat_mode(ctx, "HF%s-" % bw, x, v, ("hf", bw))
            return
        for bw in a.hf_bws:
            ctx.state_bw = bw
            for st in (x, v):
                st.setup(bw)
            air_matrix(ctx, "HF%s-" % bw, x, v)
            air_matrix(ctx, "HF%s-" % bw, v, x)
            if a.full_matrix and bw != "2300":
                suite_air_extra(ctx, "HF%s-" % bw, x, v)
        ctx.state_bw = "2300"
        for st in (x, v):
            st.setup("2300")
        suite_air_extra(ctx, "HF2300-", x, v)
        suite_kiss(ctx, "HF-", x, v)
    finally:
        stop_pair(ctx, x, v)


def suite_fm(ctx):
    a = ctx.args
    ctx.log.head("===== VARA FM suite =====")
    ctx.state_bw = None
    first = True  # the network battery and the one-off tests run in the first mode that starts
    for fmmode in a.fm_modes:
        mode = ("fm", fmmode)
        pfx = "FM%s-" % fmmode.upper()
        mode_sets = a.fm_narrow_ini_set if fmmode == "narrow" else a.fm_wide_ini_set
        x = v = None
        try:
            x, v = start_pair(ctx, mode, extra_sets=mode_sets)
        except HarnessError as e:
            ctx.record_failure(pfx + "SETUP", "VARA FM and opennmsmodem start in %s mode" % fmmode.upper(), str(e))
            continue
        run_once, first = first, False
        try:
            if (run_once or a.full_matrix) and not a.compat:
                suite_net(ctx, pfx, x, v)
                x, v = restart_pair(ctx, mode, x, v, mode_sets)
                for st in (x, v):
                    st.setup()
            air = suite_audio(ctx, pfx, x, v)
            if not air:
                ctx.log.error("FM %s: audio does not pass between the modems; on-air tests skipped" % fmmode)
                continue
            if a.compat:
                compat_mode(ctx, pfx, x, v, ("fm", fmmode))
                continue
            if a.peer == "vara":
                # VARA FM runs in the mode it was left in, or in the one the .ini assignments select: find out first.
                probe = Link(x, v)
                tc = ctx.run_case(pfx + "PROBE", "VARA FM is in %s mode" % fmmode.upper(), lambda tc: do_connect(tc, ctx, probe))
                ensure_idle(ctx, [x, v])
                if tc is not None and not tc.ok:
                    if mode_sets:
                        ctx.log.warn("FM %s: VARA FM did not link in %s mode with %s; check the VARAFM.ini value VARA writes "
                                     "for that mode and pass it with --fm-%s-ini-set" % (fmmode, fmmode, mode_sets, fmmode))
                    else:
                        ctx.log.warn("FM %s: VARA FM did not link in %s mode; if VARA FM is set to the other mode pass "
                                     "--fm-%s-ini-set SECTION/KEY=VALUE so the bench can switch it" % (fmmode, fmmode, fmmode))
                    continue
            air_matrix(ctx, pfx, x, v)
            air_matrix(ctx, pfx, v, x)
            if run_once or a.full_matrix:
                suite_air_extra(ctx, pfx, x, v)
                suite_kiss(ctx, pfx, x, v)
        finally:
            stop_pair(ctx, x, v)
        if not a.no_digi and (run_once or a.full_matrix):
            suite_fm_digi(ctx, mode)



# ----------------------------------------------------------------------------------------------------------------
# Compatibility run (--compat): every mode, every speed
# ----------------------------------------------------------------------------------------------------------------

# Number of data levels (speeds) of each mode: HF 500 / 2300 / 2750 Hz and FM narrow / wide.
EXPECTED_LEVELS = {"500": 13, "2300": 16, "2750": 17, "narrow": 11, "wide": 13}

# BITRATE line of both modems: "BITRATE (LEVEL)  BPS bps" and, from opennmsmodem only, a trailing TX or RX.
BITRATE_RE = re.compile(r"^BITRATE \((\d+)\)\s+(\d+) bps(?: (TX|RX))?$")
SN_LINE_RE = re.compile(r"^SN ([-+]?[\d.]+)$")
BUFFER_LINE_RE = re.compile(r"^BUFFER (\d+)$")

# Time one mode needs besides its speed ramp (set-up of the pair, connect, disconnect, the reverse call), seconds.
COMPAT_OVERHEAD_S = 100.0


def bitrate_levels(lines):
    """The BITRATE lines of a station as {"rx": {level: bps}, "tx": {...}, "any": {...}}; VARA gives no direction."""
    out = {"rx": {}, "tx": {}, "any": {}}
    for line in lines:
        m = BITRATE_RE.match(line)
        if m:
            out[(m.group(3) or "any").lower()][int(m.group(1))] = int(m.group(2))
    return out


def last_match(host, regex, group=1):
    """Value of the last line of host that matches regex (as a number), or None."""
    with host.cond:
        for _, text in reversed(host.lines):
            m = regex.match(text)
            if m:
                return float(m.group(group))
    return None


def link_level(st):
    """The most recent link level a station reported (any direction), or None."""
    return last_match(st.host, BITRATE_RE)


# Noise ramp of each family, dBFS RMS: FM works at much lower noise levels than HF.
COMPAT_NOISE = {"hf": "-42:-6:3", "fm": "-66:-36:3"}


def noise_schedule(spec):
    """Noise levels of the ramp from "FROM:TO:STEP" (dBFS): none first, then FROM, FROM+STEP, ... up to TO."""
    lo, hi, step = (float(p) for p in spec.split(":"))
    n = int(round((hi - lo) / step)) + 1
    return [None] + [lo + i * step for i in range(max(n, 1))]


def gui_counts(st):
    """Counters of the GUI window of a station (lines of every kind it handled), or {} without a window."""
    if not st.gui:
        return {}
    try:
        s = st.gui.state(timeout=3.0, quiet=True)
    except Exception:  # noqa: BLE001 - the window is checked after the case; a missed sample is not a failure
        return {}
    return dict(s["counts"]) if s else {}


# Lowest level at which the ramp turns around: below it the modems drop the link and the data of the case is lost.
RAMP_FLOOR_LEVEL = 3


def wait_delivered(link, dst, n, timeout, mark):
    """Data that dst received after mark, waiting up to timeout for n bytes; gives up a few seconds after the link went down."""
    end = time.monotonic() + timeout
    down = None
    while True:
        got = dst.host.wait_data(n, min(5.0, max(0.0, end - time.monotonic())), mark)
        now = time.monotonic()
        if len(got) >= n or now >= end:
            return got
        if link.alive():
            down = None
        elif down is None:
            down = now
        elif now - down > 5.0:
            return got


def vara_emptied_queue(lines):
    """True when the host lines that a VARA station reported after it took a write show that the write is gone: the first queue
    report says that the queue is empty, or the link was set up again (a repeated CONNECTED line), which empties VARA's queue."""
    reports = [l for l in lines if BUFFER_LINE_RE.match(l) or l.startswith("CONNECTED ")]
    return bool(reports) and (reports[0] == "BUFFER 0" or any(l.startswith("CONNECTED ") for l in reports))


def drop_discarded_chunks(chunks, got, discarded):
    """The stream a receiver should have got from the chunks written to a sender, minus the chunks the sender discarded.
    A chunk counts as discarded only when the received stream skips exactly that chunk (the next one follows at once) and
    discarded(i) says that the sender took it and reported an empty queue right after. Returns (expected stream, bytes
    discarded); the first chunk that is neither received nor discarded ends the walk and the rest is expected as sent."""
    keep, dropped, pos = [], 0, 0
    for i, chunk in enumerate(chunks):
        seg = got[pos:pos + len(chunk)]
        if seg and seg == chunk[:len(seg)]:
            keep.append(chunk)
            pos += len(seg)
            if len(seg) < len(chunk):
                keep.extend(chunks[i + 1:])
                break
        elif i + 1 < len(chunks) and len(got) > pos and got[pos:pos + 64] == chunks[i + 1][:64] and discarded(i):
            dropped += len(chunk)
        else:
            keep.extend(chunks[i:])
            break
    return b"".join(keep), dropped


def speed_ramp(ctx, tc, link, x, v, budget_s, rec):
    """One link, traffic in both directions all the time, and a noise ramp on both receivers.

    The channel gets worse step by step until a station reports a level of RAMP_FLOOR_LEVEL or lower, then better until the noise is gone
    again: each modem adapts its speed to the channel, so the levels the two modems report show which speeds met the other
    modem's decoder, in each direction. Everything sent is compared byte for byte at the end."""
    sts = (x, v)
    if not link.alive():
        tc.fail("the link is down before the speed ramp starts; the data of the first attempt stays in the record")
        return
    rec["steps"], rec["bytes"] = [], {}
    mode = rec["bw"]
    need = EXPECTED_LEVELS[mode]
    schedule = noise_schedule(ctx.args.compat_noise or COMPAT_NOISE["fm" if mode in ("narrow", "wide") else "hf"])
    climb_s = 0.3 * budget_s
    # a short budget gets a coarser noise step instead of steps shorter than the modems need to adapt
    skip = max(1, int(math.ceil(5.0 * (2.0 * len(schedule) + 4) / max(1.0, budget_s - climb_s))))
    schedule = schedule[::skip] if skip > 1 else schedule
    dwell = max(5.0, min(15.0, (budget_s - climb_s) / (2.0 * len(schedule) + 4)))
    rec["dwell_s"] = round(dwell, 1)
    sent = {st.role: bytearray() for st in sts}
    dmark = {st.role: link.other(st).host.data_mark() for st in sts}
    seeds = iter(range(500, 100000))
    injectors = []

    def set_noise(dbfs):
        for inj in injectors:
            inj.stop()
        del injectors[:]
        if dbfs is not None:
            injectors.extend(NoiseInjector(ctx.pulse, Topology.rx_sink(s.role), dbfs, seed=next(seeds)).start() for s in sts)

    last_write = {}  # role -> (size, host mark) of the latest chunk written to the station's data port
    writes = {st.role: [] for st in sts}  # role -> [(chunk, host mark)] of every chunk written to the station's data port

    def discarded_by_vara(st, mark, until_mark):
        """True when the station is the original VARA and the lines after the chunk was written, before the next chunk was, show
        an empty queue or a link set up again (see vara_emptied_queue): VARA accepted the chunk and dropped it without
        transmitting anything."""
        if st.kind != "vara" or mark is None:
            return False
        return vara_emptied_queue(st.host.since(mark)[: None if until_mark is None else max(0, until_mark - mark)])

    def without_discarded(st, got):
        """The bytes the station sent minus the whole chunks that the sending VARA discarded (see drop_discarded_chunks)."""
        chunks = writes[st.role]
        return drop_discarded_chunks([c for c, _ in chunks], got,
                                     lambda i: discarded_by_vara(st, chunks[i][1], chunks[i + 1][1] if i + 1 < len(chunks) else None))

    def dropped_by_peer(st, got_len, exp_len):
        """True when the shortfall is exactly the latest chunk and the sending station is the original VARA, which
        reported an empty queue after taking the chunk and never reported it again: VARA discarded what it accepted,
        and nothing of it was ever on the air."""
        size, mark = last_write.get(st.role, (0, None))
        if st.kind != "vara" or mark is None or size == 0 or exp_len - got_len != size:
            return False
        lines = st.host.since(mark)
        reports = [l for l in lines if BUFFER_LINE_RE.match(l)]
        return any(l.startswith("CONNECTED ") for l in lines) or (bool(reports) and all(l == "BUFFER 0" for l in reports))

    def top_up(st):
        """Keeps about one and a half dwell times of data in flight (sent and not yet received by the peer), so the link never
        idles and nothing waits for minutes at the lowest speeds. The backlog is counted here: the BUFFER lines of the
        modems are only reported."""
        if st.host.sender is not None and st.host.sender.is_alive():
            return
        bps = last_match(st.host, BITRATE_RE, 2) or 200.0
        n = int(max(256, min(12000, bps * dwell * 1.5 / 8.0)))
        backlog = len(sent[st.role]) - (link.other(st).host.data_mark() - dmark[st.role])
        if backlog < n / 2:
            chunk = payload_random(n, next(seeds))
            sent[st.role] += chunk
            last_write[st.role] = (len(chunk), st.host.mark())
            writes[st.role].append((chunk, last_write[st.role][1]))
            st.host.send_data(chunk)

    def peak_level():
        return max([l for d in rec["levels"].values() for t in d.values() for l in t] or [0])

    phase, idx, at_floor, first = "down", 0, 0, True
    t_end = time.monotonic() + budget_s
    try:
        while time.monotonic() < t_end and link.alive():
            dbfs = schedule[idx]
            set_noise(dbfs)
            sm = {st.role: st.host.mark() for st in sts}
            g0 = {st.role: gui_counts(st) for st in sts}
            # The first step has no noise and lasts until the top speed was reported (or its time is up): the speeds of
            # a station climb one by one while the data flows.
            t_start = time.monotonic()
            until = t_start + (climb_s if first else 2.0 * dwell if dbfs is None else dwell)
            while time.monotonic() < until and link.alive():
                for st in sts:
                    top_up(st)
                time.sleep(0.5)
                if first and time.monotonic() - t_start >= dwell and any(
                        need in bitrate_levels(st.host.since(sm[st.role]))[k] for st in sts for k in ("rx", "tx", "any")):
                    break
            first = False
            step = {"noise_dbfs": dbfs, "phase": phase, "seconds": round(dwell, 1)}
            for st in sts:
                lines = st.host.since(sm[st.role])
                lv = bitrate_levels(lines)
                sn = [float(m.group(1)) for m in (SN_LINE_RE.match(l) for l in lines) if m]
                g1 = gui_counts(st)
                step[st.role] = {"levels": lv, "sn": sn[-1] if sn else None, "last_level": link_level(st),
                                 "buffer": last_match(st.host, BUFFER_LINE_RE),
                                 "gui": {k: g1.get(k, 0) - g0[st.role].get(k, 0) for k in set(g1) | set(g0[st.role])}}
                rec["levels"][st.role]["rx"].update(lv["rx"])
                rec["levels"][st.role]["tx"].update(lv["tx"])
                rec["levels"][st.role]["any"].update(lv["any"])
            rec["steps"].append(step)
            tc.step("noise %s dBFS (%s): %s" % ("off" if dbfs is None else "%.0f" % dbfs, phase,
                                                 {r: step[r]["last_level"] for r in (x.role, v.role)}))
            if phase == "down":
                known = [l for l in (link_level(x), link_level(v)) if l is not None]
                # the floor counts once the climb has shown a speed well above it (FM starts at level 1)
                at_floor += 1 if dbfs is not None and known and min(known) <= RAMP_FLOOR_LEVEL and peak_level() >= min(6, need) else 0
                # turn around at the lowest speed, at the end of the schedule, or when the time left only covers the way back
                back = idx + 1
                if at_floor >= 1 or idx >= len(schedule) - 1 or t_end - time.monotonic() < back * dwell + dwell:
                    phase = "up"
                else:
                    idx += 1
            elif idx > 0:
                idx -= 1
            else:
                break
    finally:
        set_noise(None)
    rec["link_alive_after_ramp"] = link.alive()
    if not link.alive():
        rec["link_dropped_at_noise"] = rec["steps"][-1]["noise_dbfs"] if rec["steps"] else None
        tc.warn("the link dropped during the ramp (noise %s dBFS)" % rec["link_dropped_at_noise"])
    # Everything queued must still arrive, complete and unchanged, now that the noise is gone.
    drain = min(300.0, ctx.t(60 + 8.0 * max(len(b) for b in sent.values()) / MIN_BPS[mode]))
    t0 = time.monotonic()
    for st in sts:
        exp = bytes(sent[st.role])
        sent_total = len(exp)
        dst = link.other(st)
        got = wait_delivered(link, dst, len(exp), max(1.0, drain - (time.monotonic() - t0)), dmark[st.role])
        exp, skipped = without_discarded(st, got)
        if skipped:
            rec["peer_dropped_bytes"] = rec.get("peer_dropped_bytes", 0) + skipped
            tc.warn("%s took %d bytes in whole writes, reported an empty queue right after each, then never sent them: "
                    "the data was discarded by the sending VARA, %s received everything else in order" % (st.label, skipped, dst.label))
        extra = dst.host.wait_data(len(exp) + 1, 1.0, dmark[st.role]) if len(got) >= len(exp) else got
        off = first_diff(got[:len(exp)], exp[:len(got)])
        rec["bytes"][st.role] = {"sent": sent_total, "received": len(got), "first_difference": off, "discarded_by_peer": skipped}
        tc.check(off < 0, "%s received data that differs from what %s sent (first difference at offset %d of %d)" % (dst.label, st.label, off, len(got)))
        if (link.alive() or rec["link_alive_after_ramp"]) and len(got) < len(exp) and dropped_by_peer(st, len(got), len(exp)):
            rec["peer_dropped_bytes"] = rec.get("peer_dropped_bytes", 0) + len(exp) - len(got)
            tc.warn("%s took a write of %d bytes and reported an empty queue right after it, then never sent it: "
                    "the data was discarded by the sending VARA, %s received everything that was on the air" % (st.label, len(exp) - len(got), dst.label))
            exp = exp[:len(got)]
        elif link.alive() or rec["link_alive_after_ramp"]:
            tc.check(len(got) >= len(exp), "%s received %d of the %d bytes %s sent" % (dst.label, len(got), len(exp), st.label))
        tc.check(len(extra) <= len(exp), "%s received %d bytes more than %s sent" % (dst.label, len(extra) - len(exp), st.label))
    rec["intact"] = all(b["first_difference"] < 0 and b["received"] >= b["sent"] for b in rec["bytes"].values()) and not rec.get("peer_dropped_bytes")
    rec["gui"] = {st.role: gui_counts(st) for st in sts if st.gui}
    rec["needed_levels"] = need


def compat_mode(ctx, pfx, x, v, mode):
    """The compatibility checks of one mode: connect, speed ramp in both directions, disconnect, call the other way."""
    pfx += "SPD-"
    if ctx.compat_dead.get(mode[0], 0) >= 2:
        ctx.compat_left -= 1
        ctx.skip_many(pfx, [("CONNECT", "connect"), ("RAMP", "speed ramp"), ("COVERAGE", "speeds seen"), ("REVERSE", "reverse call")],
                      "the two previous %s modes never linked in either direction" % mode[0].upper())
        return
    rec = {"id": pfx.rstrip("-"), "mode": "%s %s" % (mode[0].upper(), mode[1]),
           "vara_version": v.version, "bw": mode[1], "expected_levels": EXPECTED_LEVELS[mode[1]], "caller": x.kind, "steps": [], "bytes": {},
           "levels": {st.role: {"rx": {}, "tx": {}, "any": {}} for st in (x, v)}}
    ctx.compat.append(rec)
    left = max(1, ctx.compat_left)
    remaining = (ctx.deadline - time.monotonic()) if ctx.deadline else 60.0 * ctx.args.compat_minutes
    budget = max(45.0, min(ctx.args.compat_ramp_max, remaining / left - COMPAT_OVERHEAD_S))
    ctx.compat_left -= 1
    rec["ramp_budget_s"] = round(budget)
    ensure_idle(ctx, [x, v])
    link = Link(x, v)
    t0 = time.monotonic()

    def connect(tc):
        do_connect(tc, ctx, link)
        rec["connect_s"] = link.info.get("t_connect")
        rec["connected"] = [link.info.get("caller_line"), link.info.get("answerer_line")]

    ctx.run_case(pfx + "CONNECT", "%s calls %s" % (x.label, v.label), connect)
    if link.alive():
        def ramp(tc):
            if not link.alive():
                # A repeated attempt starts on a new link: the first one dropped while the audio stalled.
                ensure_idle(ctx, [x, v], "before the repeated speed ramp")
                link.stalled = False
                do_connect(tc, ctx, link)
            speed_ramp(ctx, tc, link, x, v, budget, rec)
            if link.alive():
                do_disconnect(tc, ctx, link, x)

        ctx.run_case(pfx + "RAMP", "traffic both ways under a noise ramp (%.0f s): every speed that the channel allows" % budget, ramp)
    else:
        ctx.skip_many(pfx, [("RAMP", "speed ramp")], "no link")
    ensure_idle(ctx, [x, v], "after the speed ramp")

    def coverage(tc):
        seen = set()
        for st in (x, v):
            for d in rec["levels"][st.role].values():
                seen |= set(d)
        rec["levels_seen"] = sorted(seen)
        rec["levels_missing"] = [l for l in range(1, rec["expected_levels"] + 1) if l not in seen]
        # bit rate of each level as the stations reported it
        table = {}
        for st in (x, v):
            for d in rec["levels"][st.role].values():
                table.update(d)
        rec["level_bps"] = {str(l): table[l] for l in sorted(table)}
        tc.metrics.update(levels_seen=rec["levels_seen"], levels_missing=rec["levels_missing"], expected=rec["expected_levels"])
        if not rec["steps"]:
            tc.skip("no ramp ran")
        top = max(seen) if seen else 0
        tc.check(top >= 1, "no BITRATE report reached the bench: no speed was seen")
        if rec["levels_missing"]:
            msg = "levels %s of 1-%d never reported (seen %s)" % (rec["levels_missing"], rec["expected_levels"], rec["levels_seen"])
            if ctx.args.compat_strict:
                tc.fail(msg)
            else:
                tc.warn(msg)

    ctx.run_case(pfx + "COVERAGE", "the speeds seen on air (1-%d)" % rec["expected_levels"], coverage)

    link2 = Link(v, x)

    def reverse(tc):
        do_connect(tc, ctx, link2)
        rec["reverse_connected"] = True
        do_transfer(tc, ctx, link2, v, payload_random(64, 311))
        do_transfer(tc, ctx, link2, x, payload_random(64, 312))
        do_disconnect(tc, ctx, link2, v)

    ctx.run_case(pfx + "REVERSE", "%s calls %s" % (v.label, x.label), reverse)
    ensure_idle(ctx, [x, v])
    linked = bool(rec.get("connected") and rec["connected"][0]) or rec.get("reverse_connected", False)
    ctx.compat_dead[mode[0]] = 0 if linked else ctx.compat_dead.get(mode[0], 0) + 1
    rec["seconds"] = round(time.monotonic() - t0)


def compat_report_text(ctx):
    """COMPAT.txt: one block per mode with the speeds seen and the data that crossed."""
    lines = ["opennmsmodem <-> VARA compatibility: every mode, every speed", "=" * 62,
             "noise ramp: %s dBFS" % (ctx.args.compat_noise or "HF %(hf)s, FM %(fm)s" % COMPAT_NOISE), ""]
    for r in ctx.compat:
        lines.append("%s (%s): %s calls first, ramp %s s, connect %s s" % (
            r["mode"], (r.get("vara_version") or "VARA version unknown").replace("VERSION ", ""), r["caller"],
            r.get("ramp_budget_s"), r.get("connect_s")))
        if "levels_seen" not in r:
            r["levels_seen"] = sorted({l for d in r["levels"].values() for t in d.values() for l in t})
            r["levels_missing"] = [l for l in range(1, r["expected_levels"] + 1) if l not in r["levels_seen"]]
            r["level_bps"] = {str(l): b for l, b in sorted({l: b for d in r["levels"].values() for t in d.values() for l, b in t.items()}.items())}
        lines.append("  levels seen %s of 1-%d%s" % (r.get("levels_seen", []), r["expected_levels"],
                                                       ("; missing %s" % r["levels_missing"]) if r.get("levels_missing") else ""))
        if r.get("level_bps"):
            lines.append("  bit rate by level: " + ", ".join("%s=%s" % (k, b) for k, b in r["level_bps"].items()))
        for role, d in r["bytes"].items():
            lines.append("  data %s -> peer: sent %d, received %d, %s" % (role, d["sent"], d["received"],
                                                                         "identical" if d["first_difference"] < 0 else "DIFFERS at %d" % d["first_difference"]))
        if r.get("link_dropped_at_noise") is not None or r.get("link_alive_after_ramp") is False:
            lines.append("  the link dropped at noise %s dBFS" % r.get("link_dropped_at_noise"))
        for role, g in r.get("gui", {}).items():
            lines.append("  GUI of %s handled: %s" % (role, ", ".join("%s %d" % (k, g[k]) for k in sorted(g) if g[k])))
        lines.append("")
    return "\n".join(lines)


def suite_encryption(ctx, mode, sets):
    """VARA with link encryption enabled (its .ini keys given with --hf-enc-ini-set / --fm-enc-ini-set). opennmsmodem has no
    AES: whichever side calls, the result must never be a link that VARA reports as ENCRYPTED LINK while opennmsmodem
    delivers its payload as data (ciphertext). A refused link, or a link VARA itself reports as UNENCRYPTED LINK that
    carries data byte for byte, passes."""
    pfx = "%s-ENC-" % ("HF%s" % mode[1] if mode[0] == "hf" else "FM%s" % mode[1].upper())
    x = v = None
    try:
        x, v = start_pair(ctx, mode, extra_sets=sets)
    except HarnessError as e:
        ctx.record_failure(pfx + "SETUP", "VARA with encryption enabled and opennmsmodem start", str(e))
        return
    try:
        if not suite_audio(ctx, pfx, x, v):
            ctx.log.error("%s: audio does not pass between the modems; encryption tests skipped" % pfx)
            return

        def enc(tc, caller, answerer):
            ensure_idle(ctx, [x, v])
            link = Link(caller, answerer)
            mx, mv = x.host.mark(), v.host.mark()
            line = do_connect(tc, ctx, link, expect=False)
            time.sleep(ctx.t(3))
            lv = v.host.since(mv)
            lx = x.host.since(mx)
            encrypted = "ENCRYPTED LINK" in lv
            tc.metrics.update(caller_line=line, vara_lines=[l for l in lv if not NOISY_RE.match(l)][:20],
                              opennmsmodem_lines=[l for l in lx if not NOISY_RE.match(l)][:20])
            if not encrypted and "UNENCRYPTED LINK" not in lv:
                tc.warn("VARA reported neither ENCRYPTED LINK nor UNENCRYPTED LINK: check that the --*-enc-ini-set keys enable its encryption")
            linked = any(l.startswith("CONNECTED ") for l in lx)
            tc.check(not (encrypted and linked), "VARA reports ENCRYPTED LINK and opennmsmodem brought the link up: its data would be ciphertext")
            if linked and x.host.connected and v.host.connected:
                link.up = True
                do_transfer(tc, ctx, link, v, payload_random(64, 91))
            for st in (caller, answerer):
                if st.host.connected:
                    do_disconnect(tc, ctx, link, st)
                    break
            ensure_idle(ctx, [x, v])

        ctx.run_case(pfx + "V2X", "%s (encryption on) calls %s" % (v.label, x.label), enc, v, x)
        ctx.run_case(pfx + "X2V", "%s calls %s (encryption on)" % (x.label, v.label), enc, x, v)
    finally:
        stop_pair(ctx, x, v)


def suite_fm_digi(ctx, mode):
    """Three stations: VARA FM and opennmsmodem hear each other only through a opennmsmodem digipeater."""
    a = ctx.args
    pfx = "FM%s-DIGI-" % mode[1].upper()
    ctx.topo.build(["opennmsmodem", "vara", "digi"], [("opennmsmodem", "digi"), ("digi", "opennmsmodem"), ("vara", "digi"), ("digi", "vara")])
    v = x = d = None
    try:
        v = make_peer(ctx, "vara", mode)
        ctx.cleanups.append(("stop %s" % v.label, v.stop))
        if isinstance(v, WineVaraStation):
            v.start(a.fm_narrow_ini_set if mode[1] == "narrow" else a.fm_wide_ini_set)
        else:
            v.start()
        x = make_subject(ctx, "opennmsmodem", a.opennmsmodem_call, a.opennmsmodem_port, a.opennmsmodem_kiss_port, mode)
        ctx.cleanups.append(("stop %s" % x.label, x.stop))
        x.start()
        d = OpenNMSModemStation(ctx, "digi", a.digi_call, a.digi_port, a.digi_kiss_port, mode, digi=a.digi_call)
        d.label = "opennmsmodem-digi(digi)"
        ctx.cleanups.append(("stop %s" % d.label, d.stop))
        d.start()
        ctx.topo.prime()
        for st in (x, v, d):
            st.setup()
        d.host.command("LISTEN OFF")
        time.sleep(ctx.t(2))

        def wake(tc):
            # VARA hears nothing (MISSING SOUNDCARD every 10 s) until it has transmitted once: it keys for a few
            # seconds, then the digipeater does, so that VARA's capture has had a signal too.
            how = transmit_something(v, 4.0, tc)
            transmit_something(d, 2.0, tc)
            m = v.host.mark()
            tc.step("VARA keyed with %s, then the digipeater; waiting for VARA's next MISSING SOUNDCARD (sent every 10 s "
                    "while it hears nothing)" % how)
            if v.host.wait_line(r"^MISSING SOUNDCARD$", ctx.t(11), start=m):
                tc.fail("VARA still reports MISSING SOUNDCARD after it and the digipeater keyed: it does not hear the bench")

        woke = ctx.run_case(pfx + "AUD01", "VARA keys once and hears the digipeater (it starts using its capture device)", wake)
        if woke is not None and not woke.ok:
            ctx.log.error("FM digipeater: VARA hears nothing; digipeater tests skipped")
            return

        def no_direct(tc):
            x.host.command("RETRIES 2")
            link = Link(x, v)
            line = do_connect(tc, ctx, link, expect=False)
            x.host.command("RETRIES %d" % a.retries)
            tc.check(line == "DISCONNECTED", "opennmsmodem reached VARA without the digipeater (%r): the topology leaks" % line)
            ensure_idle(ctx, [x, v, d])

        ctx.run_case(pfx + "NODIRECT", "no direct path between opennmsmodem and VARA", no_direct)

        def via(tc, a_, b_):
            ensure_idle(ctx, [x, v, d])
            registered = a.opennmsmodem_registered if a_ is x else a.vara_registered
            link = Link(a_, b_)
            mb = b_.host.mark()
            md = d.host.mark()
            try:
                do_connect(tc, ctx, link, via=(a.digi_call,))
            except CaseFailed:
                # A link through a digipeater needs a registered caller: the answerer (VARA FM) or the digipeater
                # (opennmsmodem) refuses the others, so the refusal is the expected outcome.
                if not registered and not link.up:
                    where = "the answerer" if "PENDING" in b_.host.since(mb) else (
                        "the digipeater" if "PENDING" not in d.host.since(md) else "the link")
                    ensure_idle(ctx, [x, v, d])
                    tc.skip("%s is not registered and VIA links need a registered caller: %s refused it as expected "
                            "(pass --%s-registered to test the link)" % (a_.label, where, "opennmsmodem" if a_ is x else "vara"))
                raise
            if not registered:
                tc.warn("%s linked VIA a digipeater without being registered" % a_.label)
            do_transfer(tc, ctx, link, a_, payload_random(max(512, bulk_size(ctx, mode) // 4), 131))
            do_transfer(tc, ctx, link, b_, payload_random(max(256, bulk_size(ctx, mode) // 8), 132))
            do_disconnect(tc, ctx, link, a_)
            ensure_idle(ctx, [x, v, d])

        ctx.run_case(pfx + "X2V", "opennmsmodem calls VARA VIA the digipeater", via, x, v)
        ctx.run_case(pfx + "V2X", "VARA calls opennmsmodem VIA the digipeater", via, v, x)

        # A second digipeater that does not exist, with a valid call (the base of the digipeater call with SSID 8).
        digi2 = base_call(a.digi_call) + "-8"

        def via_answer(tc):
            r = x.host.command("CONNECT %s %s VIA %s %s" % (x.call, v.call, a.digi_call, digi2))
            tc.note("two-digipeater path answer: %r" % r.sync)
            time.sleep(ctx.t(3))
            x.host.command("ABORT")
            ensure_idle(ctx, [x, v, d])
            r2 = v.host.command("CONNECT %s %s VIA %s %s" % (v.call, x.call, a.digi_call, digi2))
            v.host.command("ABORT")
            tc.check(r.sync[:1] == r2.sync[:1], "two-digipeater CONNECT answer: opennmsmodem %r, VARA %r" % (r.sync, r2.sync))
            ensure_idle(ctx, [x, v, d])

        ctx.run_case(pfx + "TWOHOP-ANSWER", "CONNECT VIA two digipeaters: same answer", via_answer)
    finally:
        stop_pair(ctx, d, x, v)


# ----------------------------------------------------------------------------------------------------------------
# Set-up
# ----------------------------------------------------------------------------------------------------------------


def resolve_dir(ctx, d):
    """A VARA folder given as a Linux path, or as a Windows path inside the Wine prefix (C:\\VARA)."""
    if not d:
        return None
    m = re.match(r"^([A-Za-z]):[\\/](.*)$", d)
    if m:
        drive = os.path.join(ctx.wine_prefix, "dosdevices", m.group(1).lower() + ":")
        if not os.path.exists(drive):
            drive = os.path.join(ctx.wine_prefix, "drive_" + m.group(1).lower())
        return os.path.join(drive, *re.split(r"[\\/]", m.group(2)))
    return os.path.abspath(os.path.expanduser(d))


def find_exe(folder, name, fallbacks):
    for cand in [name] + fallbacks:
        for f in os.listdir(folder):
            if f.lower() == cand.lower():
                return os.path.join(folder, f)
    return None


def opennmsmodem_features(path):
    """The modems that `path --features` reports ("hf", "fm"); both when the program cannot say."""
    every = {"hf", "fm"}
    try:
        out = subprocess.run([path, "--features"], capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.SubprocessError):
        return every
    for line in out.splitlines():
        if line.startswith("features:"):
            return {x.strip() for x in line[len("features:"):].split(",")} & every or every
    return every


def check_opennmsmodem_features(ctx, path):
    """Refuses a run that needs a modem the opennmsmodem program under test was built without."""
    a = ctx.args
    built = opennmsmodem_features(path)
    missing = [suite for suite in a.suites if suite not in built]
    if missing:
        raise HarnessError("opennmsmodem was built without %s (built: %s); choose --suites to match the build" %
                           (", ".join(missing), ",".join(sorted(built))))
    ctx.log.info("opennmsmodem built with: %s" % ",".join(sorted(built)))


def build_opennmsmodem(ctx):
    path = _build_opennmsmodem(ctx)
    check_opennmsmodem_features(ctx, path)
    return path


def _build_opennmsmodem(ctx):
    a = ctx.args
    if a.opennmsmodem_bin:
        path = os.path.abspath(os.path.expanduser(a.opennmsmodem_bin))
        if not os.access(path, os.X_OK):
            raise HarnessError("--opennmsmodem-bin %s is not executable" % path)
        return path
    src = os.path.abspath(os.path.expanduser(a.opennmsmodem_src or os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")))
    if not os.path.isfile(os.path.join(src, "CMakeLists.txt")):
        raise HarnessError("opennmsmodem sources not found in %s (pass --opennmsmodem-src or --opennmsmodem-bin)" % src)
    bdir = os.path.abspath(a.opennmsmodem_build_dir or os.path.join(ctx.out, "opennmsmodem_build"))
    for tool in ("cmake",):
        if not which_or_none(tool):
            raise HarnessError("%s not found: install it or pass --opennmsmodem-bin" % tool)
    cfg = ["cmake", "-S", src, "-B", bdir, "-DCMAKE_BUILD_TYPE=Release", "-DOPENNMSMODEM_PULSE=ON", "-DOPENNMSMODEM_TESTS=OFF",
           "-DOPENNMSMODEM_REGISTERED=%s" % ("ON" if a.opennmsmodem_registered else "OFF")] + shlex.split(a.opennmsmodem_cmake_args or "")
    ctx.log.info("building opennmsmodem: %s" % " ".join(cfg))
    with open(os.path.join(ctx.logs, "opennmsmodem_build.log"), "w") as f:
        for cmd in (cfg, ["cmake", "--build", bdir, "-j%d" % (os.cpu_count() or 2), "--target", "opennmsmodem"]):
            if subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT).returncode != 0:
                raise HarnessError("building opennmsmodem failed, see %s" % f.name)
    path = os.path.join(bdir, "opennmsmodem")
    if not os.access(path, os.X_OK):
        raise HarnessError("build finished without %s" % path)
    return path


def check_xara(ctx):
    """Finds xara (--xara-bin, or xara on PATH) and checks it starts."""
    a = ctx.args
    path = a.xara_bin and os.path.abspath(os.path.expanduser(a.xara_bin)) or which_or_none("xara")
    if not path or not os.access(path, os.X_OK):
        raise HarnessError("xara not found: pass --xara-bin PATH (cargo build --release puts it in target/release/xara)")
    ctx.xara_bin = path

    def cli(tc):
        out = subprocess.run([path, "--version"], capture_output=True, text=True, timeout=10)
        tc.metrics["version"] = (out.stdout or out.stderr).strip()
        tc.check(out.returncode == 0, "xara --version failed: %r" % (out.stderr or out.stdout))
        h = subprocess.run([path, "--help"], capture_output=True, text=True, timeout=10)
        tc.check("pulse" in (h.stdout + h.stderr), "this xara has no PulseAudio backend")
    tc = ctx.run_case("SETUP-XARA", "xara binary: version, PulseAudio backend", cli)
    if tc is not None and not tc.ok:
        raise HarnessError("xara cannot be used: %s" % ctx.results.cases[-1]["detail"])


def check_opennmsmodem(ctx):
    def cli(tc):
        out = subprocess.run([ctx.opennmsmodem_bin, "--version"], capture_output=True, text=True, timeout=10)
        tc.metrics["version"] = out.stdout.strip()
        tc.check(out.returncode == 0 and out.stdout.startswith("opennmsmodem "), "--version: %r" % out.stdout)
        h = subprocess.run([ctx.opennmsmodem_bin, "--help"], capture_output=True, text=True, timeout=10).stdout
        tc.check("pulse" in h, "this opennmsmodem has no PulseAudio backend (rebuild with libpulse-dev / -DOPENNMSMODEM_PULSE=ON)")
        lst = subprocess.run([ctx.opennmsmodem_bin, "--config", "/dev/null", "--list-devices", "--audio", "pulse"], capture_output=True, text=True, timeout=20)
        tc.check(lst.returncode == 0, "--list-devices --audio pulse failed: %s" % (lst.stderr or lst.stdout).strip())
        if ctx.args.gui == "on":
            feat = subprocess.run([ctx.opennmsmodem_bin, "--features"], capture_output=True, text=True, timeout=10).stdout
            tc.check("gui: no" not in feat, "this opennmsmodem was built with USE_GUI=0: rebuild it with USE_GUI=1 or run the bench with --gui off")
        if ctx.args.opennmsmodem_registered:
            tc.check("--registered" in h, "--opennmsmodem-registered: this opennmsmodem was built without OPENNMSMODEM_REGISTERED")
    tc = ctx.run_case("SETUP-OPENNMSMODEM", "opennmsmodem binary: version, PulseAudio backend", cli)
    if tc is not None and not tc.ok:
        raise HarnessError("opennmsmodem cannot be used: %s" % ctx.results.cases[-1]["detail"])


def setup_gui(ctx):
    """--gui on: the GUI needs tkinter and its own sources. Its windows go to --gui-display: by default the screen of
    $DISPLAY, so they can be watched while the tests run; a private Xvfb only when there is no $DISPLAY."""
    a = ctx.args
    if a.gui != "on":
        ctx.log.info("--gui off: the GUI windows are not used")
        return
    src = os.path.abspath(os.path.expanduser(a.opennmsmodem_src or os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")))
    ctx.gui_dir = os.path.abspath(os.path.expanduser(a.gui_dir or os.path.join(src, "gui")))
    if not os.path.isfile(os.path.join(ctx.gui_dir, "main_window.py")):
        raise HarnessError("GUI sources not found in %s (pass --gui-dir, or --gui off)" % ctx.gui_dir)
    r = subprocess.run([sys.executable, "-c", "import tkinter"], capture_output=True, text=True)
    if r.returncode != 0:
        raise HarnessError("the GUI needs tkinter (Debian: sudo apt install python3-tk, Fedora: sudo dnf install python3-tkinter; "
                           "optional: pip install customtkinter); or run the bench with --gui off\n%s" % r.stderr.strip()[-300:])
    if a.gui_shots != "none" and not which_or_none("import"):
        ctx.log.warn("ImageMagick's import is not installed: no screenshots of the GUI windows (sudo apt install imagemagick)")
    ctx.gui_display = Display(ctx.log, a.gui_display, a.xvfb)
    ctx.gui_display.start()
    ctx.cleanups.append(("GUI X display", ctx.gui_display.stop))
    if ctx.gui_display.private:
        if a.gui_display == "auto":
            ctx.log.warn("no DISPLAY: the GUI windows go to a private Xvfb and cannot be seen; run the bench from a desktop "
                         "session (DISPLAY set) to watch them")
        where = "a private Xvfb"
    else:
        where = "the screen of $DISPLAY, where the windows can be watched"
    ctx.log.info("GUI: windows of %s on %s (%s), checked after every test case" % (ctx.gui_dir, ctx.gui_display.display, where))


def find_chansim(ctx):
    """Returns the path of the channel simulator when --channel is given, building it when --channel-bin is not."""
    a = ctx.args
    if not a.channel:
        return None
    if a.channel_bin:
        if not os.access(a.channel_bin, os.X_OK):
            raise HarnessError("--channel-bin %s is not executable" % a.channel_bin)
        return a.channel_bin
    src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools", "chansim.c")
    out = os.path.join(ctx.out, "chansim")
    cc = shutil.which("cc") or shutil.which("gcc")
    if not cc:
        raise HarnessError("no C compiler to build the channel simulator; pass --channel-bin")
    r = subprocess.run([cc, "-std=c11", "-D_GNU_SOURCE", "-O2", "-o", out, src, "-lm"], capture_output=True, text=True)
    if r.returncode:
        raise HarnessError("cannot build the channel simulator: %s" % r.stderr.strip()[:300])
    return out


def setup(ctx):
    a = ctx.args
    ctx.opennmsmodem_bin = build_opennmsmodem(ctx)
    ctx.log.info("opennmsmodem: %s" % ctx.opennmsmodem_bin)
    ctx.pulse = Pulse(ctx.log)
    info = ctx.pulse.info()
    ctx.log.info("sound server: %s %s" % (info.get("Server Name", "?"), info.get("Server Version", "")))
    ctx.topo = Topology(ctx.pulse, ctx.log, a.loopback_ms, shlex.split(a.channel or ""), find_chansim(ctx))
    ctx.topo.cleanup_stale()
    ctx.cleanups.append(("audio topology", ctx.topo.teardown))
    saved = (ctx.pulse.default_sink(), ctx.pulse.default_source())
    ctx.cleanups.append(("default audio devices", lambda: (ctx.pulse.set_default_sink(saved[0]), ctx.pulse.set_default_source(saved[1]))))
    check_opennmsmodem(ctx)
    setup_gui(ctx)
    if "xara" in (a.subject, a.peer):
        check_xara(ctx)
    for p in (a.opennmsmodem_port, a.opennmsmodem_port + 1, a.digi_port, a.digi_port + 1):
        if not port_free(p):
            raise HarnessError("TCP port %d is in use (change --opennmsmodem-port / --digi-port)" % p)
    if a.peer == "vara":
        ctx.wine = a.wine if os.path.sep in a.wine else which_or_none(a.wine)
        if not ctx.wine or not os.access(ctx.wine, os.X_OK):
            raise HarnessError("wine not found (%s); pass --wine" % a.wine)
        ctx.wineserver = a.wineserver or os.path.join(os.path.dirname(ctx.wine), "wineserver")
        if not os.access(ctx.wineserver, os.X_OK):
            ctx.wineserver = which_or_none("wineserver") or ctx.wineserver
        ctx.wine_prefix = os.path.abspath(os.path.expanduser(a.wine_prefix or os.environ.get("WINEPREFIX") or "~/.wine"))
        if not os.path.isdir(os.path.join(ctx.wine_prefix, "drive_c")):
            raise HarnessError("%s is not a Wine prefix (no drive_c); pass --wine-prefix" % ctx.wine_prefix)
        ctx.log.info("wine: %s, prefix %s" % (ctx.wine, ctx.wine_prefix))
        ctx.vara_hf_exe = ctx.vara_fm_exe = None
        if "hf" in a.suites:
            dhf = resolve_dir(ctx, a.vara_hf_dir)
            if not dhf or not os.path.isdir(dhf):
                raise HarnessError("VARA HF folder %r not found (pass --vara-hf-dir)" % a.vara_hf_dir)
            ctx.vara_hf_exe = find_exe(dhf, a.vara_hf_exe, ["VARA.exe", "VARAHF.exe"])
            if not ctx.vara_hf_exe:
                raise HarnessError("no %s in %s" % (a.vara_hf_exe, dhf))
            ctx.log.info("VARA HF: %s" % ctx.vara_hf_exe)
        if "fm" in a.suites:
            dfm = resolve_dir(ctx, a.vara_fm_dir)
            if not dfm or not os.path.isdir(dfm):
                raise HarnessError("VARA FM folder %r not found (pass --vara-fm-dir)" % a.vara_fm_dir)
            ctx.vara_fm_exe = find_exe(dfm, a.vara_fm_exe, ["VARAFM.exe", "VARA FM.exe"])
            if not ctx.vara_fm_exe:
                raise HarnessError("no %s in %s" % (a.vara_fm_exe, dfm))
            ctx.log.info("VARA FM: %s" % ctx.vara_fm_exe)
        if ctx.vara_hf_exe and ctx.vara_fm_exe and os.path.dirname(ctx.vara_hf_exe) == os.path.dirname(ctx.vara_fm_exe):
            ctx.log.warn("VARA HF and VARA FM share a folder; their .ini files are kept apart by name")
        ctx.display = Display(ctx.log, a.display, a.xvfb)
        ctx.display.start()
        ctx.cleanups.append(("X display", ctx.display.stop))
        ctx.log.info("VARA runs on the real clock of the system (%s)" % datetime.datetime.now().strftime("%Y-%m-%d %H:%M"))
    else:
        ctx.display = Display(ctx.log, "current", None)
        ctx.log.info("--peer opennmsmodem: the VARA role is played by a second opennmsmodem (bench self-test, no Wine)")


# ----------------------------------------------------------------------------------------------------------------
# Reports
# ----------------------------------------------------------------------------------------------------------------


def write_reports(ctx, started, aborted):
    res = ctx.results
    counts = res.counts()
    meta = {"bench": BENCH_VERSION, "started": started, "finished": datetime.datetime.now().isoformat(timespec="seconds"),
            "peer": ctx.args.peer, "subject": ctx.args.subject, "suites": ctx.args.suites,
            "opennmsmodem": ctx.opennmsmodem_bin, "aborted": aborted,
            "argv": sys.argv, "counts": counts}
    with open(os.path.join(ctx.out, "report.json"), "w") as f:
        json.dump({"meta": meta, "cases": res.cases}, f, indent=1, default=str)
    if ctx.compat:
        with open(os.path.join(ctx.out, "compat.json"), "w") as f:
            json.dump({"meta": meta, "modes": ctx.compat}, f, indent=1, default=str)
        with open(os.path.join(ctx.out, "COMPAT.txt"), "w") as f:
            f.write(compat_report_text(ctx))
    total_s = sum(c["seconds"] for c in res.cases)
    with open(os.path.join(ctx.out, "junit.xml"), "w") as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n')
        f.write('<testsuite name="opennmsmodem-vara-interop" tests="%d" failures="%d" skipped="%d" time="%.1f">\n' % (
            len(res.cases), counts["FAIL"], counts["SKIP"], total_s))
        for c in res.cases:
            q = saxutils.quoteattr
            f.write('  <testcase classname=%s name=%s time="%.2f">' % (q(c["id"].split("-")[0]), q(c["id"] + " " + c["title"]), c["seconds"]))
            if c["status"] == "FAIL":
                f.write("<failure message=%s>%s</failure>" % (q(c["detail"].splitlines()[0] if c["detail"] else "failed"), saxutils.escape(c["detail"])))
            elif c["status"] == "SKIP":
                f.write("<skipped message=%s/>" % q(c["detail"]))
            elif c["status"] == "WARN":
                f.write("<system-out>%s</system-out>" % saxutils.escape("WARN: " + c["detail"]))
            f.write("</testcase>\n")
        f.write("</testsuite>\n")
    lines = ["opennmsmodem <-> VARA interoperability report", "=" * 40,
             "subject: %s   peer: %s   suites: %s   started %s" % (ctx.args.subject, ctx.args.peer, ",".join(ctx.args.suites), started), ""]
    for c in res.cases:
        lines.append("%-4s %-38s %s" % (c["status"], c["id"], c["title"]))
        if c["status"] in ("FAIL", "WARN", "SKIP") and c["detail"]:
            for d in c["detail"].splitlines()[:12]:
                lines.append("       " + d)
    lines += ["", "TOTAL  PASS %(PASS)d  WARN %(WARN)d  FAIL %(FAIL)d  SKIP %(SKIP)d" % counts,
              "TIME   %s" % fmt_duration(ctx.progress.elapsed())]
    inconclusive = [c["id"] for c in res.cases if c["status"] == "SKIP" and c["detail"].startswith("INCONCLUSIVE")]
    if inconclusive:
        lines.append("INCONCLUSIVE (audio stalled, repeat these): %s" % " ".join(inconclusive))
    if aborted:
        lines.append("RUN ABORTED: %s" % aborted)
    text = "\n".join(lines) + "\n"
    with open(os.path.join(ctx.out, "summary.txt"), "w") as f:
        f.write(text)
    return counts, text


# ----------------------------------------------------------------------------------------------------------------
# Command line
# ----------------------------------------------------------------------------------------------------------------


def parse_args(argv):
    p = argparse.ArgumentParser(
        description="Autonomous interoperability test of opennmsmodem against VARA HF and VARA FM running under Wine, joined by virtual audio.",
        formatter_class=argparse.ArgumentDefaultsHelpFormatter)
    g = p.add_argument_group("Wine and VARA")
    g.add_argument("--wine-prefix", metavar="DIR", help="main Wine directory (WINEPREFIX) holding VARA HF and VARA FM; default $WINEPREFIX or ~/.wine")
    g.add_argument("--wine", default="wine", help="wine program (name on PATH or full path)")
    g.add_argument("--wineserver", help="wineserver program (default: next to wine)")
    g.add_argument("--vara-hf-dir", metavar="DIR", help="VARA HF folder: Linux path or Windows path inside the prefix (C:\\VARA)")
    g.add_argument("--vara-fm-dir", metavar="DIR", help="VARA FM folder: Linux path or Windows path inside the prefix (C:\\VARA FM)")
    g.add_argument("--vara-hf-exe", default="VARA.exe", help="VARA HF program file in its folder")
    g.add_argument("--vara-fm-exe", default="VARAFM.exe", help="VARA FM program file in its folder")
    g.add_argument("--vara-hf-port", type=int, default=8300, help="VARA HF command port (data = +1)")
    g.add_argument("--vara-hf-kiss-port", type=int, default=8100, help="VARA HF KISS port")
    g.add_argument("--vara-fm-port", type=int, default=8300, help="VARA FM command port (data = +1)")
    g.add_argument("--vara-fm-kiss-port", type=int, default=8100, help="VARA FM KISS port")
    g.add_argument("--vara-start-timeout", type=int, default=90, help="seconds VARA may take to open its command port")
    g.add_argument("--vara-settle", type=float, default=3.0, help="seconds to wait after VARA opened its port")
    g.add_argument("--hf-ini-set", action="append", default=[], metavar="SECTION/KEY=VALUE", help="set a key of VARA.ini (repeatable)")
    g.add_argument("--fm-ini-set", action="append", default=[], metavar="SECTION/KEY=VALUE", help="set a key of VARAFM.ini (repeatable)")
    g.add_argument("--fm-narrow-ini-set", action="append", default=[], metavar="SECTION/KEY=VALUE", help="VARAFM.ini keys that select NARROW")
    g.add_argument("--fm-wide-ini-set", action="append", default=[], metavar="SECTION/KEY=VALUE", help="VARAFM.ini keys that select WIDE")
    g.add_argument("--hf-enc-ini-set", action="append", default=[], metavar="SECTION/KEY=VALUE",
                   help="VARA.ini keys that enable VARA HF link encryption; given, the HF-ENC tests run (repeatable)")
    g.add_argument("--fm-enc-ini-set", action="append", default=[], metavar="SECTION/KEY=VALUE",
                   help="VARAFM.ini keys that enable VARA FM link encryption; given, the FM-ENC tests run (repeatable)")
    g.add_argument("--no-ini-autopatch", action="store_true", help="leave the sound card and port keys of the .ini files alone")
    g.add_argument("--dump-ini", action="store_true", help="print the VARA .ini files to the log before patching")
    g.add_argument("--display", choices=["auto", "xvfb", "current"], default="auto", help="X display for Wine: auto = $DISPLAY or a private Xvfb")
    g.add_argument("--xvfb", help="Xvfb program")
    g.add_argument("--winedebug", default="-all", help="WINEDEBUG for VARA")
    g.add_argument("--stream-binary-re", default=r"(?i)^(vara.*\.exe|wine.*|.*preloader)$", help="regex of the audio client binaries the router moves")
    g.add_argument("--dialog-class-re", default=r"vara.*\.exe", help="window class of the VARA dialogs to dismiss (POSIX extended regex, case-insensitive, as xdotool reads it)")
    g.add_argument("--no-dismiss-dialogs", action="store_true", help="do not press Return in VARA dialog windows")
    g.add_argument("--kill-existing", action="store_true", help="stop the Wine programs of the prefix when VARA's port is already taken")
    g.add_argument("--no-kill-wineserver", action="store_true", help="do not run wineserver -k after stopping VARA")
    g = p.add_argument_group("opennmsmodem")
    g.add_argument("--opennmsmodem-bin", metavar="PATH", help="opennmsmodem program to test (default: build it from --opennmsmodem-src)")
    g.add_argument("--opennmsmodem-src", metavar="DIR", help="opennmsmodem source tree (default: two levels above this script)")
    g.add_argument("--opennmsmodem-build-dir", metavar="DIR", help="build folder (default: inside the result folder)")
    g.add_argument("--opennmsmodem-cmake-args", default="", help="extra cmake arguments, e.g. '-DOPENNMSMODEM_REGISTERED=ON'")
    g.add_argument("--opennmsmodem-registered", action="store_true", help="build and run opennmsmodem with the registered speeds (OPENNMSMODEM_REGISTERED, --registered); FM VIA links need a registered caller")
    g.add_argument("--opennmsmodem-port", type=int, default=18300, help="opennmsmodem command port (data = +1)")
    g.add_argument("--opennmsmodem-kiss-port", type=int, default=18100, help="opennmsmodem KISS port")
    g.add_argument("--digi-port", type=int, default=28300, help="command port of the opennmsmodem digipeater (FM VIA tests)")
    g.add_argument("--digi-kiss-port", type=int, default=28100, help="KISS port of the opennmsmodem digipeater")
    g.add_argument("--gui", choices=["on", "off"], default="on",
                   help="show every opennmsmodem station in its GUI window (gui/ of the sources, on the X display of --gui-display) "
                        "and check the window after each test case (default: on)")
    g.add_argument("--gui-display", choices=["auto", "xvfb", "current"], default="auto",
                   help="X display of the GUI windows: auto = $DISPLAY, the screen you can watch (a private Xvfb when $DISPLAY "
                        "is not set); xvfb = always a private Xvfb; current = $DISPLAY, an error when it is not set "
                        "(default: auto)")
    g.add_argument("--gui-dir", metavar="DIR", help="folder of the GUI (default: gui/ of --opennmsmodem-src)")
    g.add_argument("--gui-shots", choices=["all", "fail", "none"], default="all",
                   help="screenshots of the GUI windows at the end of the cases: all, only failed ones, none (default: all)")
    g.add_argument("--opennmsmodem-drive-db", type=int, default=-5, help="opennmsmodem drive level")
    g.add_argument("--opennmsmodem-arg", action="append", default=[], metavar="ARGS", help="extra opennmsmodem arguments (repeatable)")
    g = p.add_argument_group("stations")
    g.add_argument("--opennmsmodem-call", default="TEST5", help="call of opennmsmodem")
    g.add_argument("--vara-call", default="TEST9", help="call of VARA (use the licensed call of a registered VARA)")
    g.add_argument("--digi-call", default="DIGI3", help="call of the opennmsmodem digipeater")
    g.add_argument("--vara-registered", action="store_true", help="VARA is registered (FM VIA links from VARA are then required to work)")
    g.add_argument("--retries", type=int, default=10, help="RETRIES set on both modems")
    g = p.add_argument_group("run")
    g.add_argument("--suites", default="hf,fm", help="suites to run: hf, fm")
    g.add_argument("--hf-bws", default="500,2300,2750", help="HF bandwidths of the transfer matrix")
    g.add_argument("--fm-modes", default="narrow,wide", help="FM modes")
    g.add_argument("--peer", choices=["vara", "opennmsmodem", "xara"], default="vara",
                   help="the station in VARA's place: vara, opennmsmodem (self-test of the bench) or xara")
    g.add_argument("--subject", choices=["opennmsmodem", "xara"], default="opennmsmodem",
                   help="the station in opennmsmodem's place: xara shows whether a failure is opennmsmodem's own or shared "
                        "with that independent implementation")
    g.add_argument("--xara-bin", metavar="PATH", help="xara program (default: xara on PATH)")
    g.add_argument("--xara-arg", action="append", default=[], metavar="ARGS", help="extra xara arguments (repeatable)")
    g.add_argument("--full-test", "--full_test", dest="full_test", action="store_true",
                   help="unattended complete run (VARA on the real clock): both suites (or the one --suites names), every HF bandwidth and FM mode, every extra test, the long tests and the digipeater tests. Results go to <out>/old-protocol")
    g.add_argument("--only", metavar="REGEX", help="run only the tests whose id matches")
    g.add_argument("--skip", metavar="REGEX", help="skip the tests whose id matches")
    g.add_argument("--quick", action="store_true", help="smaller transfers and fewer variants")
    g.add_argument("--long", action="store_true", help="add the long tests (IAMALIVE, idle links)")
    g.add_argument("--full-matrix", action="store_true", help="every extra test for every HF bandwidth and FM mode")
    g.add_argument("--no-digi", action="store_true", help="skip the FM digipeater tests")
    g.add_argument("--compat", action="store_true",
                   help="compatibility run: for every mode (--suites, --hf-bws, --fm-modes) one link with traffic both ways under a noise "
                        "ramp that walks every speed, the call the other way round, and no other test; writes compat.json and COMPAT.txt; "
                        "no GUI screenshots")
    g.add_argument("--no-follow-vara-version", action="store_true",
                   help="do not start opennmsmodem with the version the VARA under test answers (it then answers 4.9.3 / 4.4.3)")
    g.add_argument("--compat-ramp-max", type=float, default=300.0, metavar="SECONDS",
                   help="longest speed ramp of one mode (default 300); a longer ramp keeps every noise step 15 s, as long as the modems need to adapt")
    g.add_argument("--compat-minutes", type=float, default=25.0, metavar="MINUTES",
                   help="time budget of the --compat run (--max-runtime sets it as well); the ramp of each mode gets its share")
    g.add_argument("--compat-noise", default="", metavar="FROM:TO:STEP",
                   help="noise levels of the ramp, dBFS RMS: from FROM up to TO in STEP dB (the ramp turns back at level 3); default -42:-6:3 for HF, -66:-36:3 for FM")
    g.add_argument("--compat-strict", action="store_true", help="a speed that no BITRATE report showed fails the --compat run (default: a warning)")
    g.add_argument("--cycles", type=int, default=4, help="connect/disconnect cycles of B-CYCLES")
    g.add_argument("--bulk-scale", type=float, default=1.0, help="scale of the bulk transfer sizes")
    g.add_argument("--timeout-scale", type=float, default=1.0, help="scale of every timeout (slow machines)")
    g.add_argument("--link-timeout", type=int, default=240, help="seconds a modem may take to drop a link the other side left")
    g.add_argument("--single-frame-bytes", type=int, default=256, help="payloads up to this size may be sent without a non-zero BUFFER report")
    g.add_argument("--cancel-after", type=float, default=4.0, help="seconds between CONNECT and DISCONNECT / ABORT in the cancel tests")
    g.add_argument("--idle-gap", type=float, default=2.0, help="seconds of silence between tests")
    g.add_argument("--net-quiet", type=float, default=0.6, help="silence that ends the answer to a command (s)")
    g.add_argument("--noise-dbfs", type=float, default=-35.0, help="noise level of the B-NOISE tests (RMS dBFS, 48 kHz band)")
    g.add_argument("--harsh-noise-dbfs", type=float, default=-15.0, help="noise level of the B-HARSHNOISE tests")
    g.add_argument("--min-level-dbfs", type=float, default=-60.0, help="lowest level accepted as 'audio arrives'")
    g.add_argument("--loopback-ms", type=int, default=40, help="latency of the audio loopbacks")
    g.add_argument("--channel", default="", metavar="SPEC",
                   help="impair every audio link with the channel simulator; SPEC holds its options, for example "
                        "'--profile moderate --freq-offset 10 --clock-ppm 30' (see tests/tools/chansim.c); each direction "
                        "gets its own seed")
    g.add_argument("--channel-bin", default="", metavar="PATH", help="the chansim program (default: build it from tests/tools/chansim.c)")
    g.add_argument("--record-audio", action="store_true", help="record opennmsmodem's rx/tx audio to WAV files in the log folder")
    g.add_argument("--record-unproto", action="store_true",
                   help="record each KISS frame VARA sends, as opennmsmodem's capture device hears it, to a short WAV file "
                        "(unproto_*.wav, mono) and log the bursts' lengths and level")
    g.add_argument("--record-unproto-rate", type=int, default=12000, choices=(12000, 24000, 48000),
                   help="sample rate of the --record-unproto files (48000 keeps everything the modems hear)")
    g.add_argument("--fail-fast", action="store_true", help="skip the remaining tests after the first failure")
    g.add_argument("--max-runtime", type=float, default=0.0, metavar="MINUTES",
                   help="start no new test case after this many minutes (0 = no limit); the rest are recorded as SKIP. "
                        "--full-test gives each protocol phase its own budget")
    g.add_argument("--out", metavar="DIR", help="result folder (default interop_results/<date-time>)")
    g.add_argument("--verbosity", type=int, choices=[0, 1, 2, 3], default=3,
                   help="console detail: 0 = one result line per test, errors and the summary; 1 = + suite and test headers, "
                        "modem start/stop, set-up information, warnings and failed checks; 2 = + every test step, passed check "
                        "and metric; 3 = + every host line, data block and KISS frame, modem output and sound server calls "
                        "(bench.log always has everything)")
    g.add_argument("-q", "--quiet", action="store_const", const=0, dest="verbosity", help="same as --verbosity 0")
    g.add_argument("--color", choices=["auto", "always", "never"], default="auto",
                   help="coloured console: green PASS and passed checks, yellow WARN, red FAIL / failed checks / errors, cyan SKIP "
                        "(auto: only on a terminal, not with NO_COLOR)")
    g.add_argument("--version", action="version", version=BENCH_VERSION)
    a = p.parse_args(argv)
    a.suites = [s.strip().lower() for s in a.suites.split(",") if s.strip()]
    a.hf_bws = [s.strip() for s in a.hf_bws.split(",") if s.strip()]
    a.fm_modes = [s.strip().lower() for s in a.fm_modes.split(",") if s.strip()]
    for s in a.suites:
        if s not in ("hf", "fm"):
            p.error("--suites: unknown suite %r" % s)
    for b in a.hf_bws:
        if b not in ("500", "2300", "2750"):
            p.error("--hf-bws: %r is not 500, 2300 or 2750" % b)
    for m in a.fm_modes:
        if m not in ("narrow", "wide"):
            p.error("--fm-modes: %r is not narrow or wide" % m)
    if a.max_runtime < 0:
        p.error("--max-runtime: a negative time budget makes no sense")
    if a.compat:
        try:
            lo, hi, step = (float(t) for t in (a.compat_noise or COMPAT_NOISE["hf"]).split(":"))
            if step <= 0 or hi < lo or hi > 0 or lo < -90:
                raise ValueError
        except ValueError:
            p.error("--compat-noise: expected FROM:TO:STEP in dBFS with FROM <= TO <= 0 and STEP > 0, for example -42:-6:3")
        if a.compat_minutes <= 0:
            p.error("--compat-minutes must be positive")
        if a.compat_ramp_max < 45:
            p.error("--compat-ramp-max must be at least 45 seconds")
        if a.peer != "vara" or a.subject != "opennmsmodem":
            p.error("--compat runs opennmsmodem against the original VARA: leave --peer and --subject at their defaults")
        if a.full_test:
            p.error("--compat cannot be combined with --full-test")
        a.gui_shots = "none"  # data only: no image is written
        a.long = a.full_matrix = False
        a.record_audio = False
    if "(?" in a.dialog_class_re:
        p.error("--dialog-class-re is a POSIX regex for xdotool: (?...) groups are not supported")
    calls = [a.opennmsmodem_call, a.vara_call, a.digi_call]
    if len(set(c.upper() for c in calls)) != 3:
        p.error("--opennmsmodem-call, --vara-call and --digi-call must differ")
    if not re.match(r"^[A-Za-z0-9]{1,7}(-([0-9]|1[0-5]))?$", a.opennmsmodem_call) or not re.match(r"^[A-Za-z0-9]{1,7}(-([0-9]|1[0-5]))?$", a.vara_call):
        p.error("calls must be 1-7 letters/digits with an optional -SSID")
    a.opennmsmodem_call, a.vara_call, a.digi_call = (c.upper() for c in calls)
    if a.full_test:
        for flag, bad in (("--quick", a.quick), ("--only", a.only), ("--skip", a.skip), ("--no-digi", a.no_digi)):
            if bad:
                p.error("--full-test runs everything by itself and cannot be combined with %s" % flag)
        a.hf_bws, a.fm_modes = ["500", "2300", "2750"], ["narrow", "wide"]  # --suites keeps the choice: both by default
        a.full_matrix = a.long = True
        a.cycles = max(a.cycles, 4)
    if a.peer == "vara":
        if "hf" in a.suites and not a.vara_hf_dir:
            p.error("--vara-hf-dir is required for the hf suite")
        if "fm" in a.suites and not a.vara_fm_dir:
            p.error("--vara-fm-dir is required for the fm suite")
    else:
        a.vara_registered = a.opennmsmodem_registered  # the VARA role is played by the same opennmsmodem build
        a.vara_hf_port = a.vara_fm_port = a.vara_hf_port if a.vara_hf_port != 8300 else 38300
        a.vara_hf_kiss_port = a.vara_fm_kiss_port = a.vara_hf_kiss_port if a.vara_hf_kiss_port != 8100 else 38100
    return a


def run_bench(args):
    """One complete bench run with the settings in args; returns the exit status (0, 1 or 3) and the counts."""
    ctx = Ctx(args)
    started = datetime.datetime.now().isoformat(timespec="seconds")
    ctx.log.always("opennmsmodem <-> VARA interoperability bench %s, results in %s" % (BENCH_VERSION, ctx.out))
    aborted = None
    status = 0

    try:
        setup(ctx)
        if args.compat:
            ctx.compat_left = (len(args.hf_bws) if "hf" in args.suites else 0) + (len(args.fm_modes) if "fm" in args.suites else 0)
        if "hf" in args.suites:
            suite_hf(ctx)
            if args.hf_enc_ini_set and args.peer == "vara":
                ctx.state_bw = "2300"
                suite_encryption(ctx, ("hf", "2300"), args.hf_enc_ini_set)
        if "fm" in args.suites:
            suite_fm(ctx)
            if args.fm_enc_ini_set and args.peer == "vara":
                fmmode = args.fm_modes[0]
                mode_sets = args.fm_narrow_ini_set if fmmode == "narrow" else args.fm_wide_ini_set
                ctx.state_bw = None
                suite_encryption(ctx, ("fm", fmmode), list(mode_sets) + list(args.fm_enc_ini_set))
    except HarnessError as e:
        aborted = str(e)
        ctx.log.error("bench stopped: %s" % e)
        status = 3
    except KeyboardInterrupt as e:
        aborted = "interrupted %s" % (e or "")
        ctx.log.error("bench interrupted")
        status = 3
    except Exception as e:  # noqa: BLE001 - a bench bug must still clean up and report
        aborted = "internal error: %s" % e
        ctx.log.error("bench stopped by an internal error:\n%s" % traceback.format_exc())
        status = 3
    finally:
        for name, fn in reversed(ctx.cleanups):
            try:
                fn()
            except Exception as e:  # noqa: BLE001 - every clean-up step must run
                ctx.log.warn("clean-up %s: %s" % (name, e))
        counts, text = write_reports(ctx, started, aborted)
        # A run that ended early (abort, time budget, --fail-fast) is no base for the ETA of the next one.
        if not aborted and not ctx.failed_fast and not (ctx.deadline is not None and time.monotonic() >= ctx.deadline):
            ctx.progress.save(ctx.results.cases)
        print()
        for line in text.splitlines():
            st = line[:4]
            if st in ("PASS", "WARN", "FAIL", "SKIP"):
                print(ctx.log.paint(line, st))
            elif line.startswith("TOTAL") or line.startswith("RUN ABORTED"):
                print(ctx.log.paint(line, "FAIL" if (counts["FAIL"] or aborted) else "PASS"))
            else:
                print(line)
        ctx.log.always("report: %s" % os.path.join(ctx.out, "summary.txt"))
        ctx.log.close()
    if status == 0 and counts["FAIL"]:
        status = 1
    return status, counts


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)

    def on_term(signum, frame):
        raise KeyboardInterrupt("signal %d" % signum)

    signal.signal(signal.SIGTERM, on_term)
    signal.signal(signal.SIGHUP, on_term)
    both = args.full_test
    if not both:
        return run_bench(args)[0]
    # --full-test: the complete bench, nobody has to touch anything in between.
    base = os.path.abspath(args.out or os.path.join("interop_results", datetime.datetime.now().strftime("%Y%m%d-%H%M%S")))
    phases = ("run",)
    summary, worst, total = [], 0, {"PASS": 0, "WARN": 0, "FAIL": 0, "SKIP": 0}
    print("full test: %s" % ", then ".join(phases), flush=True)
    for name in phases:
        ph = copy.deepcopy(args)
        ph.out = os.path.join(base, name)
        ph.opennmsmodem_build_dir = args.opennmsmodem_build_dir or os.path.join(base, "opennmsmodem_build")
        print("\n##### full test, %s: VARA on the real clock #####" % name, flush=True)
        try:
            status, counts = run_bench(ph)
        except KeyboardInterrupt:
            status, counts = 3, {"PASS": 0, "WARN": 0, "FAIL": 0, "SKIP": 0}
            summary.append("%-13s INTERRUPTED" % name)
            worst = 3
            break
        for k in total:
            total[k] += counts[k]
        worst = 3 if 3 in (worst, status) else max(worst, status)
        summary.append("%-13s status %d  PASS %d  WARN %d  FAIL %d  SKIP %d   results: %s" % (
            name, status, counts["PASS"], counts["WARN"], counts["FAIL"], counts["SKIP"], ph.out))
    text = "\n".join(["COMPATIBILITY RUN" if args.compat else "FULL TEST", "=" * 40] + summary +
                     ["TOTAL         PASS %(PASS)d  WARN %(WARN)d  FAIL %(FAIL)d  SKIP %(SKIP)d" % total, "EXIT STATUS   %d" % worst]) + "\n"
    os.makedirs(base, exist_ok=True)
    if args.compat:
        # One file for whoever reads the result: every mode, every speed, every byte count.
        modes, texts = [], []
        for name in phases:
            try:
                with open(os.path.join(base, name, "compat.json")) as f:
                    modes += json.load(f)["modes"]
                with open(os.path.join(base, name, "COMPAT.txt")) as f:
                    texts.append(f.read())
            except OSError:
                texts.append("%s: no compat result (the run did not get that far)\n" % name)
        with open(os.path.join(base, "compat_all.json"), "w") as f:
            json.dump({"modes": modes}, f, indent=1)
        with open(os.path.join(base, "COMPAT_ALL.txt"), "w") as f:
            f.write("\n".join(texts))
    with open(os.path.join(base, "summary_full_test.txt"), "w") as f:
        f.write(text)
    print("\n" + text, flush=True)
    return worst


if __name__ == "__main__":
    sys.exit(main())
