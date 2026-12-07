#!/usr/bin/env bash
# Gate for the reset-path bus map (CTR-048).
#
#   bash scripts/check_m2_reset.sh [--arm9 PATH]
#
# `--arm9 PATH` (or DQIX_ARM9_BIN) feeds *both* halves: the probe's crt0 replay
# and the interpreted reset entry. The flag is parsed here; it used to be
# forwarded to reset_probe and then ignored by the entry half, so the documented
# form silently ran only half the gate.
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

image="${DQIX_ARM9_BIN:-}"
while [ $# -gt 0 ]; do
    case "$1" in
    --arm9)
        if [ $# -lt 2 ] || [ -z "$2" ]; then
            echo "error: --arm9 needs a path" >&2
            exit 2
        fi
        image="$2"
        shift 2
        ;;
    *)
        echo "error: unknown argument: $1" >&2
        exit 2
        ;;
    esac
done

# GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged user
# cannot write to, and the probe then fails with "Cannot create temporary
# file". Point the compiler's temporaries at the OS temp folder, outside
# this tree, without exporting TMP to the rest of the script (Python's
# tempfile must not write into the project).
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export GCC_TMP
cd "$root"

TMP="$GCC_TMP" TEMP="$GCC_TMP" TMPDIR="$GCC_TMP" \
    make -s -f Makefile.host build/host/reset_probe >/dev/null

# Capture the status explicitly: an assignment failure under `set -e` would
# otherwise swallow the probe's diagnostics and exit with no explanation.
set +e
if [ -n "$image" ]; then
    out="$(./build/host/reset_probe --arm9 "$image" 2>&1)"
else
    out="$(./build/host/reset_probe 2>&1)"
fi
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

# io=14: twelve I/O regions (DMA in M2-204, VRAMCNT in M2-208, POSTFLG)
# plus two VRAM windows.
expect "mirrors=1 io=14"
expect "first_unmapped=none"
expect "access ok=10 fault=0"
expect "closure ok=15 fault=0"
expect "closure_first_unmapped=none"
expect "entry pc=0x02000800 result=dispatch-fault fault_pc=0x02000800"
expect "state=preflight"

# The interpreted reset entry (M2-123). The preflight above replays the crt0's
# access sequence; this part executes it: the interpreter runs the entry on the
# pinned image and the host test asserts the measured stop (6 instructions,
# then 0x02000AB0 as `unimplemented` / `coprocessor`). This host's make does
# not inherit exported variables, so the image must be passed on the command
# line; a bad path has to fail the gate, never be skipped silently.
if [ -n "$image" ]; then
    set +e
    entry_out="$(make -s -f Makefile.host test \
        DQIX_ARM9_BIN="$image" 2>&1)"
    entry_status=$?
    set -e
    printf '%s\n' "$entry_out"
    if [ "$entry_status" -ne 0 ]; then
        echo "error: interpreted-entry failed (make exited $entry_status)" >&2
        exit 1
    fi
    if ! grep -qF -- "real-image ran (" <<<"$entry_out"; then
        echo "error: interpreted-entry did not run the real image" >&2
        exit 1
    fi
    echo "interpreted-entry: result=PASS"
else
    echo "interpreted-entry skipped (no --arm9 and DQIX_ARM9_BIN unset)"
fi

echo "reset: result=PASS"
