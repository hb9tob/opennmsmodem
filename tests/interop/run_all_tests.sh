#!/usr/bin/env bash
# run_all_tests.sh: every opennmsmodem test on one machine, from the unit tests to the on-air interoperability bench
# against the original VARA HF and VARA FM under Wine.
#
# Usage (from anywhere):
#   tests/interop/run_all_tests.sh [STAGE ...]
#
# Stages (default: all except full and enc):
#   deps     check the programs the tests need
#   build    configure and build opennmsmodem with the PulseAudio backend (WERROR=ON: warnings are errors)
#   unit     CTest unit and CLI tests (t_link, t_host, ...) and the GUI tests
#   self     bench self-test: a second opennmsmodem plays VARA (no Wine)
#   legacy   bench against Wine VARA HF + FM (quick)
#   full     bench --full-test: every bandwidth, both FM modes, digipeater (hours)
#   full-hf  the full test of the HF modem alone against Wine VARA HF: communication results only (no images)
#   full-fm  the full test of the FM modem alone against Wine VARA FM: communication results only (no images)
#   enc      bench encryption tests (needs ENC_HF_SETS / ENC_FM_SETS below)
#   open     open-self and open-legacy: only the cases still being worked on (OPEN_* below)
#   open-self  the open cases of the self-test (OPEN_SELF): a second opennmsmodem plays VARA (no Wine)
#   xara-vara  the open legacy cases with xara in opennmsmodem's place against VARA (needs XARA_BIN)
#   xara-peer  the open legacy cases of opennmsmodem against xara in VARA's place (needs XARA_BIN)
#   unreg    unregistered opennmsmodem (second build without OPENNMSMODEM_REGISTERED) against VARA,
#            every HF bandwidth and both FM modes: speed limits, compression, refused FM VIA links
#   stress   large transfers (STRESS_BULK_SCALE), many connect cycles (STRESS_CYCLES), noise, collisions
#   latency  the quick bench with longer audio loopbacks (LATENCIES, ms): USB sound cards, remote rigs
#   drive    the quick bench with other opennmsmodem drive levels (DRIVES, dB)
#   all      deps build unit self legacy
#   complete deps build unit self full unreg stress latency drive enc (hours)
#
# The bench shows every opennmsmodem station in the real GUI (gui/): GUI=on (default) opens one window per station on the
# screen of your session ($DISPLAY, so you can watch them; a private Xvfb when there is none), and the bench checks it
# after every test case; GUI=off runs without windows.
#
# Every setting below can be overridden from the environment, e.g.
#   WINEPREFIX_VARA=~/.wine-vara VARA_CALL=TEST0 tests/interop/run_all_tests.sh legacy
#
# Results: $OUT/<stage>/ (summary.txt, report.json, junit.xml, logs/) and $OUT/summary.txt for the whole run.

set -u

