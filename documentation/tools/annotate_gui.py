"""Derive the annotated GUI figures of the manual from the screenshots of the real GUI.

``take_screenshots.py`` plays a scripted modem session into the real console window and writes the raw frames and
``layout.json`` (the position of the numbered controls and of the sections of the settings dialog). This script copies the
frames into ``documentation/_images/`` (the Spanish ones with ``.es`` before the extension), adds the numbered markers to
the overview and cuts the settings dialog into its sections. Output:

    gui_*.png                     (English GUI)      gui_*.es.png                     (Spanish GUI)
    gui_main_annotated.png                           gui_main_annotated.es.png
    gui_settings_<part>.png                          gui_settings_<part>.es.png
    gui_es_stopped.png            the Spanish console, stopped, and gui_settings_es.png the Spanish settings dialog (both
                                  are shown in both languages of the manual)

Usage::

    python3 tools/annotate_gui.py en  SHOTS_EN_DIR
    python3 tools/annotate_gui.py es  SHOTS_ES_DIR

``SHOTS_*_DIR`` is the output directory of ``take_screenshots.py`` for that language.
"""

import json
import os
import sys

from PIL import Image, ImageDraw, ImageFont

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "_images")


def font(size):
    for f in ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
              "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"):
        if os.path.exists(f):
            return ImageFont.truetype(f, size)
    return ImageFont.load_default()


def annotate(src, dst, markers):
    im = Image.open(src).convert("RGB")
    d = ImageDraw.Draw(im)
    f = font(15)
    for n, (x, y) in markers.items():
        d.ellipse((x - 12, y - 12, x + 12, y + 12), fill="white")
        d.ellipse((x - 10, y - 10, x + 10, y + 10), fill=(221, 32, 32))
        d.text((x, y + 1), str(n), fill="white", font=f, anchor="mm")
    im.save(dst)


SETTINGS_PARTS = (("program", "program", "audio_ptt"), ("audio_ptt", "audio_ptt", "ports_extras"),
                  ("ports_extras", "ports_extras", "advanced"), ("advanced", "advanced", "end"))


def main():
    lang, shots = sys.argv[1], sys.argv[2]
    suffix = "" if lang == "en" else "." + lang
    with open(os.path.join(shots, "layout.json"), encoding="utf-8") as f:
        layout = json.load(f)
    os.makedirs(OUT, exist_ok=True)
    for name in sorted(os.listdir(shots)):
        if name.startswith("gui_") and name.endswith(".png") and name != "gui_es_stopped.png":
            Image.open(os.path.join(shots, name)).convert("RGB").save(os.path.join(OUT, name[:-4] + suffix + ".png"))
    if lang == "es":
        stopped = Image.open(os.path.join(shots, "gui_hf_stopped.png")).convert("RGB")
        for name in ("gui_es_stopped.png", "gui_es_stopped.es.png"):
            stopped.save(os.path.join(OUT, name))
        dialog = Image.open(os.path.join(shots, "gui_settings_full.png")).convert("RGB")
        for name in ("gui_settings_es.png", "gui_settings_es.es.png"):
            dialog.save(os.path.join(OUT, name))
    markers = {int(k): tuple(v) for k, v in layout["markers"].items()}
    annotate(os.path.join(shots, "gui_hf_connected.png"), os.path.join(OUT, f"gui_main_annotated{suffix}.png"), markers)
    full = Image.open(os.path.join(shots, "gui_settings_full.png")).convert("RGB")
    sec = layout["settings"]
    for name, start, end in SETTINGS_PARTS:
        y0, y1 = max(0, sec[start] - 8), min(full.height, sec[end] - 4 if end != "end" else sec[end])
        full.crop((12, y0, full.width - 12, y1)).save(os.path.join(OUT, f"gui_settings_{name}{suffix}.png"))
    print("written for", lang)


if __name__ == "__main__":
    main()
