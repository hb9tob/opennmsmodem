#!/usr/bin/env bash
# Runs the HF 500 Hz speed ramp and the FM wide speed ramp against VARA with audio recording, then cuts small clips around
# the two-frame transmissions (HF) and the rejected records (FM) and zips them.
#
# The bench forces record_audio off in --compat mode, so the opennmsmodem binary records itself through
# --opennmsmodem-arg "--record FILE", which the bench passes on unchanged.
#
# Usage (from the project root):
#   export VARA_CALL=<your call>  OPENNMSMODEM_CALL=<call>-1  DIGI_CALL=<call>-9
#   tests/record_failing_phases.sh run      # step 1: both runs, about 15 + 12 minutes (ONLY=hf or ONLY=fm runs one)
#   tests/record_failing_phases.sh clips    # step 2: clips + zip (no VARA needed)
# CHAN_FM replaces the chansim arguments of the FM run, OUT the output folder (default ~/opennmsmodem_wavs).
set -u
SRC="${SRC:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
PREFIX="${WINEPREFIX_VARA:-$HOME/.wine-vara}"
VARA_HF_DIR="${VARA_HF_DIR:-C:\\VARA}"
VARA_FM_DIR="${VARA_FM_DIR:-C:\\VARA FM}"
GUI="${GUI:-on}"; GUI_DISPLAY="${GUI_DISPLAY:-auto}"
OUT="${OUT:-$HOME/opennmsmodem_wavs}"
BENCH="$SRC/tests/interop/opennmsmodem_vara_interop.py"
# BUILD: folder holding the opennmsmodem and chansim binaries (override with BUILD=/path).
if [ -z "${BUILD:-}" ]; then
    for d in "$SRC/build-night" "$SRC/build" "$SRC/build-release" "$SRC/build-debug"; do
        [ -x "$d/opennmsmodem" ] && { BUILD="$d"; break; }
    done
fi
[ -x "${BUILD:-}/opennmsmodem" ] || { echo "no opennmsmodem binary found: build the project and run with BUILD=/path/to/build" >&2; exit 1; }
[ -x "$BUILD/chansim" ] || echo "warning: $BUILD/chansim not found (the FM run needs it; build the test tools or set CHANSIM)" >&2
CHANSIM="${CHANSIM:-$BUILD/chansim}"
mkdir -p "$OUT"

COMMON=(--wine-prefix "$PREFIX" --vara-hf-dir "$VARA_HF_DIR" --vara-fm-dir "$VARA_FM_DIR"
        --vara-call "${VARA_CALL:?set VARA_CALL}" --opennmsmodem-call "${OPENNMSMODEM_CALL:-$VARA_CALL-1}" --digi-call "${DIGI_CALL:-$VARA_CALL-9}"
        --vara-registered --fm-narrow-ini-set 'Setup/FM Mode=1' --fm-wide-ini-set "${FM_WIDE_SET:-Setup/FM Mode=2}"
        --color never --gui "$GUI" --gui-display "$GUI_DISPLAY" --gui-shots none
        --opennmsmodem-bin "$BUILD/opennmsmodem" --opennmsmodem-registered)

run() {
    # ONLY=hf or ONLY=fm runs just that phase.
    # HF 500 Hz ramp, same arguments as the night phase compat-hf, restricted to 500 Hz.
    [ "${ONLY:-hf}" = hf ] && python3 -X faulthandler "$BENCH" "${COMMON[@]}" --suites hf --hf-bws 500 --compat --compat-noise -66:-3:3 --compat-ramp-max 1100 \
        --opennmsmodem-arg "--record $OUT/hf500_ramp.wav" --max-runtime 18 --out "$OUT/run-hf500"
    # FM wide ramp through the same simulated channel as the night phase chan-fm.
    [ "${ONLY:-fm}" = fm ] && python3 -X faulthandler "$BENCH" "${COMMON[@]}" --channel-bin "$CHANSIM" \
        --channel "${CHAN_FM:---clock-ppm 100 --impulse 2:20:-14 --bandpass 300:3400}" \
        --suites fm --fm-modes wide --compat --compat-noise -84:-36:4 --compat-ramp-max 420 \
        --opennmsmodem-arg "--record $OUT/fmwide_ramp.wav" --max-runtime 14 --out "$OUT/run-fmwide"
}

clips() {
    python3 -I - "$OUT" <<'PY'
import glob, os, re, sys, wave, zipfile
out = sys.argv[1]
MARGIN = 30.0  # seconds before and after each event
def windows(log, pattern):
    ev = []
    for ln in open(log, errors="replace"):
        m = re.match(r"\s*(\d+\.\d+)\s+(.*)", ln)
        if m and re.search(pattern, m.group(2)):
            ev.append(float(m.group(1)))
    return ev
def merge(ev, wav_len):
    win = []
    for t in ev:
        a, b = max(0.0, t - MARGIN), min(wav_len, t + MARGIN)
        if win and a <= win[-1][1]:
            win[-1][1] = b
        else:
            win.append([a, b])
    return win[:8]
jobs = [
    # HF: a two-frame transmission followed by an acknowledgement request
    ("hf500_ramp", "run-hf500", "opennmsmodem_*_hf_*.log", r"tx L\d+x2|tx c1[23]\b"),
    # FM: a record 14 that the receiver rejected, and the NACK that follows
    ("fmwide_ramp", "run-fmwide", "opennmsmodem_*_fm_wide.log", r"rx rec14 \[-\]|tx c14\b"),
]
zname = os.path.join(out, "wav_clips.zip")
with zipfile.ZipFile(zname, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for stem, run, logpat, pattern in jobs:
        wavp = os.path.join(out, stem + ".wav")
        logs = glob.glob(os.path.join(out, run, "**", logpat), recursive=True)
        if not os.path.exists(wavp) or not logs:
            print("skip %s: wav or log missing" % stem)
            continue
        log = logs[0]
        with wave.open(wavp, "rb") as w:
            rate, ch, sw, n = w.getframerate(), w.getnchannels(), w.getsampwidth(), w.getnframes()
            ev = windows(log, pattern)
            win = merge(ev, n / rate)
            print("%s: %d channels, %d Hz, %.0f s, %d events, %d windows" % (stem, ch, rate, n / rate, len(ev), len(win)))
            for i, (a, b) in enumerate(win):
                w.setpos(int(a * rate))
                data = w.readframes(int((b - a) * rate))
                name = "%s_%03d_%.0f-%.0f.wav" % (stem, i, a, b)
                tmp = os.path.join(out, name)
                with wave.open(tmp, "wb") as o:
                    o.setnchannels(ch); o.setsampwidth(sw); o.setframerate(rate); o.writeframes(data)
                z.write(tmp, name)
                os.remove(tmp)
        # logs and results the clips belong to
        for pat in ("summary.txt", "report.json", "bench.log"):
            for p in glob.glob(os.path.join(out, run, pat)):
                z.write(p, os.path.join(run, pat))
        for p in glob.glob(os.path.join(out, run, "logs", "*.log")) + glob.glob(os.path.join(out, run, "logs", "*.ini.orig")):
            z.write(p, os.path.join(run, "logs", os.path.basename(p)))
print("written", zname, "%.1f MB" % (os.path.getsize(zname) / 1e6))
PY
}

case "${1:-}" in
    run) run ;;
    clips) clips ;;
    *) echo "usage: $0 run|clips" >&2; exit 1 ;;
esac
