#!/usr/bin/env bash
# CTR-016 exact-size boundary gate.
#
# Builds the pinned ndsrecomp recompiler in a disposable tree, applies the
# tracked exact-size finder patch there, emits an authoritative bank of
# exact-size functions, and compares it with the recompiler's IR interpreter on
# 64-bit and 32-bit hosts. It also compiles the generated bank for ARMv6K and
# checks its attributes and mnemonic allowlist.
#
# The ignored references/ checkout is never modified. The only game input is
# the owner's decompressed USA ARM9 image, supplied with --arm9 or
# DQIX_ARM9_BIN; its SHA-1 must match the config.
#
# Usage:
#   DQIX_ARM9_BIN=/path/to/arm9.bin \
#     tools/ctr016/check_exact_size_boundary.sh [--config PATH]
#       [--expected-functions N] [--expected-entries N] [--no-32]
#       [--switch-check]
#       [--function-check] [--tail-audit] [--start ADDR] [--stop ADDR]
#       [--steps N]            both halves' instruction bound (default 2,000,000)
#       [--itcm-config PATH --itcm-bin PATH --expected-itcm-functions N]
#       [--card ROM] [--bios9 BIOS9.bin] [--keep]
#
# Options:
#   --config PATH          bank TOML (default: tools/ctr016/arm9_boundary.toml)
#   --expected-functions N exact-size functions the finder must emit (default: 2)
#   --expected-entries N runtime dispatch entries the run resolves (default: 1;
#       a bank whose own bodies enter the generated code again needs more)
#   --no-32                skip the 32-bit host comparison
#   --switch-check         exercise func_0208da18 selectors 0..8 (wide bank)
#   --function-check       exercise func_0208d540 leaf (wide bank)
#   --tail-audit           re-check the 20 recorded post-return exclusions
#   --start ADDR           entry PC for a bank whose entry is not the wide
#                           start (e.g. the reset path's 0x02000800)
#   --stop ADDR            stop the comparison at the first transfer out of
#                           the bank instead of reporting a dispatch miss
#   --itcm-config PATH     second bank TOML for the ITCM module, whose
#                           runtime addresses lie outside the ARM9 image
#   --itcm-bin PATH        ITCM image the second bank is read from (its
#                           SHA-1 must match the TOML's identity)
#   --expected-itcm-functions N
#                          exact-size functions the ITCM bank must emit
#   --card ROM             map the owner's ROM header (0x08000000..0x080001FF)
#                          as a read-only card window, so the reset path's
#                          DMAMemcpySynchronous16Bit from 0x08000080 completes.
#                          Without it the window is unmapped and the transfer is
#                          refused. The bytes are read from the local file at run
#                          time and never copied into the work directory.
#   --keep                 keep the temporary work directory
#
# Environment:
#   DQIX_ARM9_BIN  decompressed ARM9 image
#   DQIX_ITCM_BIN  ITCM module image; only used when --itcm-config is given
#   NDSRECOMP_DIR  reference checkout (default: references/ndsrecomp)
#   CC, CXX        host C/C++ compilers (default: clang, then gcc/g++)
#   ARM_GCC        arm-none-eabi-gcc (default: PATH, then devkitPro)
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PATCH="$REPO_ROOT/tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch"
CONFIG="$REPO_ROOT/tools/ctr016/arm9_boundary.toml"
REF="${NDSRECOMP_DIR:-$REPO_ROOT/references/ndsrecomp}"
ARM9="${DQIX_ARM9_BIN:-}"
RUN_32=1
KEEP=0
START=""
STOP=""
STEPS=""
SWITCH_CHECK=0
FUNCTION_CHECK=0
TAIL_AUDIT=0
EXPECTED_FUNCTIONS=2
EXPECTED_ENTRIES=1
# A probe run has no derived stop, so it cannot know how many dispatch entries
# the comparison will resolve. `--expected-entries any` skips that count only;
# every state and instruction comparison still runs.
EXPECTED_ENTRIES_ANY=0
ITCM_CONFIG=""
ITCM_BIN=""
EXPECTED_ITCM_FUNCTIONS=0
CARD=""
# Read under `set -u` whether or not --bios9 was given; an unset BIOS9 aborted
# the gate before its first comparison.
BIOS9=""

