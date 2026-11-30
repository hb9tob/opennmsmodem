"""Choosing the UI scale: screen dpi by default, or a fixed percentage from Settings or OPENNMSMODEM_GUI_SCALE."""

import os

from i18n import t

MIN_SCALE = 0.75
MAX_SCALE = 4.0


def parse_scale(text):
    """'auto' -> None; '150%' -> 1.5; '1.5' -> 1.5. Raises ValueError for anything else."""
    text = (text or "auto").strip().lower()
    if text in ("", "auto"):
        return None
    value = float(text[:-1]) / 100.0 if text.endswith("%") else float(text)
    if not MIN_SCALE <= value <= MAX_SCALE:
        raise ValueError(t("err.scale_range", low=int(MIN_SCALE * 100), high=int(MAX_SCALE * 100)))
    return value


def choose_scale(settings_text, detected):
    """A scale chosen in the window (saved as the setting) is used at every start and cannot be overridden by the
    environment. When the setting is "auto", OPENNMSMODEM_GUI_SCALE applies if set; otherwise the detected screen scale."""
    try:
        chosen = parse_scale(settings_text)
    except ValueError:
        chosen = None
    if chosen is not None:
        return chosen
    env = os.environ.get("OPENNMSMODEM_GUI_SCALE", "").strip()
    try:
        value = parse_scale(env)
    except ValueError:
        value = None
    if value is not None:
        return value
    return min(max(detected, MIN_SCALE), MAX_SCALE)


UI_SCALE_CHOICES = ("auto", "100%", "125%", "150%", "175%", "200%", "250%", "300%")
