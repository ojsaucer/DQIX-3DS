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
#   * every address the entry body touches before its first `bl` resolves,
#     including palette RAM and OAM and their mirror windows, so no clear
#     silently lands in a discarded write;
#   * entering 0x02000800 records a dispatch fault at that PC rather than a bus
#     fault or a silent success.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

make -s -f Makefile.host build/host/reset_probe >/dev/null

# Capture the status explicitly: an assignment failure under `set -e` would
# otherwise swallow the probe's diagnostics and exit with no explanation.
set +e
out="$(./build/host/reset_probe "$@" 2>&1)"
status=$?
set -e
printf '%s\n' "$out"
if [ "$status" -ne 0 ]; then
    echo "error: reset_probe exited $status" >&2
    exit 1
fi

expect() {
    if ! grep -qF -- "$1" <<<"$out"; then
        echo "error: missing expected output: $1" >&2
        exit 1
    fi
}

expect "mirrors=3 io=4"
expect "first_unmapped=none"
expect "entry pc=0x02000800 result=dispatch-fault fault_pc=0x02000800"
expect "ok=10 fault=0"
expect "state=preflight"

echo "reset: result=PASS"
