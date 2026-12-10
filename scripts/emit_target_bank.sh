#!/usr/bin/env bash
# Emit a generated ARM9 bank for the CTR build, reproducibly.
#
# The host gates emit banks into throw-away temp directories, so the only bank
# a `make` could link was one copied out by hand. This script writes the bank
# to a stable, ignored directory (`build/bank/<profile>`) that `make
# BANK=<dir>` picks up, and records what went into it in `manifest.txt`.
#
# Nothing game-derived is written outside `build/` (ignored): the bank C, its
# headers, the generated TOML and the recompiler all stay there.
#
# Usage:
#   scripts/emit_target_bank.sh --arm9 /path/to/arm9.bin [--profile wide|reset]
#       [--itcm /path/to/itcm.bin] [--out DIR] [--force]
#
# Profiles:
#   wide   (default) the tracked tools/ctr016/arm9_wide.toml bank. Its entry
#          0x0208D9E8 needs no image bytes, so this is the bank the on-device
#          smoke run executes (src/m2/smoke_bank.c).
#   reset  the reset-path bank: the TOML is regenerated from
#          tools/ctr016/arm9_reset_seeds.json for entry 0x02000800, as
#          tools/ctr016/check_reset_path.sh does. Its entry runs the game's
#          crt0, which reads the loaded image, so linking it is a build step,
#          not yet a run.
#   With --itcm (or DQIX_ITCM_BIN) a second bank `arm9_itcm` is emitted next to
#   the ARM9 one; only the host harness links that pairing today.
#
# Environment: NDSRECOMP_DIR (reference checkout), ARM9/ITCM through the
# options above or DQIX_ARM9_BIN/DQIX_ITCM_BIN, PYTHON, CC/CXX for the host
# compiler used to build the recompiler itself.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PATCH="$REPO_ROOT/tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch"
REF="${NDSRECOMP_DIR:-$REPO_ROOT/references/ndsrecomp}"
GEN_SCRIPT="$REPO_ROOT/tools/ctr016/gen_wide_bank.py"
ARM9_SEEDS="$REPO_ROOT/tools/ctr016/arm9_reset_seeds.json"
ITCM_SEEDS="$REPO_ROOT/tools/ctr016/itcm_reset_seeds.json"
ARM9_SEEDS="$REPO_ROOT/tools/ctr016/arm9_reset_seeds.json"
WIDE_CONFIG="$REPO_ROOT/tools/ctr016/arm9_wide.toml"

# Same pins as tools/ctr016/check_exact_size_boundary.sh: a bank is only
# comparable across runs if the recompiler and the patch are the same bytes.
EXPECTED_REF=60f6652e815a5b07e5ba63457ec951e65ffcb75d
EXPECTED_CORE=90b6c510a7471c9c7146c0e8c8f5d9e6d7b13e57
EXPECTED_PATCH_SHA256=5d5d46a3ccb8e801bf7167b56f78da592ece000f82865cf81e565d0374a04302
EXPECTED_ARM9_SHA1=c7bd3a50bb95fcd0f4b8469d509718c549ffabc1

PROFILE=wide
ARM9="${DQIX_ARM9_BIN:-}"
ITCM="${DQIX_ITCM_BIN:-}"
OUT=""
FORCE=0

usage() {
    sed -n '2,34p' "$0" | sed -n 's/^# \{0,1\}//p'
}

die() {
    printf 'error: %s\n' "$*" >&2
    exit 1
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --arm9)
            [ "$#" -ge 2 ] || die "--arm9 needs a path"
            ARM9=$2
            shift 2
            ;;
        --itcm)
            [ "$#" -ge 2 ] || die "--itcm needs a path"
            ITCM=$2
            shift 2
            ;;
        --seeds)
            [ "$#" -ge 2 ] || die "--seeds needs a path"
            ARM9_SEEDS=$2
            shift 2
            ;;
        --profile)
            [ "$#" -ge 2 ] || die "--profile needs a name"
            PROFILE=$2
            shift 2
            ;;
        --out)
            [ "$#" -ge 2 ] || die "--out needs a path"
            OUT=$2
            shift 2
            ;;
        --force)
            FORCE=1
            shift
            ;;
        -h | --help)
            usage
            exit 0
            ;;
        *)
            die "unknown argument: $1"
            ;;
    esac
done

case "$PROFILE" in
    wide | reset) ;;
    *) die "--profile must be 'wide' or 'reset', not '$PROFILE'" ;;
esac

[ -n "$ARM9" ] || die "set DQIX_ARM9_BIN or pass --arm9 (decompressed USA ARM9)"
[ -f "$ARM9" ] || die "ARM9 image not found: $ARM9"
[ -f "$PATCH" ] || die "missing patch: $PATCH"
[ -d "$REF/.git" ] || die "missing recompiler checkout: $REF (set NDSRECOMP_DIR)"
if [ -z "$OUT" ]; then
    OUT="$REPO_ROOT/build/bank/$PROFILE"