EXPECTED_REF=60f6652e815a5b07e5ba63457ec951e65ffcb75d
EXPECTED_CORE=90b6c510a7471c9c7146c0e8c8f5d9e6d7b13e57
EXPECTED_ARM9_SHA1=c7bd3a50bb95fcd0f4b8469d509718c549ffabc1
EXPECTED_PATCH_SHA256=5d5d46a3ccb8e801bf7167b56f78da592ece000f82865cf81e565d0374a04302
EXPECTED_TOML_SHA256=6b5172ad4dd6519aec67b919181fa7a38a2234131e5b2afa232dfe444819783e

usage() {
    sed -n '2,52p' "$0" | sed -n 's/^# \{0,1\}//p'
}

die() {
    printf 'error: %s\n' "$*" >&2
    exit 1
}

hash_file() {
    local algorithm=$1 file=$2
    # Coreutils prefixes the whole line with a backslash (and escapes the
    # name) when the path contains one, as Windows paths do. The digest is
    # still the first field, minus that escape marker.
    if command -v "${algorithm}sum" >/dev/null 2>&1; then
        "${algorithm}sum" "$file" | awk '{print $1}' | tr -d '\\'
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a "$algorithm" "$file" | awk '{print $1}' | tr -d '\\'
    else
        die "no ${algorithm}sum or shasum available"
    fi
}

find_host_tool() {
    local name=$1 found
    if found=$(command -v "$name" 2>/dev/null); then
        printf '%s\n' "$found"
        return 0
    fi
    return 1
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --arm9)
            [ "$#" -ge 2 ] || die "--arm9 needs a path"
            ARM9=$2
            shift 2
            ;;
        --config)
            [ "$#" -ge 2 ] || die "--config needs a path"
            CONFIG=$2
            shift 2
            ;;
        --expected-functions)
            [ "$#" -ge 2 ] || die "--expected-functions needs a count"
            case "$2" in
                ''|*[!0-9]*) die "--expected-functions must be a positive integer" ;;
            esac
            [ "$2" -gt 0 ] || die "--expected-functions must be a positive integer"
            EXPECTED_FUNCTIONS=$2
            shift 2
            ;;
        --expected-entries)
            [ "$#" -ge 2 ] || die "--expected-entries needs a count"
            if [ "$2" = any ]; then
                EXPECTED_ENTRIES_ANY=1
                shift 2
                continue
            fi
            case "$2" in
                ''|*[!0-9]*) die "--expected-entries must be a positive integer or 'any'" ;;
            esac
            [ "$2" -gt 0 ] || die "--expected-entries must be a positive integer"
            EXPECTED_ENTRIES=$2
            EXPECTED_ENTRIES_ANY=0
            shift 2
            ;;
        --no-32)
            RUN_32=0
            shift
            ;;
        --switch-check)
            SWITCH_CHECK=1
            shift
            ;;
        --function-check)
            FUNCTION_CHECK=1
            shift
            ;;
        --tail-audit)
            TAIL_AUDIT=1
            shift
            ;;
        --start)
            [ "$#" -ge 2 ] || die "--start needs an address"
            START=$2
            shift 2
            ;;
        --steps)
            [ "$#" -ge 2 ] || die "--steps needs a count"
            STEPS=$2
            shift 2
            ;;
        --stop)
            [ "$#" -ge 2 ] || die "--stop needs an address"
            STOP=$2
            shift 2
            ;;
        --itcm-config)
            [ "$#" -ge 2 ] || die "--itcm-config needs a path"
            ITCM_CONFIG=$2
            shift 2
            ;;
        --itcm-bin)
            [ "$#" -ge 2 ] || die "--itcm-bin needs a path"
            ITCM_BIN=$2
            shift 2
            ;;
        --expected-itcm-functions)
            [ "$#" -ge 2 ] || die "--expected-itcm-functions needs a count"
            case "$2" in
                ''|*[!0-9]*) die "--expected-itcm-functions must be a positive integer" ;;
            esac
            [ "$2" -gt 0 ] || die "--expected-itcm-functions must be a positive integer"
            EXPECTED_ITCM_FUNCTIONS=$2
            shift 2
            ;;
        --card)
            [ "$#" -ge 2 ] || die "--card needs a ROM path"
            CARD=$2
            shift 2
            ;;
        --bios9)
            [ "$#" -ge 2 ] || die "--bios9 needs a BIOS path"
            BIOS9=$2
            shift 2
            ;;
        --irq-entry)
            IRQ_ENTRY=1
            shift
            ;;
        --keep)
            KEEP=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            die "unknown argument: $1"
            ;;
    esac
done

