#!/usr/bin/env bash
# opennmsmodem <-> real VARA HF and VARA FM (under Wine) full interoperability matrix, on your own machine. Every bench
# run has VARA as its peer: no phase runs opennmsmodem against another opennmsmodem, and the unit tests that do (t_link)
# are skipped.
#   Network side (command, data and KISS ports) and on-air, for
#   HF           : 500, 2300, 2750 Hz
#   FM           : NARROW and WIDE
#   other modes  : P2P / WINLINK sessions, compression OFF/TEXT/FILES, CHAT, registered and unregistered,
#                  FM digipeater (1 and 2 hops), KISS/APRS, CQ frames, encryption refusal, noise, latency,
#                  drive level
# Usage: tests/opennmsmodem_interop_matrix.sh [--wine-prefix PATH] [phase ...]   (WINEPREFIX_VARA in the environment works too)
#   phases: build main unreg enc robust   (default: all, in this order)
#   Only a failed build or unit test stops the script; every other phase runs and is reported in MATRIX.txt.
#   The matrix covers both modems, so the opennmsmodem under test must be built with the options of
#   mainmodem/mainmodem_config.h (USE_MODEM_HF, USE_MODEM_FM); a program built with fewer is refused after
#   the build phase, naming what it lacks. Run the bench by hand
#   (tests/interop/opennmsmodem_vara_interop.py --suites ...) to test a reduced build.
set -u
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
SRC="${SRC:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
export WINEPREFIX_VARA="${WINEPREFIX_VARA:-$HOME/.wine-vara}"
VARA_HF_DIR="${VARA_HF_DIR:-C:\\VARA}"
VARA_FM_DIR="${VARA_FM_DIR:-C:\\VARA FM}"
# The call VARA is licensed for is never built in: pass it with --vara-call CALL or VARA_CALL=CALL.
[ -n "${VARA_CALL:-}" ] || { echo "VARA_CALL is not set: pass --vara-call CALL (the call VARA is licensed for) or export VARA_CALL" >&2; exit 1; }
OPENNMSMODEM_CALL="${OPENNMSMODEM_CALL:-$VARA_CALL-1}"   # SSID variants of the VARA call unless given
DIGI_CALL="${DIGI_CALL:-$VARA_CALL-9}"
GUI="${GUI:-on}"                    # on: every opennmsmodem of the bench runs in its GUI window (tests/interop/README.md)
GUI_DISPLAY="${GUI_DISPLAY:-auto}"  # auto: your $DISPLAY, else a private Xvfb
FM_NARROW_SET='Setup/FM Mode=1'               # value VARA FM writes for NARROW (WIDE is 2)
FM_WIDE_SET="${FM_WIDE_SET:-Setup/FM Mode=2}" # check: set Wide in VARA FM, close it, grep "FM Mode" VARAFM.ini
BIN=$SRC/build-tests/opennmsmodem
BIN_UNREG=$SRC/build-tests-unreg/opennmsmodem
BENCH=$SRC/tests/interop/opennmsmodem_vara_interop.py
OUT=~/opennmsmodem_tests/matrix-$(date +%Y%m%d-%H%M%S)
mkdir -p "$OUT"

COMMON=(--wine-prefix "$WINEPREFIX_VARA" --vara-hf-dir "$VARA_HF_DIR" --vara-fm-dir "$VARA_FM_DIR"
        --vara-call "$VARA_CALL" --opennmsmodem-call "$OPENNMSMODEM_CALL" --digi-call "$DIGI_CALL" --vara-registered
        --fm-narrow-ini-set "$FM_NARROW_SET" --fm-wide-ini-set "$FM_WIDE_SET" --color never --gui "$GUI" --gui-display "$GUI_DISPLAY")
# shellcheck disable=SC2054  # the commas belong to the values of --hf-bws and --fm-modes
ALL=(--suites hf,fm --hf-bws 500,2300,2750 --fm-modes narrow,wide)

