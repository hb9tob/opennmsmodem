#!/usr/bin/env bash
# Overnight compatibility test of opennmsmodem against the original VARA HF and VARA FM under Wine, on your own machine: 8 hours by
# default, every mode, every speed the channel allows, every function. Nothing is transmitted: the audio goes through virtual devices.
#
# The time is shared between the phases below by weight. A phase that ends early hands its time to the later ones, and no new case
# starts after the budget of its phase, so the whole run, build and final report included, ends inside the hours asked for.
#   build        warnings as errors, unit and GUI tests, the bench and channel simulator self-tests, the registered and the unregistered program.
#   main-*       the bench on every mode, each case once. HF 2300 and FM narrow, the reference modes, run everything: network side
#                (command, data and KISS ports), audio path, carrier detection, connect and disconnect both ways, the transfer matrix,
#                P2P and WINLINK, compression, CHAT, CQ, KISS and AX.25, SSID and alias rules, events during transfers, connect /
#                disconnect cycles, noise, collisions, the FM VIA rules and the digipeater, IAMALIVE and the other long tests.
#                HF 500, HF 2750 and FM wide run what depends on the waveform.
#   compat-*     one link per mode with traffic both ways under a noise ramp (15 s per 3 dB step) that walks every speed up and
#                down, then the call the other way round; every byte compared. The report lists the speeds that were seen and the
#                ones the channel never reached.
#   chan-*       the compat link through a simulated radio channel: HF fading (moderate on all three bandwidths, poor, flutter), frequency
#                offset and drift with sample-clock error, impulse noise and tones with a radio passband, and FM clock error with
#                impulse noise. Wrong data fails; a link or transfer lost to the channel is a warning (no VARA baseline exists).
#   enc          VARA with encryption on: no link may carry ciphertext.
#   unreg        the unregistered program on HF 2300 and FM narrow: speed limits and refused digipeated links.
#   latency-*    audio latency of 150 and 300 ms (USB cards, remote rigs), on HF 2300 and FM narrow.
#   drive-*      weak (-20 dB) and near-clipping (-1 dB) drive, on HF 2300 and FM narrow.
#   retry        the cases that ended INCONCLUSIVE (the sound server stopped delivering audio), were not reached, or failed are run
#                once more; a failure that does not repeat is listed as flaky, never as a pass.
# opennmsmodem is built with the registered speeds and runs in its GUI windows; VARA must be registered for the call.
#
# Usage:
#   tests/run_wine_vara_night.sh --vara-call CALL [--wine-prefix PATH] [--hours N]
#   --vara-call CALL         the call VARA is licensed for (or export VARA_CALL)
#   --wine-prefix PATH       Wine prefix with VARA HF in C:\VARA and VARA FM in C:\VARA FM (default: $WINEPREFIX_VARA)
#   --hours N                total time, 2 to 24 (default 8)
# Environment: OPENNMSMODEM_NIGHT_OUT (the folder that receives night-<date>/, default ~/opennmsmodem_tests), OPENNMSMODEM_NIGHT_RECORD=1
#   (record the opennmsmodem audio of every case to WAV), VARA_HF_DIR, VARA_FM_DIR, OPENNMSMODEM_CALL, DIGI_CALL, GUI (on|off), GUI_DISPLAY, FM_WIDE_SET,
#   STRICT_SPEEDS=1 (a speed that no BITRATE report showed fails the compat phases; default: it is listed as a note).
# Before you leave: close browsers and other heavy programs (the sound server stalls on a loaded machine), keep the machine on power,
# and leave the screen on or lock it (the GUI windows need a running X session or Xvfb). The script asks systemd not to suspend it.
# Result: $OPENNMSMODEM_NIGHT_OUT/night-<date>/ (default ~/opennmsmodem_tests/night-<date>/) with NIGHT.txt (the table and the verdict, rewritten after every phase), one folder per
# phase (summary.txt, report.json, junit.xml, logs/) and night-<date>.tar.gz (the data without audio). No screenshots are saved.
# Exit status: 0 PASS, 1 FAIL (a case failed and failed again, or the build failed), 2 nothing failed but some cases were not
# reached or were flaky (see NIGHT.txt), 3 the script could not start.
set -u
SRC="${SRC:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
HOURS=8; PREFIX="${WINEPREFIX_VARA:-$HOME/.wine-vara}"
while [ $# -gt 0 ]; do
    case "$1" in
        --vara-call) VARA_CALL="${2:?--vara-call needs a call}"; shift 2 ;;
        --wine-prefix) PREFIX="${2:?--wine-prefix needs a path}"; shift 2 ;;
        --hours) HOURS="${2:?--hours needs a number}"; shift 2 ;;
        *) echo "unknown argument $1" >&2; exit 3 ;;
    esac
