#!/usr/bin/env bash
# Build, unit tests and the two ramps that exercise the HF x2 gate and the FM lead-in, against VARA under Wine.
# Usage (from anywhere):
#   export VARA_CALL=<call> OPENNMSMODEM_CALL=<call>-1 DIGI_CALL=<call>-9
#   PROJ=/path/to/opennmsmodem bash full_check.sh [all|build|ctest|hf|fm]
# ZIPS="a.zip b.zip" unpacks those archives over PROJ before the build. Default step "all": build, ctest, HF 500 Hz ramp,
# FM wide ramp. OUT (default ~/opennmsmodem_wavs) receives the logs and recordings.
set -u
PROJ="${PROJ:?set PROJ to the project root}"
STEP="${1:-all}"
BUILD="${BUILD:-$PROJ/build-night}"
OUT="${OUT:-$HOME/opennmsmodem_wavs}"
: "${VARA_CALL:?}" "${OPENNMSMODEM_CALL:?}" "${DIGI_CALL:?}"
export OUT BUILD

do_build() {
    for z in ${ZIPS:-}; do unzip -o "$z" -d "$PROJ" || return 1; done
    cmake -S "$PROJ" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_REGISTERED=ON || return 1
    cmake --build "$BUILD" -j"$(nproc)" || return 1
    ls -l "$BUILD/opennmsmodem" "$BUILD/chansim"
}
do_ctest() {
    # /usr/local/sbin/ctest may be a broken pip wrapper: prefer the system one.
    local ct=ctest
    for c in /usr/bin/ctest /usr/local/bin/ctest; do [ -x "$c" ] && { ct="$c"; break; }; done
    (cd "$BUILD" && "$ct" -j"$(nproc)" --output-on-failure)
}
do_hf() {
    ONLY=hf BUILD="$BUILD" OUT="$OUT/hfgate" bash "$PROJ/tests/record_failing_phases.sh" run
    echo "--- HF result: bytes written vs delivered"
    L=$(ls -d "$OUT"/hfgate/*/logs 2>/dev/null | head -1); [ -z "$L" ] && L=$(find "$OUT/hfgate" -name host_vara_vara.log -printf '%h\n' | head -1)
    grep "D> " "$L/host_opennmsmodem_opennmsmodem.log" | awk '{s+=$4} END{print "written",s}'
    grep "<D " "$L/host_vara_vara.log" | tail -1 | grep -o "data port total [0-9]*"
    echo "(the two numbers must be equal; ignore a 64-byte tail line if one is printed)"
    echo "--- x2 turns:"; grep -c "tx L[0-9]*x2" "$L/opennmsmodem_opennmsmodem_hf_2300.log"
}
do_fm() {
    ONLY=fm BUILD="$BUILD" OUT="$OUT/fmgate" bash "$PROJ/tests/record_failing_phases.sh" run
}
case "$STEP" in
    build) do_build ;;
    ctest) do_ctest ;;
    hf) do_hf ;;
    fm) do_fm ;;
    all) do_build && { do_ctest || echo "ctest failed: continuing with the bench"; } && do_hf && do_fm ;;
    *) echo "unknown step $STEP"; exit 2 ;;
esac