# Elapsed time and ETA of the whole matrix: the ETA is the time the runs that have not started yet took in the last matrix
# that completed without failures (kept in $OPENNMSMODEM_BENCH_CACHE/matrix.txt, default ~/.cache/opennmsmodem_bench).
MATRIX_T0=$SECONDS
MATRIX_TIMES="${OPENNMSMODEM_BENCH_CACHE:-$HOME/.cache/opennmsmodem_bench}/matrix.txt"
MATRIX_DONE=()
MATRIX_NAMES=""
fmt_dur() {
    local t=$1
    if [ "$t" -ge 3600 ]; then printf '%dh%02dm%02ds' $((t / 3600)) $((t % 3600 / 60)) $((t % 60))
    elif [ "$t" -ge 60 ]; then printf '%dm%02ds' $((t / 60)) $((t % 60))
    else printf '%ds' "$t"; fi
}
matrix_progress() {  # name of the run about to start
    local left=0 n t seen=" $MATRIX_NAMES "
    if [ -r "$MATRIX_TIMES" ]; then
        while read -r n t; do
            case "$seen" in *" $n "*) ;; *) left=$((left + t)) ;; esac
        done <"$MATRIX_TIMES"
    fi
    if [ "$left" -gt 0 ]; then
        echo "[progress] elapsed $(fmt_dur $((SECONDS - MATRIX_T0))), ETA $(fmt_dur "$left") (ends about $(date -d "+$left seconds" +%H:%M))"
    else
        echo "[progress] elapsed $(fmt_dur $((SECONDS - MATRIX_T0))), ETA unknown (first matrix on this machine)"
    fi
}

