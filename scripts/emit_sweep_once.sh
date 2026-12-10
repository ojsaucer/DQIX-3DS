#!/usr/bin/env bash
# CTR-388: emit the whole swept code region once, trimming what the emitter
# proves is not code. Each round either emits clean or cuts the seeds at a
# branch the emitter reports. Nothing is guessed: a cut is a real decode edge.
set -u
REPO_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$REPO_ROOT" || exit 1
SEEDS=${1:-tools/ctr016/arm9_sweep_seeds.json}
OUT=${2:-build/bank/sweep}
ROUNDS=${DQIX_SWEEP_ROUNDS:-4}
LOG=build/tmp/emit-sweep-loop.txt
: > "$LOG"
for round in $(seq 1 "$ROUNDS"); do
    emit_log="build/tmp/emit-sweep-round$round.log"
    PATH="build/tmp/py:$PATH" bash scripts/emit_target_bank.sh --profile reset \
        --seeds "$SEEDS" --arm9 build/tmp/extract-usa/arm9/arm9.bin \
        --itcm build/tmp/extract-usa/arm9/itcm.bin --out "$OUT" > "$emit_log" 2>&1
    status=$?
    count=$(PATH="build/tmp/py:$PATH" build/tmp/py/python3 -c "
import json,sys;print(len(json.load(open('$SEEDS'))['functions']))")
    echo "round $round: emit=$status seeds=$count" | tee -a "$LOG"
    if [ "$status" -eq 0 ]; then
        echo "round $round: CLEAN" | tee -a "$LOG"
        exit 0
    fi
    PATH="build/tmp/py:$PATH" build/tmp/py/python3 tools/ctr016/trim_seeds.py \
        "$SEEDS" "$emit_log" | tee -a "$LOG"
done
echo "rounds exhausted" | tee -a "$LOG"
exit 1
