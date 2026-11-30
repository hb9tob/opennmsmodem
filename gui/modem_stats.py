"""Live link data of the modem: parsing and history for the constellation and bitrate displays.

Nothing here touches tkinter, so the logic can be tested without a display.

The modem sends these lines for the displays:

* ``BITRATE (level)  <bps> bps TX|RX`` after every frame that completes a transmission or reception. The value is the
  net bitrate of that frame, so the bitrate graph shows what the modem actually achieved, frame by frame.
* ``CONST <level> <bps> <snr> <n> <i1> <q1> ... <in> <qn>`` after every received frame that has a constellation
  (PSK, QAM and FM modes; FSK frames have none). The points are the received symbols of that frame, equalised, spread
  evenly over the frame, scaled to unit mean power, and sent as integers multiplied by 100.
* ``TXCONST <level> <bps> nan <n> <i1> <q1> ... <in> <qn>`` the same for a frame the modem sends: the symbols its
  data cells carry (there is no SNR).
* ``SPECTRUM <n> <dB 0> ... <dB n-1>`` every half second while the transmitter is not keyed: the averaged spectrum of
  the received audio, n bins from 0 Hz upwards (SPEC_HZ_PER_BIN apart), in whole dB relative to full scale.
* ``TXSPECTRUM <n> <dB 0> ... <dB n-1>`` instead of SPECTRUM while the transmitter is keyed: the spectrum of the
  audio the modem sends.
"""

import collections
import math
import re

from i18n import t

KEEP_S = 600.0    # Bitrate samples older than this are dropped.
MAX_SAMPLES = 2000  # Most bitrate samples kept, whatever their age.
SPAN_S = 120.0    # Width of the bitrate graph in seconds.
HOLD_S = 12.0     # A bitrate value is drawn at most this long after its frame (frames can be seconds apart).

# Colour of the received symbols by SNR, as the VARA constellation shows them: green good, white fair, yellow
# weak, red poor. The thresholds are approximations taken from the VARA documentation's examples.
SNR_BANDS = ((10.0, "green"), (8.0, "white"), (5.0, "yellow"))

SPEC_HZ_PER_BIN = 48000.0 / 2048.0  # Frequency step of the bins: 48 kHz audio, 2048-point FFT.
SPEC_FLOOR_DB = -120.0        # Lowest level of the spectrum, the modem's silence value.
SPEC_PEAK_FIRST_BIN = 2       # The peak search skips the DC bins below about 50 Hz.

# Limits of the values the modem can send. Lines outside them are ignored, so a malformed or hostile line cannot make
# the displays allocate or draw without bound.
MAX_BITS_PER_SYMBOL = 8       # Largest bits per symbol of the modem (FM constellations; HF uses up to 5).
MAX_CONST_POINTS = 64         # Symbols per CONST line (OPENNMSMODEM_CST_MAX in the engine).
MAX_CONST_LEVEL = 999         # Largest speed level or record number.
MAX_CONST_SNR_DB = 200.0      # Largest frame SNR accepted, in dB.
MAX_CONST_COORD = 100000      # Largest point coordinate as sent: the value times 100, so |value| <= 1000.
MAX_BPS = 10000000            # Largest net bitrate accepted, in bit/s (10 Mbit/s).
NICE_CEILING_MAX = 1e12       # Largest axis value nice_ceiling returns.

_BITRATE_RE = re.compile(r"^BITRATE\s+\((\d{1,3})\)\s+(\d{1,9})\s+bps\s+(TX|RX)\b", re.IGNORECASE)


def monitor_text(decoder, payload):
    """Text to show in the monitor for one chunk of received data, decoded as UTF-8 with the state kept in decoder.

    Returns (text, binary). Control characters and undecodable bytes are dropped from the text. When more than a tenth
    of the characters are not text, the chunk is binary data (a file or a compressed block): text is then "" and
    binary is True, so the monitor shows a short note instead of the raw bytes."""
    decoded = decoder.decode(payload)
    if not decoded:
        return "", False
    bad = sum(1 for ch in decoded if not _is_text(ch))
    if bad * 10 > len(decoded):
        return "", True
    return "".join(ch for ch in decoded if _is_text(ch)), False


def _is_text(ch):
    return ch in "\r\n\t" or (ch.isprintable() and ch != "\ufffd")


def parse_bitrate(line):
    """Return {"level", "bps", "tx"} for a BITRATE line, or None when the line is not one or the rate is out of range."""
    m = _BITRATE_RE.match(line.strip())
    if not m:
        return None
    bps = int(m.group(2))
    if bps > MAX_BPS:
        return None
    return {"level": int(m.group(1)), "bps": bps, "tx": m.group(3).upper() == "TX"}


