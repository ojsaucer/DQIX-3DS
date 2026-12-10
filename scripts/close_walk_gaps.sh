#!/usr/bin/env bash
# CTR-386: close the walk's bank gaps in one run.
#
# Each pass: run the canonical walk, read the targets it could not reach, seed
# them with their real extents (symbols.txt), re-emit the bank, and run again.
# The loop stops on a fault, an unimplemented service, an unmapped device or a
# real divergence from the reference — never on a missing block, because a
# missing block is what a pass fixes.
#
# Usage: DQIX_ROM=/path/to/rom.nds bash scripts/close_walk_gaps.sh [rounds]
# Report: build/tmp/gap-loop.txt (targets per pass, final count).
set -euo pipefail
cd "$(dirname "$0")/.."

ROUNDS=${DQIX_GAP_ROUNDS:-${1:-8}}
ARM9=${DQIX_ARM9_BIN:-build/tmp/extract-usa/arm9/arm9.bin}
ITCM=${DQIX_ITCM_BIN:-build/tmp/extract-usa/arm9/itcm.bin}
BANK=${DQIX_BANK:-build/bank/gap}
SCRIPT=${DQIX_SCRIPT:-tools/m2/scripts/entry-walk.dqs}
PY=${PYTHON:-}
if [ -z "$PY" ]; then
    if [ -x build/tmp/py/python3 ]; then PY=build/tmp/py/python3; else PY=python3; fi
fi
REPORT=build/tmp/gap-loop.txt

[ -f "$ARM9" ] || { echo "skip: no ARM9 image at $ARM9" >&2; exit 2; }
: >"$REPORT"
printf 'gap-loop: rounds=%s bank=%s\n' "$ROUNDS" "$BANK" | tee -a "$REPORT"

run_walk() {
    local log=$1
    PATH=build/tmp/py:$PATH DQIX_WALK=1 DQIX_IRQ_REAL=1 \
        bash scripts/check_m2_diff.sh --bank "$BANK" --itcm "$ITCM" \
        --arm9 "$ARM9" --script "$SCRIPT" >"$log" 2>&1 || true
}

# Pass 0 uses the bank that already exists; later passes re-emit.
for pass in $(seq 1 "$ROUNDS"); do
    log="build/tmp/gap-pass-$pass.txt"
    run_walk "$log"
    summary=$(grep -E "^walk\[0\] entry=" "$log" | tail -1)
    targets=$(grep -c "^emit: missing-target" "$log" || true)
    printf 'pass %d: targets=%s %s\n' "$pass" "$targets" "$summary" | tee -a "$REPORT"
    if [ "$targets" -eq 0 ]; then
        printf 'pass %d: no missing target; stop: %s\n' "$pass" "$(grep -E '^step\[0\]' "$log" | tail -1)" |
            tee -a "$REPORT"
        break
    fi
    grep "^emit: missing-target" "$log" | sort -u | sed 's/^/  /' | tee -a "$REPORT"
    "$PY" tools/ctr016/absorb_missing_targets.py "$log" \
        --batch-bytes "${DQIX_BATCH_BYTES:-0x800}" | tee -a "$REPORT"
    if ! PATH=build/tmp/py:$PATH bash scripts/emit_target_bank.sh --profile reset \
            --arm9 "$ARM9" --itcm "$ITCM" --out "$BANK" >>"$REPORT" 2>&1; then
        printf 'pass %d: emit failed; stop\n' "$pass" | tee -a "$REPORT"
        break
    fi
done

grep -E '^pass |^  emit:|^absorb: seed' "$REPORT" | tail -30
