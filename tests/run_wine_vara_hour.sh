#!/usr/bin/env bash
# One-hour compatibility check of opennmsmodem against the original VARA HF and VARA FM under Wine, on your own machine.
# Nothing is transmitted: the audio goes through virtual devices.
#
# Two passes, each with its own time budget, so the whole run, build included, ends in less than one hour:
#   1. Features (26 min, 60 % for HF and 40 % for FM, so FM is always reached): the quick bench on HF 2300 Hz and FM narrow with the
#      digipeater: audio paths and carrier detection,
#      every host command and its answer, connect and disconnect in both directions, data and compression (TEXT, FILES, OFF),
#      KISS and AX.25 (generic, CQ, short frames, beacons), the FM VIA rules, the FM digipeater, LISTEN, CLEANTXBUFFER, SSID
#      spellings, the CW ID and the encryption refusal. The FM ping and autotune start from the VARA FM window: try them by hand.
#      No new case starts after the budget; a case that was not reached is a SKIP in the report, never a PASS.
#   2. Modes and speeds (20 min): HF 500 / 2300 / 2750 Hz and FM narrow / wide, one link per mode with traffic both ways under a
#      noise ramp that walks every speed up and down, compared byte for byte, and the call the other way round.
# opennmsmodem is built with the registered speeds and runs in its GUI windows; VARA must be registered for the call.
#
# Usage:
#   tests/run_wine_vara_hour.sh --vara-call CALL [--wine-prefix PATH] [--features-minutes N] [--modes-minutes N]
#   --vara-call CALL         the call VARA is licensed for (or export VARA_CALL)
#   --wine-prefix PATH       Wine prefix with VARA HF in C:\VARA and VARA FM in C:\VARA FM (default: $WINEPREFIX_VARA)
#   --features-minutes N     budget of pass 1, shared by its HF and FM runs (default 26)
#   --modes-minutes N        budget of pass 2 (default 20)
# Environment: VARA_HF_DIR, VARA_FM_DIR, OPENNMSMODEM_CALL, DIGI_CALL, GUI (on|off), GUI_DISPLAY, FM_WIDE_SET.
# Result: ~/opennmsmodem_tests/hour-<date>/ with features-hf/, features-fm/ and modes/ (summary.txt, report.json, junit.xml, logs/), modes/COMPAT.txt
# and hour-<date>.tar.gz (the data without audio and images), and a PASS / FAIL line at the end.
set -u
SRC="${SRC:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
FEAT_MIN=26; MODES_MIN=20; PREFIX="${WINEPREFIX_VARA:-$HOME/.wine-vara}"
while [ $# -gt 0 ]; do
    case "$1" in
        --vara-call) VARA_CALL="${2:?--vara-call needs a call}"; shift 2 ;;
        --wine-prefix) PREFIX="${2:?--wine-prefix needs a path}"; shift 2 ;;
        --features-minutes) FEAT_MIN="${2:?--features-minutes needs a number}"; shift 2 ;;
        --modes-minutes) MODES_MIN="${2:?--modes-minutes needs a number}"; shift 2 ;;
        *) echo "unknown argument $1" >&2; exit 1 ;;
    esac
done
VARA_HF_DIR="${VARA_HF_DIR:-C:\\VARA}"
VARA_FM_DIR="${VARA_FM_DIR:-C:\\VARA FM}"
[ -n "${VARA_CALL:-}" ] || { echo "run_wine_vara_hour: pass --vara-call CALL (the call VARA is licensed for) or export VARA_CALL" >&2; exit 1; }
OPENNMSMODEM_CALL="${OPENNMSMODEM_CALL:-$VARA_CALL-1}"
DIGI_CALL="${DIGI_CALL:-$VARA_CALL-9}"
GUI="${GUI:-on}"; GUI_DISPLAY="${GUI_DISPLAY:-auto}"
FM_NARROW_SET='Setup/FM Mode=1'
FM_WIDE_SET="${FM_WIDE_SET:-Setup/FM Mode=2}"
die() { echo "run_wine_vara_hour: $*" >&2; exit 1; }

for p in python3 cmake wine pactl parec pacat; do command -v "$p" >/dev/null 2>&1 || die "$p not found: install it"; done
if [ "$GUI" = on ]; then
    python3 -c 'import tkinter' 2>/dev/null || die "the GUI needs tkinter (python3-tk / python3-tkinter), or run with GUI=off"
    [ -n "${DISPLAY:-}" ] || command -v Xvfb >/dev/null 2>&1 || die "no \$DISPLAY and no Xvfb for the GUI windows"
fi
[ -d "$PREFIX/drive_c" ] || die "$PREFIX is not a Wine prefix (no drive_c)"
find "$PREFIX/drive_c" -maxdepth 3 \( -iname 'VARA.exe' -o -iname 'VARAHF.exe' \) 2>/dev/null | grep -q . || die "VARA.exe (VARA HF) not found in $PREFIX/drive_c"
find "$PREFIX/drive_c" -maxdepth 3 \( -iname 'VARAFM.exe' -o -iname 'VARA FM.exe' \) 2>/dev/null | grep -q . || die "VARAFM.exe (VARA FM) not found in $PREFIX/drive_c"