bench() {  # name, then bench arguments
    local name=$1; shift
    echo; echo "==== $name ($(date +%H:%M)) ===="
    matrix_progress "$name"
    local t0=$SECONDS
    python3 -X faulthandler "$BENCH" "${COMMON[@]}" "$@" --out "$OUT/$name"
    local rc=$?
    MATRIX_NAMES="$MATRIX_NAMES $name"
    [ $rc -eq 0 ] && MATRIX_DONE+=("$name $((SECONDS - t0))") || MATRIX_FAILED=1
    echo "$name status $rc" | tee -a "$OUT/runs.txt"
    if [ $rc -ne 0 ]; then
        # status 1: failed cases; 3: the run stopped (see "bench stopped" above); above 128: the bench was killed by a signal
        local why="failed cases"
        [ $rc -eq 3 ] && why="the run stopped"
        [ $rc -gt 128 ] && why="the bench itself was killed by signal $((rc - 128))"
        echo "!!!! $name: $why (status $rc); details: $OUT/$name/summary.txt and $OUT/$name/logs/" | tee -a "$OUT/runs.txt"
        ls -t "$OUT/$name"/logs/*.log 2>/dev/null | head -3 | while read -r f; do echo "---- end of $f"; tail -n 15 "$f"; done
    fi
}

phase_build() {
    cd "$SRC" || exit 1
    OUT="$OUT/build" WERROR=ON CTEST_EXCLUDE='^t_link' tests/interop/run_all_tests.sh deps build unit || { echo "build/unit FAILED: see $OUT/build"; exit 1; }
    cmake -S "$SRC" -B "$SRC/build-tests-unreg" -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_PULSE=ON \
          -DOPENNMSMODEM_REGISTERED=OFF -DOPENNMSMODEM_TESTS=OFF >"$OUT/build-unreg.log" 2>&1 &&
        cmake --build "$SRC/build-tests-unreg" -j"$(nproc)" >>"$OUT/build-unreg.log" 2>&1 || { echo "unregistered build FAILED"; exit 1; }
    grep -i "FM Mode" "$WINEPREFIX_VARA/drive_c/VARA FM/VARAFM.ini"
}

# Every case (network battery, audio path, transfer matrix, every extra, KISS, digipeater) everywhere.
phase_main() {
    bench legacy-fixed "${ALL[@]}" --full-matrix --long --opennmsmodem-bin "$BIN" --opennmsmodem-registered
}

# Unregistered opennmsmodem: speed limits, compression, refused digipeated links.
phase_unreg() {
    bench unreg-legacy "${ALL[@]}" --opennmsmodem-bin "$BIN_UNREG"
}

# VARA with AES on: no link may carry ciphertext.
phase_enc() {
    local e=(--hf-enc-ini-set 'Setup/Encryption=1' --hf-enc-ini-set 'Setup/Password encryption=0123456789ABCDEF'
             --fm-enc-ini-set 'Setup/Encryption=1' --fm-enc-ini-set 'Setup/Password encryption=0123456789ABCDEF')
    bench enc-legacy "${ALL[@]}" --opennmsmodem-bin "$BIN" --opennmsmodem-registered --no-digi --only 'SETUP|ENC' "${e[@]}"
}

# Stress, audio latency (USB cards, remote rigs), weak and near-clipping drive.
phase_robust() {
    bench stress-legacy "${ALL[@]}" --opennmsmodem-bin "$BIN" --opennmsmodem-registered --full-matrix --long --no-digi \
          --bulk-scale 4 --cycles 20 --only 'AUD0|PROBE|(BULK|BINARY|BIDIR|B-CYCLES|B-NOISE|B-HARSHNOISE|B-COLLISION|B-IDLE)'
    bench latency150-legacy "${ALL[@]}" --opennmsmodem-bin "$BIN" --opennmsmodem-registered --quick --no-digi --loopback-ms 150 --skip 'N0|N1'
    bench latency300-legacy "${ALL[@]}" --opennmsmodem-bin "$BIN" --opennmsmodem-registered --quick --no-digi --loopback-ms 300 --skip 'N0|N1'
    bench drive-20-legacy "${ALL[@]}" --opennmsmodem-bin "$BIN" --opennmsmodem-registered --quick --no-digi --opennmsmodem-drive-db -20 --skip 'N0|N1' \
          --record-unproto --record-unproto-rate 48000
    bench drive-1-legacy  "${ALL[@]}" --opennmsmodem-bin "$BIN" --opennmsmodem-registered --quick --no-digi --opennmsmodem-drive-db -1 --skip 'N0|N1'
}

# Coverage matrix: PASS/FAIL per run and per mode (HF network, HF500/2300/2750, FM network, FM NARROW/WIDE), the
# failures, and the audio stalls the bench saw (a failure during a stall is the sound server's, not opennmsmodem's).
report() {
    python3 -I - "$OUT" <<'PY'
import json, glob, os, re, sys, collections
out = sys.argv[1]
cols = ["HF-net", "HF500", "HF2300", "HF2750", "HF-K", "FM-net", "FMNARROW", "FMWIDE", "FM-K", "DIGI", "other"]
def col(i):
    if re.match(r"^HF(500|2300|2750)-", i): return "HF" + re.match(r"^HF(\d+)", i).group(1)
    if i.startswith("HF-K-"): return "HF-K"
    if i.startswith("HF-"): return "HF-net"
    if "-DIGI-" in i: return "DIGI"
    if re.match(r"^FM(NARROW|WIDE)-K-", i): return "FM-K"
    if re.match(r"^FM(NARROW|WIDE)-N\d", i): return "FM-net"
    if i.startswith("FMNARROW-"): return "FMNARROW"
    if i.startswith("FMWIDE-"): return "FMWIDE"
    return "other"
print("%-16s" % "run" + "".join("%11s" % c for c in cols) + "   (pass/fail, '-' = not run)")
bad, stalls, ran = [], [], 0
for rp in sorted(glob.glob(os.path.join(out, "*", "report.json"))):
    run = os.path.basename(os.path.dirname(rp))
    t = collections.defaultdict(lambda: [0, 0])
    for c in json.load(open(rp))["cases"]:
        k = col(c["id"])
        if c["status"] != "SKIP": ran += 1
        if c["status"] in ("PASS", "WARN"): t[k][0] += 1
        elif c["status"] == "FAIL":
            t[k][1] += 1
            inc = " [INCONCLUSIVE]" if any(n.startswith("INCONCLUSIVE") for n in c.get("notes", [])) else ""
            bad.append("%s  %s%s  %s" % (run, c["id"], inc, (c["detail"] or "").splitlines()[0][:110] if c["detail"] else ""))
    print("%-16s" % run + "".join("%11s" % ("%d/%d" % tuple(t[c]) if c in t else "-") for c in cols))
    bl = os.path.join(os.path.dirname(rp), "bench.log")
    if os.path.exists(bl):
        for l in open(bl, errors="replace"):
            if "audio input stalled" in l:
                stalls.append("%s  %s" % (run, l.strip()[:150]))
stopped = []
if os.path.exists(os.path.join(out, "runs.txt")):
    for l in open(os.path.join(out, "runs.txt")):
        m = re.match(r"^(\S+) status (\d+)$", l.strip())
        if m and m.group(2) != "0":
            stopped.append("%s (status %s)" % (m.group(1), m.group(2)))
print("\nFAILED CASES (%d):" % len(bad))
if bad:
    print("\n".join(bad))
elif ran == 0:
    print("nothing was tested: no case ran (see the runs above)")
elif stopped:
    print("no failed case, but not every run finished: %s" % ", ".join(stopped))
else:
    print("none: opennmsmodem interoperates in every tested mode")
print("\nAUDIO STALLS SEEN BY THE BENCH (%d):" % len(stalls))
print("\n".join(stalls) if stalls else "none")
PY
}

phases=("$@"); [ ${#phases[@]} -eq 0 ] && phases=(build main unreg enc robust)

# The matrix tests both modems: refuse a build without them before the first run. The program
# prints "features: a,b,c" on its first line; later lines (for example "gui: yes") are not features.
check_features() {
    local f need
    f=$("$BIN" --features 2>/dev/null | sed -n '1s/^features: *//p' | tr -d ' ') || return 0
    [ -n "$f" ] || return 0
    for need in hf fm; do
        case ",$f," in *",$need,"*) ;; *) echo "$BIN was built without $need (features: $f): the matrix needs it"; exit 1 ;; esac
    done
}