fi

hash_file() {
    local algorithm=$1 file=$2
    if command -v "${algorithm}sum" >/dev/null 2>&1; then
        "${algorithm}sum" "$file" | awk '{print $1}' | tr -d '\\'
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a "$algorithm" "$file" | awk '{print $1}' | tr -d '\\'
    else
        die "no ${algorithm}sum or shasum available"
    fi
}

find_host_tool() {
    command -v "$1" 2>/dev/null
}

if [ -n "${PYTHON:-}" ]; then
    :
elif PYTHON=$(find_host_tool python3); then
    :
elif [ -x /c/msys64/ucrt64/bin/python.exe ]; then
    PYTHON=/c/msys64/ucrt64/bin/python.exe
else
    die "no Python 3 (set PYTHON)"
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

# ── pinned inputs ────────────────────────────────────────────────────────────
actual_patch_hash=$(hash_file sha256 "$PATCH")
[ "$actual_patch_hash" = "$EXPECTED_PATCH_SHA256" ] ||
    die "patch checksum changed: $actual_patch_hash"

actual_arm9_hash=$(hash_file sha1 "$ARM9")
[ "$actual_arm9_hash" = "$EXPECTED_ARM9_SHA1" ] ||
    die "ARM9 SHA-1 mismatch: $actual_arm9_hash (expected $EXPECTED_ARM9_SHA1)"
if [ -n "$ITCM" ]; then
    [ -f "$ITCM" ] || die "ITCM image not found: $ITCM"
fi

actual_ref=$(git -C "$REF" rev-parse HEAD)
[ "$actual_ref" = "$EXPECTED_REF" ] ||
    die "ndsrecomp is $actual_ref, expected $EXPECTED_REF"
[ -z "$(git -C "$REF" status --porcelain)" ] ||
    die "ndsrecomp checkout is dirty; restore it (this script never edits it)"

CORE="$REF/external/arm-recomp-core"
[ -d "$CORE" ] || die "missing submodule: $CORE"
actual_core=$(git -C "$CORE" rev-parse HEAD)
[ "$actual_core" = "$EXPECTED_CORE" ] ||
    die "arm-recomp-core is $actual_core, expected $EXPECTED_CORE"
[ -z "$(git -C "$CORE" status --porcelain)" ] ||
    die "arm-recomp-core checkout is dirty"

TOML_DIR="$REF/recompiler/third_party"
[ -f "$TOML_DIR/toml.hpp" ] ||
    die "missing $TOML_DIR/toml.hpp (the pinned toml++ header)"

# ── recompiler (cached under build/tools) ────────────────────────────────────
TOOLS_DIR="$REPO_ROOT/build/tools"
SRC="$TOOLS_DIR/ndsrecomp-src"
STAMP="$TOOLS_DIR/nds_recompile.stamp"
RECOMPILER="$TOOLS_DIR/nds_recompile"
case "$(uname -s 2>/dev/null || printf unknown)" in
    MINGW* | MSYS* | CYGWIN*) RECOMPILER="$RECOMPILER.exe" ;;
esac
WANT_STAMP="$EXPECTED_REF $EXPECTED_CORE $actual_patch_hash $HOST_CXX"

build_recompiler() {
    printf '== building the pinned recompiler once into %s ==\n' "$TOOLS_DIR"
    rm -rf "$SRC" "$RECOMPILER" "$STAMP"
    mkdir -p "$SRC/external/arm-recomp-core" "$TOOLS_DIR"
    git -C "$REF" archive --format=tar HEAD | tar -xf - -C "$SRC"
    git -C "$CORE" archive --format=tar HEAD |
        tar -xf - -C "$SRC/external/arm-recomp-core"
    # `patch`, not `git apply`: $SRC lives inside this repository's working
    # tree, so `git apply` resolves the patch paths against the outer repo root
    # and silently skips them ("Skipped patch …", exit 0). `patch -p1` applies
    # relative to $SRC, which is the tree being built.
    (
        cd "$SRC"
        patch -p1 --forward --batch <"$PATCH"
    ) || die "tracked patch does not apply to the pinned source"
    # Prove the patch reached the file the build compiles. A silently skipped
    # hunk (git apply exiting 0 for paths outside the work tree) is exactly the
    # failure that truncated every seed at its first branch.
    grep -q "exact_size == 0u" "$SRC/recompiler/finder/function_finder.cpp" ||
        die "the pinned patch is not in $SRC/recompiler/finder/function_finder.cpp"

    local sources=(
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
    local flags=(
        -std=c++20 -O2 -DNDEBUG
        -I "$SRC/recompiler/src"
        -I "$SRC/recompiler/finder"
        -I "$SRC/recompiler/support"
        -I "$SRC/recompiler/armv4t"
        -I "$SRC/external/arm-recomp-core/common"
        -I "$SRC/external/arm-recomp-core/profiles/armv5te_nds"
        -I "$TOML_DIR"
    )
    local link_flags=()
    case "$(uname -s 2>/dev/null || printf unknown)" in
        MINGW* | MSYS* | CYGWIN*)
            if [[ "$(basename "$HOST_CXX")" == *clang* ]]; then
                link_flags=(
                    -D_DLL -D_MT
                    -Xclang --dependent-lib=msvcrt
                    -fuse-ld=lld-link
                    -Xlinker /subsystem:console
                    -lkernel32 -luser32 -lgdi32 -lwinspool -lshell32
                    -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32 -loldnames
                )
            fi
            ;;
    esac
    if ! "$HOST_CXX" "${flags[@]}" "${sources[@]}" "${link_flags[@]}" \
            -o "$RECOMPILER" >"$TOOLS_DIR/recompiler-build.log" 2>&1; then
        cat "$TOOLS_DIR/recompiler-build.log"
        die "recompiler build failed"
    fi
    printf '%s\n' "$WANT_STAMP" >"$STAMP"
}

