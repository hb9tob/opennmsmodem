#!/usr/bin/env python3
"""Generate the vector figures of the manual, one file per language.

Output (in ``documentation/_images/``)::

    diagram_<name>.svg       English
    diagram_<name>.es.svg    Spanish

Sphinx picks ``<name>.<language>.svg`` automatically when the manual is built with ``-D language=<language>``
(``figure_language_filename`` in ``conf.py``), and falls back to the English file otherwise.

Usage::

    python3 tools/gen_diagrams.py            # rewrite every figure
"""

import os
from xml.sax.saxutils import escape

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "_images")

NAVY, CYAN, AMBER = "#0b2a4a", "#4fc3f7", "#ffb74d"
INK, MUTED, PAPER = "#12263f", "#51657d", "#f7f9fc"
BLOCK_FILL, BLOCK_STROKE = "#e3f2fd", "#1e5a8e"
EXT_FILL, EXT_STROKE = "#fff3e0", "#d9840b"
SANS = "'Segoe UI', 'DejaVu Sans', Helvetica, Arial, sans-serif"
MONO = "'DejaVu Sans Mono', Consolas, Menlo, monospace"


class Svg:
    """A tiny SVG writer: boxes, text, arrows."""

    def __init__(self, w, h, title, desc):
        self.w, self.h = w, h
        self.title, self.desc = title, desc
        self.items = []

    def rect(self, x, y, w, h, fill=BLOCK_FILL, stroke=BLOCK_STROKE, rx=8, sw=1.6, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.items.append(
            f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" fill="{fill}" stroke="{stroke}" stroke-width="{sw}"{d}/>')

    def text(self, x, y, s, size=14, anchor="middle", weight="normal", fill=INK, mono=False, italic=False):
        fam = MONO if mono else SANS
        st = ' font-style="italic"' if italic else ""
        self.items.append(
            f'<text x="{x}" y="{y}" font-family="{fam}" font-size="{size}" font-weight="{weight}" '
            f'text-anchor="{anchor}" fill="{fill}"{st}>{escape(s)}</text>')

    def lines(self, cx, y, rows, size=14, gap=19, **kw):
        for i, r in enumerate(rows):
            self.text(cx, y + i * gap, r, size=size, **kw)

    def box(self, x, y, w, h, title, rows=(), mono_rows=(), fill=BLOCK_FILL, stroke=BLOCK_STROKE, badge=None):
        """A block: bold title, normal rows, then small monospace rows (file names)."""
        self.rect(x, y, w, h, fill, stroke)
        n = 1 + len(rows) + len(mono_rows)
        gap = 19
        y0 = y + (h - (n - 1) * gap) / 2 + 5
        fit = lambda t, size, k: min(size, (w - 20) / (len(t) * k))
        self.text(x + w / 2, y0, title, size=fit(title, 15, 0.64), weight="bold", fill=NAVY)
        for i, r in enumerate(rows):
            self.text(x + w / 2, y0 + (i + 1) * gap, r, size=fit(r, 13, 0.56), fill=INK)
        for i, r in enumerate(mono_rows):
            self.text(x + w / 2, y0 + (1 + len(rows) + i) * gap, r, size=fit(r, 12, 0.62), fill=MUTED, mono=True)
        if badge is not None:
            self.items.append(f'<circle cx="{x + 4}" cy="{y + 4}" r="11" fill="{NAVY}"/>')
            self.text(x + 4, y + 8.5, str(badge), size=12, weight="bold", fill="#ffffff")

    def arrow(self, pts, both=False, color=NAVY, sw=2, dash=None):
        p = " ".join(f"{x},{y}" for x, y in pts)
        d = f' stroke-dasharray="{dash}"' if dash else ""
        start = ' marker-start="url(#ah)"' if both else ""
        self.items.append(
            f'<polyline points="{p}" fill="none" stroke="{color}" stroke-width="{sw}" stroke-linejoin="round"'
            f'{d} marker-end="url(#ah)"{start}/>')

    def line(self, x1, y1, x2, y2, color=MUTED, sw=1.4, dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.items.append(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{color}" stroke-width="{sw}"{d}/>')

    def raw(self, s):
        self.items.append(s)

    def dump(self, path):
        head = (
            f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {self.w} {self.h}" width="{self.w}" '
            f'height="{self.h}" role="img" aria-labelledby="t d">\n'
            f'<title id="t">{escape(self.title)}</title><desc id="d">{escape(self.desc)}</desc>\n'
            f'<defs><marker id="ah" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="8" markerHeight="8" '
            f'orient="auto-start-reverse"><path d="M0,0 L10,5 L0,10 z" fill="{NAVY}"/></marker></defs>\n'
            f'<rect width="{self.w}" height="{self.h}" rx="12" fill="{PAPER}" stroke="#d5dde8"/>\n')
        with open(path, "w", encoding="utf-8") as f:
            f.write(head + "\n".join(self.items) + "\n</svg>\n")


# --------------------------------------------------------------------------------------------------------------
# 1. Architecture
# --------------------------------------------------------------------------------------------------------------
ARCH = {
    "en": dict(
        title="Architecture of opennmsmodem",
        desc="Audio backends exchange 48 kHz audio with the station (modem, ARQ, scheduler, busy detector), which drives "
             "the HF and FM transmitters and receivers and reports to the TNC; the TNC feeds the host servers, which "
             "talk to client programs over TCP.",
        radio=["Radio", "speaker / mic", "or USB sound card"],
        audio=["Audio backends", "ALSA / PulseAudio", "/ null", "iface: audio…"],
        station=["STATION", "modem + ARQ", "+ scheduler", "+ busy detect"],
        txrx=["HF / FM", "transmitters", "and receivers", "FSK / PSK / OFDM,", "turbo, CRC"],
        tnc=["TNC", "mainmodem/tnc.c"],
        host=["HOST", "command · data · KISS servers", "libmodemnetwork"],
        clients="Winlink client · packet program · chat · APRS",
        lab_audio="48 kHz audio", lab_play="playback", lab_rep="reports / commands", lab_ptt="PTT / VOX",
        lab_tcp="TCP 8300 / 8301 / 8100", sub="mainmodem/  ·  libmodemhf / libmodemfm / libmodemcommon",
    ),
    "es": dict(
        title="Arquitectura de opennmsmodem",
        desc="Los controladores de audio intercambian audio a 48 kHz con la estación (módem, ARQ, planificador, detector "
             "de canal ocupado), que maneja los transmisores y receptores de HF y FM e informa al TNC; el TNC alimenta "
             "los servidores del anfitrión, que hablan con los programas cliente por TCP.",
        radio=["Radio", "altavoz / micrófono", "o tarjeta de sonido USB"],
        audio=["Controladores", "de audio", "ALSA / PulseAudio / null", "iface: audio…"],
        station=["ESTACIÓN", "módem + ARQ", "+ planificador", "+ canal ocupado"],
        txrx=["HF / FM", "transmisores y", "receptores", "FSK / PSK / OFDM,", "turbo, CRC"],
        tnc=["TNC", "mainmodem/tnc.c"],
        host=["ANFITRIÓN (HOST)", "servidores de comandos,", "datos y KISS", "libmodemnetwork"],
        clients="Cliente Winlink · programa de paquetes · chat · APRS",
        lab_audio="audio 48 kHz", lab_play="reproducción", lab_rep="informes / comandos", lab_ptt="PTT / VOX",
        lab_tcp="TCP 8300 / 8301 / 8100", sub="mainmodem/  ·  libmodemhf / libmodemfm / libmodemcommon",
    ),
}


def arch(lang):
    L = ARCH[lang]
    s = Svg(1000, 610, L["title"], L["desc"])
    # outer program frame
    s.rect(230, 20, 746, 480, fill="#ffffff", stroke=NAVY, rx=14, sw=2, dash="7 5")
    s.text(250, 48, "opennmsmodem", size=18, weight="bold", fill=NAVY, anchor="start")
    s.text(956, 48, L["sub"], size=12, fill=MUTED, anchor="end", mono=True)
    # external entities
    s.rect(24, 105, 160, 110, fill=EXT_FILL, stroke=EXT_STROKE)
    s.text(104, 142, L["radio"][0], size=17, weight="bold", fill=NAVY)
    s.lines(104, 168, L["radio"][1:], size=12.5, gap=18, fill=INK)
    # blocks
    s.box(256, 100, 160, 120, L["audio"][0], L["audio"][1:-1], [L["audio"][-1]])
    s.box(520, 100, 190, 120, L["station"][0], L["station"][1:])
    s.box(796, 100, 164, 120, L["txrx"][0], L["txrx"][1:])
    s.box(520, 280, 190, 64, L["tnc"][0], [], [L["tnc"][1]])
    s.box(520, 390, 190, 92, L["host"][0], L["host"][1:-1], [L["host"][-1]])
    s.rect(430, 540, 480, 48, fill=EXT_FILL, stroke=EXT_STROKE)
    s.text(670, 570, L["clients"], size=15, weight="bold", fill=NAVY)
    # arrows
    s.arrow([(184, 160), (256, 160)], both=True)
    s.arrow([(416, 134), (520, 134)])
    s.text(468, 124, L["lab_audio"], size=11, fill=MUTED)
    s.arrow([(520, 196), (416, 196)])
    s.text(468, 215, L["lab_play"], size=11, fill=MUTED)
    s.arrow([(710, 134), (796, 134)], both=True)
    s.arrow([(710, 196), (796, 196)], both=True)
    s.arrow([(615, 220), (615, 280)], both=True)
    s.text(625, 255, L["lab_rep"], size=11, fill=MUTED, anchor="start")
    s.arrow([(615, 344), (615, 390)], both=True)
    s.arrow([(615, 482), (615, 540)], both=True)
    s.text(625, 522, L["lab_tcp"], size=12, fill=MUTED, anchor="start", mono=True)
    # PTT path from the audio block down and back to the radio
    s.arrow([(336, 220), (336, 566), (104, 566), (104, 215)], dash="6 4", color=EXT_STROKE)
    s.text(220, 558, L["lab_ptt"], size=13, weight="bold", fill=EXT_STROKE)
    s.dump(os.path.join(OUT, "diagram_architecture" + ("" if lang == "en" else ".es") + ".svg"))


# --------------------------------------------------------------------------------------------------------------
# 2/3. Transmit and receive chains
# --------------------------------------------------------------------------------------------------------------
def chain(s, rows, bw, bh, gap, x0, y0, rowgap):
    """Boxes in rows joined by arrows; rows are joined by an elbow. Returns nothing."""
    ys = []
    for r, items in enumerate(rows):
        y = y0 + r * (bh + rowgap)
        for i, it in enumerate(items):
            x = x0 + i * (bw + gap)
            s.box(x, y, bw, bh, it["t"], it.get("r", ()), it.get("m", ()), fill=it.get("fill", BLOCK_FILL),
                  stroke=it.get("stroke", BLOCK_STROKE), badge=it.get("b"))
            if i:
                s.arrow([(x - gap, y + bh / 2), (x, y + bh / 2)])
        ys.append(y)
        if r:
            last = x0 + (len(rows[r - 1]) - 1) * (bw + gap)
            ymid = y - rowgap / 2
            s.arrow([(last + bw / 2, ys[r - 1] + bh), (last + bw / 2, ymid), (x0 + bw / 2, ymid), (x0 + bw / 2, y)])


TX = {
    "en": dict(
        title="Transmit chain", desc="Host bytes become ARQ frames, get a CRC-16, are whitened, turbo encoded, "
        "interleaved, mapped to symbols and modulated into 48 kHz audio.",
        row1=[dict(t="Host bytes", r=["data port"], fill=EXT_FILL, stroke=EXT_STROKE),
              dict(t="ARQ frames", m=["hf_frame.c, fm_frame.c"], b=1), dict(t="CRC-16", r=["GENIBUS"], m=["crc.c"], b=2),
              dict(t="Whitening", m=["seq.c, fec.c"], b=3),
              dict(t="Turbo encoder", r=["rate 1/3, punctured"], m=["fec.c"], b=4)],
        row2=[dict(t="Channel interleaver", m=["hf_dat.c, fm_dat.c"], b=5),
              dict(t="Mapper", r=["FSK / PSK / OFDM-QAM"], m=["hf_constellation.c, fm_constellation.c"], b=6),
              dict(t="Modulator", r=["IFFT 1024 + prefix"], m=["hf_tx.c, fm_tx.c, ofdm.c"], b=7),
              dict(t="48 kHz audio", r=["to the sound card"], fill=EXT_FILL, stroke=EXT_STROKE)]),
    "es": dict(
        title="Cadena de transmisión", desc="Los bytes del anfitrión se convierten en tramas ARQ, reciben un CRC-16, "
        "se blanquean, se codifican con turbo, se entrelazan, se asignan a símbolos y se modulan en audio de 48 kHz.",
        row1=[dict(t="Bytes del anfitrión", r=["puerto de datos"], fill=EXT_FILL, stroke=EXT_STROKE),
              dict(t="Tramas ARQ", m=["hf_frame.c, fm_frame.c"], b=1), dict(t="CRC-16", r=["GENIBUS"], m=["crc.c"], b=2),
              dict(t="Blanqueo", m=["seq.c, fec.c"], b=3),
              dict(t="Codificador turbo", r=["tasa 1/3, perforado"], m=["fec.c"], b=4)],
        row2=[dict(t="Entrelazador de canal", m=["hf_dat.c, fm_dat.c"], b=5),
              dict(t="Mapeador", r=["FSK / PSK / OFDM-QAM"], m=["hf_constellation.c, fm_constellation.c"], b=6),
              dict(t="Modulador", r=["IFFT 1024 + prefijo"], m=["hf_tx.c, fm_tx.c, ofdm.c"], b=7),
              dict(t="Audio de 48 kHz", r=["hacia la tarjeta de sonido"], fill=EXT_FILL, stroke=EXT_STROKE)]),
}


def tx(lang):
    L = TX[lang]
    s = Svg(1000, 250, L["title"], L["desc"])
    chain(s, [L["row1"], L["row2"]], 160, 84, 40, 20, 24, 50)
    s.dump(os.path.join(OUT, "diagram_tx_chain" + ("" if lang == "en" else ".es") + ".svg"))


RX = {
    "en": dict(
        title="Receive chain", desc="48 kHz audio goes through the front end, the control-frame detector, the frame "
        "engine, the turbo decoder and the CRC check before reaching the ARQ session.",
        row1=[dict(t="48 kHz audio", r=["from the sound card"], fill=EXT_FILL, stroke=EXT_STROKE),
              dict(t="Front end", r=["3 kHz HF / 6 kHz FM", "complex baseband"], m=["frontend.c"]),
              dict(t="Control-frame", r=["detector"]),
              dict(t="Frame engine", r=["FSK / PSK / OFDM:", "sync, AFC, equaliser,", "soft demapping"], m=["demap.c"])],
        row2=[dict(t="Turbo decoder", r=["max-log-MAP,", "early stop on CRC"], m=["turbo.c"]),
              dict(t="CRC check", m=["crc.c"]),
              dict(t="ARQ session", r=["ACK / repeats, order,", "decompress, to the TNC"])]),
    "es": dict(
        title="Cadena de recepción", desc="El audio de 48 kHz pasa por el frontal, el detector de tramas de control, el "
        "motor de tramas, el decodificador turbo y la verificación de CRC antes de llegar a la sesión ARQ.",
        row1=[dict(t="Audio de 48 kHz", r=["desde la tarjeta de sonido"], fill=EXT_FILL, stroke=EXT_STROKE),
              dict(t="Etapa de entrada", r=["banda base compleja", "3 kHz HF / 6 kHz FM"], m=["frontend.c"]),
              dict(t="Detector de", r=["tramas de control"]),
              dict(t="Motor de tramas", r=["FSK / PSK / OFDM: sincronía,", "AFC, ecualizador,", "demapeo blando"], m=["demap.c"])],
        row2=[dict(t="Decodificador turbo", r=["max-log-MAP, parada", "anticipada con el CRC"], m=["turbo.c"]),
              dict(t="Verificación CRC", m=["crc.c"]),
              dict(t="Sesión ARQ", r=["ACK / repeticiones, orden,", "descompresión, hacia el TNC"])]),
}


def rx(lang):
    L = RX[lang]
    s = Svg(1000, 290, L["title"], L["desc"])
    chain(s, [L["row1"], L["row2"]], 210, 100, 40, 20, 24, 50)
    s.dump(os.path.join(OUT, "diagram_rx_chain" + ("" if lang == "en" else ".es") + ".svg"))


# --------------------------------------------------------------------------------------------------------------
# 4. HF data frame layout
# --------------------------------------------------------------------------------------------------------------
FRAME = {
    "en": dict(
        title="HF data frame layout", desc="An HF data frame of N bytes: user data, terminator 0x14, marker byte, zero "
        "padding, optional offer byte, control byte and CRC-16. The payload room is N minus 3, or minus 4 with an offer byte.",
        room="payload room: N − 3  (N − 4 with a trailing offer byte)", total="frame of N bytes",
        f=[("user data", "", 250, 0), ("0x14", "terminator", 90, 0), ("marker", "byte", 90, 0), ("0x00 … 0x00", "padding", 130, 0),
           ("offer byte", "optional", 110, 1), ("control", "byte", 90, 2), ("CRC-16", "2 bytes", 100, 2)],
        note="Without a terminator when the payload fills the whole room (the “full” flag of the control byte says so).",
    ),
    "es": dict(
        title="Estructura de la trama de datos HF", desc="Trama de datos HF de N bytes: datos del usuario, terminador "
        "0x14, byte marcador, relleno de ceros, byte de oferta opcional, byte de control y CRC-16. El espacio útil es N "
        "menos 3, o menos 4 con byte de oferta.",
        room="espacio útil: N − 3  (N − 4 con byte de oferta final)", total="trama de N bytes",
        f=[("datos del usuario", "", 250, 0), ("0x14", "terminador", 90, 0), ("marcador", "byte", 90, 0),
           ("0x00 … 0x00", "relleno", 130, 0), ("byte de oferta", "opcional", 120, 1), ("control", "byte", 90, 2),
           ("CRC-16", "2 bytes", 100, 2)],
        note="Sin terminador cuando la carga llena todo el espacio (lo indica el indicador «lleno» del byte de control).",
    ),
}


def frame(lang):
    L = FRAME[lang]
    s = Svg(1000, 210, L["title"], L["desc"])
    x = 70
    xs = []
    y, h = 84, 64
    fills = {0: BLOCK_FILL, 1: "#fff8e1", 2: "#e8f5e9"}
    strokes = {0: BLOCK_STROKE, 1: EXT_STROKE, 2: "#2e7d32"}
    for name, sub, w, kind in L["f"]:
        s.rect(x, y, w, h, fills[kind], strokes[kind], rx=4)
        fs = min(14, (w - 12) / (len(name) * 0.66))
        if sub:
            s.text(x + w / 2, y + 28, name, size=fs, weight="bold", fill=NAVY, mono=name.startswith("0x"))
            s.text(x + w / 2, y + 48, sub, size=min(12, (w - 12) / (len(sub) * 0.58)), fill=MUTED)
        else:
            s.text(x + w / 2, y + 37, name, size=fs, weight="bold", fill=NAVY)
        xs.append((x, w))
        x += w
    # bracket over the payload room: data .. offer byte (first five fields)
    x1, x2 = xs[0][0], xs[4][0] + xs[4][1]
    s.raw(f'<path d="M{x1} 74 V62 H{x2} V74" fill="none" stroke="{NAVY}" stroke-width="2"/>')
    s.text((x1 + x2) / 2, 52, L["room"], size=14, weight="bold", fill=NAVY)
    # total
    t1, t2 = xs[0][0], xs[-1][0] + xs[-1][1]
    s.raw(f'<path d="M{t1} 158 V170 H{t2} V158" fill="none" stroke="{MUTED}" stroke-width="1.6"/>')
    s.text((t1 + t2) / 2, 190, L["total"], size=13, fill=MUTED)
    s.text(70, 24, L["note"], size=12, fill=MUTED, anchor="start", italic=True)
    s.dump(os.path.join(OUT, "diagram_hf_frame" + ("" if lang == "en" else ".es") + ".svg"))


# --------------------------------------------------------------------------------------------------------------
# 5. Source tree
# --------------------------------------------------------------------------------------------------------------
# (depth, name, is_dir, description key)
TREE = [
    (0, "opennmsmodem/", 1, "root"),
    (1, "CMakeLists.txt", 0, "cmake"),
    (1, "LICENSE.md", 0, "lic"),
    (1, "README.md", 0, "readme"),
    (1, ".clang-format", 0, "fmt"),
    (1, "cmake/", 1, ""),
    (2, "check_no_alloc.cmake", 0, "noalloc"),
    (1, "src/", 1, "src"),
    (2, "libmodemcommon/", 1, "common"),
    (2, "libmodemhf/", 1, "hf"),
    (2, "libmodemfm/", 1, "fm"),
    (2, "libmodemnetwork/", 1, "net"),
    (1, "mainmodem/", 1, "main"),
    (2, "mainmodem_config.h", 0, "mcfg"),
    (1, "port/network/", 1, "pnet"),
    (2, "opennmsmodem_port_network.h", 0, "contract_net"),
    (2, "linux/", 1, "n_linux"),
    (2, "windows/", 1, "n_win"),
    (2, "example/", 1, "n_ex"),
    (1, "port/audio/", 1, "paud"),
    (2, "opennmsmodem_port_audio.h", 0, "contract_aud"),
    (2, "common/", 1, "a_common"),
    (2, "linux/", 1, "a_linux"),
    (2, "windows/", 1, "a_win"),
    (2, "example/", 1, "a_ex"),
    (1, "port/system/", 1, "psys"),
    (2, "opennmsmodem_port_system.h", 0, "contract_sys"),
    (2, "linux/", 1, "s_linux"),
    (2, "windows/", 1, "s_win"),
    (2, "example/", 1, "s_ex"),
    (1, "tests/", 1, ""),
    (2, "t_*.c", 0, "unit"),
    (2, "host_conformance.py", 0, "conf"),
    (2, "vectors/vara_hf_host/", 1, "vec"),
    (2, "interop/", 1, "interop"),
]

TREE_TXT = {
    "en": dict(
        title="Source tree of opennmsmodem", desc="Directory tree of the project: libraries under src, the program in "
        "mainmodem, the network, audio and system ports under port, and the tests.",
        root="", cmake="Libraries, build flags, the program, tests, opennmsmodem_cli_tests()", lic="MIT License text",
        readme="The project README", fmt="Source formatting rules", noalloc="Test script of libs_no_alloc",
        src="The libraries (no dynamic memory, no files, no name resolution)",
        common="SHARED CORE: only what both modems use (DSP, FEC, ARQ core, AX.25)",
        hf="VARA HF MODEM: levels, tables, frames, KISS unproto, transmitter, receiver, control codes, HF ARQ",
        fm="VARA FM MODEM: levels, tables, frames, transmitter, receiver, frame coding, control codes, FM ARQ",
        net="HOST INTERFACE: command parser, command / data / KISS servers on the network port",
        main="PROGRAM that uses the libraries: memory provider, station, TNC, audio selection, options, main loop",
        mcfg="USE_MODEM_HF / USE_MODEM_FM: the modems to compile; USE_GUI: the GUI support",
        pnet="NETWORK PORTS: the platform side of the host servers",
        contract_net="The contract (listeners, connections, polling, clock)",
        n_linux="BSD sockets, owner lookup of local clients", n_win="Winsock2 sockets, owner lookup of local clients",
        n_ex="In-memory network (and its test double) to copy for a new platform",
        paud="AUDIO PORTS: the platform side of the audio",
        contract_aud="The contract (sources, sinks, drivers, clock, recorder)", a_common="WAV recorder shared by the ports",
        a_linux="ALSA and PulseAudio / PipeWire drivers, clock", a_win="WASAPI driver, clock",
        a_ex="Hardware-free port (driver loop) to copy for a new platform",
        psys="SYSTEM PORTS: clocks, signals, PID file, scheduling, private files, release helper",
        contract_sys="The contract", s_linux="POSIX implementation", s_win="Win32 implementation",
        s_ex="C11-only port to copy for a new platform",
        unit="Unit tests: t_link, t_host, t_release, t_dsp, t_ax25, t_ptt, t_audio, t_net_example",
        conf="The command port against VARA HF's recorded replies",
        vec="Those replies (from xara, MIT licence: NOTICE.md)", interop="Python interoperability bench + its README",
    ),
    "es": dict(
        title="Árbol de fuentes de opennmsmodem", desc="Árbol de directorios del proyecto: las bibliotecas en src, el "
        "programa en mainmodem, los puertos de red, audio y sistema en port, y las pruebas.",
        root="", cmake="Bibliotecas, opciones de compilación, el programa, pruebas, opennmsmodem_cli_tests()",
        lic="Texto de la licencia MIT", readme="El README del proyecto", fmt="Reglas de formato del código fuente",
        noalloc="Script de prueba de libs_no_alloc",
        src="Las bibliotecas (sin memoria dinámica, sin archivos, sin resolución de nombres)",
        common="NÚCLEO COMPARTIDO: solo lo que usan ambos módems (DSP, FEC, núcleo ARQ, AX.25)",
        hf="MÓDEM VARA HF: niveles, tablas, tramas, KISS sin protocolo, transmisor, receptor, códigos de control, ARQ de HF",
        fm="MÓDEM VARA FM: niveles, tablas, tramas, transmisor, receptor, codificación de tramas, códigos de control, ARQ de FM",
        net="INTERFAZ CON EL ANFITRIÓN: intérprete de comandos, servidores de comandos / datos / KISS en el puerto de red",
        main="PROGRAMA que usa las bibliotecas: proveedor de memoria, estación, TNC, selección de audio, opciones, bucle principal",
        mcfg="USE_MODEM_HF / USE_MODEM_FM: los módems a compilar; USE_GUI: soporte de la GUI",
        pnet="PUERTOS DE RED: la parte de plataforma de los servidores del anfitrión",
        contract_net="El contrato (escuchas, conexiones, sondeo, reloj)",
        n_linux="Sockets BSD, búsqueda del propietario de los clientes locales",
        n_win="Sockets Winsock2, búsqueda del propietario de los clientes locales",
        n_ex="Red en memoria (y su doble de prueba) para copiar en una plataforma nueva",
        paud="PUERTOS DE AUDIO: la parte de plataforma del audio",
        contract_aud="El contrato (fuentes, sumideros, controladores, reloj, grabador)",
        a_common="Grabador WAV compartido por los puertos", a_linux="Controladores ALSA y PulseAudio / PipeWire, reloj",
        a_win="Controlador WASAPI, reloj", a_ex="Puerto sin hardware (controlador loop) para copiar en una plataforma nueva",
        psys="PUERTOS DE SISTEMA: relojes, señales, archivo PID, planificación, archivos privados, ayuda de liberación",
        contract_sys="El contrato", s_linux="Implementación POSIX", s_win="Implementación Win32",
        s_ex="Puerto solo C11 para copiar en una plataforma nueva",
        unit="Pruebas unitarias: t_link, t_host, t_release, t_dsp, t_ax25, t_ptt, t_audio, t_net_example",
        conf="El puerto de comandos frente a las respuestas grabadas de VARA HF",
        vec="Esas respuestas (de xara, licencia MIT: NOTICE.md)", interop="Banco de interoperabilidad en Python + su README",
    ),
}


def wrap(text, width):
    out, cur = [], ""
    for w in text.split(" "):
        if cur and len(cur) + 1 + len(w) > width:
            out.append(cur)
            cur = w
        else:
            cur = (cur + " " + w).strip()
    if cur:
        out.append(cur)
    return out


def tree(lang):
    L = TREE_TXT[lang]
    x_name, step, x_desc = 40, 24, 400
    rows = []
    for depth, name, is_dir, key in TREE:
        d = wrap(L[key], 82) if key and L.get(key) else []
        rows.append((depth, name, is_dir, d))
    h = 20 + sum(max(1, len(r[3])) * 17 + 9 for r in rows) + 10
    s = Svg(1000, h, L["title"], L["desc"])
    y = 26
    # vertical guides are drawn after we know where each branch ends; first pass: positions
    pos = []
    for r in rows:
        n = max(1, len(r[3]))
        pos.append(y)
        y += n * 17 + 9
    for i, (depth, name, is_dir, d) in enumerate(rows):
        cy = pos[i] - 4
        x = x_name + depth * step
        if depth:
            # connector: find the parent row and draw its vertical guide down to this row
            parent = max(j for j in range(i) if rows[j][0] == depth - 1)
            px = x_name + (depth - 1) * step + 8
            s.line(px, pos[parent] + 4, px, cy, color="#9fb3c8", sw=1.3)
            s.line(px, cy, x - 2, cy, color="#9fb3c8", sw=1.3)
        # icon
        if is_dir:
            s.raw(f'<path d="M{x} {cy - 6} h6 l2 2 h8 v10 h-16 z" fill="{AMBER}" stroke="{EXT_STROKE}" stroke-width="1"/>')
        else:
            s.raw(f'<path d="M{x + 2} {cy - 7} h8 l4 4 v10 h-12 z" fill="#ffffff" stroke="{BLOCK_STROKE}" stroke-width="1.1"/>')
        s.text(x + 22, cy + 4, name, size=13, anchor="start", mono=True, weight="bold" if is_dir else "normal",
               fill=NAVY if is_dir else INK)
        for k, t in enumerate(d):
            s.text(x_desc, cy + 4 + k * 17, t, size=12.5, anchor="start", fill=MUTED)
    s.dump(os.path.join(OUT, "diagram_source_tree" + ("" if lang == "en" else ".es") + ".svg"))


def main():
    os.makedirs(OUT, exist_ok=True)
    for lang in ("en", "es"):
        arch(lang)
        tx(lang)
        rx(lang)
        frame(lang)
        tree(lang)
    print("diagrams written to", os.path.normpath(OUT))


if __name__ == "__main__":
    main()
