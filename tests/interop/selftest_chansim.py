#!/usr/bin/env python3
"""selftest_chansim.py - checks the channel simulator (tests/tools/chansim.c) without audio, Wine or VARA.

Run: python3 selftest_chansim.py CHANSIM_PROGRAM   (exit status 0 = all good)
"""
import array
import math
import subprocess
import sys

RATE = 48000
failures = []


def check(ok, what):
    print("%-4s %s" % ("ok" if ok else "FAIL", what))
    if not ok:
        failures.append(what)


def sine(hz, amp, seconds):
    n = int(RATE * seconds)
    a = array.array("h", (int(amp * math.sin(2 * math.pi * hz * i / RATE)) for i in range(n)))
    return a.tobytes()


def run(prog, data, *args):
    r = subprocess.run([prog, *args], input=data, capture_output=True, timeout=120)
    if r.returncode:
        raise RuntimeError("chansim %s exited with %d" % (" ".join(args), r.returncode))
    out = array.array("h")
    out.frombytes(r.stdout)
    return out


def samples(data):
    a = array.array("h")
    a.frombytes(data)
    return a


def tone_level(s, hz):
    """Amplitude of the tone at hz in s (Goertzel-like projection)."""
    re = sum(v * math.cos(2 * math.pi * hz * i / RATE) for i, v in enumerate(s))
    im = sum(v * math.sin(2 * math.pi * hz * i / RATE) for i, v in enumerate(s))
    return 2.0 * math.hypot(re, im) / len(s)


def rms(s):
    return math.sqrt(sum(v * v for v in s) / len(s))


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    prog = sys.argv[1]
    x = sine(1500, 8000, 1.0)
    xs = samples(x)

    check(run(prog, x) == xs, "no option: bit-exact copy")
    check(run(prog, x[:-1]) == xs[:-1], "an odd trailing byte is dropped")

    y = run(prog, x, "--gain", "-6")
    check(abs(rms(y) / rms(xs) - 0.5012) < 0.01, "gain -6 dB halves the amplitude")

    y = run(prog, x, "--freq-offset", "20")[8000:]
    check(tone_level(y, 1520) > 0.95 * 8000 and tone_level(y, 1500) < 0.02 * 8000, "frequency offset +20 Hz moves 1500 Hz to 1520 Hz")
    y = run(prog, x, "--freq-offset", "-15")[8000:]
    check(tone_level(y, 1485) > 0.95 * 8000, "frequency offset -15 Hz moves 1500 Hz to 1485 Hz")

    # A long run averages the Rayleigh fading: the power is kept.
    z = sine(1500, 8000, 40.0)
    zs = samples(z)
    y = run(prog, z, "--profile", "flutter", "--seed", "5")
    check(len(y) == len(zs), "fading keeps the length")
    ratio = rms(y[48000:]) / rms(zs)
    check(0.7 < ratio < 1.4, "fading keeps the average power (ratio %.2f)" % ratio)
    a = run(prog, z[:RATE * 8], "--profile", "poor", "--seed", "3")
    check(a == run(prog, z[:RATE * 8], "--profile", "poor", "--seed", "3"), "the same seed gives the same output")
    check(a != run(prog, z[:RATE * 8], "--profile", "poor", "--seed", "4"), "another seed gives another output")
    seg = [rms(y[i:i + 4800]) for i in range(48000, len(y) - 4800, 4800)]
    check(max(seg) / max(min(seg), 1.0) > 1.5, "the flutter profile makes the level vary (%.1fx)" % (max(seg) / max(min(seg), 1.0)))

    # Clock error: the tone frequency scales with the ratio of the clocks.
    y = run(prog, z[:RATE * 40], "--clock-ppm", "-5000")
    check(abs(len(y) - int(len(z[:RATE * 40]) // 2 / (1 - 5000e-6))) < 4, "clock error changes the number of samples by the clock ratio")
    f = 1500 * (1 - 5000e-6)
    check(tone_level(y[RATE:], f) > 0.9 * 8000, "clock error of -5000 ppm scales 1500 Hz to %.2f Hz" % f)

    y = run(prog, x, "--tone", "1000:-20")
    amp = tone_level(y, 1000) / 32768.0
    check(abs(20 * math.log10(amp / math.sqrt(2) ) + 20) < 0.5, "tone level -20 dBFS RMS")

    sil = bytes(RATE * 10 * 2)
    y = run(prog, sil, "--impulse", "2:50:-10", "--seed", "9")
    bursts, last = 0, -10000
    for i, v in enumerate(y):
        if v != 0:
            if i - last > 2400:
                bursts += 1
            last = i
    check(5 <= bursts <= 40, "impulse noise: %d bursts in 10 s at 2 per second" % bursts)

    y = run(prog, x, "--clip", "-12")
    check(max(y) <= int(32768 * 10 ** (-12 / 20.0)) + 1, "clip limits the peak")

    y = run(prog, sine(100, 8000, 1.0) + sine(1500, 8000, 1.0), "--bandpass", "300:2700")
    check(rms(y[:RATE]) < 0.1 * 8000 / math.sqrt(2) and rms(y[RATE + 4800:]) > 0.8 * 8000 / math.sqrt(2),
          "bandpass 300-2700 Hz rejects 100 Hz and passes 1500 Hz")

    check(subprocess.run([prog, "--bogus"], capture_output=True).returncode == 2, "an unknown option exits with status 2")
    print("selftest_chansim: %s" % ("FAIL" if failures else "ok"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
