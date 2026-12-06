#!/usr/bin/env bash
# Build and replay an overlay bank through the M2 bridge on the host.
#
#   bash scripts/check_m2_overlay_replay.sh \
#       --overlay build/tmp/.../ov030.bin --load-address 0x021D8A40 \
#       --bank /tmp/ov030/gen --expected-functions 11
#
# The bank directory is the `gen/` tree the ndsrecomp recompiler writes from
# the config `tools/ctr016/gen_wide_bank.py` emits; it is never part of the
# repository. `--symbols PATH` is an alternative to `--expected-functions`:
# the overlay's decomp symbol map is run through
# `tools/ctr016/collect_overlay_symbols.py` and its function count is the
# expected count.
#
# The bank is refused before anything is compiled when its header does not
# record the overlay's function count, or when a dispatch row lies outside
# the overlay's loaded image: a bank for a different overlay must not be
# replayed as if it were this one (the same failure the ARM9 checks hit when
# they took the newest `/tmp` bank unconditionally).
#
# `--load ADDR:PATH` (repeatable) loads extra images at their own addresses
# so a computed target inside one is real bytes. It is not a claim about
# which overlay the game maps: several overlays share one load base, so
# loading a chosen overlay there would be a guess, not evidence. Each load
# is validated before anything compiles: `0x` address, 4-aligned, non-empty
# 4-byte-aligned file inside the 4 MiB window, and no overlap with the
# overlay or with another load.
#
# Runs each generated function at its own entry under the replay's uniform
# fixtures and compares R0-R15, CPSR, the 4 MiB memory hash and completion
# against the reference IR interpreter. Host evidence only: no game boot, no
# hardware, and a skipped case is printed with its reason and never counted
# as a comparison.
#
# `--fallback interpreter` is passed through to the replay (default `none`):
# past the bank's edge the reference interpreter follows the trace until the
# guest returns to a banked PC, and the bridge resumes there. Such a run
# prints `mode=mixed` and its result is `PASS-WITH-FALLBACK`, never a pure
# `PASS`; `--fallback-steps N` and `--fallback-segments N` bound it.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

REF="${NDSRECOMP_DIR:-references/ndsrecomp}"
OVERLAY=""
LOAD=""
BANK=""
SYMBOLS=""
EXPECTED=""
LOADS=()
FALLBACK=""
FALLBACK_STEPS=""
FALLBACK_SEGMENTS=""

while [ "$#" -gt 0 ]; do
    case "$1" in
        --overlay) OVERLAY=$2; shift 2 ;;
        --load-address) LOAD=$2; shift 2 ;;
        --bank) BANK=$2; shift 2 ;;
        --symbols) SYMBOLS=$2; shift 2 ;;
        --expected-functions) EXPECTED=$2; shift 2 ;;
        --fallback) FALLBACK=$2; shift 2 ;;
        --fallback-steps) FALLBACK_STEPS=$2; shift 2 ;;
        --fallback-segments) FALLBACK_SEGMENTS=$2; shift 2 ;;
        --load) LOADS+=("$2"); shift 2 ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
done

case "$FALLBACK" in
    ""|none|interpreter) ;;
    *) echo "error: --fallback takes none or interpreter" >&2; exit 2 ;;
esac
for value in "$FALLBACK_STEPS" "$FALLBACK_SEGMENTS"; do
    case "$value" in
        "") ;;
        ''|*[!0-9]*) echo "error: fallback limits must be positive integers" \
                          >&2; exit 2 ;;
    esac
done

[ -n "$OVERLAY" ] && [ -f "$OVERLAY" ] ||
    { echo "error: overlay image required (--overlay PATH)" >&2; exit 2; }
[[ "$LOAD" =~ ^0x[0-9A-Fa-f]+$ ]] ||
    { echo "error: --load-address needs a 0x-prefixed hex address" >&2; exit 2; }

