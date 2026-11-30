#!/usr/bin/env python3
"""Generates the C API reference pages (reStructuredText) from the Doxygen comments of the opennmsmodem headers.

The headers are the single source of truth: every page under ``api/generated/`` is rebuilt from them each time the
documentation is built (``conf.py`` calls :func:`generate`), so the reference never goes stale. Nothing is read from
anywhere else, and no external tool (Doxygen, Breathe) is needed.

Usage (stand-alone)::

    python3 tools/gen_api.py [PROJECT_ROOT] [OUTPUT_DIR]
"""

import os
import re
import sys

# (group id, title, intro, [(header path relative to the project root), ...])
GROUPS = [
    ("common", "libmodemcommon",
     "The shared core: DSP, FEC, framing, level tables, the ARQ core, link state and AX.25. "
     "Used by both modems and by the host interface.",
     "src/libmodemcommon"),
    ("hf", "libmodemhf",
     "The VARA HF modem: transmitter, receiver, control codes and the HF ARQ session.",
     "src/libmodemhf"),
    ("fm", "libmodemfm",
     "The VARA FM modem: transmitter, receiver, frame coding, control codes and the FM ARQ session.",
     "src/libmodemfm"),
    ("network", "libmodemnetwork",
     "The host interface: the VARA command parser and the command, data and KISS servers.",
     "src/libmodemnetwork"),
    ("mainmodem", "mainmodem",
     "The program: memory provider, station, TNC, logger, PTT drivers, audio driver selection and the radio-interface API.",
     "mainmodem"),
    ("port_audio", "Audio port contract",
     "Everything of the audio that depends on the platform. The contract header and the shared recorder.",
     ["port/audio/opennmsmodem_port_audio.h", "port/audio/common/audio_port_common.h"]),
    ("port_network", "Network port contract",
     "Everything the host servers need from the network stack, and the in-memory example network.",
     ["port/network/opennmsmodem_port_network.h", "port/network/example/opennmsmodem_example_network.h"]),
    ("port_system", "System port contract",
     "Clocks, scheduling, signals, instance lock, private files and the release helper.",
     ["port/system/opennmsmodem_port_system.h"]),
    ("port_ptt", "PTT port contract",
     "The drivers that key the transmitter: the driver table of a platform and its three functions.",
     ["port/ptt/opennmsmodem_port_ptt.h"]),
]

SKIP = set()   # headers that are not listed


def esc(text):
    """Escapes the characters that reStructuredText treats as markup in running text."""
    out = []
    for ch in text:
        if ch in "\\*|`_<>":
            out.append("\\" + ch)
        else:
            out.append(ch)
    return "".join(out)


def convert_inline(text):
    """Doxygen inline commands to reStructuredText; everything else is escaped."""
    parts = re.split(r"(@p\s+\S+|@c\s+\S+|@a\s+\S+|@ref\s+\S+|\\p\s+\S+)", text)
    out = []
    for part in parts:
        m = re.match(r"(?:@p|@c|@a|@ref|\\p)\s+(\S+)$", part)
        if m:
            word = m.group(1).rstrip(".,;:)")
            tail = m.group(1)[len(word):]
            out.append("``%s``%s" % (word, esc(tail)))
        else:
            out.append(esc(part))
    return "".join(out)


def clean_block(raw):
    """Removes the comment decoration of a /** ... */ block and returns its lines."""
    body = raw[3:-2] if raw.startswith("/**") else raw
    lines = []
    for line in body.split("\n"):
        line = line.strip()
        line = re.sub(r"^\*+ ?", "", line)
        lines.append(line.rstrip())
    while lines and not lines[0]:
        lines.pop(0)
    while lines and not lines[-1]:
        lines.pop()
    return lines


def parse_doc(lines):
    """Splits a comment into brief, paragraphs, params, return and extra sections."""
    brief = []
    paras = []
    params = []
    returns = []
    extras = []          # (title, [lines])
    current = ("para", None)
    buf = []
    in_code = False
    code = []

    def flush():
        nonlocal buf
        text = " ".join(x for x in buf if x).strip()
        kind, name = current
        if text or kind == "para":
            if kind == "brief" and text:
                brief.append(text)
            elif kind == "para" and text:
                paras.append(text)
            elif kind == "param":
                params.append((name, text))
            elif kind == "return":
                returns.append(text)
            elif kind == "extra" and text:
                extras.append((name, text))
        buf = []

    for line in lines:
        if in_code:
            if re.match(r"[@\\]endcode", line):
                paras.append(("code", code)); code = []; in_code = False
            else:
                code.append(line)
            continue
        if re.match(r"[@\\]code\b", line):
            flush(); current = ("para", None); in_code = True; continue
        m = re.match(r"[@\\]brief\s*(.*)", line)
        if m:
            flush(); current = ("brief", None); buf = [m.group(1)]; continue
        m = re.match(r"[@\\]param(?:\[[a-z, ]+\])?\s+(\S+)\s*(.*)", line)
        if m:
            flush(); current = ("param", m.group(1)); buf = [m.group(2)]; continue
        m = re.match(r"[@\\](?:return|returns|retval)\s*(.*)", line)
        if m:
            flush(); current = ("return", None); buf = [m.group(1)]; continue
        m = re.match(r"[@\\]par\s*(.*)", line)
        if m:
            flush(); current = ("extra", m.group(1).strip() or "Note"); buf = []; continue
        m = re.match(r"[@\\](note|warning|attention|see|todo|deprecated)\s*(.*)", line)
        if m:
            flush(); current = ("extra", m.group(1).capitalize()); buf = [m.group(2)]; continue
        if re.match(r"[@\\](file|license|ingroup|defgroup)\b", line):
            continue
        if not line:
            if current[0] in ("para",):
                flush()
            elif current[0] == "brief":
                flush(); current = ("para", None)
            else:
                buf.append("")
            continue
        buf.append(line)
    flush()
    return brief, paras, params, returns, extras