[ -n "$ARM9" ] || die "set DQIX_ARM9_BIN or pass --arm9 (decompressed USA ARM9)"
[ -f "$ARM9" ] || die "ARM9 image not found: $ARM9"
[ -f "$PATCH" ] || die "missing patch: $PATCH"
[ -f "$CONFIG" ] || die "missing config: $CONFIG"
if [ -n "$ITCM_CONFIG" ]; then
    [ -f "$ITCM_CONFIG" ] || die "missing ITCM config: $ITCM_CONFIG"
    [ -n "$ITCM_BIN" ] || die "--itcm-config needs --itcm-bin"
    [ -f "$ITCM_BIN" ] || die "ITCM image not found: $ITCM_BIN"
    [ "$EXPECTED_ITCM_FUNCTIONS" -gt 0 ] ||
        die "--itcm-config needs --expected-itcm-functions"
fi
if [ -n "$CARD" ]; then
    [ -f "$CARD" ] || die "card image not found: $CARD"
fi
if [ -n "$BIOS9" ]; then
    [ -f "$BIOS9" ] || die "bios9 image not found: $BIOS9"
fi
[ -d "$REF" ] || die "missing recompiler checkout: $REF (set NDSRECOMP_DIR)"

actual_patch_hash=$(hash_file sha256 "$PATCH")
[ "$actual_patch_hash" = "$EXPECTED_PATCH_SHA256" ] ||
    die "patch checksum changed: $actual_patch_hash"

actual_arm9_hash=$(hash_file sha1 "$ARM9")
[ "$actual_arm9_hash" = "$EXPECTED_ARM9_SHA1" ] ||
    die "ARM9 SHA-1 mismatch: $actual_arm9_hash (expected $EXPECTED_ARM9_SHA1)"

actual_ref=$(git -C "$REF" rev-parse HEAD)
[ "$actual_ref" = "$EXPECTED_REF" ] ||
    die "ndsrecomp is $actual_ref, expected $EXPECTED_REF"
[ -z "$(git -C "$REF" status --porcelain)" ] ||
    die "ndsrecomp checkout is dirty; restore it before running (the script never edits it)"

CORE="$REF/external/arm-recomp-core"
[ -d "$CORE" ] || die "missing submodule: $CORE"
actual_core=$(git -C "$CORE" rev-parse HEAD)
[ "$actual_core" = "$EXPECTED_CORE" ] ||
    die "arm-recomp-core is $actual_core, expected $EXPECTED_CORE"
[ -z "$(git -C "$CORE" status --porcelain)" ] ||
    die "arm-recomp-core checkout is dirty"

if [ -n "${CC:-}" ]; then
    HOST_CC=$CC
elif HOST_CC=$(find_host_tool clang); then
    :
elif [ -x "/c/Program Files/LLVM/bin/clang.exe" ]; then
    HOST_CC="/c/Program Files/LLVM/bin/clang.exe"
elif HOST_CC=$(find_host_tool gcc); then
    :
else
    die "no host C compiler (set CC)"
fi

if [ -n "${CXX:-}" ]; then
    HOST_CXX=$CXX
elif HOST_CXX=$(find_host_tool clang++); then
    :
elif [ -x "/c/Program Files/LLVM/bin/clang++.exe" ]; then
    HOST_CXX="/c/Program Files/LLVM/bin/clang++.exe"
elif HOST_CXX=$(find_host_tool g++); then
    :
else
    die "no host C++ compiler (set CXX)"
fi

if [ -n "${ARM_GCC:-}" ]; then
    :
elif ARM_GCC=$(find_host_tool arm-none-eabi-gcc); then
    :
elif [ -x "/c/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe" ]; then
    ARM_GCC="/c/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe"
else
    die "no arm-none-eabi-gcc (set ARM_GCC or DEVKITARM)"
fi

arm_dir=$(dirname "$ARM_GCC")
find_arm_tool() {
    local name=$1
    if [ -x "$arm_dir/$name" ]; then
        printf '%s\n' "$arm_dir/$name"
    elif [ -x "$arm_dir/$name.exe" ]; then
        printf '%s\n' "$arm_dir/$name.exe"
    elif found=$(command -v "$name" 2>/dev/null); then
        printf '%s\n' "$found"
    else
        return 1
    fi
}
ARM_SIZE=$(find_arm_tool arm-none-eabi-size) ||
    die "arm-none-eabi-size not found next to $ARM_GCC"