done
die() { echo "run_wine_vara_night: $*" >&2; exit 3; }
[ -n "${VARA_CALL:-}" ] || die "pass --vara-call CALL (the call VARA is licensed for) or export VARA_CALL"
case "$HOURS" in ''|*[!0-9]*) die "--hours: a whole number of hours" ;; esac
[ "$HOURS" -ge 2 ] && [ "$HOURS" -le 24 ] || die "--hours: between 2 and 24"

# The machine must not suspend during the night.
if [ -z "${NIGHT_INHIBIT:-}" ] && command -v systemd-inhibit >/dev/null 2>&1 && systemd-inhibit --what=sleep:idle true >/dev/null 2>&1; then
    export NIGHT_INHIBIT=1 VARA_CALL
    exec systemd-inhibit --what=sleep:idle --who=opennmsmodem --why="overnight VARA compatibility run" "$0" --vara-call "$VARA_CALL" \
        --wine-prefix "$PREFIX" --hours "$HOURS"
fi

VARA_HF_DIR="${VARA_HF_DIR:-C:\\VARA}"
VARA_FM_DIR="${VARA_FM_DIR:-C:\\VARA FM}"
OPENNMSMODEM_CALL="${OPENNMSMODEM_CALL:-$VARA_CALL-1}"
DIGI_CALL="${DIGI_CALL:-$VARA_CALL-9}"
GUI="${GUI:-on}"; GUI_DISPLAY="${GUI_DISPLAY:-auto}"
FM_NARROW_SET='Setup/FM Mode=1'
FM_WIDE_SET="${FM_WIDE_SET:-Setup/FM Mode=2}"
STRICT_SPEEDS="${STRICT_SPEEDS:-0}"

for p in python3 cmake wine pactl parec pacat timeout; do command -v "$p" >/dev/null 2>&1 || die "$p not found: install it"; done
if [ "$GUI" = on ]; then
    python3 -c 'import tkinter' 2>/dev/null || die "the GUI needs tkinter (python3-tk / python3-tkinter), or run with GUI=off"
    [ -n "${DISPLAY:-}" ] || command -v Xvfb >/dev/null 2>&1 || die "no \$DISPLAY and no Xvfb for the GUI windows"
fi
[ -d "$PREFIX/drive_c" ] || die "$PREFIX is not a Wine prefix (no drive_c)"
find "$PREFIX/drive_c" -maxdepth 3 \( -iname 'VARA.exe' -o -iname 'VARAHF.exe' \) 2>/dev/null | grep -q . || die "VARA.exe (VARA HF) not found in $PREFIX/drive_c"
find "$PREFIX/drive_c" -maxdepth 3 \( -iname 'VARAFM.exe' -o -iname 'VARA FM.exe' \) 2>/dev/null | grep -q . || die "VARAFM.exe (VARA FM) not found in $PREFIX/drive_c"

START=$(date +%s)
END=$(( START + HOURS * 3600 ))
OUT="${OPENNMSMODEM_NIGHT_OUT:-$HOME/opennmsmodem_tests}/night-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT" || die "cannot create $OUT"
free_kb=$(df -Pk "$OUT" | awk 'NR==2 {print $4}')
[ "${free_kb:-0}" -ge 3000000 ] || die "less than 3 GB free in $OUT"
CORES=$(nproc); LOAD=$(cut -d' ' -f1 /proc/loadavg 2>/dev/null || echo 0)
if awk -v l="$LOAD" -v c="$CORES" 'BEGIN { exit !(l > c * 0.7) }'; then
    echo "warning: load average $LOAD on $CORES CPU(s): close browsers and other programs, otherwise the sound server may stall and cases end INCONCLUSIVE" >&2
