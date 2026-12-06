#!/usr/bin/env bash
# Build and run the M2 bridge replay over one generated ndsrecomp bank.
#
#   bash scripts/check_m2_replay.sh \
#       --bank /tmp/ctr016-exact.XXXX/gen \
#       --arm9 /path/to/arm9.bin
#
# The bank directory is the `gen/` tree left by
#   tools/ctr016/check_exact_size_boundary.sh --keep
# and is never part of the repository. Without --bank the newest kept gate
# directory under /tmp is used.
#
# Runs each case twice: once through src/core/generated_runtime.c on the shared
# ArmCpuState storage, once through the reference IR interpreter, and compares
# R0-R15, CPSR, a 4 MiB memory hash and the instruction count.
#
# Coverage: the ten recorded CTR-016 cases (start plus the nine
# func_0208da18 switch selectors) and every function emitted into the bank,
# entered at its own entry address under two uniform fixtures ("base" and
# "zero"). The summary separates executed, fault-parity, bounded, skipped and
# failed cases; a skipped case is printed with its reason and never replaces a
# comparison.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

REF="${NDSRECOMP_DIR:-references/ndsrecomp}"
BANK="${DQIX_BANK_DIR:-}"
ARM9="${DQIX_ARM9_BIN:-}"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --bank) BANK=$2; shift 2 ;;
        --arm9) ARM9=$2; shift 2 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

# The bank must be the recorded CTR-016 wide bank, not whichever directory
# was built last: the ITCM bank, the boundary bank and the wide bank share
# the `/tmp/ctr016-exact.*` namespace. A bank is accepted only when its
# header records the 27 functions below, and an explicit `--bank` that does
# not is refused before anything is compiled.
REQUIRED_FUNCTIONS="Total functions: 27"
bank_is_wide() {
    [ -n "$1" ] && [ -f "$1/arm9_block.h" ] &&
        grep -qF "$REQUIRED_FUNCTIONS" "$1/arm9_block.h"
}
if [ -z "$BANK" ]; then
    while IFS= read -r candidate; do
        if bank_is_wide "$candidate"; then
            BANK=$candidate
            break
        fi
    done < <(ls -dt /tmp/ctr016-exact.*/gen 2>/dev/null || true)
fi
[ -n "$BANK" ] && [ -f "$BANK/arm9_block.c" ] ||
    { echo "error: no generated bank (pass --bank DIR)" >&2; exit 2; }
bank_is_wide "$BANK" ||
    { echo "error: $BANK is not the recorded CTR-016 wide bank (its header" \
           "does not say '$REQUIRED_FUNCTIONS'). Build one with" \
           "tools/ctr016/check_exact_size_boundary.sh --config" \
           "tools/ctr016/arm9_wide.toml --expected-functions 27 --keep." \
           >&2; exit 2; }
[ -n "$ARM9" ] && [ -f "$ARM9" ] ||
    { echo "error: ARM9 image required (--arm9 PATH)" >&2; exit 2; }

armv4t="$REF/recompiler/armv4t"
common="$REF/external/arm-recomp-core/common"
for header in "$armv4t/runtime_arm.h" "$common/runtime_arm_types.h"; do
    [ -f "$header" ] ||
        { echo "error: missing reference header $header" >&2; exit 2; }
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
    if [ "${CC##*/}" = "clang.exe" ] || [ "${CC##*/}" = "clang" ]; then
        CXX="${CC%clang*}clang++.exe"
        [ -x "$CXX" ] || CXX="$CC"
    fi
fi

out="build/m2_replay"
mkdir -p "$out"

cflags=(-std=c11 -O2 -Iinclude -I"$armv4t" -I"$common")
cxxflags=(-std=c++20 -O2 -Iinclude -I"$armv4t" -I"$common")

"$CC" "${cflags[@]}" -c "$BANK/arm9_block.c" -o "$out/arm9_block.o"
"$CC" "${cflags[@]}" -c "$BANK/arm9_block_dispatch.c" \
    -o "$out/arm9_block_dispatch.o"
for unit in generated_runtime guest_cpu memory; do
    "$CC" "${cflags[@]}" -Wall -Wextra -Werror \
        -c "src/core/$unit.c" -o "$out/$unit.o"
done
"$CXX" "${cxxflags[@]}" -Wall -Wextra \
    -c tools/m2/replay.cpp -o "$out/replay.o"
for unit in arm_decode arm_ir interpreter thumb_decode; do
    "$CXX" "${cxxflags[@]}" -c "$common/$unit.cpp" -o "$out/ref_$unit.o"
done

"$CXX" -o "$out/replay" \
    "$out/replay.o" "$out/generated_runtime.o" "$out/guest_cpu.o" \
    "$out/memory.o" "$out/arm9_block.o" "$out/arm9_block_dispatch.o" \
    "$out/ref_arm_decode.o" "$out/ref_arm_ir.o" "$out/ref_interpreter.o" \
    "$out/ref_thumb_decode.o"

echo "bank: $BANK"
"$out/replay" "$ARM9"