ARM_READELF=$(find_arm_tool arm-none-eabi-readelf) ||
    die "arm-none-eabi-readelf not found next to $ARM_GCC"
ARM_OBJDUMP=$(find_arm_tool arm-none-eabi-objdump) ||
    die "arm-none-eabi-objdump not found next to $ARM_GCC"

command -v git >/dev/null 2>&1 || die "git not found"

WORK=$(mktemp -d "${TMPDIR:-/tmp}/ctr016-exact.XXXXXX")
SRC="$WORK/src"
GEN="$WORK/gen"
mkdir -p "$SRC/external/arm-recomp-core" "$GEN"

cleanup() {
    local status=$?
    if [ "$KEEP" -eq 1 ]; then
        printf 'work directory kept: %s\n' "$WORK"
    else
        rm -rf "$WORK"
    fi
    exit "$status"
}
trap cleanup EXIT

printf '== CTR-016 exact-size boundary ==\n'
printf 'reference: %s\n' "$actual_ref"
printf 'core:      %s\n' "$actual_core"
printf 'ARM9:      %s\n' "$actual_arm9_hash"

# Extract only committed source, so build products and working-tree edits in
# the reference checkout cannot influence the result.
git -C "$REF" archive --format=tar HEAD | tar -xf - -C "$SRC"
git -C "$CORE" archive --format=tar HEAD |
    tar -xf - -C "$SRC/external/arm-recomp-core"

# `patch`, not `git apply`: $SRC lives inside this repository's working tree,
# so `git apply` resolves the patch paths against the outer repo root and
# silently skips them ("Skipped patch …", exit 0). `patch -p1` applies
# relative to $SRC, which is the tree being built.
(
    cd "$SRC"
    patch -p1 --forward --batch <"$PATCH"
) || die "tracked patch does not apply to the pinned source"

# Build the one recompiler target directly. The reference checkout's CMake
# configuration mixes native Windows and MSYS paths on this host, while this
# source list is fixed by recompiler/CMakeLists.txt and compiles cleanly with
# the same clang/libc++/MSVC runtime used by the recorded probe.
TOML_DIR="$REF/recompiler/third_party"
if [ ! -f "$TOML_DIR/toml.hpp" ]; then
    command -v curl >/dev/null 2>&1 ||
        die "missing $TOML_DIR/toml.hpp and curl is unavailable"
    mkdir -p "$WORK/toml"
    (
        cd "$WORK/toml"
        curl -fsSL \
            https://raw.githubusercontent.com/marzer/tomlplusplus/v3.4.0/toml.hpp \
            -o toml.hpp
    ) || die "could not fetch the pinned toml++ header"
    TOML_DIR="$WORK/toml"
fi
actual_toml_hash=$(hash_file sha256 "$TOML_DIR/toml.hpp")
[ "$actual_toml_hash" = "$EXPECTED_TOML_SHA256" ] ||
    die "toml++ header checksum changed: $actual_toml_hash"
recompile_sources=(
    "$SRC/recompiler/src/main.cpp"
    "$SRC/recompiler/src/flat_codegen.cpp"
    "$SRC/recompiler/finder/config.cpp"
    "$SRC/recompiler/finder/function_finder.cpp"
    "$SRC/recompiler/finder/reloc_scan.cpp"
    "$SRC/recompiler/support/sha1.cpp"
    "$SRC/external/arm-recomp-core/common/arm_decode.cpp"
    "$SRC/external/arm-recomp-core/common/thumb_decode.cpp"
    "$SRC/external/arm-recomp-core/common/arm_ir.cpp"
    "$SRC/external/arm-recomp-core/common/interpreter.cpp"
    "$SRC/external/arm-recomp-core/profiles/armv5te_nds/arm_codegen.cpp"
)
recompile_flags=(
    -std=c++20
    -O2
    -DNDEBUG
    -I "$SRC/recompiler/src"
    -I "$SRC/recompiler/finder"
    -I "$SRC/recompiler/support"
    -I "$SRC/recompiler/armv4t"
    -I "$SRC/external/arm-recomp-core/common"
    -I "$SRC/external/arm-recomp-core/profiles/armv5te_nds"
    -I "$TOML_DIR"
)
recompile_link_flags=()
case "$(uname -s 2>/dev/null || printf unknown)" in
    MINGW*|MSYS*|CYGWIN*)
        RECOMPILER="$WORK/nds_recompile.exe"
        if [[ "$(basename "$HOST_CXX")" == *clang* ]]; then
            recompile_link_flags=(
                -D_DLL -D_MT
                -Xclang --dependent-lib=msvcrt
                -fuse-ld=lld-link
                -Xlinker /subsystem:console
                -lkernel32 -luser32 -lgdi32 -lwinspool -lshell32
                -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32 -loldnames
            )
        fi
        ;;
    *)
        RECOMPILER="$WORK/nds_recompile"
        ;;
