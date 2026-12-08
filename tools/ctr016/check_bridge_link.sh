#!/usr/bin/env bash
# M2_RUNTIME section 3 (staged acceptance) step 1: ABI compile/link.
#
#   tools/ctr016/check_bridge_link.sh [--out DIR] [--inject-unresolved]
#                                     [--bank DIR]
#
# --bank DIR links a real emitted ndsrecomp bank (DIR/arm9_block.c and its
# DIR/arm9_block_dispatch.c) against the bridge units only -- no
# src/m2/smoke_bank.c -- and prints bridge_undefined=<n>, which must be 0.
# The bank is compiled with -w because the emitter is not warning-clean, and
# its reference headers are include-only. Loading an image or a bank is not a
# claim about which overlay the game maps.
#
# 1. Compiles the synthetic generated bank (tools/ctr016/synthetic_bank.c) and
#    the bridge sources for ARMv6K/VFPv2 (hard-float), partially links them,
#    and requires every undefined symbol to be empty -- except the documented
#    newlib intrinsics the final target link supplies. Any other undefined
#    symbol fails the check; nothing is linked with --allow-undefined.
# 2. Builds the host probe (tools/ctr016/bridge_probe.c) with the same bridge
#    sources, runs the synthetic bank through the real runtime, and scans the
#    whole guest main-RAM window and its mirror for host code/object addresses.
#
# --inject-unresolved is a negative control: it adds a reference nothing
# defines, so the symbol check must fail loudly with that name.
#
# This is host/compile evidence only. It does not boot a game, run real
# generated code, or measure anything on hardware.
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"

OUT="build/bridge"
INJECT=0
BANK=""
while [ "$#" -gt 0 ]; do
    case "$1" in
        --out)
            if [ "$#" -lt 2 ]; then
                echo "error: --out needs a directory" >&2
                exit 2
            fi
            OUT="$2"
            shift 2
            ;;
        --inject-unresolved)
            INJECT=1
            shift
            ;;
        --bank)
            if [ "$#" -lt 2 ]; then
                echo "error: --bank needs a directory" >&2
                exit 2
            fi
            BANK="$2"
            shift 2
            ;;
        -h|--help)
            echo "usage: $0 [--out DIR] [--inject-unresolved] [--bank DIR]"
            exit 0
            ;;
        *)
            echo "usage: $0 [--out DIR] [--inject-unresolved] [--bank DIR]" >&2
            exit 2
            ;;
    esac
done

mkdir -p "$OUT"

find_gcc() {
    if command -v arm-none-eabi-gcc >/dev/null 2>&1; then
        command -v arm-none-eabi-gcc
        return
    fi
    for candidate in "${HOME}"/toolchains/xpack-arm-none-eabi-gcc-*/bin/arm-none-eabi-gcc \
                     /opt/devkitpro/devkitARM/bin/arm-none-eabi-gcc \
                     /c/devkitPro/devkitARM/bin/arm-none-eabi-gcc \
                     "C:/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe"; do
        if [ -x "$candidate" ]; then
            echo "$candidate"
            return
        fi
    done
    return 1
}

GCC="${ARM_GCC:-$(find_gcc || true)}"
if [ -z "$GCC" ]; then
    if [ "$INJECT" -eq 1 ]; then
        echo "error: --inject-unresolved needs arm-none-eabi-gcc" >&2
        exit 3
    fi
    echo "abi=skipped (no arm-none-eabi-gcc; see scripts/bootstrap_toolchain.sh)"
