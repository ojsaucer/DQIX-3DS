#!/usr/bin/env bash
# Gate for the reset-path bus map (CTR-048).
#
#   bash scripts/check_m2_reset.sh [--arm9 PATH]
#
# Builds and runs tools/m2/reset_probe, which drives the decoded crt0's memory
# accesses through the same bus generated code uses. This is not execution:
# there is no instruction decoder, and the entry attempt therefore ends at the
# dispatch layer. What the gate fixes is the bus contract the reset path needs:
#
#   * the crt0's first two instructions (IME write, VCOUNT poll) are mapped;
#   * the startup's uncached stacks are the same bytes as main RAM;
#   * palette RAM at 0x05000000 is the first address still unmapped, so the
#     remaining gap is a VRAM model, not a hidden zero;
#   * entering 0x02000800 records a dispatch fault at that PC rather than a bus
#     fault or a silent success.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

make -s -f Makefile.host build/host/reset_probe >/dev/null

out="$(./build/host/reset_probe "$@")"
printf '%s\n' "$out"

expect() {
    if ! grep -qF -- "$1" <<<"$out"; then
        echo "error: missing expected output: $1" >&2
        exit 1
    fi
}

expect "mirrors=3 io=6"
expect "first_unmapped=0x05000000"
expect "entry pc=0x02000800 result=dispatch-fault fault_pc=0x02000800"
expect "ok=6 fault=2"
expect "state=preflight"

echo "reset: result=PASS"