def render_doc(lines, indent=""):
    brief, paras, params, returns, extras = parse_doc(lines)
    out = []
    if brief:
        out.append(indent + convert_inline(" ".join(brief)))
        out.append("")
    for p in paras:
        if isinstance(p, tuple) and p[0] == "code":
            out.append(indent + ".. code-block:: c")
            out.append("")
            out.extend(indent + "   " + c for c in p[1])
            out.append("")
        else:
            out.append(indent + convert_inline(p))
            out.append("")
    if params:
        out.append(indent + ":Parameters:")
        out.append("")
        for name, text in params:
            out.append(indent + "   * ``%s`` -- %s" % (name, convert_inline(text) if text else ""))
        out.append("")
    if returns:
        out.append(indent + ":Returns: " + convert_inline(" ".join(returns)))
        out.append("")
    for title, text in extras:
        out.append(indent + ":%s: %s" % (esc(title), convert_inline(text)))
        out.append("")
    return out


def declaration_after(text, pos):
    """Text of the declaration that follows a comment: up to the matching ';' or the start of a body."""
    n = len(text)
    i = pos
    while i < n and text[i] in " \t\r\n":
        i += 1
    if i >= n:
        return "", i
    # preprocessor line(s)
    if text[i] == "#":
        j = i
        while True:
            e = text.find("\n", j)
            if e < 0:
                e = n
            if text[j:e].rstrip().endswith("\\"):
                j = e + 1
                continue
            return text[i:e], e
    depth_paren = 0
    depth_brace = 0
    j = i
    while j < n:
        c = text[j]
        if c == "(":
            depth_paren += 1
        elif c == ")":
            depth_paren -= 1
        elif c == "{":
            if depth_paren == 0 and depth_brace == 0:
                head = text[i:j]
                if re.search(r"\b(struct|enum|union)\b", head) and not re.search(r"\)\s*$", head.strip()):
                    depth_brace = 1
                else:
                    # a function body: signature only
                    return head.rstrip(), j
            else:
                depth_brace += 1
        elif c == "}":
            depth_brace -= 1
        elif c == ";" and depth_paren == 0 and depth_brace == 0:
            return text[i:j + 1], j + 1
        elif c == "/" and text[j:j + 2] == "//":
            e = text.find("\n", j)
            j = e if e >= 0 else n
            continue
        elif c == "/" and text[j:j + 2] == "/*":
            e = text.find("*/", j)
            j = e + 2 if e >= 0 else n
            continue
        j += 1
    return text[i:j], j


def name_of(decl):
    d = re.sub(r"/\*.*?\*/", "", decl, flags=re.S)
    d = re.sub(r"//[^\n]*", "", d)
    m = re.match(r"\s*#\s*define\s+(\w+)", d)
    if m:
        return m.group(1), "macro"
    m = re.match(r"\s*typedef\s+(?:struct|enum|union)\b[^{;]*\{.*\}\s*(\w+)\s*;", d, re.S)
    if m:
        kind = re.match(r"\s*typedef\s+(struct|enum|union)", d).group(1)
        return m.group(1), kind
    m = re.match(r"\s*typedef\b.*?\(\s*\*\s*(\w+)\s*\)", d, re.S)
    if m:
        return m.group(1), "callback type"
    m = re.match(r"\s*typedef\b.*?(\w+)\s*;\s*$", d, re.S)
    if m:
        return m.group(1), "type"
    m = re.match(r"\s*(?:struct|enum|union)\s+(\w+)\s*\{", d)
    if m:
        return m.group(1), "struct"
    m = re.search(r"(\w+)\s*\(", d)
    if m:
        return m.group(1), "function"
    m = re.search(r"(\w+)\s*(?:\[[^\]]*\])?\s*(?:=[^;]*)?;\s*$", d)
    if m:
        return m.group(1), "variable"
    return d.strip().split("\n")[0][:60], "declaration"


