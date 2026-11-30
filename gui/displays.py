"""Live displays of the operator console: the constellation and the spectrum of what is received or sent, and the bitrate graph.

All are plain tkinter canvases. The constellation and the spectrum are drawn on a dark scope, so the coloured symbols and the trace stand out; the
bitrate graph uses the light palette of the console. The data comes from modem_stats, which holds all
the parsing and scaling logic.
"""

import tkinter as tk

import modem_stats as ms
from i18n import t
from ui_toolkit import P, S, tfont

SCOPE_BG = "#0E1620"
SCOPE_GRID = "#2C3E52"
SCOPE_TEXT = "#9FB3C8"
BAND_COLOUR = {"green": "#3DDC84", "white": "#F2F5F8", "yellow": "#F5C518", "red": "#FF5A4E", "grey": "#7F8C9A"}
SCOPE_RANGE = 1.6            # Half width of the constellation plot, in units of the RMS symbol amplitude.
SCOPE_MARGIN = 8             # Pixels kept free around the plot (unscaled).
POINT_RADIUS = 2             # Radius of a symbol dot (unscaled).
SPEC_SPAN_HZ = 3000.0        # Frequency range of the spectrum plot, from 0 Hz.
RX_DIR_COLOUR = "#2A7FFF"    # Blue: the label, spectrum trace of what is received.
TX_DIR_COLOUR = "#E06600"    # Dark orange: the label, spectrum trace and symbols of what is sent.

GRAPH_LEFT = 40              # Room for the value labels (unscaled).
GRAPH_RIGHT = 8
GRAPH_TOP = 8
GRAPH_BOTTOM = 18
RX_COLOUR = P["ok"]
TX_COLOUR = P["accent"]


def _canvas_size(canvas, fallback_w, fallback_h):
    """Current canvas size, or the requested one before the canvas is mapped (winfo reports 1 px then)."""
    w, h = canvas.winfo_width(), canvas.winfo_height()
    return (w if w >= 2 else fallback_w), (h if h >= 2 else fallback_h)


class ConstellationView:
    """Scatter plot of the symbols of the last frame received (coloured by its SNR) or sent (dark orange), with the I and Q
    axes and the unit circle."""

    def __init__(self, parent, size):
        self.size = S(size)
        self.canvas = tk.Canvas(parent, width=self.size, height=self.size, bg=SCOPE_BG, highlightthickness=0)
        self.data = None
        self.canvas.bind("<Configure>", lambda _e: self.redraw())

    def show(self, data):
        """Show a parsed CONST line (modem_stats.parse_const), or clear the plot when data is None."""
        self.data = data
        self.redraw()

    def redraw(self):
        c = self.canvas
        c.delete("all")
        w, h = _canvas_size(c, self.size, self.size)
        cx, cy = w / 2.0, h / 2.0
        half = min(w, h) / 2.0 - S(SCOPE_MARGIN)
        scale = half / SCOPE_RANGE
        c.create_line(cx - half, cy, cx + half, cy, fill=SCOPE_GRID)
        c.create_line(cx, cy - half, cx, cy + half, fill=SCOPE_GRID)
        c.create_oval(cx - scale, cy - scale, cx + scale, cy + scale, outline=SCOPE_GRID, dash=(3, 3))
        c.create_text(cx + half, cy - S(3), text="I", fill=SCOPE_TEXT, anchor="se", font=tfont(7, True))
        c.create_text(cx + S(3), cy - half, text="Q", fill=SCOPE_TEXT, anchor="nw", font=tfont(7, True))
        d = self.data
        if d is None or not d["points"]:
            c.create_text(cx, cy + half * 0.6, text=t("disp.no_constellation"), fill=SCOPE_TEXT, font=tfont(8))
            return
        colour = TX_DIR_COLOUR if d.get("tx") else BAND_COLOUR[ms.symbol_band(d["snr"])]
        r = S(POINT_RADIUS)
        for x, y in d["points"]:
            px = cx + x * scale
            py = cy - y * scale
            c.create_oval(px - r, py - r, px + r, py + r, fill=colour, outline="")


