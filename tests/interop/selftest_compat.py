#!/usr/bin/env python3
"""selftest_compat.py - checks the logic of the --compat speed ramp without Wine, VARA or audio.

Two simulated stations adapt their level to a simulated channel (the level falls when the noise rises and climbs one to
four steps at a time when it falls). The ramp must walk the levels down and up, send data in both directions, compare it
byte for byte, and give a record the report can use. A corrupted byte and a dropped link must be found.

Run: python3 selftest_compat.py   (exit status 0 = all good)
"""

import os
import sys
import threading
import time
import types

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import opennmsmodem_vara_interop as B  # noqa: E402

NOW = [0.0]
LEVEL_BPS = [20 * (2 ** (i / 2.2)) for i in range(17)]


class FakeHost:
    def __init__(self, sim, role):
        self.sim, self.role = sim, role
        self.cond = threading.Condition()
        self.lines = []
        self.data = bytearray()
        self.sender = None
        self.connected = True
        self.queue = bytearray()

    def mark(self):
        return len(self.lines)

    def since(self, m):
        return [t for _, t in self.lines[m:]]

    def data_mark(self):
        return len(self.data)

    def wait_data(self, n, timeout, start):
        end = NOW[0] + timeout
        while len(self.data) - start < n and NOW[0] < end:
            self.sim.advance(0.5)
        return bytes(self.data[start:])

    def send_data(self, chunk):
        self.queue += chunk
        self.sender = None
        return None

    def put(self, text):
        self.lines.append((NOW[0], text))


class Sim:
    """Level of a station follows the channel; bytes cross at the bit rate of the level."""

    def __init__(self, corrupt=False, drop_at=None):
        self.noise = None
        self.level = 17
        self.x = FakeHost(self, "opennmsmodem")
        self.v = FakeHost(self, "vara")
        self.t_report = 0.0
        self.corrupt, self.drop_at, self.flipped = corrupt, drop_at, False

    def target(self):
        if self.noise is None:
            return 17
        return max(1, min(17, int(round(17 - (self.noise + 42) * 0.5))))

    def advance(self, dt):
        NOW[0] += dt
        tgt = self.target()
        if self.level > tgt:
            self.level -= 1
        elif self.level < tgt:
            self.level = min(tgt, self.level + 2)
        if self.drop_at is not None and self.noise is not None and self.noise >= self.drop_at:
            self.x.connected = self.v.connected = False
        bps = LEVEL_BPS[self.level - 1]
        for src, dst in ((self.x, self.v), (self.v, self.x)):
            n = min(len(src.queue), int(bps * dt / 8.0))
            if n and src.connected:
                chunk = bytes(src.queue[:n])
                del src.queue[:n]
                if self.corrupt and not self.flipped and len(dst.data) > 100:
                    chunk = bytes([chunk[0] ^ 1]) + chunk[1:]
                    self.flipped = True
                dst.data += chunk
        if NOW[0] - self.t_report >= 2.0:
            self.t_report = NOW[0]
            for st in (self.x, self.v):
                rate = int(LEVEL_BPS[self.level - 1])
                if st is self.x:
                    st.put("BITRATE (%d)  %d bps RX" % (self.level, rate))
                    st.put("BITRATE (%d)  %d bps TX" % (self.level, rate))
                else:
                    st.put("BITRATE (%d) %d bps" % (self.level, rate))
                st.put("SN %.1f" % (self.level - 4.0))
                if st is not self.x:
                    st.put("BUFFER %d" % len(st.queue))


class Tc:
    def __init__(self):
        self.failures, self.warnings, self.steps, self.metrics = [], [], [], {}

    def check(self, cond, msg):
        if not cond:
            self.failures.append(msg)

    def fail(self, msg):
        self.failures.append(msg)

    def warn(self, msg):
        self.warnings.append(msg)

    def step(self, msg):
        self.steps.append(msg)

    def note(self, msg):
        pass


class FakeInjector:
    sim = None

    def __init__(self, pulse, sink, dbfs, seed=0):
        self.dbfs = dbfs

    def start(self):
        FakeInjector.sim.noise = self.dbfs
        return self

    def stop(self):
        FakeInjector.sim.noise = None


def run(sim, budget=300.0, noise="-42:-6:3"):
    FakeInjector.sim = sim
    B.NoiseInjector = FakeInjector
    time.sleep = lambda dt: sim.advance(dt)
    time.monotonic = lambda: NOW[0]
    B.gui_counts = lambda st: {}
    args = types.SimpleNamespace(compat_noise=noise)
    ctx = types.SimpleNamespace(args=args, pulse=None, t=lambda s: s)
    x = types.SimpleNamespace(role="opennmsmodem", host=sim.x, label="opennmsmodem(opennmsmodem)", mode=("hf", "2300"), gui=None)
    v = types.SimpleNamespace(role="vara", host=sim.v, label="vara(vara)", mode=("hf", "2300"), gui=None)

    class L:
        caller, answerer = x, v

        def alive(self):
            return sim.x.connected and sim.v.connected

        def other(self, st):
            return v if st is x else x

    rec = {"bw": "2300", "steps": [], "bytes": {}, "levels": {st.role: {"rx": {}, "tx": {}, "any": {}} for st in (x, v)}}
    tc = Tc()
    B.speed_ramp(ctx, tc, L(), x, v, budget, rec)
    return rec, tc