if [ "$FORCE" -eq 1 ] || [ ! -x "$RECOMPILER" ] ||
        [ "$(cat "$STAMP" 2>/dev/null)" != "$WANT_STAMP" ]; then
    build_recompiler
else
    printf 'recompiler: cached (%s)\n' "$RECOMPILER"
fi

# ── emit ─────────────────────────────────────────────────────────────────────
mkdir -p "$OUT"

# Snapshot the timestamps *before* anything is deleted or rewritten; restore
# puts them back for byte-identical files, so their objects are not rebuilt.
# Recording after the delete was the first version's bug: every file then
# looked new and the whole bank recompiled anyway.
MTIME_STATE="$OUT/../.emit-mtimes.json"
if [ -f "$REPO_ROOT/tools/ctr016/keep_mtimes.py" ]; then
    "$PYTHON" "$REPO_ROOT/tools/ctr016/keep_mtimes.py" record \
        --dir "$OUT" --state "$MTIME_STATE" || true
fi

rm -f "$OUT/arm9_block.c" "$OUT/arm9_block.h" "$OUT/arm9_block_dispatch.c" \
    "$OUT"/arm9_block_*.c \
    "$OUT/arm9_itcm.c" "$OUT/arm9_itcm.h" "$OUT/arm9_itcm_dispatch.c"

CONFIG=""
BANK_ARGS=()
if [ "$PROFILE" = wide ]; then
    CONFIG="$WIDE_CONFIG"
    [ -f "$CONFIG" ] || die "missing tracked config: $CONFIG"
else
    CONFIG="$OUT/arm9_reset.toml"
    "$PYTHON" "$GEN_SCRIPT" --seeds "$ARM9_SEEDS" --entry 0x02000800 \
        --out "$CONFIG" --arm9 "$ARM9" ||
        die "could not regenerate the reset TOML"
fi

# Shards are the emitter's own option (`--shards N --stable-address-shards`):
# the bank body becomes arm9_block_00.c ... _NN.c, each independently
# compilable, so `make -j` uses more than one core. Stable address bands mean a
# shard index does not move when functions are added, which is what lets an
# unchanged shard keep its object (CTR-266).
SHARDS=${SHARDS:-8}

emit_bank() {
    local config=$1 bin=$2 name=$3 out_dir=$4 log=$5
    local shard_args=()
    if [ "$name" = arm9_block ] && [ "$SHARDS" -gt 1 ]; then
        shard_args=(--shards "$SHARDS" --stable-address-shards)
    fi
    NDSRECOMP_NO_RELOC_SCAN=1 "$RECOMPILER" \
        --config "$config" --bin "$bin" --out "$out_dir" --bank "$name" \
        "${shard_args[@]}" \
        >"$log" 2>&1 || {
        cat "$log"
        die "bank emission failed ($name)"
    }
    grep -Fq "bank '$name':" "$log" || {
        cat "$log"
        die "emitter reported no '$name' bank"
    }
}

ARM9_LOG="$OUT/emit_arm9_block.log"
emit_bank "$CONFIG" "$ARM9" arm9_block "$OUT" "$ARM9_LOG"
ARM9_FUNCTIONS=$(sed -n "s/.*bank 'arm9_block': \([0-9][0-9]*\) functions.*/\1/p" \
    "$ARM9_LOG" | tail -1)
[ -n "$ARM9_FUNCTIONS" ] || die "could not read the emitted function count"