class SpectrumView:
    """Spectrum of the received audio (blue trace) or of the audio sent (dark orange trace) from 0 to SPEC_SPAN_HZ, in dB
    relative to full scale."""

    def __init__(self, parent, width, height):
        self.w, self.h = S(width), S(height)
        self.canvas = tk.Canvas(parent, width=self.w, height=self.h, bg=SCOPE_BG, highlightthickness=1,
                                highlightbackground=P["border"])
        self.values = None
        self.tx = False
        self.canvas.bind("<Configure>", lambda _e: self.redraw())

    def show(self, values, tx=False):
        """values: dB per bin from 0 Hz (modem_stats.parse_spectrum); None clears the plot. tx: the audio is the one sent."""
        self.values = values
        self.tx = tx
        self.redraw()

    def redraw(self):
        c = self.canvas
        c.delete("all")
        w, h = _canvas_size(c, self.w, self.h)
        x0, x1 = S(GRAPH_LEFT), w - S(GRAPH_RIGHT)
        y0, y1 = S(GRAPH_TOP), h - S(GRAPH_BOTTOM)
        floor = -ms.SPEC_FLOOR_DB

        def fx(hz):
            return x0 + (hz / SPEC_SPAN_HZ) * (x1 - x0)

        def fy(db):                       # 0 dB at the top, the floor at the bottom
            return y0 + (-db / floor) * (y1 - y0)

        for hz, label in ((0, "0"), (1000, "1k"), (2000, "2k"), (3000, "3k")):
            c.create_line(fx(hz), y0, fx(hz), y1, fill=SCOPE_GRID)
            c.create_text(fx(hz), y1 + S(3), text=label, anchor="n", fill=SCOPE_TEXT, font=tfont(7))
        for db in (0, -40, -80, -120):
            yy = fy(db)
            c.create_line(x0, yy, x1, yy, fill=SCOPE_GRID)
            c.create_text(x0 - S(4), yy, text=f"{db}", anchor="e", fill=SCOPE_TEXT, font=tfont(7))
        if not self.values:
            c.create_text((x0 + x1) / 2, (y0 + y1) / 2, text=t("disp.no_audio"), fill=SCOPE_TEXT, font=tfont(8))
            return
        pts = []
        for i, db in enumerate(self.values):
            hz = i * ms.SPEC_HZ_PER_BIN
            if hz > SPEC_SPAN_HZ:
                break
            pts += [fx(hz), fy(db)]
        if len(pts) >= 4:
            c.create_line(*pts, fill=TX_DIR_COLOUR if self.tx else RX_DIR_COLOUR, width=S(1))


class BitrateGraph:
    """Bitrate of the modem over the last ms.SPAN_S seconds, drawn as steps: one level per frame, in bps."""

    def __init__(self, parent, width, height):
        self.w, self.h = S(width), S(height)
        self.canvas = tk.Canvas(parent, width=self.w, height=self.h, bg=P["log_bg"], highlightthickness=1,
                                highlightbackground=P["border"])
        self.samples = []
        self.now = 0.0
        self.canvas.bind("<Configure>", lambda _e: self.redraw())

    def show(self, samples, now):
        """samples: (time, bps, tx, level) tuples (modem_stats.BitrateHistory.window); now: current monotonic time."""
        self.samples = samples
        self.now = now
        self.redraw()

    def redraw(self):
        c = self.canvas
        c.delete("all")
        w, h = _canvas_size(c, self.w, self.h)
        x0, x1 = S(GRAPH_LEFT), w - S(GRAPH_RIGHT)
        y0, y1 = S(GRAPH_TOP), h - S(GRAPH_BOTTOM)
        segs = ms.graph_segments(self.samples, self.now)
        ymax = ms.nice_ceiling(max((bps for _a, _b, bps, _tx in segs), default=0))

        def gx(age):
            return x1 - (age / ms.SPAN_S) * (x1 - x0)

        def gy(bps):
            return y1 - (min(bps, ymax) / ymax) * (y1 - y0)

        for frac in (0.0, 0.5, 1.0):
            yy = y1 - frac * (y1 - y0)
            c.create_line(x0, yy, x1, yy, fill=P["border"])
            c.create_text(x0 - S(4), yy, text=f"{ymax * frac:.0f}", anchor="e", fill=P["muted"], font=tfont(7))
        for age, label, anchor in ((0, t("disp.now"), "ne"), (60, "-60 s", "n"), (ms.SPAN_S, f"-{ms.SPAN_S:.0f} s", "n")):
            c.create_text(gx(age), y1 + S(3), text=label, anchor=anchor, fill=P["muted"], font=tfont(7))
        if not segs:
            c.create_text((x0 + x1) / 2, (y0 + y1) / 2, text=t("disp.no_frames"), fill=P["muted"], font=tfont(8))
            return
        prev = None
        for a_from, a_to, bps, tx in segs:
            col = TX_COLOUR if tx else RX_COLOUR
            c.create_line(gx(a_from), gy(bps), gx(a_to), gy(bps), fill=col, width=S(2))
            if prev is not None and abs(prev[1] - a_from) < 1e-6:
                c.create_line(gx(a_from), gy(prev[2]), gx(a_from), gy(bps), fill=col, width=S(2))
            prev = (a_from, a_to, bps)
            r = S(2)
            c.create_oval(gx(a_from) - r, gy(bps) - r, gx(a_from) + r, gy(bps) + r, fill=col, outline="")