OUT=~/opennmsmodem_tests/hour-$(date +%Y%m%d-%H%M%S)
mkdir -p "$OUT"
START=$(date +%s)

BUILD="$SRC/build-hour"
echo "==== build ($(date +%H:%M)) ===="
cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_PULSE=ON -DOPENNMSMODEM_REGISTERED=ON -DOPENNMSMODEM_TESTS=OFF >"$OUT/build.log" 2>&1 &&
    cmake --build "$BUILD" -j"$(nproc)" >>"$OUT/build.log" 2>&1 || { tail -n 30 "$OUT/build.log"; die "build failed: $OUT/build.log"; }
[ -x "$BUILD/opennmsmodem" ] || die "$BUILD/opennmsmodem was not built"

python3 "$SRC/tests/interop/selftest_compat.py" >"$OUT/selftest.log" 2>&1 || { cat "$OUT/selftest.log"; die "selftest_compat failed"; }

COMMON=(--wine-prefix "$PREFIX" --vara-hf-dir "$VARA_HF_DIR" --vara-fm-dir "$VARA_FM_DIR"
        --vara-call "$VARA_CALL" --opennmsmodem-call "$OPENNMSMODEM_CALL" --digi-call "$DIGI_CALL" --vara-registered
        --fm-narrow-ini-set "$FM_NARROW_SET" --fm-wide-ini-set "$FM_WIDE_SET" --color never --gui "$GUI" --gui-display "$GUI_DISPLAY"
        --opennmsmodem-bin "$BUILD/opennmsmodem" --opennmsmodem-registered)
BENCH="$SRC/tests/interop/opennmsmodem_vara_interop.py"
# The two audio paths of a bench run share the sound server and the CPU with VARA under Wine: on a loaded machine the server stops
# delivering audio and the simultaneous-transfer cases cannot be judged. Say so before the run starts.
CORES=$(nproc); LOAD=$(cut -d' ' -f1 /proc/loadavg 2>/dev/null || echo 0)
if awk -v l="$LOAD" -v c="$CORES" 'BEGIN { exit !(l > c * 0.7) }'; then
    echo "warning: load average $LOAD on $CORES CPU(s): close browsers and other programs, otherwise the sound server may stall and cases end INCONCLUSIVE" >&2
fi
# A hard stop a few minutes after each budget: the bench writes its reports when it is told to end.
GRACE=5

FEAT_HF=$(( FEAT_MIN * 60 / 100 )); [ "$FEAT_HF" -ge 1 ] || FEAT_HF=1
FEAT_FM=$(( FEAT_MIN - FEAT_HF )); [ "$FEAT_FM" -ge 1 ] || FEAT_FM=1
echo "==== pass 1a: HF features, $FEAT_HF min ($(date +%H:%M)) ===="
timeout -s TERM -k 60 $(( (FEAT_HF + GRACE) * 60 )) \
    python3 -X faulthandler "$BENCH" "${COMMON[@]}" --suites hf \
        --quick --hf-bws 2300 --max-runtime "$FEAT_HF" --out "$OUT/features-hf"
r1a=$?

echo "==== pass 1b: FM features, $FEAT_FM min ($(date +%H:%M)) ===="
timeout -s TERM -k 60 $(( (FEAT_FM + GRACE) * 60 )) \
    python3 -X faulthandler "$BENCH" "${COMMON[@]}" --suites fm \
        --quick --fm-modes narrow --max-runtime "$FEAT_FM" --out "$OUT/features-fm"
r1b=$?
r1=$(( r1a != 0 || r1b != 0 ))

echo "==== pass 2: modes and speeds, $MODES_MIN min ($(date +%H:%M)) ===="
timeout -s TERM -k 60 $(( (MODES_MIN + GRACE) * 60 )) \
    python3 -X faulthandler "$BENCH" "${COMMON[@]}" \
        --hf-bws 500,2300,2750 --fm-modes narrow,wide --compat --compat-minutes "$MODES_MIN" --max-runtime "$MODES_MIN" \
        --out "$OUT/modes"
r2=$?

( cd "$OUT" && tar --exclude='*.wav' --exclude='*.png' -czf "hour-$(basename "$OUT").tar.gz" features-hf features-fm modes build.log selftest.log 2>/dev/null )
echo
echo "==== result ===="
for d in features-hf features-fm modes; do
    echo "---- $d ----"
    [ -f "$OUT/$d/summary.txt" ] && tail -n 25 "$OUT/$d/summary.txt"
done
[ -f "$OUT/modes/COMPAT_ALL.txt" ] && cat "$OUT/modes/COMPAT_ALL.txt"
skipped=0
for d in features-hf features-fm; do
    n=$(grep -m1 '^TOTAL' "$OUT/$d/summary.txt" 2>/dev/null | sed -n 's/.*SKIP *\([0-9]*\).*/\1/p')
    skipped=$(( skipped + ${n:-0} ))
done
echo "features: HF status $r1a, FM status $r1b, $skipped case(s) skipped; modes and speeds: status $r2; $(( ($(date +%s) - START) / 60 )) min"
echo "data: $OUT/hour-$(basename "$OUT").tar.gz"
if [ "$r1" -eq 0 ] && [ "$r2" -eq 0 ]; then echo "RESULT: PASS"; exit 0; fi
echo "RESULT: FAIL"
exit 1
