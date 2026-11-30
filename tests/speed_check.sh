#!/usr/bin/env bash
# Every speed of every mode against VARA, nothing else: the compat phases of the night run (noise ramp up and down, every byte
# compared, the speeds seen on air listed), in strict mode (a speed that no BITRATE report showed fails the run).
# About one hour: HF 500/2300/2750 Hz about 40 min, FM narrow/wide about 20 min (times of the night run).
#
#   export VARA_CALL=<call> OPENNMSMODEM_CALL=<call>-1 DIGI_CALL=<call>-9
#   BUILD=/path/to/build tests/speed_check.sh [hf|fm|all]
# EXTRA_BENCH_ARGS adds bench arguments (for example "--opennmsmodem-drive-db -20"), TAG names the output folders (default speeds).
set -u
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="${WINEPREFIX_VARA:-$HOME/.wine-vara}"
VARA_HF_DIR="${VARA_HF_DIR:-C:\\VARA}"; VARA_FM_DIR="${VARA_FM_DIR:-C:\\VARA FM}"
GUI="${GUI:-on}"; GUI_DISPLAY="${GUI_DISPLAY:-auto}"
OUT="${OUT:-$HOME/opennmsmodem_speeds}"
BENCH="$SRC/tests/interop/opennmsmodem_vara_interop.py"
if [ -z "${BUILD:-}" ]; then
    for d in "$SRC/build-night" "$SRC/build" "$SRC/build-release"; do [ -x "$d/opennmsmodem" ] && { BUILD="$d"; break; }; done
fi
[ -x "${BUILD:-}/opennmsmodem" ] || { echo "set BUILD=/path/to/build" >&2; exit 1; }
mkdir -p "$OUT"
COMMON=(--wine-prefix "$PREFIX" --vara-hf-dir "$VARA_HF_DIR" --vara-fm-dir "$VARA_FM_DIR"
        --vara-call "${VARA_CALL:?set VARA_CALL}" --opennmsmodem-call "${OPENNMSMODEM_CALL:-$VARA_CALL-1}" --digi-call "${DIGI_CALL:-$VARA_CALL-9}"
        --vara-registered --fm-narrow-ini-set 'Setup/FM Mode=1' --fm-wide-ini-set "${FM_WIDE_SET:-Setup/FM Mode=2}"
        --color never --gui "$GUI" --gui-display "$GUI_DISPLAY" --gui-shots none
        --opennmsmodem-bin "$BUILD/opennmsmodem" --opennmsmodem-registered --compat --compat-strict ${EXTRA_BENCH_ARGS:-})
what="${1:-all}"
if [ "$what" = hf ] || [ "$what" = all ]; then
    python3 -X faulthandler "$BENCH" "${COMMON[@]}" --suites hf --hf-bws 500,2300,2750 \
        --compat-noise -66:-3:3 --compat-ramp-max 1100 --max-runtime 45 --out "$OUT/${TAG:-speeds}-hf"
fi
if [ "$what" = fm ] || [ "$what" = all ]; then
    python3 -X faulthandler "$BENCH" "${COMMON[@]}" --suites fm --fm-modes narrow,wide \
        --compat-noise -84:-30:3 --compat-ramp-max 1100 --max-runtime 25 --out "$OUT/${TAG:-speeds}-fm"
fi
echo "results: $OUT/${TAG:-speeds}-hf/summary.txt $OUT/${TAG:-speeds}-fm/summary.txt (look at the *-SPD-COVERAGE lines)"
