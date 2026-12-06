#!/usr/bin/env bash
# Build and run the M2 scripted differential harness.
#
#   bash scripts/check_m2_diff.sh \
#       --bank /tmp/ctr016-exact.XXXX/gen \
#       --arm9 /path/to/arm9.bin \
#       --script tools/m2/scripts/reset-path.dqs
#
# The bank directory is the `gen/` tree left by
#   tools/ctr016/check_exact_size_boundary.sh --keep
# and is never part of the repository. `--objects DIR` reuses already built
# bank objects instead (e.g. build/m2_replay) when regenerating the bank is
# not possible here.
#
# Steps: validate and normalize the script with tools/m2/diff_script.py, build
# the bank and the reference IR interpreter, link the harness, then run it
# twice: once for the negative control (`--selfcheck`) and once for the
# scripted comparison. The run PASSes only when every step compares equal; a
# dispatch miss, a mismatch or a missing input is an explicit failure, never a
# silent pass.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

REF="${NDSRECOMP_DIR:-references/ndsrecomp}"
BANK="${DQIX_BANK_DIR:-}"
OBJECTS="${DQIX_BANK_OBJECTS:-}"
ARM9="${DQIX_ARM9_BIN:-}"
SCRIPT="${DQIX_DIFF_SCRIPT:-}"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --bank) BANK=$2; shift 2 ;;
        --objects) OBJECTS=$2; shift 2 ;;
        --arm9) ARM9=$2; shift 2 ;;
        --script) SCRIPT=$2; shift 2 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

[ -n "$ARM9" ] && [ -f "$ARM9" ] ||
    { echo "skip: no ARM9 image (pass --arm9 PATH)" >&2; exit 2; }
[ -n "$SCRIPT" ] && [ -f "$SCRIPT" ] ||
    { echo "skip: no differential script (pass --script PATH)" >&2; exit 2; }
if [ -z "$BANK" ] && [ -z "$OBJECTS" ]; then
    echo "skip: no generated bank (pass --bank DIR or --objects DIR)" >&2
    exit 2
fi
if [ -n "$BANK" ] && [ ! -f "$BANK/arm9_block.c" ]; then
    echo "skip: $BANK holds no arm9_block.c" >&2
    exit 2
fi

armv4t="$REF/recompiler/armv4t"
common="$REF/external/arm-recomp-core/common"
for header in "$armv4t/runtime_arm.h" "$common/runtime_arm_types.h"; do
    [ -f "$header" ] ||
        { echo "skip: missing reference header $header" >&2; exit 2; }
done

CC="${CC:-}"
if [ -z "$CC" ]; then
    if [ -x "/c/Program Files/LLVM/bin/clang.exe" ]; then
        CC="/c/Program Files/LLVM/bin/clang.exe"
    elif [ -x /c/msys64/ucrt64/bin/gcc.exe ]; then
        CC=/c/msys64/ucrt64/bin/gcc.exe
    else
        CC=cc
    fi
fi
CXX="${CXX:-}"
if [ -z "$CXX" ]; then
    CXX="$CC"
    case "${CC##*/}" in
        clang.exe|clang) CXX="${CC%clang*}clang++.exe" ;;
        gcc.exe|gcc) CXX="${CC%gcc*}g++.exe" ;;
    esac
    [ -x "$CXX" ] || CXX="$CC"
fi

out="build/m2_diff"
mkdir -p "$out"

# Validate first, so a malformed script fails before any build time is spent.
python3 tools/m2/diff_script.py --script "$SCRIPT" --check
python3 tools/m2/diff_script.py --script "$SCRIPT" > "$out/plan.txt"

cflags=(-std=c11 -O2 -Iinclude -I"$armv4t" -I"$common")
cxxflags=(-std=c++20 -O2 -Iinclude -I"$armv4t" -I"$common")

if [ -n "$BANK" ]; then
    # The emitted bank is not warning-clean (unused post-index temporaries and
    # labels are normal in generated output), so it compiles with -w. Our own
    # units keep -Werror.
    "$CC" "${cflags[@]}" -w -c "$BANK/arm9_block.c" -o "$out/arm9_block.o"
    "$CC" "${cflags[@]}" -w -c "$BANK/arm9_block_dispatch.c" \
        -o "$out/arm9_block_dispatch.o"
else
    for unit in arm9_block arm9_block_dispatch; do
        [ -f "$OBJECTS/$unit.o" ] ||
            { echo "skip: $OBJECTS holds no $unit.o" >&2; exit 2; }
        cp "$OBJECTS/$unit.o" "$out/$unit.o"
    done
fi
for unit in generated_runtime guest_cpu memory; do
    "$CC" "${cflags[@]}" -Wall -Wextra -Werror \
        -c "src/core/$unit.c" -o "$out/$unit.o"
done
"$CXX" "${cxxflags[@]}" -Wall -Wextra -Werror \
    -c tools/m2/diff.cpp -o "$out/diff.o"
for unit in arm_decode arm_ir interpreter thumb_decode; do
    "$CXX" "${cxxflags[@]}" -c "$common/$unit.cpp" -o "$out/ref_$unit.o"
done

"$CXX" -o "$out/diff" \
    "$out/diff.o" "$out/generated_runtime.o" "$out/guest_cpu.o" \
    "$out/memory.o" "$out/arm9_block.o" "$out/arm9_block_dispatch.o" \
    "$out/ref_arm_decode.o" "$out/ref_arm_ir.o" "$out/ref_interpreter.o" \
    "$out/ref_thumb_decode.o"

echo "bank: ${BANK:-$OBJECTS}"
echo "script: $SCRIPT"
"$out/diff" "$ARM9" "$out/plan.txt" --selfcheck
"$out/diff" "$ARM9" "$out/plan.txt"