def main():
    bad = 0

    def expect(cond, what):
        nonlocal bad
        print("%-4s %s" % ("ok" if cond else "FAIL", what))
        bad += 0 if cond else 1

    rec, tc = run(Sim())
    seen = set()
    for r in rec["levels"].values():
        for d in r.values():
            seen |= set(d)
    expect(not tc.failures, "clean run: no failure (%s)" % tc.failures[:2])
    expect(rec["intact"], "clean run: data intact both ways")
    expect(all(b["sent"] > 0 and b["received"] == b["sent"] for b in rec["bytes"].values()), "clean run: every byte sent arrived (%s)" % rec["bytes"])
    carried = rec["bytes"]["opennmsmodem"]["sent"]
    expect(carried < 120000, "a station that reports no BUFFER does not get an endless queue (%d bytes sent)" % carried)
    expect(min(seen) <= B.RAMP_FLOOR_LEVEL and 17 in seen, "the ramp reached the floor level and the highest level (%s)" % sorted(seen))
    expect(len(seen) >= 10, "most levels reported (%d of 17)" % len(seen))
    expect(any(s["phase"] == "down" for s in rec["steps"]) and any(s["phase"] == "up" for s in rec["steps"]), "down and up phases ran")
    expect([st["noise_dbfs"] for st in rec["steps"][:3]] == [None, -42.0, -39.0], "the ramp starts clean, then adds noise (%s)" % [st["noise_dbfs"] for st in rec["steps"][:3]])
    expect(rec["steps"][-1]["noise_dbfs"] is None, "the ramp ends without noise")
    expect(sorted(rec["levels"]["opennmsmodem"]["rx"]) and sorted(rec["levels"]["vara"]["any"]), "directional levels from opennmsmodem, plain from VARA")
    expect(B.bitrate_levels(["BITRATE (3)  45 bps RX", "BITRATE (4) 60 bps", "SN 1"]) == {"rx": {3: 45}, "tx": {}, "any": {4: 60}}, "BITRATE parser")
    expect(B.noise_schedule("-48:-15:3")[:3] == [None, -48.0, -45.0] and B.noise_schedule("-48:-15:3")[-1] == -15.0, "noise schedule")

    sim = Sim()
    sim.level = 1
    rec, tc = run(sim)
    expect(any(st["noise_dbfs"] is not None for st in rec["steps"]) and max(l for r in rec["levels"].values() for d in r.values() for l in d) == 17,
           "a link that starts at level 1 climbs first, then the ramp runs")

    rec, tc = run(Sim(corrupt=True))
    expect(any("differs" in f for f in tc.failures) and not rec["intact"], "a corrupted byte is found")

    rec, tc = run(Sim(drop_at=-30.0))
    expect(rec["link_alive_after_ramp"] is False and tc.warnings, "a dropped link is reported")
    expect(not any("differs" in f for f in tc.failures), "a dropped link does not make intact data fail")

    c = [bytes([i]) * 100 + bytes([i + 100]) * 30 for i in range(1, 6)]
    full = b"".join(c)
    exp, dropped = B.drop_discarded_chunks(c, c[0] + c[1] + c[3] + c[4], lambda i: i == 2)
    expect(dropped == len(c[2]) and exp == c[0] + c[1] + c[3] + c[4], "a whole chunk that VARA discarded in the middle is skipped")
    expect(B.vara_emptied_queue(["BUFFER 0", "BUFFER 40"]), "an empty first queue report is a discarded write")
    expect(not B.vara_emptied_queue(["BUFFER 40", "BUFFER 0"]), "a later empty report is not")
    expect(B.vara_emptied_queue(["PTT ON", "CONNECTED A B NARROW", "BUFFER 12"]), "a repeated CONNECTED empties the queue")
    expect(not B.vara_emptied_queue(["PTT ON"]), "no report is no evidence")
    exp, dropped = B.drop_discarded_chunks(c, c[0] + c[1] + c[3] + c[4], lambda i: False)
    expect(dropped == 0 and exp == full, "a missing chunk that VARA did not report as discarded stays a difference")
    exp, dropped = B.drop_discarded_chunks(c, c[0] + c[1][:10] + c[2][10:] + c[3], lambda i: True)
    expect(dropped == 0 and exp == full, "a partly lost chunk is never excused")
    exp, dropped = B.drop_discarded_chunks(c, c[0] + c[1] + c[2][:50], lambda i: True)
    expect(dropped == 0 and exp == full, "a stream that is only shorter (data in flight) is not a discard")
    exp, dropped = B.drop_discarded_chunks(c, c[0] + c[2] + c[4], lambda i: i in (1, 3))
    expect(dropped == len(c[1]) + len(c[3]) and exp == c[0] + c[2] + c[4], "two discarded chunks are skipped")

    print("selftest_compat: %s" % ("FAIL" if bad else "ok"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
