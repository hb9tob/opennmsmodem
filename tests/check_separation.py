#!/usr/bin/env python3
"""Checks that the four libraries stay separated by functionality.

Rules, checked on the sources of src/:
  * libmodemcommon includes no header of libmodemhf, libmodemfm or libmodemnetwork, and has no file named hf_* or fm_*;
  * libmodemcommon contains no conditional on OPENNMSMODEM_HAVE_HF / OPENNMSMODEM_HAVE_FM, except the header that defines them;
  * libmodemhf includes no header of libmodemfm or libmodemnetwork, and libmodemfm none of libmodemhf or libmodemnetwork;
  * libmodemnetwork includes no header of libmodemhf or libmodemfm;
  * every file of libmodemhf is named hf_*, every file of libmodemfm is named fm_*.
Usage: check_separation.py <project root>
"""

import os
import re
import sys

LIBS = ("libmodemcommon", "libmodemhf", "libmodemfm", "libmodemnetwork")
FORBIDDEN = {
    "libmodemcommon": ("libmodemhf", "libmodemfm", "libmodemnetwork"),
    "libmodemhf": ("libmodemfm", "libmodemnetwork"),
    "libmodemfm": ("libmodemhf", "libmodemnetwork"),
    "libmodemnetwork": ("libmodemhf", "libmodemfm"),
}
PREFIX = {"libmodemhf": "hf_", "libmodemfm": "fm_"}
INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)
FEATURE = re.compile(r"OPENNMSMODEM_HAVE_(HF|FM)\b")


def main(root):
    src = os.path.join(root, "src")
    files = {lib: sorted(os.listdir(os.path.join(src, lib))) for lib in LIBS}
    errors = []
    for lib in LIBS:
        for name in files[lib]:
            path = os.path.join(src, lib, name)
            if lib in PREFIX and not name.startswith(PREFIX[lib]):
                errors.append(f"{lib}/{name}: the name does not start with {PREFIX[lib]}")
            if lib == "libmodemcommon" and name.startswith(("hf_", "fm_")):
                errors.append(f"{lib}/{name}: a mode-specific file in the common library")
            if not name.endswith((".c", ".h")):
                continue
            with open(path, encoding="utf-8") as f:
                text = f.read()
            for inc in INCLUDE.findall(text):
                for other in FORBIDDEN[lib]:
                    if inc in files[other]:
                        errors.append(f"{lib}/{name}: includes {inc}, which belongs to {other}")
            if lib == "libmodemcommon" and name != "modem_features.h" and FEATURE.search(text):
                errors.append(f"{lib}/{name}: conditional on a modem that the common library must not know")
    for e in errors:
        print("FAIL " + e)
    print("separation: %s" % ("FAIL" if errors else "ok"))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))