# ---------------------------------------------------------------------------------------------------------------
# Settings
# ---------------------------------------------------------------------------------------------------------------
WINEPREFIX_VARA="${WINEPREFIX_VARA:-${WINEPREFIX:-$HOME/.wine-vara}}" # Wine prefix holding VARA HF and VARA FM
VARA_HF_DIR="${VARA_HF_DIR:-C:\\VARA}"                    # VARA HF folder (Windows path in the prefix, or a Linux path)
VARA_FM_DIR="${VARA_FM_DIR:-C:\\VARA FM}"                 # VARA FM folder
VARA_CALL="${VARA_CALL:-TEST0}"                         # call VARA is licensed for: set it to your own; no real call is built in
OPENNMSMODEM_CALL="${OPENNMSMODEM_CALL:-$VARA_CALL-1}"   # call of the opennmsmodem under test
DIGI_CALL="${DIGI_CALL:-$VARA_CALL-9}"                   # call of the opennmsmodem FM digipeater
VARA_REGISTERED="${VARA_REGISTERED:-yes}"                # yes: VARA is registered (FM VIA tests must then pass)
OPENNMSMODEM_REGISTERED="${OPENNMSMODEM_REGISTERED:-$VARA_REGISTERED}"   # yes: build and run opennmsmodem with the registered speeds, like VARA
HF_BWS="${HF_BWS:-2300}"                                 # HF bandwidths of the quick runs (500,2300,2750 for all)
FM_MODES="${FM_MODES:-narrow}"                           # FM modes of the quick runs (narrow,wide for both)
GUI="${GUI:-on}"                                         # on: every opennmsmodem of the bench runs in its GUI window, checked after each case; off: no windows
GUI_SHOTS="${GUI_SHOTS:-all}"                            # screenshots of the GUI windows after the cases: all, fail or none
GUI_DISPLAY="${GUI_DISPLAY:-auto}"                       # X display of the GUI windows: auto ($DISPLAY, else a private Xvfb), xvfb or current
EXTRA_BENCH_ARGS="${EXTRA_BENCH_ARGS:-}"                 # extra bench arguments, e.g. "--timeout-scale 1.5"
CMAKE_ARGS="${CMAKE_ARGS:-}"                             # extra CMake arguments, e.g. "-DOPENNMSMODEM_REGISTERED=ON"
WERROR="${WERROR:-OFF}"                                  # ON: build with warnings as errors (-DOPENNMSMODEM_WERROR=ON)
CMAKE="${CMAKE:-}"                                       # cmake program (default: the first one on PATH that runs)
CTEST_EXCLUDE="${CTEST_EXCLUDE:-}"                        # regular expression of the CTest tests the unit stage skips
CTEST="${CTEST:-}"                                       # ctest program (default: the one next to cmake, else the first that runs)
# Open stages: bench test ids (regular expressions, matched as with --only) of the cases still being worked on, and
# of the cases the latest changes should turn to PASS. Everything else is not run.
OPEN_CASES='(-B-SSID-|-K-X2V-GENERIC-(SHORT|SHORT-FIRST|3-TEXT-FIRST|OPAQUE|[1-4]-[A-Z]+)$|-K-DCD$|-K-SYMMETRY$|-N0[3-7]$|-N1[01]$|-B-CQ|-B-DURING[37]-|-B-NOISE-|-B-COMP2-|-DIGI-X2V$|-PROBE$|-AUD00$)'
OPEN_LEGACY="${OPEN_LEGACY:-$OPEN_CASES}"
OPEN_SELF="${OPEN_SELF:-(-B-DURING|-K-DCD$|-B-SSID-|-N0[34]$|-B-CQ)}"
# xara stages: xara, an independent open VARA-compatible modem. A case that fails for
# opennmsmodem against VARA but passes for xara points at opennmsmodem; one that fails for both points at what the two
# share. XARA_BIN is the xara program (cargo build --release puts it in target/release/xara).
XARA_BIN="${XARA_BIN:-$(command -v xara || true)}"
# Encryption stage: VARA .ini keys that switch its link encryption on (space-separated SECTION/KEY=VALUE).
ENC_HF_SETS="${ENC_HF_SETS:-Setup/Encryption=1 Setup/Password encryption=0123456789ABCDEF}"
ENC_FM_SETS="${ENC_FM_SETS:-Setup/Encryption=1 Setup/Password encryption=0123456789ABCDEF}"
# VARAFM.ini keys that select each FM mode (space-separated SECTION/KEY=VALUE). VARA FM writes FM Mode=1 for NARROW and FM Mode=2 for WIDE;
# for WIDE set it to Wide once in the VARA FM settings and copy the value it writes here if it is not 2. Empty: VARA FM
# runs in the mode it was left in, and the bench probes it (FMxxx-PROBE) before the FM air tests.
FM_NARROW_SETS="${FM_NARROW_SETS-Setup/FM Mode=1}"
FM_WIDE_SETS="${FM_WIDE_SETS-Setup/FM Mode=2}"
# Stages unreg, stress, latency, drive, midnight, dual.
FULL_HF_BWS="${FULL_HF_BWS:-500,2300,2750}"                # HF bandwidths of the unreg and stress stages
FULL_FM_MODES="${FULL_FM_MODES:-narrow,wide}"              # FM modes of the unreg and stress stages
STRESS_BULK_SCALE="${STRESS_BULK_SCALE:-4}"                # scale of the bulk transfers of the stress stage
STRESS_CYCLES="${STRESS_CYCLES:-20}"                       # connect/disconnect cycles of the stress stage