def parse_const(line):
    """Return {"level", "bps", "snr", "points", "tx"} for a CONST or TXCONST line, or None when it is missing, malformed
    or out of range.

    points is a list of (re, im) tuples. tx is True for a TXCONST line (a frame the modem sends). snr is None when the
    modem sent no usable value, as it never does for a frame it sends.
    """
    parts = line.split()
    if len(parts) < 5 or parts[0].upper() not in ("CONST", "TXCONST"):
        return None
    try:
        level = int(parts[1])
        bps = int(parts[2])
        snr = float(parts[3])
        n = int(parts[4])
        vals = [int(v) for v in parts[5:]]
    except ValueError:
        return None
    if not (0 <= bps <= MAX_BITS_PER_SYMBOL) or not (0 <= n <= MAX_CONST_POINTS) or len(vals) != 2 * n:
        return None
    if not (abs(level) <= MAX_CONST_LEVEL) or any(abs(v) > MAX_CONST_COORD for v in vals):
        return None
    points = [(vals[2 * i] / 100.0, vals[2 * i + 1] / 100.0) for i in range(n)]
    if not math.isfinite(snr) or abs(snr) > MAX_CONST_SNR_DB:
        snr = None
    return {"level": level, "bps": bps, "snr": snr, "points": points, "tx": parts[0].upper() == "TXCONST"}


def parse_spectrum(line):
    """Return the list of dB values of a SPECTRUM or TXSPECTRUM line (one per bin, from 0 Hz), or None when it is not one.

    Values are limited to the range from SPEC_FLOOR_DB to 0 dB.
    """
    parts = line.split()
    if len(parts) < 3 or parts[0].upper() not in ("SPECTRUM", "TXSPECTRUM"):
        return None
    try:
        n = int(parts[1])
        vals = [float(v) for v in parts[2:]]
    except ValueError:
        return None
    if n <= 0 or len(vals) != n or not all(math.isfinite(v) for v in vals):
        return None
    return [min(0.0, max(SPEC_FLOOR_DB, v)) for v in vals]


def is_tx_line(line):
    """True for a TXCONST or TXSPECTRUM line: the data is what the modem sends, not what it receives."""
    return line.lstrip().upper().startswith(("TXCONST ", "TXSPECTRUM "))


def spectrum_peak(values):
    """Return (frequency in Hz, dB) of the strongest bin above the DC bins, or None when there are no values."""
    if len(values) <= SPEC_PEAK_FIRST_BIN:
        return None
    k = max(range(SPEC_PEAK_FIRST_BIN, len(values)), key=lambda i: values[i])
    return k * SPEC_HZ_PER_BIN, values[k]


def symbol_band(snr):
    """Colour name of the received symbols for an SNR in dB (None: unknown)."""
    if snr is None:
        return "grey"
    for limit, name in SNR_BANDS:
        if snr >= limit:
            return name
    return "red"


def points_label(bps):
    """Size of the constellation, for example '16 points, 4 bit/symbol'."""
    if bps <= 0 or bps > MAX_BITS_PER_SYMBOL:
        return t("disp.points_none")
    return t("disp.points", points=2 ** bps, bits=bps)


def nice_ceiling(value, floor=100.0):
    """Smallest 1, 2, 5 or 10 times a power of ten that is at least value, and never below floor."""
    if not value or value <= floor:
        return floor
    if value > NICE_CEILING_MAX:
        return NICE_CEILING_MAX
    mag = 10.0 ** math.floor(math.log10(value))
    for step in (1.0, 2.0, 5.0, 10.0):
        if step * mag >= value:
            return step * mag
    return 10.0 * mag


class BitrateHistory:
    """Bitrate samples of the modem as (time, bps, tx, level) tuples, oldest first. Times are monotonic seconds."""

    def __init__(self, keep_s=KEEP_S):
        self.keep_s = keep_s
        self.samples = collections.deque(maxlen=MAX_SAMPLES)

    def add(self, when, bps, tx, level):
        self.samples.append((when, bps, tx, level))
        cut = when - self.keep_s
        while self.samples and self.samples[0][0] < cut:
            self.samples.popleft()

    def clear(self):
        self.samples.clear()

    def last(self):
        return self.samples[-1] if self.samples else None

    def window(self, now, span_s=SPAN_S):
        """Samples within the last span_s seconds."""
        return [s for s in self.samples if now - span_s <= s[0] <= now]


def graph_segments(samples, now, span_s=SPAN_S, hold_s=HOLD_S):
    """Step segments of the bitrate graph.

    Each sample holds its value until the next sample or hold_s seconds after it, whichever is first, so a pause in the
    frames shows as a gap rather than as a value that never changes. Returns (age_from, age_to, bps, tx) tuples, with
    ages in seconds before now and age_from >= age_to.
    """
    out = []
    for i, (stamp, bps, tx, _level) in enumerate(samples):
        if stamp > now:
            continue
        end = stamp + hold_s
        if i + 1 < len(samples):
            end = min(end, samples[i + 1][0])
        end = min(end, now)
        if end <= now - span_s:
            continue
        start = max(stamp, now - span_s)
        out.append((now - start, now - end, bps, tx))
    return out