for p in "${phases[@]}"; do
    if [ "$p" != build ] && { [ ! -x "$BIN" ] || { [ "$p" = unreg ] && [ ! -x "$BIN_UNREG" ]; }; }; then
        echo "the opennmsmodem program for phase $p does not exist: building first (phase build)"
        phase_build
    fi
    [ "$p" = build ] || check_features
    "phase_$p"
done
echo "[progress] matrix done, elapsed $(fmt_dur $((SECONDS - MATRIX_T0)))"
if [ -z "${MATRIX_FAILED:-}" ] && [ ${#MATRIX_DONE[@]} -gt 0 ]; then
    # The runs of this matrix replace their old entries; the entries of runs that were not made now stay.
    mkdir -p "$(dirname "$MATRIX_TIMES")" 2>/dev/null
    {
        printf '%s\n' "${MATRIX_DONE[@]}"
        [ -r "$MATRIX_TIMES" ] && while read -r n t; do
            case " $MATRIX_NAMES " in *" $n "*) ;; *) echo "$n $t" ;; esac
        done <"$MATRIX_TIMES"
    } >"$MATRIX_TIMES.new" 2>/dev/null && mv "$MATRIX_TIMES.new" "$MATRIX_TIMES"
fi
report | tee "$OUT/MATRIX.txt"
echo; echo "Results: $OUT   (matrix: $OUT/MATRIX.txt)"
