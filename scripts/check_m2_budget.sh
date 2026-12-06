#!/usr/bin/env bash
# Host gate for the M2 memory workload probe (tools/m2/budget_probe.c).
#
#   bash scripts/check_m2_budget.sh
#
# Builds the probe with the host suite's compiler settings, runs it twice and
# requires byte-identical output, a PASS verdict, zero unexpected faults, and
# both model high-water marks inside their target caps.
#
# This is host evidence only: it is not a hardware measurement, not an
# emulator timing, and not a claim about target memory use.
set -euo pipefail
cd "$(dirname "$0")/.."

out=build/m2_budget
mkdir -p "$out"

make -f Makefile.host build/host/budget_probe >/dev/null

./build/host/budget_probe > "$out/run1.txt"
./build/host/budget_probe > "$out/run2.txt"

status=0
if cmp -s "$out/run1.txt" "$out/run2.txt"; then
    echo "reproducible: two runs byte-identical"
else
    echo "reproducible: FAIL (two runs differ)"
    status=1
fi
cat "$out/run1.txt"

grep -q '^verdict: PASS$' "$out/run1.txt" || {
    echo "verdict: FAIL (probe did not pass)"; status=1; }

grep -Eq '^totals .* faults=1 ' "$out/run1.txt" || {
    echo "faults: FAIL (expected exactly one deliberate bounds fault)"; status=1; }
if grep -Eq '^phase=(guest|mmio|vram) .* faults=[1-9]' "$out/run1.txt"; then
    echo "faults: FAIL (a real phase faulted)"; status=1
else
    echo "faults: PASS (one deliberate bounds fault, none elsewhere)"
fi

if grep -Eq '^phase=(asset|arena) kind=model .* ok=0$' "$out/run1.txt"; then
    echo "caps: FAIL (a model crossed its cap)"; status=1
else
    echo "caps: PASS (both model high-water marks inside their caps)"
fi

echo "host binary (this host, not the 3DS):"
stat -c 'file_bytes=%s' build/host/budget_probe
LLVM_READOBJ=/c/Program\ Files/LLVM/bin/llvm-readobj.exe
if [ -x "$LLVM_READOBJ" ]; then
    # The PE image keeps uninitialized storage out of the file, so .data's
    # VirtualSize (not its raw size) is the storage the linked runtime
    # reserves when the probe references it. This is the host binary.
    "$LLVM_READOBJ" --sections build/host/budget_probe | awk '
        /Name: \.data/ { seen = 1 }
        seen && /VirtualSize/ { print "data_virtual=" $2; exit }'
else
    echo "data_virtual=unavailable (llvm-readobj not found)"
fi

if [ "$status" -eq 0 ]; then
    echo "verdict: PASS"
else
    echo "verdict: FAIL"
fi
exit "$status"