esac
if ! "$HOST_CXX" "${recompile_flags[@]}" "${recompile_sources[@]}" \
        "${recompile_link_flags[@]}" -o "$RECOMPILER" >"$WORK/build.log" 2>&1; then
    cat "$WORK/build.log"
    die "recompiler build failed"
fi

if ! NDSRECOMP_NO_RELOC_SCAN=1 "$RECOMPILER" \
        --config "$CONFIG" \
        --bin "$ARM9" \
        --out "$GEN" \
        --bank arm9_block >"$WORK/recompile.log" 2>&1; then
    cat "$WORK/recompile.log"
    die "bank emission failed"
fi
cat "$WORK/recompile.log"
grep -Fq "[finder] functions=$EXPECTED_FUNCTIONS " "$WORK/recompile.log" ||
    die "expected $EXPECTED_FUNCTIONS discovered functions"
grep -Fq "bank 'arm9_block': $EXPECTED_FUNCTIONS functions" "$WORK/recompile.log" ||
    die "expected $EXPECTED_FUNCTIONS whole bodies"

# The ITCM is a second pinned bank: its own image, entry points and dispatch
# table. It is emitted once here and compiled once per host variant below.
GEN_ITCM="$WORK/gen_itcm"
if [ -n "$ITCM_CONFIG" ]; then
    mkdir -p "$GEN_ITCM"
    if ! NDSRECOMP_NO_RELOC_SCAN=1 "$RECOMPILER" \
            --config "$ITCM_CONFIG" --bin "$ITCM_BIN" \
            --out "$GEN_ITCM" --bank arm9_itcm \
            >"$WORK/recompile_itcm.log" 2>&1; then
        cat "$WORK/recompile_itcm.log"
        die "ITCM bank emission failed"
    fi
    cat "$WORK/recompile_itcm.log"
    grep -Fq "[finder] functions=$EXPECTED_ITCM_FUNCTIONS " \
        "$WORK/recompile_itcm.log" ||
        die "expected $EXPECTED_ITCM_FUNCTIONS ITCM functions"
    grep -Fq "bank 'arm9_itcm': $EXPECTED_ITCM_FUNCTIONS functions" \
        "$WORK/recompile_itcm.log" ||
        die "expected $EXPECTED_ITCM_FUNCTIONS ITCM whole bodies"
fi

host_common=(
    -O2
    -I "$REPO_ROOT/include"
    -I "$SRC/recompiler/armv4t"
    -I "$SRC/external/arm-recomp-core/common"
)
core_cxx=(
    "$SRC/external/arm-recomp-core/common/arm_decode.cpp"
    "$SRC/external/arm-recomp-core/common/arm_ir.cpp"
    "$SRC/external/arm-recomp-core/common/interpreter.cpp"
    "$SRC/external/arm-recomp-core/common/thumb_decode.cpp"
)

