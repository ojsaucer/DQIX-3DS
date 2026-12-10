#!/usr/bin/env bash
# CTR-379: build the bank harness and take one synthetic interrupt through it
# at an instruction boundary. The guest is the frozen copy loop; the handler is
# the bank's own `bx lr` at 0x0200096C; the VBlank is raised at instruction 100.
#
# This is a synthetic result. It is not hardware and not gameplay evidence.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

arm9=${1:-build/tmp/extract-usa/arm9/arm9.bin}
bank=${2:-build/bank/reset-both}

PATH="build/tmp/py:$PATH" bash scripts/check_m2_diff.sh \
    --bank "$bank" --arm9 "$arm9" \
    --script tools/m2/scripts/memcpy-loop.dqs > build/tmp/irq-boundary-build.txt 2>&1 ||
    { echo "bank harness build failed; see build/tmp/irq-boundary-build.txt" >&2; exit 2; }

out=build/tmp/irq-boundary.txt
./build/m2_diff/diff "$arm9" build/m2_diff/plan.txt \
    --irq-test 0x0200096C --irq-raise 100 | tee "$out"
grep -q 'irq-test: result=PASS' "$out"