fi

BENCH="$SRC/tests/interop/opennmsmodem_vara_interop.py"
BUILD="$SRC/build-night"; BUILD_UNREG="$SRC/build-night-unreg"
BIN="$BUILD/opennmsmodem"; BIN_UNREG="$BUILD_UNREG/opennmsmodem"
[ "${OPENNMSMODEM_NIGHT_RECORD:-0}" = 1 ] && RECORD_ARGS=(--record-audio) || RECORD_ARGS=()
COMMON=(--wine-prefix "$PREFIX" --vara-hf-dir "$VARA_HF_DIR" --vara-fm-dir "$VARA_FM_DIR"
        --vara-call "$VARA_CALL" --opennmsmodem-call "$OPENNMSMODEM_CALL" --digi-call "$DIGI_CALL" --vara-registered
        --fm-narrow-ini-set "$FM_NARROW_SET" --fm-wide-ini-set "$FM_WIDE_SET" --color never --gui "$GUI" --gui-display "$GUI_DISPLAY"
        --gui-shots none)
COMMON+=(${RECORD_ARGS[@]+"${RECORD_ARGS[@]}"})
GRACE=5       # minutes a phase may run past its budget (the case in progress, the reports)
RESERVE=6     # minutes kept for the last report
PHASES_TSV="$OUT/phases.tsv"; : >"$PHASES_TSV"
NOTE_FILE="$OUT/NIGHT.txt"

echo "==== night run: $HOURS h, started $(date +%H:%M), ends about $(date -d "@$END" +%H:%M); data: $OUT ===="