run_host_variant() {
    local suffix=$1 m32=$2
    local cflags=(-std=c11 "${host_common[@]}")
    local cxxflags=(-std=c++20 "${host_common[@]}")
    if [ -n "$ITCM_CONFIG" ]; then
        cflags+=(-DCTR016_ITCM_BANK)
        cxxflags+=(-DCTR016_ITCM_BANK)
    fi
    local start_args=()
    if [ -n "$START" ]; then start_args+=(--start "$START"); fi
    if [ -n "$STOP" ]; then start_args+=(--stop "$STOP"); fi
    if [ -n "$STEPS" ]; then start_args+=(--steps "$STEPS"); fi
    if [ "${IRQ_ENTRY:-0}" -eq 1 ]; then start_args+=(--irq-entry); fi
    if [ "$m32" -eq 1 ]; then
        cflags+=(-m32)
        cxxflags+=(-m32)
    fi

    "$HOST_CC" "${cflags[@]}" -c "$GEN/arm9_block.c" \
        -o "$WORK/arm9_block$suffix.o"
    "$HOST_CC" "${cflags[@]}" -c "$GEN/arm9_block_dispatch.c" \
        -o "$WORK/arm9_block_dispatch$suffix.o"
    local itcm_objects=()
    if [ -n "$ITCM_CONFIG" ]; then
        "$HOST_CC" "${cflags[@]}" -c "$GEN_ITCM/arm9_itcm.c" \
            -o "$WORK/arm9_itcm$suffix.o"
        "$HOST_CC" "${cflags[@]}" -c "$GEN_ITCM/arm9_itcm_dispatch.c" \
            -o "$WORK/arm9_itcm_dispatch$suffix.o"
        itcm_objects=("$WORK/arm9_itcm$suffix.o" "$WORK/arm9_itcm_dispatch$suffix.o")
    fi
    # The emitted bank calls ndsrecomp runtime helpers the harness does not
    # define; this adapter mirrors the interpreter for the comparison only.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/tools/ctr016/runtime_shim.c" \
        -o "$WORK/runtime_shim$suffix.o"
    # The harness models TIMER/IE/IF with the runtime's own module, so the
    # comparison uses the implementation the port ships, not a copy.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/guest_irq.c" -o "$WORK/guest_irq$suffix.o"
    # ... and the register file its entry primitive drives (M3-001).
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/guest_cpu.c" -o "$WORK/guest_cpu$suffix.o"
    # Same for the guest CP15 model: the bank resolves CP15 through the
    # runtime registry, so the harness installs the model the port ships.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/cp15_guest.c" -o "$WORK/cp15_guest$suffix.o"
    # ... and the resolver registry it installs into.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/cp15.c" -o "$WORK/cp15_core$suffix.o"
    # The IPC block has one model for the harness and the port (M2-198).
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/ipc.c" -o "$WORK/ipc$suffix.o"
    # The register file is the port's model (M2-208): every register ds_mmio
    # answers — DISPCNT, DISPCNTSUB, VCOUNT, TIMER0, EXMEMCNT, the DMA block,
    # IME/IE/IF, the IPC block and VRAMCNT_A..H — is answered here by the same
    # handlers, so the gate cannot pass against a sibling copy of the model.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/ds_mmio.c" -o "$WORK/ds_mmio$suffix.o"
    # BIOS services are the port's model too (M2-210): CpuSet runs here through
    # the same dq_bios_swi() the runtime calls, not a harness-local copy.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/guest_bios.c" -o "$WORK/guest_bios$suffix.o"
    # Palette RAM and OAM come from the port's own device model: the crt0 clears
    # both before its first call, and a harness-only mirror of them onto main RAM
    # zeroed the cartridge header instead.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/ds_vram.c" -o "$WORK/ds_vram$suffix.o"
    # The ARM9 math unit (0x04000280..0x040002BF) is the port's model too: the
    # boot path copies the block out at 0x020CD594 and stopped on the read.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/nds_math.c" -o "$WORK/nds_math$suffix.o"
    # The oracle tuple's MainRAM digest is the port's own dq_fnv1a (crc32.c), so
    # the harness links the same function the state digest uses.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/crc32.c" -o "$WORK/crc32$suffix.o"
    # --mln reads the owner's savestate through the port's own reader, so the
    # harness starts from the emulator's memory and pc rather than a fixture.
    "$HOST_CC" "${cflags[@]}" -c "$REPO_ROOT/src/core/mln_state.c" -o "$WORK/mln_state$suffix.o"
    "$HOST_CXX" "${cxxflags[@]}" \
        "$REPO_ROOT/tools/ctr016/harness.cpp" \
        "${core_cxx[@]}" \
        "$WORK/arm9_block$suffix.o" \
        "$WORK/arm9_block_dispatch$suffix.o" \
        "${itcm_objects[@]}" \
        "$WORK/runtime_shim$suffix.o" \
        "$WORK/guest_irq$suffix.o" "$WORK/guest_cpu$suffix.o" \
        "$WORK/cp15_guest$suffix.o" "$WORK/cp15_core$suffix.o" \
        "$WORK/ipc$suffix.o" "$WORK/ds_vram$suffix.o" "$WORK/nds_math$suffix.o" \
        "$WORK/ds_mmio$suffix.o" "$WORK/guest_bios$suffix.o" \
        "$WORK/crc32$suffix.o" "$WORK/mln_state$suffix.o" \
        -o "$WORK/harness$suffix"

    local output="$WORK/harness$suffix.out"
    local -a itcm_args=()
    if [ -n "$ITCM_BIN" ]; then
        # The harness must hold the module bytes itself: the ITCM bank was
        # built from this image, so without it the interpreter would execute
        # whatever main-RAM mirror happened to sit at 0x01FF8000.
        itcm_args=(--itcm "$ITCM_BIN")
    fi
    local -a card_args=()
    if [ -n "$CARD" ]; then
        card_args=(--card "$CARD")
    fi
    local -a bios_args=()
    if [ -n "$BIOS9" ]; then
        bios_args=(--bios9 "$BIOS9")
    fi
    # --oracle-tuple prints the native tuple the priority-10 differential
    # consumes (pc, cpsr, 16 MiB MainRAM FNV-1a). The gate's own checks below
    # match whole lines, so the extra line changes no verdict.
    if ! "$WORK/harness$suffix" "$ARM9" "${start_args[@]}" "${itcm_args[@]}" \
            "${card_args[@]}" "${bios_args[@]}" --oracle-tuple \
            >"$output" 2>&1; then
        cat "$output"
        die "host harness failed ($suffix)"
    fi
    cat "$output"
    grep -Fq 'compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS' \
        "$output" || die "host comparison failed ($suffix)"
    if [ "$EXPECTED_ENTRIES_ANY" -eq 0 ]; then
        grep -Fq "entries=$EXPECTED_ENTRIES " "$output" ||
            die "expected $EXPECTED_ENTRIES runtime dispatch entries ($suffix)"
    fi
    grep -Fq 'fallthrough=0' "$output" ||
        die "expected no runtime fall-through dispatch ($suffix)"
    grep -Fq 'bad=0 misses=0' "$output" ||
        die "dispatch gate reported a failure ($suffix)"
    # A reset-path run may end in a device wait the model cannot answer. That
    # is a measured boundary only when both sides hit the same bound at the
    # same PC (wait=PASS); it is never accepted in place of the sentinel
    # return the wide-bank checks require when no --start is given.
    if [ -n "$START" ]; then
        grep -Fq 'wait=PASS' "$output" ||
            grep -Fq 'completion=PASS' "$output" ||
            die "expected completion or a matched bounded wait ($suffix)"
    else
        grep -Fq 'completion=PASS' "$output" ||
            die "expected completion=PASS ($suffix)"
    fi
    wait_pc=$(sed -n 's/^wait: step-limit insns=[0-9][0-9]* pc=0x\([0-9A-Fa-f][0-9A-Fa-f]*\)$/\1/p' \
        "$output" | head -n 1)
    if [ -n "$wait_pc" ]; then WAIT_PC=$wait_pc; fi

    if [ "$SWITCH_CHECK" -eq 1 ]; then
        local switch_output="$WORK/switch$suffix.out"
        if ! "$WORK/harness$suffix" "$ARM9" --check-switch >"$switch_output" 2>&1; then
            cat "$switch_output"
            die "switch execution test failed ($suffix)"
        fi
        cat "$switch_output"
        grep -Fq 'switch: selectors=9 result=PASS' "$switch_output" ||
            die "switch execution test did not pass all nine selectors ($suffix)"
        switch_passes=$(grep -cE '^switch\[[0-8]\]: .*regs=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS' \
            "$switch_output" || true)
        [ "$switch_passes" -eq 9 ] ||
            die "expected nine passing switch rows, saw $switch_passes ($suffix)"
    fi

    if [ "$FUNCTION_CHECK" -eq 1 ]; then
        local function_output="$WORK/function$suffix.out"
        if ! "$WORK/harness$suffix" "$ARM9" --check-function >"$function_output" 2>&1; then
            cat "$function_output"
            die "function execution test failed ($suffix)"
        fi
        cat "$function_output"
        grep -Fq 'function[0x0208D540]: ' "$function_output" ||
            die "function execution test did not report func_0208d540 ($suffix)"
        grep -Fq 'regs=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS' \
            "$function_output" ||
            die "function execution test did not pass all state checks ($suffix)"
    fi

    # The dispatch regression drives the wide bank's entry and its injected
    # miss; it does not describe a bank selected with --start.
    if [ -z "$START" ]; then
        if ! "$REPO_ROOT/tools/ctr016/check_dispatch_regression.sh" \
                "$WORK/harness$suffix" "$ARM9" \
                >"$WORK/regression$suffix.log" 2>&1; then
            cat "$WORK/regression$suffix.log"
            die "dispatch regression failed ($suffix)"
        fi
        cat "$WORK/regression$suffix.log"
    fi
}