def tidy_decl(decl):
    """Normalises indentation of a multi-line declaration for display."""
    lines = decl.rstrip().split("\n")
    if len(lines) == 1:
        return decl.strip()
    first = lines[0].strip()
    rest = lines[1:]
    indents = [len(l) - len(l.lstrip()) for l in rest if l.strip()]
    base = min(indents) if indents else 0
    # keep struct bodies at 4 spaces, closing brace at 0
    out = [first]
    for l in rest:
        if not l.strip():
            continue
        stripped = l.strip()
        if stripped.startswith("}"):
            out.append(stripped)
        else:
            out.append("    " + l[base:].rstrip() if (len(l) - len(l.lstrip())) >= base else "    " + stripped)
    return "\n".join(out)


def parse_header(path):
    text = open(path, encoding="utf-8", errors="replace").read()
    items = []
    file_doc = None
    for m in re.finditer(r"/\*\*(.*?)\*/", text, re.S):
        lines = clean_block(m.group(0))
        if any(re.match(r"[@\\]file\b", l) for l in lines):
            file_doc = lines
            continue
        decl, _end = declaration_after(text, m.end())
        if not decl.strip():
            continue
        if decl.lstrip().startswith("#") and not re.match(r"\s*#\s*define\b", decl):
            continue
        name, kind = name_of(decl)
        items.append((name, kind, decl, lines))
    # macros documented with ///< on the same line (no leading /** block)
    seen = {n for n, _k, _d, _l in items}
    for m in re.finditer(r"^[ \t]*#\s*define\s+(\w+)([^\n]*?)///<\s*(.*)$", text, re.M):
        name = m.group(1)
        if name in seen or name.endswith("_H"):
            continue
        decl = "#define %s%s" % (name, m.group(2).rstrip())
        items.append((name, "macro", decl, [m.group(3).strip()]))
        seen.add(name)
    return file_doc, items


def heading(text, ch):
    return [text, ch * max(len(text), 3), ""]


def render_header(rel, path):
    file_doc, items = parse_header(path)
    base = os.path.basename(path)
    out = []
    out += heading("``%s``" % base, "=")
    out.append(".. rubric:: Source file")
    out.append("")
    out.append("``%s``" % rel)
    out.append("")
    if file_doc:
        brief, paras, _p, _r, extras = parse_doc(file_doc)
        if brief:
            out.append(convert_inline(" ".join(brief)))
            out.append("")
        for p in paras:
            if isinstance(p, str):
                out.append(convert_inline(p))
                out.append("")
        for title, text in extras:
            if title.lower() in ("license", "origin"):
                continue
            out.append("**%s.** %s" % (esc(title), convert_inline(text)))
            out.append("")
    # merge enum/struct/type families under "Types"
    groups = {}
    for n, k, d, l in items:
        key = "Macros and constants" if k == "macro" else "Types" if k in ("enum", "struct", "union", "type", "callback type") else \
            "Functions" if k == "function" else "Variables"
        groups.setdefault(key, []).append((n, k, d, l))
    for key in ("Macros and constants", "Types", "Variables", "Functions"):
        if key not in groups:
            continue
        out += heading(key, "-")
        for n, k, d, l in groups[key]:
            label = "%s (%s)" % (n, k) if k not in ("function", "macro") else n
            out.append(".. rubric:: ``%s``" % label.replace("`", ""))
            out.append("")
            out.append(".. code-block:: c")
            out.append("")
            for line in tidy_decl(d).split("\n"):
                out.append("   " + line)
            out.append("")
            out.extend(render_doc(l))
    return "\n".join(out).rstrip() + "\n"


def generate(root, outdir):
    os.makedirs(outdir, exist_ok=True)
    written = []
    for gid, title, intro, src in GROUPS:
        if isinstance(src, str):
            d = os.path.join(root, src)
            headers = sorted(f for f in os.listdir(d) if f.endswith(".h") and f not in SKIP) if os.path.isdir(d) else []
            rels = [os.path.join(src, f) for f in headers]
        else:
            rels = [r for r in src if os.path.isfile(os.path.join(root, r))]
        page = []
        page += heading(title, "=")
        page.append(esc(intro))
        page.append("")
        page.append(".. contents:: Headers")
        page.append("   :local:")
        page.append("   :depth: 1")
        page.append("")
        for rel in rels:
            page.append(render_header(rel, os.path.join(root, rel)))
        fn = os.path.join(outdir, gid + ".rst")
        with open(fn, "w", encoding="utf-8") as f:
            f.write("\n".join(page))
        written.append(gid)
    with open(os.path.join(outdir, "index.rst"), "w", encoding="utf-8") as f:
        f.write("C API reference\n===============\n\n")
        f.write("Generated from the Doxygen comments of the headers by ``documentation/tools/gen_api.py`` each time the "
                "documentation is built.\n\n.. toctree::\n   :maxdepth: 1\n\n")
        for g in written:
            f.write("   %s\n" % g)
    return written


if __name__ == "__main__":
    project = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", ".."))
    out = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else os.path.join(project, "documentation", "api", "generated"))
    print("generated:", ", ".join(generate(project, out)))
