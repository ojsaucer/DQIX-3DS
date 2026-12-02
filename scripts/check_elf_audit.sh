#!/usr/bin/env bash
# Check the compiled VFP operand fixture, and optionally a linked ARM ELF.
#
#   ./scripts/check_elf_audit.sh                 # fixture only
#   ./scripts/check_elf_audit.sh dqix3ds.elf      # fixture + linked ELF
#
# The fixture contains q0 and d16 operands, so the audit must reject it with
# exactly two instruction findings. A linked ELF must pass (exit 0). Requires
# arm-none-eabi-readelf/objdump; they are found in PATH, $DEVKITARM or the
# xpack install used by CI.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

FIXTURE="tools/tests/fixtures/vfp_operand_fixture.bin"

find_tool() {
    local name=$1
    if command -v "$name" >/dev/null 2>&1; then
        command -v "$name"
        return
    fi
    local candidates=()
    if [ -n "${DEVKITARM:-}" ]; then
        candidates+=("$DEVKITARM/bin/$name")
    fi
    candidates+=("$HOME"/toolchains/xpack-arm-none-eabi-gcc-*/bin/"$name")
    candidates+=("/opt/devkitpro/devkitARM/bin/$name")
    candidates+=("/c/devkitPro/devkitARM/bin/$name")
    candidates+=("C:/devkitPro/devkitARM/bin/$name.exe")
    local candidate
    for candidate in "${candidates[@]}"; do
        if [ -x "$candidate" ]; then
            printf '%s\n' "$candidate"
            return
        fi
    done
    return 1
}

READELF="$(find_tool arm-none-eabi-readelf || true)"
OBJDUMP="$(find_tool arm-none-eabi-objdump || true)"
if [ -z "$READELF" ] || [ -z "$OBJDUMP" ]; then
    echo "error: arm-none-eabi-readelf/objdump not found" >&2
    exit 2
fi

PYTHON="${PYTHON:-python}"
if ! command -v "$PYTHON" >/dev/null 2>&1; then
    PYTHON=python3
fi
if ! command -v "$PYTHON" >/dev/null 2>&1; then
    echo "error: Python 3 not found" >&2
    exit 2
fi

run_audit() {
    local target=$1
    set +e
    output="$("$PYTHON" tools/elfattr_audit.py "$target" \
        --readelf "$READELF" --objdump "$OBJDUMP" 2>&1)"
    status=$?
    set -e
}

echo "== compiled VFP operand fixture =="
run_audit "$FIXTURE"
printf '%s\n' "$output"
if [ "$status" -ne 1 ]; then
    echo "error: fixture audit exit $status, expected 1 (rejected)" >&2
    exit 1
fi
findings="$(printf '%s\n' "$output" | grep -c '^UNSAFE: instruction' || true)"
if [ "$findings" -ne 2 ]; then
    echo "error: fixture audit reported $findings instruction findings, expected 2" >&2
    exit 1
fi
if ! printf '%s\n' "$output" | grep -Fq 'q0, q0, q0'; then
    echo "error: fixture audit did not reject the q-register form" >&2
    exit 1
fi
if ! printf '%s\n' "$output" | grep -Fq 'd16, d16, d16'; then
    echo "error: fixture audit did not reject the high-D form" >&2
    exit 1
fi
echo "fixture correctly rejected: 2 operand findings"

if [ "$#" -ge 1 ]; then
    echo "== linked ELF =="
    run_audit "$1"
    printf '%s\n' "$output"
    if [ "$status" -ne 0 ]; then
        echo "error: linked ELF audit failed (exit $status)" >&2
        exit 1
    fi
    echo "linked ELF passed"
fi
