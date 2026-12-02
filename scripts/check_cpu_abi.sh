#!/usr/bin/env bash
# Verify DQ-CPU-ABI-1 against the ndsrecomp reference ArmCpuState.
#
#   bash scripts/check_cpu_abi.sh
#
# Skips with exit 0 when the (ignored, read-only) reference checkout is absent,
# so a fresh clone without references/ still passes. Needs no devkitARM and no
# game data.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

ref="${DQIX_REFERENCE_RUNTIME:-references/ndsrecomp/external/arm-recomp-core/common}"
header="$ref/runtime_arm_types.h"

if [ ! -f "$header" ]; then
    echo "skip: $header not present (references/ is optional)"
    exit 0
fi

mkdir -p build/host

# `cc` is absent on a plain Git Bash PATH; prefer the toolchain Makefile.host
# resolves, then MSYS2 GCC, then whatever CC names.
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

"$cc_bin" -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic \
    -Iinclude -I"$ref" \
    -o build/host/cpu_abi_check tools/m2/abi_check.c

./build/host/cpu_abi_check
echo "cpu ABI: ArmCpuState matches dq_guest_cpu (180 bytes)"
