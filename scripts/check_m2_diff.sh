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
ITCM="${DQIX_ITCM_BIN:-}"
ARM7="${DQIX_ARM7_BIN:-}"
ARM7_STEPS="${DQIX_ARM7_STEPS:-200000}"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --bank) BANK=$2; shift 2 ;;
        --objects) OBJECTS=$2; shift 2 ;;
        --arm9) ARM9=$2; shift 2 ;;
        --script) SCRIPT=$2; shift 2 ;;
        --itcm) ITCM=$2; shift 2 ;;
        --arm7) ARM7=$2; shift 2 ;;
        --arm7-steps) ARM7_STEPS=$2; shift 2 ;;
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
# Two bank layouts are accepted: a single arm9_block.c, and the sharded
# arm9_block_NN.c set that emit_target_bank.sh writes. Both are the same
# emitted code; refusing the sharded form made the host runner unusable for the
# bank the console builds link (CTR-318).
bank_blocks=()
if [ -n "$BANK" ]; then
    if [ -f "$BANK/arm9_block.c" ]; then
        bank_blocks=("$BANK/arm9_block.c")
    else
        for shard in "$BANK"/arm9_block_[0-9][0-9].c; do
            [ -f "$shard" ] && bank_blocks+=("$shard")
        done
    fi
    if [ ${#bank_blocks[@]} -eq 0 ]; then
        echo "skip: $BANK holds no arm9_block.c and no arm9_block_NN.c" >&2
        exit 2
    fi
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
    block_objects=()
    for block in "${bank_blocks[@]}"; do
        name=$(basename "$block" .c)
        "$CC" "${cflags[@]}" -w -c "$block" -o "$out/$name.o"
        block_objects+=("$out/$name.o")
    done
    "$CC" "${cflags[@]}" -w -c "$BANK/arm9_block_dispatch.c" \
        -o "$out/arm9_block_dispatch.o"
    block_objects+=("$out/arm9_block_dispatch.o")
    # CTR-370: an emitted ITCM shard is a second bank, as on the console. It is
    # optional: a bank directory without one still links (weak table in diff.cpp).
    if [ -f "$BANK/arm9_itcm.c" ] && [ -f "$BANK/arm9_itcm_dispatch.c" ]; then
        "$CC" "${cflags[@]}" -w -c "$BANK/arm9_itcm.c" -o "$out/arm9_itcm.o"
        "$CC" "${cflags[@]}" -w -c "$BANK/arm9_itcm_dispatch.c" \
            -o "$out/arm9_itcm_dispatch.o"
        block_objects+=("$out/arm9_itcm.o" "$out/arm9_itcm_dispatch.o")
        echo "itcm: linked"
    else
        echo "itcm: none in $BANK"
    fi
else
    for unit in arm9_block arm9_block_dispatch; do
        [ -f "$OBJECTS/$unit.o" ] ||
            { echo "skip: $OBJECTS holds no $unit.o" >&2; exit 2; }
        cp "$OBJECTS/$unit.o" "$out/$unit.o"
    done
fi
# cp15.c supplies dq_cp15_read/write/resolver_get, which the sharded bank
# references; cp15_guest.c is the documented ARM946E-S file the harness binds for
# both engines (CTR-367); swi_stub.c supplies the bank's runtime_swi entry
# point (CTR-318).
# CTR-378: ds_mmio/guest_irq/ipc are the production registers and the IPC
# service, linked here so the harness has one implementation of them.
for unit in generated_runtime guest_cpu guest_bios memory cp15 cp15_guest ds_mmio guest_irq ipc; do
    "$CC" "${cflags[@]}" -Wall -Wextra -Werror \
        -c "src/core/$unit.c" -o "$out/$unit.o"
done
"$CC" "${cflags[@]}" -Wall -Wextra -Werror \
    -c tools/m2/swi_stub.c -o "$out/swi_stub.o"
"$CXX" "${cxxflags[@]}" -Wall -Wextra -Werror \
    -c tools/m2/diff.cpp -o "$out/diff.o"
for unit in arm_decode arm_ir interpreter thumb_decode; do
    "$CXX" "${cxxflags[@]}" -c "$common/$unit.cpp" -o "$out/ref_$unit.o"
done

"$CXX" -o "$out/diff" \
    "$out/diff.o" "$out/generated_runtime.o" "$out/guest_cpu.o" \
    "$out/memory.o" "$out/cp15.o" "$out/cp15_guest.o" "$out/swi_stub.o" \
    "$out/guest_bios.o" \
    "$out/ds_mmio.o" "$out/guest_irq.o" "$out/ipc.o" \
    "${block_objects[@]}" \
    "$out/ref_arm_decode.o" "$out/ref_arm_ir.o" "$out/ref_interpreter.o" \
    "$out/ref_thumb_decode.o"

echo "bank: ${BANK:-$OBJECTS}"
echo "script: $SCRIPT"
# CTR-370: the loader's itcm.bin, preloaded into the ITCM window on both engines.
itcm_arg=()
if [ -n "$ITCM" ]; then
    [ -f "$ITCM" ] || { echo "skip: no ITCM image at $ITCM" >&2; exit 2; }
    itcm_arg=(--itcm "$ITCM")
    echo "itcm image: $ITCM"
fi
# CTR-374: the ARM7 probe is research only; it runs after the ARM9 step.
if [ -n "$ARM7" ]; then
    [ -f "$ARM7" ] || { echo "skip: no ARM7 image at $ARM7" >&2; exit 2; }
    itcm_arg+=(--arm7 "$ARM7" --arm7-steps "$ARM7_STEPS")
    echo "arm7 image: $ARM7"
fi
# CTR-362: the walk has an I/O page in the host bus and the reference
# interpreter does not, so the negative control cannot run on the same fixture.
# The walk is diagnostic only and never claims a comparison, so the control is
# skipped for it and the differential run below stays gated as before.
if [ -z "${DQIX_WALK:-}" ]; then
    "$out/diff" "$ARM9" "$out/plan.txt" --selfcheck "${itcm_arg[@]}"
fi
# CTR-360: DQIX_WALK=1 also reports, for each step, why the guest stopped and
# how many instructions it ran, instead of only the one-instruction comparison.
# CTR-383: DQIX_IRQ_REAL=1 arms the game's own interrupt path (the install plus
# the DTCM+0 table) without a separate command line for the canonical walk.
irq_arg=()
if [ -n "${DQIX_IRQ_REAL:-}" ]; then
    irq_arg=(--irq-real)
fi
# CTR-385: the slot-1 ROM window is a read-only view of the owner's image. The
# path comes from the environment; nothing derived from it is committed.
if [ -n "${DQIX_ROM:-}" ]; then
    irq_arg+=(--rom "$DQIX_ROM")
fi
if [ -n "${DQIX_WALK:-}" ]; then
    "$out/diff" "$ARM9" "$out/plan.txt" --walk "${itcm_arg[@]}" "${irq_arg[@]}"
fi
"$out/diff" "$ARM9" "$out/plan.txt" "${itcm_arg[@]}"