# `--load` is validated before the bank check so a bad load fails cheaply,
# and before anything compiles.
load_ranges=()
for spec in "${LOADS[@]}"; do
    case "$spec" in
        0x*:*) ;;
        *) echo "error: --load takes ADDR:PATH, not $spec" >&2; exit 2 ;;
    esac
    addr=${spec%%:*}
    path=${spec#*:}
    [[ "$addr" =~ ^0x[0-9A-Fa-f]+$ ]] ||
        { echo "error: --load address must be 0x-prefixed hex: $addr" \
              >&2; exit 2; }
    [ -n "$path" ] ||
        { echo "error: --load needs a path after the colon" >&2; exit 2; }
    [ -f "$path" ] ||
        { echo "error: --load image not found: $path" >&2; exit 2; }
    start=$((addr))
    load_size=$(wc -c <"$path")
    end=$((start + load_size))
    [ $((start % 4)) -eq 0 ] ||
        { echo "error: --load address 0x$(printf %X "$start") is not 4-byte aligned" \
              >&2; exit 2; }
    [ "$load_size" -gt 0 ] ||
        { echo "error: --load image is empty: $path" >&2; exit 2; }
    [ $((load_size % 4)) -eq 0 ] ||
        { echo "error: --load image $path is not 4-byte aligned" >&2; exit 2; }
    if [ "$start" -lt 33554432 ] || [ "$end" -gt 37748736 ]; then
        echo "error: --load image $path does not fit the 4 MiB guest window" \
             >&2; exit 2
    fi
    load_ranges+=("$start:$end:$path")
    overlay_start=$((LOAD))
    overlay_end=$((overlay_start + $(wc -c <"$OVERLAY")))
    if [ "$start" -lt "$overlay_end" ] && [ "$overlay_start" -lt "$end" ]; then
        echo "error: --load image $path overlaps the overlay image" \
             "[0x$(printf %X "$overlay_start"), 0x$(printf %X "$overlay_end"))" \
             >&2; exit 2
    fi
done
for ((i = 0; i < ${#load_ranges[@]}; i++)); do
    for ((j = i + 1; j < ${#load_ranges[@]}; j++)); do
        a=${load_ranges[i]%%:*}; arest=${load_ranges[i]#*:}; aend=${arest%%:*}
        b=${load_ranges[j]%%:*}; brest=${load_ranges[j]#*:}; bend=${brest%%:*}
        if [ "$a" -lt "$bend" ] && [ "$b" -lt "$aend" ]; then
            echo "error: --load images ${arest#*:} and ${brest#*:} overlap" \
                 >&2; exit 2
        fi
    done
done
[ -n "$BANK" ] && [ -f "$BANK/arm9_block.c" ] && [ -f "$BANK/arm9_block.h" ] &&
    [ -f "$BANK/arm9_block_dispatch.c" ] ||
    { echo "error: no generated bank (pass --bank DIR)" >&2; exit 2; }

if [ -z "$EXPECTED" ]; then
    [ -n "$SYMBOLS" ] ||
        { echo "error: pass --expected-functions N or --symbols PATH" >&2; exit 2; }
    seed="$(mktemp -d)/seed.json"
    python3 tools/ctr016/collect_overlay_symbols.py --symbols "$SYMBOLS" \
        --image "$OVERLAY" --load-address "$LOAD" --output "$seed" >/dev/null
    EXPECTED="$(python3 -c 'import json,sys; print(len(json.load(open(sys.argv[1]))["functions"]))' "$seed")"
fi

header_count="$(sed -n 's|^/\* Total functions: \([0-9][0-9]*\) \*/$|\1|p' "$BANK/arm9_block.h")"
[ -n "$header_count" ] ||
    { echo "error: $BANK/arm9_block.h does not record its function count" >&2; exit 2; }
[ "$header_count" = "$EXPECTED" ] ||
    { echo "error: $BANK is not this overlay's bank: its header records" \
           "$header_count functions, the overlay has $EXPECTED. Build it with" \
           "tools/ctr016/gen_wide_bank.py --seeds <overlay manifest> --entry" \
           "$LOAD and the ndsrecomp recompiler." >&2; exit 2; }

load_dec=$((LOAD))
size=$(wc -c <"$OVERLAY")
end=$((load_dec + size))
while IFS= read -r addr; do
    value=$((16#$addr))
    if [ "$value" -lt "$load_dec" ] || [ "$value" -ge "$end" ]; then
        echo "error: $BANK dispatch row 0x$addr lies outside the overlay" \
             "image [0x$(printf '%X' "$load_dec"), 0x$(printf '%X' "$end"))" >&2
        exit 2
    fi
done < <(grep -oE '^    \{0x[0-9A-Fa-f]+u,' "$BANK/arm9_block_dispatch.c" |
         sed -E 's/^    \{0x([0-9A-Fa-f]+)u,/\1/')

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

out="build/m2_overlay_replay"
mkdir -p "$out"

cflags=(-std=c11 -O2 -Iinclude -I"$BANK" -I"$armv4t" -I"$common")
cxxflags=(-std=c++20 -O2 -Iinclude -I"$BANK" -I"$armv4t" -I"$common")

"$CC" "${cflags[@]}" -c "$BANK/arm9_block.c" -o "$out/arm9_block.o"
"$CC" "${cflags[@]}" -c "$BANK/arm9_block_dispatch.c" \
    -o "$out/arm9_block_dispatch.o"
for unit in generated_runtime guest_cpu memory; do
    "$CC" "${cflags[@]}" -Wall -Wextra -Werror \
        -c "src/core/$unit.c" -o "$out/$unit.o"
done
"$CXX" "${cxxflags[@]}" -Wall -Wextra -c tools/m2/replay.cpp -o "$out/replay.o"
for unit in arm_decode arm_ir interpreter thumb_decode; do
    "$CXX" "${cxxflags[@]}" -c "$common/$unit.cpp" -o "$out/ref_$unit.o"
done

"$CXX" -o "$out/replay" \
    "$out/replay.o" "$out/generated_runtime.o" "$out/guest_cpu.o" \
    "$out/memory.o" "$out/arm9_block.o" "$out/arm9_block_dispatch.o" \
    "$out/ref_arm_decode.o" "$out/ref_arm_ir.o" "$out/ref_interpreter.o" \
    "$out/ref_thumb_decode.o"

echo "overlay: $OVERLAY load=$LOAD size=$size functions=$EXPECTED"
fallback_args=()
[ -n "$FALLBACK" ] && fallback_args+=(--fallback "$FALLBACK")
[ -n "$FALLBACK_STEPS" ] && fallback_args+=(--fallback-steps "$FALLBACK_STEPS")
[ -n "$FALLBACK_SEGMENTS" ] &&
    fallback_args+=(--fallback-segments "$FALLBACK_SEGMENTS")
load_args=()
for spec in "${LOADS[@]}"; do load_args+=(--load "$spec"); done
"$out/replay" --overlay --load-address "$LOAD" \
    --expected-functions "$EXPECTED" "${fallback_args[@]}" \
    "${load_args[@]}" "$OVERLAY"