# ---- the report ---------------------------------------------------------------------------------------------------------------
report() {
    python3 -I - "$OUT" "$START" "$END" "$HOURS" >"$NOTE_FILE.tmp" 2>&1 <<'PY'
import json, os, re, sys, time
out, start, end, hours = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
phases = []
tsv = os.path.join(out, "phases.tsv")
if os.path.exists(tsv):
    for ln in open(tsv):
        f = ln.rstrip("\n").split("\t")
        if len(f) >= 4:
            phases.append({"name": f[0], "rc": int(f[1]), "minutes": f[2], "kind": f[3]})

def load(path):
    try:
        return json.load(open(path))
    except (OSError, ValueError):
        return None

def not_reached(c):
    d = c.get("detail") or ""
    return c["status"] == "SKIP" and ("run time budget" in d or d.startswith("INCONCLUSIVE") or "time left of the budget" in d)

def stalls(name):
    n, s = 0, 0.0
    try:
        for ln in open(os.path.join(out, name, "bench.log"), errors="replace"):
            m = re.search(r"its audio input stalled: ([0-9.]+) s", ln)
            if m:
                n += 1
    except OSError:
        pass
    return n

rows, fails, flaky, notrun, incomplete, speed_lines = [], [], [], [], [], []
tot = {"PASS": 0, "WARN": 0, "FAIL": 0, "SKIP": 0}
by_design = 0
for p in phases:
    name = p["name"]
    if p["kind"] == "build":
        rows.append((name, p["minutes"], "-", "-", "-", "-", "build status %d" % p["rc"]))
        if p["rc"]:
            fails.append("%s: build, unit tests or bench self-test failed (see %s/%s*.log)" % (name, out, name))
        continue
    rep = load(os.path.join(out, name, "report.json"))
    if rep is None:
        rows.append((name, p["minutes"], "-", "-", "-", "-", "NO REPORT (status %d)" % p["rc"]))
        incomplete.append("%s: the bench left no report (status %d)" % (name, p["rc"]))
        continue
    cases = {c["id"]: dict(c) for c in rep["cases"]}
    retry = load(os.path.join(out, name + "-retry", "report.json"))
    if retry:
        for c in retry["cases"]:
            o = cases.get(c["id"])
            if o is None or c["status"] == "SKIP" and not not_reached(c):
                continue
            if c["status"] == "SKIP":
                continue
            if o["status"] == "FAIL":
                if c["status"] in ("PASS", "WARN"):
                    flaky.append("%s %s failed once and passed on the repeat: %s" % (name, c["id"], (o.get("detail") or "").splitlines()[0][:150] if o.get("detail") else ""))
                    cases[c["id"]] = dict(c, detail="flaky: failed once; " + (c.get("detail") or ""))
                else:
                    cases[c["id"]] = dict(c, detail="failed twice: " + (c.get("detail") or ""))
            elif not_reached(o):
                cases[c["id"]] = dict(c, detail="ran in the repeat; " + (c.get("detail") or ""))
    cnt = {"PASS": 0, "WARN": 0, "FAIL": 0, "SKIP": 0}
    nr = 0
    for c in cases.values():
        cnt[c["status"]] = cnt.get(c["status"], 0) + 1
        if c["status"] == "FAIL":
            fails.append("%s %s: %s" % (name, c["id"], ((c.get("detail") or "").splitlines() or [""])[0][:200]))
        elif not_reached(c):
            nr += 1
            notrun.append("%s %s: %s" % (name, c["id"], ((c.get("detail") or "").splitlines() or [""])[0][:120]))
        elif c["status"] == "SKIP":
            by_design += 1
    for k in tot:
        tot[k] += cnt.get(k, 0)
    ab = rep["meta"].get("aborted")
    if ab:
        incomplete.append("%s: the bench stopped: %s" % (name, ab))
    rows.append((name, p["minutes"], cnt["PASS"], cnt["WARN"], cnt["FAIL"], nr, ("stopped: %s" % ab) if ab else ("%d stalls of the audio input" % stalls(name) if stalls(name) else "")))
    if p["kind"] == "compat":
        try:
            for ln in open(os.path.join(out, name, "COMPAT.txt"), errors="replace"):
                if re.match(r"^(HF|FM) ", ln) or "levels seen" in ln or "identical" in ln or "DIFFER" in ln.upper() and "data" in ln:
                    speed_lines.append(("%s: " % name if re.match(r"^(HF|FM) ", ln) else "") + ln.rstrip())
        except OSError:
            pass

L = []
L.append("opennmsmodem <-> VARA HF / FM overnight compatibility run")
L.append("=" * 62)
L.append("started %s, %s h planned, report written %s" % (time.strftime("%Y-%m-%d %H:%M", time.localtime(start)), hours, time.strftime("%H:%M")))
L.append("")
L.append("%-16s %6s %5s %5s %5s %8s  %s" % ("phase", "min", "PASS", "WARN", "FAIL", "notrun", "note"))
for r in rows:
    L.append("%-16s %6s %5s %5s %5s %8s  %s" % r)
L.append("")
L.append("TOTAL  PASS %d  WARN %d  FAIL %d  not reached %d  (SKIP by design: %d)" % (tot["PASS"], tot["WARN"], tot["FAIL"], len(notrun), by_design))
for title, items in (("FAILED (and failed again when repeated)", fails), ("FLAKY (failed once, passed on the repeat)", flaky),
                     ("NOT REACHED or INCONCLUSIVE (run time budget or audio stalls)", notrun), ("INCOMPLETE", incomplete)):
    if items:
        L.append("")
        L.append("%s: %d" % (title, len(items)))
        L.extend("  " + i for i in items[:80])
        if len(items) > 80:
            L.append("  ... %d more in the phase folders" % (len(items) - 80))
if speed_lines:
    L.append("")
    L.append("Speeds and data of the compat phases")
    L.extend("  " + i for i in speed_lines)
L.append("")
done = os.path.exists(os.path.join(out, "FINISHED"))
if fails:
    v, rc = "FAIL", 1
elif flaky or notrun or incomplete:
    v, rc = "INCOMPLETE", 2
else:
    v, rc = "PASS", 0
if done:
    L.append("RESULT: " + {"PASS": "PASS - opennmsmodem is compatible with this VARA in every mode, every speed the channel allowed, and every function tested",
                          "INCOMPLETE": "NOTHING FAILED, but the cases listed above were not reached or were flaky: repeat them with --only",
                          "FAIL": "FAIL - send the night folder for analysis"}[v])
else:
    L.append("RUN IN PROGRESS (verdict so far: %s)" % v)
print("\n".join(L))
open(os.path.join(out, "VERDICT"), "w").write("%d\n" % rc)
PY
    mv -f "$NOTE_FILE.tmp" "$NOTE_FILE"
}

