#!/usr/bin/env bash
# Build and run the host twin of the M2 target smoke test.
#
#   bash scripts/check_m2_smoke.sh --bank /tmp/ctr016-exact.XXXX/gen
#
# The bank directory is the `gen/` tree left by
#   tools/ctr016/check_exact_size_boundary.sh --keep
# and is never part of the repository.
#
# The gate is `state=returned`: the generated function ran, dispatched, pushed
# and popped its return, and stopped through the explicit caller-return marker.
# Its printed digest is the value the device report must reproduce.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

REF="${NDSRECOMP_DIR:-references/ndsrecomp}"
BANK="${DQIX_BANK_DIR:-}"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --bank) BANK=$2; shift 2 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

# The bank must be the pinned ARM9 reset/boundary bank, not whichever
# directory was built last: the ITCM bank and the wide bank live in the same
# /tmp namespace, and picking the newest silently dispatched into the wrong
# one (`state=fault-dispatch` at 0x0208D9E8 instead of `returned`). A bank is
# accepted only when its header lists the recorded entry below, and an
# explicit `--bank` that does not is refused rather than used.
REQUIRED_ENTRY="0x0208D9E8"
bank_has_entry() {
    [ -n "$1" ] && [ -f "$1/arm9_block.h" ] &&
        grep -qF "$REQUIRED_ENTRY arm */" "$1/arm9_block.h"
}
if [ -z "$BANK" ]; then
    while IFS= read -r candidate; do
        if bank_has_entry "$candidate"; then
            BANK=$candidate
            break
        fi
    done < <(ls -dt /tmp/ctr016-exact.*/gen 2>/dev/null || true)
fi
[ -n "$BANK" ] && [ -f "$BANK/arm9_block.c" ] ||
    { echo "error: no generated bank (pass --bank DIR)" >&2; exit 2; }
bank_has_entry "$BANK" ||
    { echo "error: $BANK is not the pinned ARM9 boundary bank: its header" \
           "has no function at $REQUIRED_ENTRY. Build one with" \
           "tools/ctr016/check_exact_size_boundary.sh --keep." >&2; exit 2; }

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

out="build/m2_smoke"
mkdir -p "$out"
cflags=(-std=c11 -O2 -Iinclude -I"$BANK" -I"$armv4t" -I"$common"
        -DDQ_SMOKE_BANK=1)

# The emitted bank is not warning-clean (unused post-index temporaries and
# labels are normal in the output), so it compiles with -w. Our own units keep
# -Werror: a warning in the glue is a defect here, not in generated code.
"$CC" "${cflags[@]}" -w \
    -c "$BANK/arm9_block.c" -o "$out/arm9_block.o"
"$CC" "${cflags[@]}" -w \
    -c "$BANK/arm9_block_dispatch.c" -o "$out/arm9_block_dispatch.o"
for unit in "src/m2/smoke_bank.c" "src/ctr/smoke.c" \
            "src/core/game_runtime.c" "src/core/generated_runtime.c" \
            "src/core/guest_cpu.c" "src/core/memory.c" \
            "src/core/ds_mmio.c" "src/core/ds_vram.c"; do
    base="$(basename "${unit%.c}")"
    "$CC" "${cflags[@]}" -Wall -Wextra -Werror -c "$unit" -o "$out/$base.o"
done
"$CC" "${cflags[@]}" -Wall -Wextra -Werror \
    -c tools/m2/smoke_host.c -o "$out/smoke_host.o"

"$CC" -o "$out/smoke_host" \
    "$out/smoke_host.o" "$out/smoke_bank.o" "$out/smoke.o" \
    "$out/game_runtime.o" "$out/generated_runtime.o" \
    "$out/guest_cpu.o" "$out/memory.o" "$out/ds_mmio.o" "$out/ds_vram.o" \
    "$out/arm9_block.o" "$out/arm9_block_dispatch.o"

echo "bank: $BANK"
line="$("$out/smoke_host")"
echo "smoke: $line"
case "$line" in
    state=returned\ *) ;;
    *) echo "error: expected state=returned" >&2; exit 1 ;;
esac
echo "smoke: result=PASS"