LATENCIES="${LATENCIES:-150 300}"                          # audio loopback latencies of the latency stage (ms)
DRIVES="${DRIVES:--20 -1}"                                 # opennmsmodem drive levels of the drive stage (dB)

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$(cd "$HERE/../.." && pwd)"
BUILD="${BUILD:-$SRC/build-tests}"
OUT="${OUT:-$HOME/opennmsmodem_tests/$(date +%Y%m%d-%H%M%S)}"
BENCH="$HERE/opennmsmodem_vara_interop.py"
BIN="$BUILD/opennmsmodem"
BUILD_UNREG="${BUILD_UNREG:-$BUILD-unreg}"
BIN_UNREG="$BUILD_UNREG/opennmsmodem"

mkdir -p "$OUT"
SUMMARY="$OUT/summary.txt"
: >"$SUMMARY"
FAILED=0

# First program of the list that exists and answers --version (a broken wrapper earlier on PATH is skipped).
first_working() {
    local c
    for c in "$@"; do
        [ -n "$c" ] && [ -x "$c" ] && "$c" --version >/dev/null 2>&1 && { printf '%s' "$c"; return 0; }
    done
    return 1
}

find_tools() {
    local p cands=() dir
    if [ -z "$CMAKE" ]; then
        IFS=: read -r -a p <<<"$PATH"
        for dir in "${p[@]}"; do cands+=("$dir/cmake"); done
        CMAKE="$(first_working "${cands[@]}" /usr/bin/cmake /usr/local/bin/cmake)" || CMAKE=cmake
    fi
    if [ -z "$CTEST" ]; then
        dir="$(dirname "$(readlink -f "$(command -v "$CMAKE")" 2>/dev/null || echo /usr/bin/cmake)")"
        cands=("$dir/ctest" /usr/bin/ctest /usr/local/bin/ctest)
        IFS=: read -r -a p <<<"$PATH"
        for dir in "${p[@]}"; do cands+=("$dir/ctest"); done
        CTEST="$(first_working "${cands[@]}")" || CTEST=ctest
    fi
}
find_tools

say() { printf '\n==== %s ====\n' "$*"; }
record() { printf '%-10s %s\n' "$1" "$2" | tee -a "$SUMMARY"; [ "$2" = PASS ] || [ "$2" = SKIP ] || FAILED=1; }

# Linux path of a VARA folder given as a Windows path inside the prefix (C:\X -> $WINEPREFIX_VARA/drive_c/X).
linux_dir() {
    local d="$1"
    case "$d" in
        [A-Za-z]:\\*|[A-Za-z]:/*)
            local drive rest
            drive="$(printf '%s' "${d:0:1}" | tr 'A-Z' 'a-z')"
            rest="${d:2}"
            rest="${rest//\\//}"
            printf '%s/drive_%s%s' "$WINEPREFIX_VARA" "$drive" "$rest" ;;
        *) printf '%s' "$d" ;;
    esac
}

# One SECTION/KEY=VALUE assignment per line; a key may contain spaces, so a list is split on the SECTION/ prefix of the
# next assignment.
split_sets() {
    [ -n "$1" ] && printf '%s\n' "$1" | sed 's# \([A-Za-z]*/\)#\n\1#g'
}

bench_common() {
    BENCH_ARGS=(--wine-prefix "$WINEPREFIX_VARA" --vara-hf-dir "$VARA_HF_DIR" --vara-fm-dir "$VARA_FM_DIR"
        --vara-call "$VARA_CALL" --opennmsmodem-call "$OPENNMSMODEM_CALL" --digi-call "$DIGI_CALL"
        --opennmsmodem-bin "$BIN" --color never --gui "$GUI" --gui-shots "$GUI_SHOTS" --gui-display "$GUI_DISPLAY")
    [ "$VARA_REGISTERED" = yes ] && BENCH_ARGS+=(--vara-registered)
    [ "$OPENNMSMODEM_REGISTERED" = yes ] && BENCH_ARGS+=(--opennmsmodem-registered)
    local s
    while IFS= read -r s; do [ -n "$s" ] && BENCH_ARGS+=(--fm-narrow-ini-set "$s"); done < <(split_sets "$FM_NARROW_SETS")
    while IFS= read -r s; do [ -n "$s" ] && BENCH_ARGS+=(--fm-wide-ini-set "$s"); done < <(split_sets "$FM_WIDE_SETS")
    # shellcheck disable=SC2206
    [ -n "$EXTRA_BENCH_ARGS" ] && BENCH_ARGS+=($EXTRA_BENCH_ARGS)
}