ITCM_FUNCTIONS=""
if [ -n "$ITCM" ]; then
    ITCM_CONFIG="$OUT/arm9_itcm.toml"
    "$PYTHON" "$GEN_SCRIPT" --seeds "$ITCM_SEEDS" --entry 0x01FF8000 \
        --out "$ITCM_CONFIG" --arm9 "$ITCM" ||
        die "could not regenerate the ITCM TOML"
    emit_bank "$ITCM_CONFIG" "$ITCM" arm9_itcm "$OUT" "$OUT/emit_arm9_itcm.log"
    ITCM_FUNCTIONS=$(sed -n "s/.*bank 'arm9_itcm': \([0-9][0-9]*\) functions.*/\1/p" \
        "$OUT/emit_arm9_itcm.log" | tail -1)
    [ -n "$ITCM_FUNCTIONS" ] || die "could not read the ITCM function count"
fi

if [ -f "$REPO_ROOT/tools/ctr016/keep_mtimes.py" ]; then
    "$PYTHON" "$REPO_ROOT/tools/ctr016/keep_mtimes.py" restore \
        --dir "$OUT" --state "$MTIME_STATE" || true
fi

SHARD_FILES=$(ls "$OUT"/arm9_block_*.c 2>/dev/null | wc -l)
if [ ! -f "$OUT/arm9_block.c" ] && [ "$SHARD_FILES" -eq 0 ]; then
    die "emitter produced no arm9_block body"
fi
[ -f "$OUT/arm9_block_dispatch.c" ] || die "emitter produced no dispatch table"

{
    printf 'profile: %s\n' "$PROFILE"
    printf 'arm9_sha1: %s\n' "$actual_arm9_hash"
    printf 'config: %s\n' "$(basename "$CONFIG")"
    printf 'config_sha256: %s\n' "$(hash_file sha256 "$CONFIG")"
    printf 'bank: arm9_block\n'
    printf 'functions: %s\n' "$ARM9_FUNCTIONS"
    printf 'shards: %s\n' "${SHARD_FILES:-1}"
    if [ -n "$ITCM_FUNCTIONS" ]; then
        printf 'bank: arm9_itcm\n'
        printf 'itcm_functions: %s\n' "$ITCM_FUNCTIONS"
        printf 'itcm_sha1: %s\n' "$(hash_file sha1 "$ITCM")"
    fi
    printf 'recompiler: %s\n' "$actual_ref"
    printf 'recompiler_core: %s\n' "$actual_core"
    printf 'patch_sha256: %s\n' "$actual_patch_hash"
} >"$OUT/manifest.txt"

printf '\nbank: %s\n' "$OUT"
printf '  arm9_block: %s functions\n' "$ARM9_FUNCTIONS"
if [ -n "$ITCM_FUNCTIONS" ]; then
    printf '  arm9_itcm:  %s functions\n' "$ITCM_FUNCTIONS"
fi
# ── coverage, from the emitted manifest and TOML ────────────────────────────
# The figure a report quotes is read back from what this run emitted, never from
# a remembered number (CTR-251, CTR-255). A missing tool leaves the bank as it
# is: this step only reads the emitted files.
COVERAGE=""
if [ -f "$REPO_ROOT/tools/ctr016/emitted_coverage.py" ]; then
    COVERAGE=$("$PYTHON" "$REPO_ROOT/tools/ctr016/emitted_coverage.py" --bank "$OUT" 2>/dev/null |
        sed -n 's/^together //p' | tail -1) || COVERAGE=""
fi
if [ -n "$COVERAGE" ]; then
    printf 'coverage: %s\n' "$COVERAGE" >>"$OUT/manifest.txt"
fi

printf '\nbank: %s\n' "$OUT"
printf '  arm9_block: %s functions\n' "$ARM9_FUNCTIONS"
if [ -n "$ITCM_FUNCTIONS" ]; then
    printf '  arm9_itcm:  %s functions\n' "$ITCM_FUNCTIONS"
fi
printf '  manifest:   %s\n' "$OUT/manifest.txt"
if [ -n "$COVERAGE" ]; then
    printf '  coverage:   %s\n' "$COVERAGE"
fi
if [ "$PROFILE" = wide ]; then
    printf '\nlink it:  make BANK=%s\n' "$OUT"
else
    printf '\nThe reset bank runs the game crt0, which reads the loaded image; it\n'
    printf 'links but is not an on-device run. The runnable bank is --profile wide.\n'
fi

# ── runtime slots ───────────────────────────────────────────────────────────
# The bank lowers some instructions to runtime helpers. A helper that does not
# exist links nowhere and would only show up as an undefined symbol later (CDP
# did, CTR-260), so this fails here, by name, instead of at link time.
if [ -f "$REPO_ROOT/tools/ctr016/runtime_slots.py" ]; then
    if ! "$PYTHON" "$REPO_ROOT/tools/ctr016/runtime_slots.py" --bank "$OUT"; then
        printf 'error: the emitted bank calls a runtime slot that is not declared\n' >&2
        exit 1
    fi
fi
