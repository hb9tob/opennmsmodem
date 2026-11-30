"""Loads the bundled Orbitron fonts for this process only.

Nothing is installed system-wide: the TTF files in ./fonts are registered with the
operating system's font layer for the lifetime of the GUI process:

* Linux   : FcConfigAppFontAddFile() from fontconfig (Tk draws text through Xft/fontconfig)
* Windows : AddFontResourceExW() with FR_PRIVATE (private to this process)
* macOS   : CTFontManagerRegisterFontsForURL() with process scope

If registration fails, the GUI keeps running with the system default font.
"""

import ctypes
import ctypes.util
import os
import sys

FONT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fonts")
FAMILY = "Orbitron"
FONT_FILES = (
    "Orbitron-Regular.ttf",
    "Orbitron-Medium.ttf",
    "Orbitron-SemiBold.ttf",
    "Orbitron-Bold.ttf",
    "Orbitron-ExtraBold.ttf",
    "Orbitron-Black.ttf",
)


def _register_linux(path):
    name = ctypes.util.find_library("fontconfig") or "libfontconfig.so.1"
    lib = ctypes.CDLL(name)
    lib.FcConfigAppFontAddFile.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.FcConfigAppFontAddFile.restype = ctypes.c_int
    return bool(lib.FcConfigAppFontAddFile(None, path.encode("utf-8")))


def _register_windows(path):
    gdi = ctypes.WinDLL("gdi32")
    gdi.AddFontResourceExW.argtypes = [ctypes.c_wchar_p, ctypes.c_uint, ctypes.c_void_p]
    gdi.AddFontResourceExW.restype = ctypes.c_int
    fr_private = 0x10
    return gdi.AddFontResourceExW(path, fr_private, None) > 0


def _register_macos(path):
    cf = ctypes.CDLL(ctypes.util.find_library("CoreFoundation"))
    ct = ctypes.CDLL(ctypes.util.find_library("CoreText"))
    cf.CFURLCreateFromFileSystemRepresentation.restype = ctypes.c_void_p
    cf.CFURLCreateFromFileSystemRepresentation.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_long, ctypes.c_bool]
    cf.CFRelease.argtypes = [ctypes.c_void_p]
    raw = path.encode("utf-8")
    url = cf.CFURLCreateFromFileSystemRepresentation(None, raw, len(raw), False)
    if not url:
        return False
    ct.CTFontManagerRegisterFontsForURL.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p]
    ct.CTFontManagerRegisterFontsForURL.restype = ctypes.c_bool
    scope_process = 1
    ok = ct.CTFontManagerRegisterFontsForURL(url, scope_process, None)
    cf.CFRelease(url)
    return bool(ok)


def _register_file(path):
    try:
        if sys.platform.startswith("win"):
            return _register_windows(path)
        if sys.platform == "darwin":
            return _register_macos(path)
        return _register_linux(path)
    except (OSError, AttributeError, TypeError):
        return False


def register_all():
    """Registers every bundled Orbitron weight. Returns True when all files were accepted."""
    present = [os.path.join(FONT_DIR, n) for n in FONT_FILES if os.path.isfile(os.path.join(FONT_DIR, n))]
    return bool(present) and all(_register_file(p) for p in present)


def family_available(root):
    """True when Tk can see the Orbitron family (call after the Tk root exists)."""
    from tkinter import font as tkfont
    return FAMILY in tkfont.families(root)