else
    PREFIX="$(dirname "$GCC")"
    LD="$PREFIX/arm-none-eabi-ld"
    NM="$PREFIX/arm-none-eabi-nm"
    if [ ! -x "$LD" ] || [ ! -x "$NM" ]; then
        echo "error: arm-none-eabi-ld/nm not found next to $GCC" >&2
        exit 2
    fi

    # A Windows toolchain with no writable TMPDIR falls back to the read-only
    # C:\WINDOWS for its temporaries (CTR-053), so point it inside the output
    # directory.
    mkdir -p "$OUT/tmp"
    export TMPDIR="$OUT/tmp" TMP="$OUT/tmp" TEMP="$OUT/tmp"

    ARM_FLAGS=(-std=gnu11 -O2 -g -march=armv6k -mtune=mpcore
               -mfloat-abi=hard -mfpu=vfp -mtp=soft -mword-relocations
               -ffreestanding -Wall -Wextra -Werror -Iinclude)
    # The bridge's own newlib dependencies are separated from the bank's:
    # `memset`/`memcpy` and the ARM EABI runtime helpers (__aeabi_*) are
    # supplied by the final target link, never by the bridge.
    bridge_sources=(src/core/guest_cpu.c src/core/memory.c
                    src/core/generated_runtime.c src/core/game_runtime.c
                    src/core/anim_speed.c
                    src/core/ds_mmio.c src/core/ds_vram.c src/core/guest_irq.c src/core/ipc.c
                    src/core/cp15_guest.c src/core/cp15.c
                    src/core/nds_math.c src/core/rom_window.c
                    src/core/runtime_abi.c)
    bank_flags=("${ARM_FLAGS[@]}")
    if [ "$INJECT" -eq 1 ]; then
        bank_flags+=(-DDQ_INJECT_UNRESOLVED)
    fi

    bridge_objects=()
    for source in "${bridge_sources[@]}"; do
        object="$OUT/$(basename "${source%.c}").arm.o"
        if ! "$GCC" -c "${ARM_FLAGS[@]}" "$source" -o "$object"; then
            echo "abi=FAIL (ARMv6K compile failed for $source)" >&2
            exit 1
        fi
        bridge_objects+=("$object")
    done
    if ! "$GCC" -c "${bank_flags[@]}" tools/ctr016/synthetic_bank.c \
            -o "$OUT/synthetic_bank.arm.o"; then
        echo "abi=FAIL (ARMv6K compile failed for the synthetic bank)" >&2
        exit 1
    fi

    if ! "$LD" -r -o "$OUT/bridge_only.arm.o" "${bridge_objects[@]}"; then
        echo "abi=FAIL (ARMv6K partial link failed for the bridge)" >&2
        exit 1
    fi
    if ! "$LD" -r -o "$OUT/bridge_abi.arm.o" "${bridge_objects[@]}" \
            "$OUT/synthetic_bank.arm.o"; then
        echo "abi=FAIL (ARMv6K partial link failed for the bank and bridge)" >&2
        exit 1
    fi

    if ! "$NM" --defined-only "$OUT/bridge_abi.arm.o" |
            grep -q ' g_synthetic_bank$'; then
        echo "abi=FAIL (g_synthetic_bank is not defined by the linked set)" >&2
        exit 1
    fi

    "$NM" --defined-only "$OUT/bridge_only.arm.o" | awk '{print $NF}' |
        LC_ALL=C sort -u > "$OUT/bridge_defined.txt"

    bank_undefined="$("$NM" -u "$OUT/synthetic_bank.arm.o" |
                     awk '{print $NF}' | LC_ALL=C sort -u)"
    missing=""
    if [ -n "$bank_undefined" ]; then
        while IFS= read -r symbol; do
            [ -n "$symbol" ] || continue
            case "$symbol" in
                memset|memcpy|__aeabi_*) continue ;;
            esac
            if ! grep -qxF "$symbol" "$OUT/bridge_defined.txt"; then
                missing="$missing $symbol"
            fi
        done <<< "$bank_undefined"
    fi
    if [ -n "$missing" ]; then
        echo "abi=FAIL (synthetic bank references symbols the bridge does not define)" >&2
        printf '  %s\n' $missing >&2
        exit 1
    fi

    whole_undefined="$("$NM" -u "$OUT/bridge_abi.arm.o" |
                      awk '{print $NF}' | LC_ALL=C sort -u)"
    unexpected=""
    if [ -n "$whole_undefined" ]; then
        # `rom_window.c` reads the card through stdio; Newlib provides those at
        # the final target link, exactly like memset/memcpy (CTR-253).
        unexpected="$(printf '%s\n' "$whole_undefined" |
                      grep -v -x -E 'memset|memcpy|fopen|fread|fclose|fseek|ftell|__aeabi_.*' || true)"
    fi
    if [ -n "$unexpected" ]; then
        echo "abi=FAIL (the bank and bridge link leaves unexpected undefined symbols)" >&2
        printf '  %s\n' $unexpected >&2
        exit 1
    fi
    bank_count="$(printf '%s\n' "$bank_undefined" | grep -c . || true)"
    whole_list="$(printf '%s' "$whole_undefined" | tr '\n' ' ' | sed 's/ *$//')"
    echo "abi=pass bank_references=$bank_count whole_undefined=${whole_list:-none}"

    if [ -n "$BANK" ]; then
        for bank_source in arm9_block.c arm9_block_dispatch.c; do
            [ -f "$BANK/$bank_source" ] ||
                { echo "error: --bank $BANK has no $bank_source" >&2
                  exit 2; }
        done
        armv4t="references/ndsrecomp/recompiler/armv4t"
        common="references/ndsrecomp/external/arm-recomp-core/common"
        for header in "$armv4t/runtime_arm.h" \
                      "$common/runtime_arm_types.h"; do
            [ -f "$header" ] ||
                { echo "error: missing reference header $header" >&2
                  exit 2; }
        done

        bank_objects=()
        for bank_source in arm9_block.c arm9_block_dispatch.c; do
            object="$OUT/${bank_source%.c}.bank.o"
            if ! "$GCC" -c "${ARM_FLAGS[@]}" -w \
                    -I"$BANK" -I"$armv4t" -I"$common" \
                    "$BANK/$bank_source" -o "$object"; then
                echo "bank_link=FAIL (ARMv6K compile failed for $bank_source)" >&2
                exit 1
            fi
            bank_objects+=("$object")
        done

        # Layout equality between the ABI the bank was emitted against and the
        # bridge's mirror. Compile-only: every size/offset drift is a build
        # error before anything could run.
        if ! "$GCC" -c "${ARM_FLAGS[@]}" -w \
                -Iinclude -I"$armv4t" -I"$common" \
                tools/ctr016/runtime_abi_probe.c \
                -o "$OUT/runtime_abi_probe.arm.o"; then
            echo "bank_link=FAIL (ABI layout differs from the reference)" >&2
            exit 1
        fi

        # Signature equality: compile the bridge's ABI unit a second time with
        # the reference header included instead of ours, so every exported
        # name, parameter type and return type must match or fail here.
        if ! "$GCC" -c "${ARM_FLAGS[@]}" -w \
                -DDQ_RUNTIME_ABI_REFERENCE_SIGNATURES \
                -Iinclude -I"$armv4t" -I"$common" \
                src/core/runtime_abi.c \
                -o "$OUT/runtime_abi_signatures.arm.o"; then
            echo "bank_link=FAIL (ABI signatures differ from the reference)" >&2
            exit 1
        fi
        # The signature build must not be what the bank links against.
        bridge_objects=()
        for source in src/core/guest_cpu.c src/core/memory.c \
                      src/core/generated_runtime.c src/core/game_runtime.c \
                      src/core/anim_speed.c \
                      src/core/ds_mmio.c src/core/ds_vram.c src/core/guest_irq.c src/core/ipc.c \
                      src/core/cp15_guest.c src/core/cp15.c \
                      src/core/nds_math.c src/core/rom_window.c \
                      src/core/runtime_abi.c src/core/cp15.c; do
            object="$OUT/$(basename "${source%.c}").arm.o"
            if ! "$GCC" -c "${ARM_FLAGS[@]}" "$source" -o "$object"; then
                echo "bank_link=FAIL (ARMv6K compile failed for $source)" >&2
                exit 1
            fi
            bridge_objects+=("$object")
        done

        if ! "$LD" -r -o "$OUT/bank_bridge.arm.o" \
                "${bridge_objects[@]}" "${bank_objects[@]}"; then
            echo "bank_link=FAIL (ARMv6K partial link failed for the bank)" >&2
            exit 1
        fi

        bank_undefined="$("$NM" -u "$OUT/bank_bridge.arm.o" |
                         awk '{print $NF}' | LC_ALL=C sort -u)"
        bridge_undefined=0
        if [ -n "$bank_undefined" ]; then
            while IFS= read -r symbol; do
                [ -n "$symbol" ] || continue
                # Newlib supplies these at final link on the target and in the
                # host probe; the gate is about symbols the *bridge* must
                # define, and `rom_window.c` is the unit that reads the card
                # through stdio (CTR-248/CTR-253).
                case "$symbol" in
                    memset|memcpy|__aeabi_*) continue ;;
                    fopen|fread|fclose|fseek|ftell) continue ;;
                esac
                bridge_undefined=$((bridge_undefined + 1))
                printf '  unresolved %s\n' "$symbol" >&2
            done <<< "$bank_undefined"
        fi
        echo "bridge_undefined=$bridge_undefined abi_layout=pass"
        if [ "$bridge_undefined" -ne 0 ]; then
            echo "bank_link=FAIL (the bank references symbols the bridge does not define)" >&2
            exit 1
        fi
        echo "bank_link=pass"
    fi
fi

find_host_cc() {
    for candidate in cc gcc clang; do
        if command -v "$candidate" >/dev/null 2>&1; then
            command -v "$candidate"
            return
        fi
    done
    for candidate in "/c/Program Files/LLVM/bin/clang.exe" \
                     /c/msys64/ucrt64/bin/gcc.exe; do
        if [ -x "$candidate" ]; then
            echo "$candidate"
            return
        fi
    done
    return 1
}
HOST_CC="${HOST_CC:-$(find_host_cc || true)}"
if [ -z "$HOST_CC" ]; then
    echo "probe=FAIL (no host C compiler found)" >&2
    exit 2
fi
if ! "$HOST_CC" -std=c11 -O1 -g -Iinclude -D_CRT_SECURE_NO_WARNINGS \
        -Wall -Wextra -Werror \
        src/core/*.c tools/ctr016/synthetic_bank.c tools/ctr016/bridge_probe.c \
        -o "$OUT/bridge_probe"; then
    echo "probe=FAIL (host build failed)" >&2
    exit 1
fi
if ! "$OUT/bridge_probe"; then
    exit 1
fi
echo "probe=pass"
exit 0
