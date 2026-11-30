"""Translations of the GUI.

Each language is one file in this folder: en.py, es.py and so on. A language file defines:

    NAME           the language's name in that language, as shown in the LANGUAGE selector ("Español")
    LOCALE_NAMES   optional extra names that match this language when the system language is detected
    STRINGS        {key: text}. A text may hold {name} placeholders, filled in by t(key, name=value).

To add a language, copy en.py to a new file named with its code (fr.py), translate the values, and restart
the GUI. Nothing else changes: the file is found automatically and listed in the selector. A key that a
language does not have shows the English text. Run `python3 -m i18n.check` in the gui folder to see the
keys that are missing, unused or have different placeholders.

This package has no tkinter dependency, so every part of the GUI can use it.
"""

import importlib
import locale
import os
import pkgutil

DEFAULT = "en"

_languages = {}      # code -> language module
LOAD_ERRORS = []     # (file name, message) of language files that could not be loaded
_current = DEFAULT


_TOOLS = ("check",)      # modules of this package that are not languages


def _load():
    for info in pkgutil.iter_modules(__path__):
        if info.name.startswith("_") or info.name in _TOOLS:
            continue
        try:
            module = importlib.import_module(f"{__name__}.{info.name}")
        except Exception as e:  # noqa: BLE001  (a broken translation must not stop the GUI)
            LOAD_ERRORS.append((info.name, str(e)))
            continue
        if hasattr(module, "NAME") and hasattr(module, "STRINGS"):
            _languages[info.name] = module


_load()


def codes():
    """Codes of the available languages: English first, then by name."""
    return sorted(_languages, key=lambda c: (c != DEFAULT, _languages[c].NAME.lower()))


def name_of(code):
    return _languages[code].NAME


def code_for_name(name):
    """Code of the language with this name, or None."""
    for code, module in _languages.items():
        if module.NAME == name:
            return code
    return None


def current():
    return _current


def set_language(code):
    global _current
    _current = code if code in _languages else DEFAULT


def system_language():
    """Code of the language that matches the system locale, or English when none does."""
    values = [os.environ.get(var, "") for var in ("LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG")]
    try:
        values.append(locale.getlocale()[0] or "")
    except ValueError:
        pass
    for value in values:
        for part in value.replace(":", " ").split():
            token = part.split(".")[0].split("@")[0].replace("-", "_").split("_")[0].lower()
            for code, module in _languages.items():
                if token == code or token in getattr(module, "LOCALE_NAMES", ()):
                    return code
    return DEFAULT


def resolve(setting):
    """Language code for the saved setting: a known code, or the system language when the setting is empty."""
    return setting if setting in _languages else system_language()


def t(key, **values):
    """Text of a key in the current language, or in English when the language lacks the key or its placeholders
    do not match the values. {name} placeholders are filled from values. An unknown key is returned as it is."""
    for code in (_current, DEFAULT):
        module = _languages.get(code)
        if module is None or key not in module.STRINGS:
            continue
        text = module.STRINGS[key]
        if not values:
            return text
        try:
            return text.format(**values)
        except (KeyError, IndexError, ValueError):
            continue         # a broken translation must not break the GUI; `python3 -m i18n.check` reports it
    return key