cleanup_audio() {  # after a bench was killed: stray Wine programs and virtual devices would block the next phase
    WINEPREFIX="$PREFIX" wineserver -k >/dev/null 2>&1
    pactl list short modules 2>/dev/null | awk '/xit_/ {print $1}' | xargs -r -n1 pactl unload-module >/dev/null 2>&1
    sleep 3
}
trap 'echo "interrupted"; cleanup_audio; touch "$OUT/FINISHED"; report; cat "$NOTE_FILE"; exit 130' INT TERM

# Every 30 seconds a line with the start hour, the elapsed time, the end hour and the phase in progress.
PHASE_FILE="$OUT/.phase"; echo build >"$PHASE_FILE"
heartbeat() {
    local now el
    while sleep 30; do
        now=$(date +%s); el=$(( now - START ))
        printf '[%s] started %s, elapsed %02d:%02d:%02d, ends about %s, phase %s\n' "$(date +%H:%M:%S)" "$(date -d "@$START" +%H:%M:%S)" \
            $(( el / 3600 )) $(( el % 3600 / 60 )) $(( el % 60 )) "$(date -d "@$END" +%H:%M)" "$(cat "$PHASE_FILE" 2>/dev/null)"
    done
}
heartbeat & HEARTBEAT_PID=$!
trap 'kill "$HEARTBEAT_PID" 2>/dev/null' EXIT

# ---- build --------------------------------------------------------------------------------------------------------------------
t0=$SECONDS
echo "==== build and unit tests ($(date +%H:%M)) ===="
build_ok=1
ALSA=(); pkg-config --exists alsa 2>/dev/null || ALSA=(-DOPENNMSMODEM_ALSA=OFF)
{
    BUILD="$BUILD" OUT="$OUT/build" OPENNMSMODEM_REGISTERED=yes WERROR=ON CTEST_EXCLUDE='^t_link' \
        "$SRC/tests/interop/run_all_tests.sh" deps build unit &&
    cmake -S "$SRC" -B "$BUILD_UNREG" -DCMAKE_BUILD_TYPE=Release -DOPENNMSMODEM_PULSE=ON -DOPENNMSMODEM_REGISTERED=OFF -DOPENNMSMODEM_TESTS=OFF "${ALSA[@]}" &&
    cmake --build "$BUILD_UNREG" -j"$(nproc)" &&
    python3 "$SRC/tests/interop/selftest_compat.py" &&
    python3 "$SRC/tests/interop/selftest_chansim.py" "$BUILD/chansim"
} >"$OUT/build.log" 2>&1 || build_ok=0
[ -x "$BIN" ] && [ -x "$BIN_UNREG" ] && [ -x "$BUILD/chansim" ] || build_ok=0
printf 'build\t%d\t%d\tbuild\n' $(( build_ok ? 0 : 1 )) $(( (SECONDS - t0) / 60 )) >>"$PHASES_TSV"
if [ "$build_ok" -eq 0 ]; then
    tail -n 30 "$OUT/build.log"
    touch "$OUT/FINISHED"; report; cat "$NOTE_FILE"
    echo "RESULT: FAIL - the build, the unit tests or the bench self-test failed: $OUT/build.log"
    exit 1
fi

# ---- the phases ---------------------------------------------------------------------------------------------------------------
REG=(--opennmsmodem-bin "$BIN" --opennmsmodem-registered)
ENC=(--hf-enc-ini-set 'Setup/Encryption=1' --hf-enc-ini-set 'Setup/Password encryption=0123456789ABCDEF'
     --fm-enc-ini-set 'Setup/Encryption=1' --fm-enc-ini-set 'Setup/Password encryption=0123456789ABCDEF')
