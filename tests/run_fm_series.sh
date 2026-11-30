#!/usr/bin/env bash
# Runs the FM wide phase several times with one simulated channel and prints each result.
# Usage: tests/run_fm_series.sh NAME COUNT 'CHANSIM ARGS'
#   tests/run_fm_series.sh mid 3 '--clock-ppm 100 --impulse 2:20:-20 --bandpass 300:3400'
# Needs VARA_CALL, OPENNMSMODEM_CALL and DIGI_CALL exported, and BUILD pointing to the build folder.
set -u
NAME="${1:?name}"; COUNT="${2:?count}"; CHAN="${3:?chansim args}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BASE="${BASE:-$HOME/opennmsmodem_wavs}"
for i in $(seq 1 "$COUNT"); do
    CHAN_FM="$CHAN" ONLY=fm OUT="$BASE/$NAME$i" "$HERE/record_failing_phases.sh" run
done
for d in "$BASE/$NAME"*/run-fmwide; do
    echo "$d: $(grep -m1 'data opennmsmodem' "$d/COMPAT.txt") | $(grep -m1 'data vara' "$d/COMPAT.txt")"
done