printf '\n== host comparison ==\n'
run_host_variant 64 0

if [ "$RUN_32" -eq 1 ]; then
    printf '\n== 32-bit host comparison ==\n'
    if ! run_host_variant 32 1; then
        die "32-bit host comparison failed (use --no-32 only for a 64-bit-only check)"
    fi
fi

printf '\n== ARMv6K compile ==\n'
# GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged user cannot
# write to; the compile then fails with "Cannot create temporary file" and the
# gate exits 3 after its host comparisons already passed. Point the ARM
# compiler's temporaries at the OS temp folder, as the other host gates do.
ARM_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
arm_gcc() {
    TMP="$ARM_TMP" TEMP="$ARM_TMP" TMPDIR="$ARM_TMP" "$ARM_GCC" "$@"
}
arm_gcc -std=c11 -O2 -march=armv6k -marm -mfloat-abi=soft \
    "${host_common[@]}" -c "$GEN/arm9_block.c" \
    -o "$WORK/arm9_block_armv6k.o"
arm_gcc -std=c11 -O2 -march=armv6k -marm -mfloat-abi=soft \
    "${host_common[@]}" -c "$GEN/arm9_block_dispatch.c" \
    -o "$WORK/arm9_block_dispatch_armv6k.o"
arm_objects=("$WORK/arm9_block_armv6k.o" "$WORK/arm9_block_dispatch_armv6k.o")
if [ -n "$ITCM_CONFIG" ]; then
            arm_gcc -std=c11 -O2 -march=armv6k -marm -mfloat-abi=soft \
            "${host_common[@]}" -c "$WORK/gen_itcm/arm9_itcm.c" \
            -o "$WORK/arm9_itcm_armv6k.o"
        arm_gcc -std=c11 -O2 -march=armv6k -marm -mfloat-abi=soft \
            "${host_common[@]}" -c "$WORK/gen_itcm/arm9_itcm_dispatch.c" \
            -o "$WORK/arm9_itcm_dispatch_armv6k.o"
    arm_objects+=("$WORK/arm9_itcm_armv6k.o" "$WORK/arm9_itcm_dispatch_armv6k.o")