STRICT=(); [ "$STRICT_SPEEDS" = 1 ] && STRICT=(--compat-strict)
# Every case runs once. The cases that do not depend on the waveform (network ports, KISS, the protocol cases of the B group) run
# on the reference mode of each suite, HF 2300 and FM narrow; the other modes run what depends on the waveform: audio path, connect
# and the transfer matrix both ways, compression, bandwidth changes, CQ, noise, collisions and idle links.
PROTO='-B-(DURING|SSID|ALIAS|CYCLES|HOSTDROP|ABORT|DISCONNECT|LISTEN|NOBODY|NEGATIVE)'
SHARED_HF='^HF2300-B-|^HF-N[0-9]|^HF-K'
QUICK_AUDIO='AUD0|X2V-CONNECT|V2X-CONNECT|X2V-BULK-FWD|V2X-BULK-FWD'

PN=(); PW=(); PK=(); PA=()
add() {  # name weight kind bench-arguments...   (the budget options and --out are added when the phase starts)
    PN+=("$1"); PW+=("$2"); PK+=("$3"); shift 3
    PA+=("$(printf '%q ' "$@")")
}
add main-hf2300    115 bench --suites hf --hf-bws 2300 "${REG[@]}" --full-matrix --long
add main-hf500      45 bench --suites hf --hf-bws 500 "${REG[@]}" --full-matrix --long --skip "$SHARED_HF|$PROTO"
add main-hf2750     42 bench --suites hf --hf-bws 2750 "${REG[@]}" --full-matrix --long --skip "$SHARED_HF|$PROTO"
add main-fm-narrow  72 bench --suites fm --fm-modes narrow "${REG[@]}" --full-matrix --long
add main-fm-wide    52 bench --suites fm --fm-modes wide "${REG[@]}" --full-matrix --long --skip "^FMWIDE-N[0-9]|$PROTO"
add compat-hf       66 compat --suites hf --hf-bws 500,2300,2750 "${REG[@]}" --compat --compat-noise -66:-3:3 --compat-ramp-max 1100 ${STRICT[@]+"${STRICT[@]}"}
add compat-fm       34 compat --suites fm --fm-modes narrow,wide "${REG[@]}" --compat --compat-noise -84:-30:3 --compat-ramp-max 1100 ${STRICT[@]+"${STRICT[@]}"}
# Simulated radio channels (tests/tools/chansim.c between the two modems, each direction with its own seed): fading, offsets, clock
# errors and interference. No VARA baseline exists for them: wrong data fails, a lost link or transfer is a warning.
CH=(--channel-bin "$BUILD/chansim")
chan_hf() { local name=$1 w=$2 bws=$3 spec=$4
    add "$name" "$w" compat --suites hf --hf-bws "$bws" "${REG[@]}" "${CH[@]}" --channel "$spec" --compat --compat-noise -60:-6:4 --compat-ramp-max 420
}
chan_hf chan-hf-fade     26 500,2300,2750 '--profile moderate'
chan_hf chan-hf-poor     16 2300          '--profile poor'
chan_hf chan-hf-flutter  14 2300          '--profile flutter'
chan_hf chan-hf-offset-a 14 500,2300      '--freq-offset 15 --clock-ppm 50'
chan_hf chan-hf-offset-b 14 500,2300      '--freq-offset -12 --freq-drift 0.05 --clock-ppm -40'
chan_hf chan-hf-qrm      14 2300          '--impulse 1:20:-20 --tone 1200:-40 --tone 2000:-44 --bandpass 300:2700'
add chan-fm          16 compat --suites fm --fm-modes narrow,wide "${REG[@]}" "${CH[@]}" --channel '--clock-ppm 100 --impulse 2:20:-14 --bandpass 300:3400' --compat --compat-noise -84:-36:4 --compat-ramp-max 420
add enc             10 bench --suites hf,fm --hf-bws 2300 --fm-modes narrow "${REG[@]}" --no-digi --only 'SETUP|ENC' "${ENC[@]}"
add unreg           15 bench --suites hf,fm --hf-bws 2300 --fm-modes narrow --opennmsmodem-bin "$BIN_UNREG" --no-digi --bulk-scale 0.25 --only 'AUD0|CONNECT|SMALL|BULK|VIA'
add latency150       7 bench --suites hf,fm --hf-bws 2300 --fm-modes narrow "${REG[@]}" --quick --no-digi --loopback-ms 150 --only "$QUICK_AUDIO"
add latency300       7 bench --suites hf,fm --hf-bws 2300 --fm-modes narrow "${REG[@]}" --quick --no-digi --loopback-ms 300 --only "$QUICK_AUDIO"
add drive-20         7 bench --suites hf,fm --hf-bws 2300 --fm-modes narrow "${REG[@]}" --quick --no-digi --opennmsmodem-drive-db -20 --only "$QUICK_AUDIO"
add drive-1          7 bench --suites hf,fm --hf-bws 2300 --fm-modes narrow "${REG[@]}" --quick --no-digi --opennmsmodem-drive-db -1 --only "$QUICK_AUDIO"
RETRY_WEIGHT=25

