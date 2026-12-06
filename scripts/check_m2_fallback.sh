#!/usr/bin/env bash
# Exercise the M2 replay's interpreter fallback on a hand-written self-test.
#
#   bash scripts/check_m2_fallback.sh
#
# The recorded fixtures cannot reach a resume: their computed targets are
# not valid code, so the fallback runs and gives up instead of returning to
# a banked PC. This gate compiles the same bridge and reference interpreter
# with a stub bank and runs the replay's `--fixture` self-test, which is a
# hand-written three-function bank plus a 0x30-byte image built in
# `tools/m2/replay.cpp`. No game bytes, no generated game code, and no
# target execution are involved: this is host evidence only.
#
# The four runs prove:
#   1. `--fixture resume --fallback none` is a plain bounded-bank run: the
#      unresolvable transfer is a recorded skip and the result is PASS.
#   2. `--fixture resume --fallback interpreter` follows that transfer with
#      the reference interpreter, resumes at a banked PC (fallback_resumes
#      must be non-zero) and reports PASS-WITH-FALLBACK with mode=mixed.
#   3. `--fixture mismatch` disagrees with the reference after the resume
#      and must FAIL, so the comparator is not vacuous.
#   4. `--fixture gaveup --fallback interpreter` never resumes, reports the
#      fallback limit, and is labelled, never relabelled as proven.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

REF="${NDSRECOMP_DIR:-references/ndsrecomp}"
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

out="build/m2_fallback"
rm -rf "$out"
mkdir -p "$out"

# A stub bank: the self-fixture supplies its own dispatch table, so the
# linked table is empty. Defining the two symbols is all the replay links
# against.
cat >"$out/stub_bank.c" <<'EOF'
#include "runtime_arm.h"
const NdsDispatchEntry g_dispatch_arm9_block[] = {{0u, 0u, 0, 0}};
const unsigned g_dispatch_arm9_block_len = 0;
EOF

cflags=(-std=c11 -O2 -Iinclude -I"$armv4t" -I"$common")
cxxflags=(-std=c++20 -O2 -Iinclude -I"$armv4t" -I"$common")

for unit in generated_runtime guest_cpu memory cp15; do
    "$CC" "${cflags[@]}" -Wall -Wextra -Werror \
        -c "src/core/$unit.c" -o "$out/$unit.o"
done
"$CC" "${cflags[@]}" -c "$out/stub_bank.c" -o "$out/stub_bank.o"
"$CXX" "${cxxflags[@]}" -Wall -Wextra -c tools/m2/replay.cpp \
    -o "$out/replay.o"
for unit in arm_decode arm_ir interpreter thumb_decode; do
    "$CXX" "${cxxflags[@]}" -c "$common/$unit.cpp" -o "$out/ref_$unit.o"
done

"$CXX" -o "$out/replay" "$out/replay.o" "$out/generated_runtime.o" \
    "$out/guest_cpu.o" "$out/memory.o" "$out/cp15.o" "$out/stub_bank.o" \
    "$out/ref_arm_decode.o" "$out/ref_arm_ir.o" "$out/ref_interpreter.o" \
    "$out/ref_thumb_decode.o"

fail() { echo "error: $*" >&2; exit 1; }

# 1. Pure bank run: the edge is a skip, not a comparison.
"$out/replay" --fixture resume --fallback none >"$out/pure.log" ||
    { cat "$out/pure.log"; fail "pure fixture run failed"; }
grep -q "result=PASS fixture=resume" "$out/pure.log" ||
    { cat "$out/pure.log"; fail "pure fixture did not report PASS"; }
grep -q "PASS-WITH-FALLBACK" "$out/pure.log" &&
    fail "a pure run must not report PASS-WITH-FALLBACK"
grep -q "fallback=" "$out/pure.log" &&
    fail "a pure run must not report fallback counts"
grep -q "result=PASS" "$out/pure.log"

# 2. Fallback run: the interpreter hands back and the bridge resumes.
"$out/replay" --fixture resume --fallback interpreter \
    >"$out/mixed.log" ||
    { cat "$out/mixed.log"; fail "mixed fixture run failed"; }
grep -q "result=PASS-WITH-FALLBACK" "$out/mixed.log" ||
    { cat "$out/mixed.log"; fail "mixed fixture did not report PASS-WITH-FALLBACK"; }
grep -q "mode=mixed" "$out/mixed.log" ||
    { cat "$out/mixed.log"; fail "mixed fixture did not report mode=mixed"; }
resumes="$(sed -n 's/.*fallback_resumes=\([0-9][0-9]*\).*/\1/p' \
    "$out/mixed.log" | tail -1)"
[ -n "$resumes" ] && [ "$resumes" -ge 1 ] ||
    { cat "$out/mixed.log"; fail "the fallback never resumed into the bank"; }
grep -q "fallback_steps=[1-9]" "$out/mixed.log" ||
    { cat "$out/mixed.log"; fail "the fallback never ran"; }

# 3. Mismatch after the resume must FAIL.
status=0
"$out/replay" --fixture mismatch --fallback none >"$out/mismatch.log" ||
    status=$?
[ "$status" -eq 1 ] ||
    { cat "$out/mismatch.log"; fail "a mismatch must exit 1, got $status"; }
grep -q "result=FAIL" "$out/mismatch.log" ||
    { cat "$out/mismatch.log"; fail "a mismatch must report result=FAIL"; }
grep -q "mismatched=0" "$out/mismatch.log" &&
    fail "a mismatch must count a mismatched case"

# 4. A fallback that never resumes is reported with its limit, never
#    relabelled as a proven bridge run.
"$out/replay" --fixture gaveup --fallback interpreter \
    >"$out/gaveup.log" ||
    { cat "$out/gaveup.log"; fail "gave-up fixture run failed"; }
grep -q "fallback_limit=1" "$out/gaveup.log" ||
    { cat "$out/gaveup.log"; fail "the gave-up fallback did not report its limit"; }
grep -q "fallback_resumes=0" "$out/gaveup.log" ||
    { cat "$out/gaveup.log"; fail "the gave-up fallback resumed somehow"; }

# 5. An unknown fixture name is refused.
if "$out/replay" --fixture sometimes >"$out/bad.log" 2>&1; then
    fail "an unknown fixture name was accepted"
fi
grep -q -- "--fixture takes resume, mismatch or gaveup" "$out/bad.log" ||
    fail "an unknown fixture name was not named"

echo "fallback: pure=PASS mixed=PASS-WITH-FALLBACK resumes=$resumes" \
     "mismatch=FAIL gaveup=limit"
echo "fallback: result=PASS"
