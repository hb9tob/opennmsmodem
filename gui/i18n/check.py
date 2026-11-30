"""Checks the language files against English: python3 -m i18n.check (run in the gui folder).

Prints the keys each language is missing (those show the English text), the keys it has but English does not,
and the keys whose {placeholders} differ from English. Exit status 1 when a language has unused keys or
placeholders that do not match English, because those would show the wrong text or break formatting.
"""

import string
import sys
import textwrap

from . import DEFAULT, LOAD_ERRORS, _languages, codes


def placeholders(text):
    return {field for _lit, field, _spec, _conv in string.Formatter().parse(text) if field}


def main():
    base = _languages[DEFAULT].STRINGS
    problems = 0
    for name, message in LOAD_ERRORS:
        print(f"language file {name}.py could not be loaded: {message}")
        problems += 1
    print(f"English ({DEFAULT}): {len(base)} keys")
    for code in codes():
        if code == DEFAULT:
            continue
        module = _languages[code]
        strings = module.STRINGS
        missing = sorted(set(base) - set(strings))
        unused = sorted(set(strings) - set(base))
        mismatched = [k for k in sorted(set(base) & set(strings))
                      if placeholders(base[k]) != placeholders(strings[k])]
        print(f"{code} ({module.NAME}): {len(strings) - len(unused)} of {len(base)} keys translated")
        if missing:
            print("  missing (English is shown):")
            for line in textwrap.wrap(", ".join(missing), 96, initial_indent="    ", subsequent_indent="    "):
                print(line)
        for key in unused:
            print(f"  not in English, unused: {key}")
        for key in mismatched:
            print(f"  placeholders differ from English: {key}")
        problems += len(unused) + len(mismatched)
    print("OK" if problems == 0 else f"{problems} problem(s) to fix")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