minutes_left() { echo $(( (END - $(date +%s)) / 60 - RESERVE )); }

# The bench measures audio that must arrive on time: a loaded machine stalls the sound server and turns cases into INCONCLUSIVE.
# Before each phase the run waits (up to QUIET_WAIT minutes) until the one-minute load average is at most LOAD_MAX.
LOAD_MAX=${OPENNMSMODEM_NIGHT_LOAD_MAX:-$(( $(nproc) / 2 > 2 ? $(nproc) / 2 : 2 ))}
QUIET_WAIT=${OPENNMSMODEM_NIGHT_QUIET_WAIT:-15}
load1() { cut -d' ' -f1 /proc/loadavg | cut -d. -f1; }
wait_quiet() {
    local waited=0
    while [ "$(load1)" -gt "$LOAD_MAX" ] && [ "$waited" -lt "$QUIET_WAIT" ]; do
        [ "$waited" -eq 0 ] && echo "machine busy (load $(cut -d' ' -f1-3 /proc/loadavg), limit $LOAD_MAX): waiting up to $QUIET_WAIT min; busiest: $(ps -eo pcpu,comm --sort=-pcpu | sed -n 2,4p | tr -s ' ' | tr '\n' ';')"
        sleep 60
        waited=$(( waited + 1 ))
    done
    [ "$waited" -gt 0 ] && echo "waited $waited min for a quiet machine (load now $(cut -d' ' -f1-3 /proc/loadavg))"
    return 0
}
if pgrep -f 'firefox|chromium|google-chrome' >/dev/null 2>&1; then
    echo "WARNING: a web browser is running; it loads the machine and stalls the audio of the bench. Close it for the night."
fi

run_bench() {  # name minutes out-name then the bench arguments
    local name=$1 mins=$2 outname=$3; shift 3
    timeout -s TERM -k 60 $(( (mins + GRACE) * 60 )) \
        python3 -X faulthandler "$BENCH" "${COMMON[@]}" "$@" --max-runtime "$mins" --out "$OUT/$outname"
}

