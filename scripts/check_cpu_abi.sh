#!/usr/bin/env bash
# Verify DQ-CPU-ABI-1 against the ndsrecomp reference ArmCpuState.
#
#   bash scripts/check_cpu_abi.sh
#
# Two configurations are compiled, because "the header the bank compiles
# against" depends on include order:
#
#   bank     - the exact include set the CTR-016 gate uses for emitted banks
#              (recompiler/armv4t, then common)
#   profile  - the NDS profile directory placed ahead of common, so a
#              profile-specific runtime type header would win if one exists
#
# Skips with exit 0 when the (ignored, read-only) reference checkout is absent.
# Needs no devkitARM and no game data.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

ref="${NDSRECOMP_DIR:-references/ndsrecomp}"
armv4t="$ref/recompiler/armv4t"
common="$ref/external/arm-recomp-core/common"
profile="$ref/external/arm-recomp-core/profiles/armv5te_nds"

if [ ! -f "$armv4t/runtime_arm.h" ] || [ ! -f "$common/runtime_arm_types.h" ]; then
    echo "skip: reference runtime headers not present (references/ is optional)"
    exit 0
fi

mkdir -p build/host

# `cc` is absent on a plain Git Bash PATH; prefer the toolchains Makefile.host
# resolves, then whatever CC names.
cc_bin="${CC:-}"
if [ -z "$cc_bin" ]; then
    if [ -x "/c/Program Files/LLVM/bin/clang.exe" ]; then
        cc_bin="/c/Program Files/LLVM/bin/clang.exe"
    elif [ -x /c/msys64/ucrt64/bin/gcc.exe ]; then
        cc_bin=/c/msys64/ucrt64/bin/gcc.exe
    else
        cc_bin=cc
    fi
fi

build_and_run() {
    local name=$1
    shift
    "$cc_bin" -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic \
        -Iinclude "$@" \
        -o "build/host/cpu_abi_check_$name" tools/m2/abi_check.c
    "./build/host/cpu_abi_check_$name"
    echo "cpu ABI ($name): ArmCpuState matches dq_guest_cpu (180 bytes)"
}

build_and_run bank -I"$armv4t" -I"$common"

if [ -d "$profile" ]; then
    build_and_run profile -I"$armv4t" -I"$profile" -I"$common"
else
    echo "cpu ABI (profile): skipped, $profile not present"
fi