fi

"$ARM_SIZE" "${arm_objects[@]}" | tee "$WORK/arm_size.txt"

for arm_object in "${arm_objects[@]}"; do
    "$ARM_READELF" -A "$arm_object" | tee "$WORK/arm_attrs.txt"
    grep -Fq 'Tag_CPU_arch: v6K' "$WORK/arm_attrs.txt" ||
        die "ARMv6K attribute missing"
    grep -Fq 'Tag_ARM_ISA_use: Yes' "$WORK/arm_attrs.txt" ||
        die "ARM ISA attribute missing"
done

forbidden=$(for arm_object in "${arm_objects[@]}"; do
    "$ARM_OBJDUMP" -d "$arm_object"
done |
    awk -F'\t' 'NF >= 3 { split($3, a, " "); print a[1] }' |
    grep -xE '(movw|movt|sdiv|udiv|dmb|dsb|isb|clrex|ubfx|sbfx|bfi|bfc|rbit|it)' |
    sort -u || true)
[ -z "$forbidden" ] ||
    die "forbidden ARMv6K mnemonics: $forbidden"

if [ "$TAIL_AUDIT" -eq 1 ]; then
    printf '\n== tail-exclusion audit ==\n'
    PYTHON_BIN="${PYTHON:-}"
    if [ -z "$PYTHON_BIN" ]; then
        if command -v python3 >/dev/null 2>&1; then
            PYTHON_BIN=python3
        elif [ -x /c/msys64/ucrt64/bin/python.exe ]; then
            PYTHON_BIN=/c/msys64/ucrt64/bin/python.exe
        else
            die "--tail-audit needs Python 3 (set PYTHON)"
        fi
    fi
    "$PYTHON_BIN" "$REPO_ROOT/tools/ctr016/check_tail_exclusions.py" \
        --manifest "$REPO_ROOT/tools/ctr016/arm9_wide_seeds.json" \
        --arm9 "$ARM9" || die "tail-exclusion audit failed"
fi

if [ -n "${WAIT_PC:-}" ]; then
    printf '\nCTR-016 exact-size boundary: PASS (bounded wait at 0x%s)\n' \
        "$WAIT_PC"
else
    printf '\nCTR-016 exact-size boundary: PASS\n'
fi