n=${#PN[@]}
for (( i = 0; i < n; i++ )); do
    wait_quiet
    left=$(minutes_left)
    sumw=$RETRY_WEIGHT
    for (( j = i; j < n; j++ )); do sumw=$(( sumw + PW[j] )); done
    share=$(( left * PW[i] / sumw ))
    mins=$(( share - GRACE ))
    if [ "$left" -lt 8 ] || [ "$mins" -lt 3 ]; then
        echo "==== ${PN[$i]}: no time left, not run ($(date +%H:%M)) ===="
        continue
    fi
    echo; echo "==== ${PN[$i]}: ${mins} min ($(date +%H:%M); the run ends about $(date -d "@$END" +%H:%M)) ===="
    echo "${PN[$i]}" >"$PHASE_FILE"
    args=()
    eval "args=(${PA[$i]})"
    t0=$SECONDS
    if [ "${PK[$i]}" = compat ]; then
        run_bench "${PN[$i]}" "$mins" "${PN[$i]}" "${args[@]}" --compat-minutes "$mins"
    else
        run_bench "${PN[$i]}" "$mins" "${PN[$i]}" "${args[@]}"
    fi
    rc=$?
    printf '%s\t%d\t%d\t%s\n' "${PN[$i]}" "$rc" $(( (SECONDS - t0) / 60 )) "${PK[$i]}" >>"$PHASES_TSV"
    echo "${PN[$i]} status $rc"
    [ "$rc" -ge 124 ] && cleanup_audio
    report
done

# ---- the repeat: cases that ended INCONCLUSIVE, were not reached, or failed -------------------------------------------------------
ids_of() {  # phase name: the ids to repeat, one regex
    python3 -I - "$OUT/$1/report.json" <<'PY'
import json, sys
try:
    c = json.load(open(sys.argv[1]))["cases"]
except (OSError, ValueError):
    sys.exit(0)
ids = [x["id"] for x in c if x["status"] == "FAIL" or (x["status"] == "SKIP" and (
       "run time budget" in (x.get("detail") or "") or (x.get("detail") or "").startswith("INCONCLUSIVE")))]
print("|".join(ids))
PY
}
cands=(); cn=0
for (( i = 0; i < n; i++ )); do
    [ "${PK[$i]}" = bench ] && [ -f "$OUT/${PN[$i]}/report.json" ] || { cands+=(""); continue; }
    ids=$(ids_of "${PN[$i]}")
    cands+=("$ids")
    [ -n "$ids" ] && cn=$(( cn + $(echo "$ids" | tr '|' '\n' | wc -l) ))
done
if [ "$cn" -gt 0 ]; then
    echo; echo "==== repeat: $cn case(s) ($(date +%H:%M)) ===="
    rem=$cn   # the cases of the phases not repeated yet: each phase takes its share of the time that is left
    for (( i = 0; i < n; i++ )); do
        [ -n "${cands[$i]}" ] || continue
        k=$(echo "${cands[$i]}" | tr '|' '\n' | wc -l)
        left=$(minutes_left)
        mins=$(( left * k / rem - GRACE ))
        rem=$(( rem - k ))
        [ "$mins" -le $(( k * 15 + 5 )) ] || mins=$(( k * 15 + 5 ))   # a repeated case needs minutes, not hours
        [ "$left" -ge 8 ] && [ "$mins" -ge 3 ] || { echo "${PN[$i]}: no time left for the repeat"; continue; }
        # The ids are matched exactly: the repeat of one case never runs another one.
        eval "args=(${PA[$i]})"
        # Drop the original --only filter: the ids of the repeat replace it.
        clean=(); skipnext=0
        for a in "${args[@]}"; do
            if [ "$skipnext" = 1 ]; then skipnext=0; continue; fi
            [ "$a" = --only ] && { skipnext=1; continue; }
            clean+=("$a")
        done
        echo "---- repeat ${PN[$i]}: $k case(s), $mins min ($(date +%H:%M)) ----"
        echo "${PN[$i]}-retry" >"$PHASE_FILE"
        run_bench "${PN[$i]}-retry" "$mins" "${PN[$i]}-retry" "${clean[@]}" --only "^(${cands[$i]})\$"
        rc=$?
        echo "${PN[$i]}-retry status $rc"
        [ "$rc" -ge 124 ] && cleanup_audio
        report
    done
else
    echo "nothing to repeat"
fi

echo end >"$PHASE_FILE"
# ---- the end ------------------------------------------------------------------------------------------------------------------
( cd "$OUT" && tar --exclude='*.wav' -czf "night-$(basename "$OUT").tar.gz" --ignore-failed-read . 2>/dev/null )
touch "$OUT/FINISHED"
report
echo
cat "$NOTE_FILE"
echo "$(( ($(date +%s) - START) / 60 )) min; data: $OUT/night-$(basename "$OUT").tar.gz"
exit "$(cat "$OUT/VERDICT" 2>/dev/null || echo 2)"