run_bench() {
    local name="$1"
    shift
    say "bench: $name"
    python3 "$BENCH" "$@" --out "$OUT/$name"
    local rc=$?
    case $rc in
        0) record "$name" PASS ;;
        1) record "$name" "FAIL (see $OUT/$name/summary.txt)" ;;
        2) record "$name" "BAD-OPTIONS" ;;
        *) record "$name" "NOT-RUN (status $rc, see $OUT/$name/bench.log)" ;;
    esac
}

# ---------------------------------------------------------------------------------------------------------------
# Stages
# ---------------------------------------------------------------------------------------------------------------
stage_deps() {
    say "dependencies"
    local missing=()
    for p in python3 cc pactl parec pacat wine; do command -v "$p" >/dev/null 2>&1 || missing+=("$p"); done
    "$CMAKE" --version >/dev/null 2>&1 || missing+=("a working cmake (set CMAKE=/usr/bin/cmake)")
    "$CTEST" --version >/dev/null 2>&1 || missing+=("a working ctest (set CTEST=/usr/bin/ctest)")
    command -v Xvfb >/dev/null 2>&1 || [ -n "${DISPLAY:-}" ] || missing+=("Xvfb (or an X display)")
    if [ "$GUI" = on ]; then
        if [ "$GUI_DISPLAY" = xvfb ] || [ -z "${DISPLAY:-}" ]; then
            command -v Xvfb >/dev/null 2>&1 || missing+=("Xvfb (no screen to show the GUI windows: set DISPLAY, or GUI=off)")
        fi
        python3 -c 'import tkinter' >/dev/null 2>&1 || missing+=("python3 tkinter (GUI=off to skip the GUI windows)")
        command -v import >/dev/null 2>&1 || [ "$GUI_SHOTS" = none ] || echo "note: ImageMagick 'import' not found: no screenshots of the GUI windows"
    fi
    pactl info >/dev/null 2>&1 || missing+=("a running PulseAudio / PipeWire server")
    if [ ! -d "$WINEPREFIX_VARA" ]; then
        missing+=("Wine prefix: the folder $WINEPREFIX_VARA does not exist (set WINEPREFIX_VARA to the folder that holds drive_c)")
    elif [ ! -d "$WINEPREFIX_VARA/drive_c" ]; then
        missing+=("Wine prefix: $WINEPREFIX_VARA has no drive_c folder")
    else
        local hf fm
        hf="$(linux_dir "$VARA_HF_DIR")"
        fm="$(linux_dir "$VARA_FM_DIR")"
        [ -d "$hf" ] || missing+=("VARA HF folder $hf (VARA_HF_DIR=$VARA_HF_DIR)")
        [ -d "$fm" ] || missing+=("VARA FM folder $fm (VARA_FM_DIR=$VARA_FM_DIR)")
    fi
    if [ ${#missing[@]} -eq 0 ]; then
        record deps PASS
    else
        printf 'missing: %s\n' "${missing[@]}"
        echo "GUI windows: Fedora python3-tkinter, Debian python3-tk (optional: pip install customtkinter)"
        echo "Fedora: sudo dnf install python3 cmake gcc zlib-devel pulseaudio-libs-devel pulseaudio-utils wine xorg-x11-server-Xvfb xdotool"
        echo "Debian: sudo apt install python3 cmake gcc zlib1g-dev libpulse-dev pulseaudio-utils wine xvfb xdotool"
        record deps FAIL
    fi
}

BUILT=no
stage_build() {
    say "build"
    BUILT=failed
    local alsa=()
    # ALSA is only the fallback backend here (the bench uses PulseAudio): leave it out when its headers are missing.
    pkg-config --exists alsa 2>/dev/null || alsa=(-DOPENNMSMODEM_ALSA=OFF)
    local reg=OFF
    [ "$OPENNMSMODEM_REGISTERED" = yes ] && reg=ON
    if "$CMAKE" -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_PULSE=ON -DOPENNMSMODEM_WERROR="$WERROR" \
        -DOPENNMSMODEM_REGISTERED="$reg" "${alsa[@]}" ${CMAKE_ARGS:-} \
        >"$OUT/build.log" 2>&1 &&
        "$CMAKE" --build "$BUILD" -j"$(nproc)" >>"$OUT/build.log" 2>&1; then
        "$BIN" --version
        BUILT=yes
        record build PASS
    else
        tail -30 "$OUT/build.log"
        record build "FAIL (see $OUT/build.log)"
    fi
}

stage_unit() {
    say "unit tests (CTest)"
    if (cd "$BUILD" && "$CTEST" --output-on-failure -j"$(nproc)" ${CTEST_EXCLUDE:+-E "$CTEST_EXCLUDE"}) >"$OUT/ctest.log" 2>&1; then
        tail -3 "$OUT/ctest.log"
        record unit PASS
    else
        tail -40 "$OUT/ctest.log"
        record unit "FAIL (see $OUT/ctest.log)"
    fi
    say "GUI tests"
    if (cd "$SRC/gui" && python3 -m unittest discover -s tests) >"$OUT/gui_tests.log" 2>&1 &&
        (cd "$SRC" && python3 -m gui.i18n.check) >>"$OUT/gui_tests.log" 2>&1; then
        record gui PASS
    else
        tail -20 "$OUT/gui_tests.log"
        record gui "FAIL (see $OUT/gui_tests.log)"
    fi
}

stage_self() {
    local reg=()
    [ "$OPENNMSMODEM_REGISTERED" = yes ] && reg=(--opennmsmodem-registered)
    run_bench self --peer opennmsmodem --opennmsmodem-bin "$BIN" "${reg[@]}" --quick --hf-bws "$HF_BWS" --fm-modes "$FM_MODES" --color never
}

stage_legacy() {
    bench_common
    run_bench legacy "${BENCH_ARGS[@]}" --quick --hf-bws "$HF_BWS" --fm-modes "$FM_MODES"
}

stage_open-self() {
    local reg=()
    [ "$OPENNMSMODEM_REGISTERED" = yes ] && reg=(--opennmsmodem-registered)
    run_bench open-self --peer opennmsmodem --opennmsmodem-bin "$BIN" "${reg[@]}" --quick --hf-bws "$HF_BWS" --fm-modes "$FM_MODES" \
        --color never --only "$OPEN_SELF"
}

stage_open-legacy() {
    bench_common
    run_bench open-legacy "${BENCH_ARGS[@]}" --quick --hf-bws "$HF_BWS" --fm-modes "$FM_MODES" --only "$OPEN_LEGACY"
}

xara_check() {
    if [ -z "$XARA_BIN" ] || [ ! -x "$XARA_BIN" ]; then
        echo "xara not found: set XARA_BIN to the xara program" >&2
        record "$1" "NOT-RUN (xara not found: set XARA_BIN)"
        return 1
    fi
}

stage_xara-vara() {
    xara_check xara-vara || return 0
    bench_common
    run_bench xara-vara "${BENCH_ARGS[@]}" --quick --hf-bws "$HF_BWS" --fm-modes "$FM_MODES" --only "$OPEN_LEGACY" \
        --subject xara --xara-bin "$XARA_BIN"
}

stage_xara-peer() {
    xara_check xara-peer || return 0
    bench_common
    run_bench xara-peer "${BENCH_ARGS[@]}" --quick --hf-bws "$HF_BWS" --fm-modes "$FM_MODES" --only "$OPEN_LEGACY" \
        --peer xara --xara-bin "$XARA_BIN"
}

stage_full() {
    bench_common
    run_bench full "${BENCH_ARGS[@]}" --full-test
}

# The full test of one modem against the original VARA: every bandwidth or mode, every extra test, the long tests, and for HF
# the transfer matrix.
stage_full_suite() {
    local suite="$1"
    bench_common
    run_bench "full-$suite" "${BENCH_ARGS[@]}" --suites "$suite" --hf-bws 500,2300,2750 --fm-modes narrow,wide --full-matrix --long --cycles 4
}

stage_full-hf() { stage_full_suite hf; }
stage_full-fm() { stage_full_suite fm; }

stage_enc() {
    bench_common
    local sets=() s
    local IFS_SAVE="$IFS"
    # Each assignment is SECTION/KEY=VALUE; a key may contain spaces, so split on the SECTION/ prefix of the next one.
    while IFS= read -r s; do [ -n "$s" ] && sets+=(--hf-enc-ini-set "$s"); done < <(split_sets "$ENC_HF_SETS")
    while IFS= read -r s; do [ -n "$s" ] && sets+=(--fm-enc-ini-set "$s"); done < <(split_sets "$ENC_FM_SETS")
    IFS="$IFS_SAVE"
    run_bench enc "${BENCH_ARGS[@]}" --quick --hf-bws 2300 --fm-modes "${FM_MODES%%,*}" --no-digi --only 'SETUP|ENC' "${sets[@]}"
}

stage_unreg() {
    say "build without the registered speeds"
    local alsa=()
    pkg-config --exists alsa 2>/dev/null || alsa=(-DOPENNMSMODEM_ALSA=OFF)
    if ! "$CMAKE" -S "$SRC" -B "$BUILD_UNREG" -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_PULSE=ON -DOPENNMSMODEM_WERROR="$WERROR" \
        -DOPENNMSMODEM_REGISTERED=OFF -DOPENNMSMODEM_TESTS=OFF "${alsa[@]}" ${CMAKE_ARGS:-} >"$OUT/build-unreg.log" 2>&1 ||
        ! "$CMAKE" --build "$BUILD_UNREG" -j"$(nproc)" >>"$OUT/build-unreg.log" 2>&1; then
        tail -30 "$OUT/build-unreg.log"
        record unreg "NOT-RUN (build failed, see $OUT/build-unreg.log)"
        return
    fi
    local saved="$BIN" reg_saved="$OPENNMSMODEM_REGISTERED"
    BIN="$BIN_UNREG"
    OPENNMSMODEM_REGISTERED=no
    bench_common
    BIN="$saved"
    OPENNMSMODEM_REGISTERED="$reg_saved"
    run_bench unreg-legacy "${BENCH_ARGS[@]}" --hf-bws "$FULL_HF_BWS" --fm-modes "$FULL_FM_MODES"
}

stage_stress() {
    bench_common
    local only="${STRESS_ONLY:-(BULK|BINARY|BIDIR|B-CYCLES|B-NOISE|B-HARSHNOISE|B-COLLISION|B-IDLE)}"
    run_bench stress-legacy "${BENCH_ARGS[@]}" --hf-bws "$FULL_HF_BWS" --fm-modes "$FULL_FM_MODES" --full-matrix --long --no-digi \
        --bulk-scale "$STRESS_BULK_SCALE" --cycles "$STRESS_CYCLES" --only "AUD0|PROBE|$only"
}

stage_latency() {
    bench_common
    local ms
    for ms in $LATENCIES; do
        run_bench "latency-$ms" "${BENCH_ARGS[@]}" --quick --hf-bws "$HF_BWS" --fm-modes "$FM_MODES" --no-digi --loopback-ms "$ms" \
            --skip 'N0|N1'
    done
}

stage_drive() {
    bench_common
    local db
    for db in $DRIVES; do
        run_bench "drive$db" "${BENCH_ARGS[@]}" --quick --hf-bws "$HF_BWS" --fm-modes "$FM_MODES" --no-digi --opennmsmodem-drive-db "$db" \
            --skip 'N0|N1'
    done
}

# ---------------------------------------------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------------------------------------------
stages=("$@")
[ ${#stages[@]} -eq 0 ] && stages=(all)
expanded=()
for s in "${stages[@]}"; do
    if [ "$s" = all ]; then
        expanded+=(deps build unit self legacy)
    elif [ "$s" = complete ]; then
        expanded+=(deps build unit self full unreg stress latency drive enc)
    elif [ "$s" = open ]; then
        expanded+=(open-self open-legacy)
    else
        expanded+=("$s")
    fi
done

echo "opennmsmodem sources: $SRC"
echo "build:              $BUILD"
echo "results:            $OUT"
echo "Wine prefix:        $WINEPREFIX_VARA  (VARA HF $VARA_HF_DIR, VARA FM $VARA_FM_DIR)"
echo "calls:              VARA $VARA_CALL, opennmsmodem $OPENNMSMODEM_CALL, digipeater $DIGI_CALL"
echo "cmake / ctest:      $CMAKE / $CTEST"

# Elapsed time and ETA: the ETA is the sum of the durations the stages took the last time they completed with the same
# settings (kept in $OPENNMSMODEM_BENCH_CACHE/stages.txt, default ~/.cache/opennmsmodem_bench); stages without a history
# are counted as unknown.
RUN_T0=$SECONDS
STAGE_TIMES="${OPENNMSMODEM_BENCH_CACHE:-$HOME/.cache/opennmsmodem_bench}/stages.txt"
STAGE_SIG="$(printf '%s|' "$HF_BWS" "$FM_MODES" "$FULL_HF_BWS" "$FULL_FM_MODES" "${EXTRA_BENCH_ARGS:-}" | md5sum | cut -c1-12)"

fmt_dur() {
    local t=$1
    if [ "$t" -ge 3600 ]; then printf '%dh%02dm%02ds' $((t / 3600)) $((t % 3600 / 60)) $((t % 60))
    elif [ "$t" -ge 60 ]; then printf '%dm%02ds' $((t / 60)) $((t % 60))
    else printf '%ds' "$t"; fi
}

stage_time() { awk -v k="$STAGE_SIG:$1" '$1 == k { v = $2 } END { if (v != "") print v }' "$STAGE_TIMES" 2>/dev/null; }

# progress INDEX: one line with the elapsed time and the ETA of the stages from INDEX on.
progress() {
    local i=$1 j t sum=0 unknown=0 line
    for ((j = i; j < ${#expanded[@]}; j++)); do
        t="$(stage_time "${expanded[$j]}")"
        if [ -n "$t" ]; then sum=$((sum + t)); else unknown=$((unknown + 1)); fi
    done
    line="[progress] stage $((i + 1))/${#expanded[@]}, elapsed $(fmt_dur $((SECONDS - RUN_T0)))"
    if [ "$sum" -gt 0 ]; then
        line="$line, ETA $(fmt_dur "$sum") (ends about $(date -d "+$sum seconds" +%H:%M))"
        [ "$unknown" -gt 0 ] && line="$line, $unknown stage(s) without history not counted"
    else
        line="$line, ETA unknown (first run of these stages)"
    fi
    echo "$line"
}

save_stage_time() {
    mkdir -p "$(dirname "$STAGE_TIMES")" 2>/dev/null || return 0
    { grep -v "^$STAGE_SIG:$1 " "$STAGE_TIMES" 2>/dev/null; echo "$STAGE_SIG:$1 $2"; } >"$STAGE_TIMES.new" 2>/dev/null &&
        mv "$STAGE_TIMES.new" "$STAGE_TIMES"
}

idx=-1
for s in "${expanded[@]}"; do
    idx=$((idx + 1))
    progress "$idx"
    stage_t0=$SECONDS
    FAILED_BEFORE=$FAILED
    case "$s" in
        deps | build | unit | self | legacy | open-self | open-legacy | xara-vara | xara-peer | full | full-hf | full-fm | enc | \
            unreg | stress | latency | drive)
            if [ "$s" != deps ] && [ "$s" != build ]; then
                [ "$BUILT" = no ] && [ ! -x "$BIN" ] && stage_build
                if [ "$BUILT" = failed ] || [ ! -x "$BIN" ]; then
                    record "$s" "NOT-RUN (opennmsmodem was not built)"
                    continue
                fi
            fi
            "stage_$s" ;;
        *) echo "unknown stage: $s"; exit 2 ;;
    esac
    # Only a stage that passed gives a duration for the next ETA.
    [ "$FAILED" = "$FAILED_BEFORE" ] && save_stage_time "$s" $((SECONDS - stage_t0))
done

echo "[progress] all stages done, elapsed $(fmt_dur $((SECONDS - RUN_T0)))"
say "summary ($SUMMARY)"
cat "$SUMMARY"
exit $FAILED
