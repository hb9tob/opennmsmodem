#!/usr/bin/env bash
# Full interoperability test of the FM modem of opennmsmodem against the original VARA FM running under Wine.
#
# It runs, with the real VARA FM as the peer of every case (opennmsmodem is never tested against itself):
#   - both FM modes (narrow and wide): network (command, data and KISS ports), audio path, connect and disconnect,
#     transfer matrix on every speed level, P2P, compression, CHAT, CQ, KISS / APRS, ping and autotune, noise, cancel
#     and reconnect cycles, the long tests, and the digipeater (VIA) links
# Every opennmsmodem station always runs in its real GUI window (GUI=on, checked after each case, on your $DISPLAY or a
# private Xvfb), but no screenshot or other image is written: only communication results are produced. The
# results are text and data: summary.txt, report.json, junit.xml and the logs of both modems and of the host ports.
#
# Usage:
#   tests/run_full_fm.sh --vara-call CALL [--wine-prefix DIR]
#     --vara-call CALL    the call VARA is licensed for (or VARA_CALL=CALL); no call is built in
#     --wine-prefix DIR   Wine prefix with VARA FM (or WINEPREFIX_VARA=DIR; default $HOME/.wine-vara)
# Other settings come from the environment, see tests/interop/run_all_tests.sh (VARA_REGISTERED, OPENNMSMODEM_CALL, DIGI_CALL,
# EXTRA_BENCH_ARGS, OUT, ...). Takes several hours.
# Results: $OUT (default ~/opennmsmodem_tests/<date>/full-fm*/); the exit status is 0 only when every case passed.
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
while [ $# -gt 0 ]; do
    case "$1" in
        --wine-prefix) [ $# -ge 2 ] || { echo "--wine-prefix needs a path" >&2; exit 1; }; WINEPREFIX_VARA="$2"; shift 2 ;;
        --wine-prefix=*) WINEPREFIX_VARA="${1#*=}"; shift ;;
        --vara-call) [ $# -ge 2 ] || { echo "--vara-call needs a call" >&2; exit 1; }; VARA_CALL="$2"; shift 2 ;;
        --vara-call=*) VARA_CALL="${1#*=}"; shift ;;
        -h | --help) sed -n '2,/^set -u/p' "${BASH_SOURCE[0]}" | sed '$d'; exit 0 ;;
        *) echo "run_full_fm: unknown argument $1" >&2; exit 1 ;;
    esac
done
[ -n "${VARA_CALL:-}" ] || { echo "run_full_fm: pass --vara-call CALL (the call VARA is licensed for) or export VARA_CALL" >&2; exit 1; }
export VARA_CALL
export WINEPREFIX_VARA="${WINEPREFIX_VARA:-$HOME/.wine-vara}"
export VARA_HF_DIR="${VARA_HF_DIR:-C:\\VARA}" VARA_FM_DIR="${VARA_FM_DIR:-C:\\VARA FM}"
[ -d "$WINEPREFIX_VARA/drive_c" ] || { echo "run_full_fm: $WINEPREFIX_VARA is not a Wine prefix (no drive_c)" >&2; exit 1; }
python3 -c 'import tkinter' 2>/dev/null || { echo "run_full_fm: the GUI needs tkinter (python3-tk / python3-tkinter)" >&2; exit 1; }
[ -n "${DISPLAY:-}" ] || command -v Xvfb >/dev/null 2>&1 || { echo "run_full_fm: no $DISPLAY and no Xvfb for the GUI windows" >&2; exit 1; }
export GUI=on GUI_SHOTS=none
exec "$HERE/interop/run_all_tests.sh" deps build full-fm
