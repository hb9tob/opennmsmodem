#!/usr/bin/env bash
# Full test of opennmsmodem against the original VARA HF and VARA FM running under Wine, on your own machine.
#
# What it covers (all with every opennmsmodem station shown in its real GUI window, checked after each case):
#   build + unit   CMake build (warnings as errors), CTest without the tests that run opennmsmodem against itself, GUI tests
#   main           every case, VARA HF 500/2300/2750 Hz and VARA FM
#                  narrow/wide: network (command, data and KISS ports) and on air (audio path, connect, transfer matrix,
#                  P2P / WINLINK, compression, CHAT, CQ, KISS/APRS, FM digipeater)
#   unreg          unregistered opennmsmodem (speed limits, refused digipeated links)
#   enc            VARA with encryption on (no link may carry ciphertext)
#   robust         stress, audio latency, weak and near-clipping drive
#
# Usage:
#   tests/run_wine_vara_full.sh [PHASE ...]       default: build main unreg enc robust
#   tests/run_wine_vara_full.sh --vara-call CALL --wine-prefix $HOME/.wine-vara [PHASE ...]   (or WINEPREFIX_VARA=...)
#   tests/run_wine_vara_full.sh quick             build, then the quick bench against VARA (about an hour)
#   tests/run_wine_vara_full.sh compat [ARGS]     every mode and every speed, in under an hour, data only (run_wine_vara_compat.sh)
# tests/run_wine_vara_last.sh runs the same matrix plus the compatibility run.
# Every test has the real VARA HF or VARA FM as its peer; none runs opennmsmodem against opennmsmodem.
#
# Defaults (override from the environment):
#   WINEPREFIX_VARA=$HOME/.wine-vara   Wine prefix with VARA HF (C:\VARA) and VARA FM (C:\VARA FM)
#   VARA_HF_DIR='C:\VARA'  VARA_FM_DIR='C:\VARA FM'
# Required: the call VARA is licensed for, as --vara-call CALL or VARA_CALL=CALL (no call is built in). OPENNMSMODEM_CALL and
# DIGI_CALL default to CALL-1 and CALL-9; set them to use other calls.
#   GUI=on|off             GUI windows of the stations (on: your $DISPLAY, else a private Xvfb)
# Results: ~/opennmsmodem_tests/matrix-<date>/ (MATRIX.txt is the pass/fail table, <run>/report.json and logs/ per run,
# GUI screenshots in logs/gui_*.png).
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# --wine-prefix PATH (or WINEPREFIX_VARA in the environment): the Wine prefix that holds VARA HF and VARA FM.
while [ $# -gt 0 ]; do
    case "$1" in
        --wine-prefix) [ $# -ge 2 ] || { echo "--wine-prefix needs a path" >&2; exit 1; }; WINEPREFIX_VARA="$2"; shift 2 ;;
        --vara-call) [ $# -ge 2 ] || { echo "--vara-call needs a call" >&2; exit 1; }; VARA_CALL="$2"; shift 2 ;;
        --vara-call=*) VARA_CALL="${1#*=}"; shift ;;
        --wine-prefix=*) WINEPREFIX_VARA="${1#*=}"; shift ;;
        *) break ;;
    esac
done
export WINEPREFIX_VARA="${WINEPREFIX_VARA:-$HOME/.wine-vara}"
export VARA_HF_DIR="${VARA_HF_DIR:-C:\\VARA}"
export VARA_FM_DIR="${VARA_FM_DIR:-C:\\VARA FM}"
export GUI="${GUI:-on}"
[ -n "${VARA_CALL:-}" ] || { echo "run_wine_vara_full: pass --vara-call CALL (the call VARA is licensed for) or export VARA_CALL" >&2; exit 1; }
export VARA_CALL

die() { echo "run_wine_vara_full: $*" >&2; exit 1; }

# Preflight: everything the bench needs, checked before anything long starts.
[ -d "$WINEPREFIX_VARA/drive_c" ] || die "$WINEPREFIX_VARA is not a Wine prefix (no drive_c)"
for p in python3 cmake wine pactl parec pacat; do command -v "$p" >/dev/null 2>&1 || die "$p not found: install it"; done
if [ "$GUI" = on ]; then
    python3 -c 'import tkinter' 2>/dev/null || die "the GUI needs tkinter (python3-tk / python3-tkinter), or run with GUI=off"
    [ -n "${DISPLAY:-}" ] || command -v Xvfb >/dev/null 2>&1 || die "no \$DISPLAY and no Xvfb for the GUI windows"
fi
c="$WINEPREFIX_VARA/drive_c"
hf=$(find "$c" -maxdepth 3 \( -iname 'VARA.exe' -o -iname 'VARAHF.exe' \) 2>/dev/null | head -1)
fm=$(find "$c" -maxdepth 3 \( -iname 'VARAFM.exe' -o -iname 'VARA FM.exe' \) 2>/dev/null | head -1)
[ -n "$hf" ] || die "VARA.exe (VARA HF) not found in $c: set WINEPREFIX_VARA / VARA_HF_DIR"
[ -n "$fm" ] || die "VARAFM.exe (VARA FM) not found in $c: set WINEPREFIX_VARA / VARA_FM_DIR"
echo "VARA HF: $hf"; echo "VARA FM: $fm"; echo "GUI: $GUI"

if [ "${1:-}" = compat ]; then
    shift
    exec "$HERE/run_wine_vara_compat.sh" --vara-call "$VARA_CALL" --wine-prefix "$WINEPREFIX_VARA" "$@"
fi

if [ "${1:-}" = quick ]; then
    export OUT="${OUT:-$HOME/opennmsmodem_tests/quick-$(date +%Y%m%d-%H%M%S)}"
    exec env WINEPREFIX_VARA="$WINEPREFIX_VARA" VARA_HF_DIR="$VARA_HF_DIR" VARA_FM_DIR="$VARA_FM_DIR" GUI="$GUI" \
        CTEST_EXCLUDE='^t_link' "$HERE/interop/run_all_tests.sh" deps build unit legacy
fi
exec "$HERE/opennmsmodem_interop_matrix.sh" "$@"
