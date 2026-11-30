#!/usr/bin/env bash
# Definitive test of opennmsmodem against the latest VARA HF (4.9.3) and VARA FM (4.4.3) under Wine, on your own machine.
#
#   1. tests/opennmsmodem_interop_matrix.sh: build with warnings as errors, unit and GUI tests, then every case of the
#      bench on VARA HF 500/2300/2750 Hz and VARA FM narrow/wide (network ports, audio path, connect, transfer matrix, P2P / WINLINK,
#      compression, CHAT, CQ, KISS/APRS, FM digipeater), unregistered opennmsmodem,
#      VARA with encryption on, stress, audio latency, weak and near-clipping drive.
#   2. tests/run_wine_vara_compat.sh: every mode and every speed with traffic both ways under a noise ramp.
# opennmsmodem answers the version VARA answers to VERSION. Every opennmsmodem runs in its GUI window; every case has the real VARA as peer.
#
# Usage: tests/run_wine_vara_last.sh --vara-call CALL [--wine-prefix PATH] [--minutes N]
#   --minutes N   time budget of the compatibility run (default 28)
# Environment as in run_wine_vara_full.sh (VARA_HF_DIR, VARA_FM_DIR, OPENNMSMODEM_CALL, DIGI_CALL, GUI, GUI_DISPLAY, FM_WIDE_SET).
# The run takes several hours. Result: the table and the verdict printed at the end; the data under ~/opennmsmodem_tests/
# (matrix-<date>/ with MATRIX.txt, compat-<date>/<prefix name>/run/COMPAT_ALL.txt and its .tar.gz). Exit status 0 only when nothing failed.
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MINUTES=28
while [ $# -gt 0 ]; do
    case "$1" in
        --vara-call) VARA_CALL="${2:?--vara-call needs a call}"; shift 2 ;;
        --wine-prefix) WINEPREFIX_VARA="${2:?--wine-prefix needs a path}"; shift 2 ;;
        --minutes) MINUTES="${2:?--minutes needs a number}"; shift 2 ;;
        *) echo "unknown argument $1" >&2; exit 1 ;;
    esac
done
[ -n "${VARA_CALL:-}" ] || { echo "run_wine_vara_last: pass --vara-call CALL (the call VARA is licensed for)" >&2; exit 1; }
export WINEPREFIX_VARA="${WINEPREFIX_VARA:-$HOME/.wine-vara}" VARA_CALL
START=$(date +%s)

echo "######## 1/2: full matrix ########"
"$HERE/opennmsmodem_interop_matrix.sh" --wine-prefix "$WINEPREFIX_VARA" --vara-call "$VARA_CALL"
rc_matrix=$?
echo "######## 2/2: every mode and every speed ########"
"$HERE/run_wine_vara_compat.sh" --wine-prefix "$WINEPREFIX_VARA" --vara-call "$VARA_CALL" --minutes "$MINUTES"
rc_compat=$?

MATRIX=$(ls -dt ~/opennmsmodem_tests/matrix-* 2>/dev/null | head -1)
echo
echo "######## verdict ########"
ver=$(grep -rhoE "answers 'VERSION VARA (HF|FM) v[0-9.]+'" "$MATRIX"/*/bench.log 2>/dev/null | sort -u | tr '\n' ' ')
echo "VARA under test: ${ver:-unknown (see bench.log)}"
failed=unknown
if [ -f "$MATRIX/MATRIX.txt" ]; then
    grep -q "^none: opennmsmodem interoperates" "$MATRIX/MATRIX.txt" && failed=0 || failed=1
fi
echo "matrix: status $rc_matrix, failed cases: $([ "$failed" = 0 ] && echo none || echo "see $MATRIX/MATRIX.txt")"
echo "compatibility run: status $rc_compat"
if [ "$failed" = 0 ] && [ "$rc_matrix" -eq 0 ] && [ "$rc_compat" -eq 0 ]; then
    echo "RESULT: PASS - opennmsmodem is compatible with this VARA in every mode, every speed the channel allowed, and every function tested"
    rc=0
else
    echo "RESULT: FAIL - send $MATRIX and the newest ~/opennmsmodem_tests/compat-*/compat-*.tar.gz for analysis"
    rc=1
fi
echo "$(( ($(date +%s) - START) / 60 )) min"
exit $rc
