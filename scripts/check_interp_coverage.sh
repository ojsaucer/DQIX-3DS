#!/usr/bin/env bash
# Gate for the interpreter's class coverage (M2-136).
#
#   bash scripts/check_interp_coverage.sh
#
# Builds and runs tools/m2/interp_coverage, which decodes synthetic
# instruction words through dq_interp_step. It opens no file, so a ROM path
# cannot reach it. The gate fixes three things:
#
#   * every class the header claims as covered has a fixture that executes;
#   * every class it excludes has a fixture that is refused by that name;
#   * with no CP15 resolver registered the coprocessor class still refuses, so
#     the class cannot drift when a resolver is added.
#
# A class added to the header without a fixture fails here
# (`uncovered_classes`), which is the regression this gate exists for.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged user
# cannot write to. Point the compiler's temporaries at the OS temp folder,
# outside this tree, without exporting TMP to the rest of the script.
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export GCC_TMP
cd "$root"

TMP="$GCC_TMP" TEMP="$GCC_TMP" TMPDIR="$GCC_TMP" \
    make -s -f Makefile.host build/host/interp_coverage >/dev/null

# Capture the status explicitly: an assignment failure under `set -e` would
# otherwise swallow the tool's diagnostics and exit with no explanation.
set +e
out="$(./build/host/interp_coverage 2>&1)"
status=$?
set -e
# Native Windows stdout ends lines with CRLF; strip the CR so an exact
# line comparison matches the tool's own text.
out="${out//$'\r'/}"
printf '%s\n' "$out"
if [ "$status" -ne 0 ]; then
    echo "error: interp_coverage exited $status" >&2
    exit 1
fi

expect() {
    if ! grep -qxF -- "$1" <<<"$out"; then
        echo "error: missing expected output: $1" >&2
        exit 1
    fi
}

expect "interp-coverage: image=none covered=3 refused=18 fixtures=49"
# The CP15 write path is covered beside the read path: a *test-configured*
# recorder executes the DTCM configuration write and leaves the bus alone,
# and with no recorder the same write must refuse exactly as today.
expect "cp15-write fixture=test-configured result=PASS recorded=0x00000000 crn=6 bus=unchanged"
expect "cp15-write unregistered=refused class=coprocessor executed=0 bus=unchanged"
# The run's budget verdict carries the steps it reached (a caller bound,
# never a hardware behaviour), and a stopping bank never reports it.
expect "budget fixture=budget ran=5 run_executed=5 name=budget result=PASS"
expect "budget fixture=stop budget=UINT32_MAX run_executed=3 result=PASS"
expect "resolver=none"
expect "uncovered_classes=0"
expect "unknown_fixtures=0"
expect "result=PASS"

# The three covered classes are the header's own class names, and every one
# of the eighteen refusals names its class; neither set may shrink.
for class in data-processing branch load-store; do
    if ! grep -qE "^covered ${class} fixtures=[1-9][0-9]* failed=0$" <<<"$out"; then
        echo "error: covered class '${class}' has no passing fixture" >&2
        exit 1
    fi
done
for class in multiply block-transfer psr swap coprocessor undefined thumb-mode \
             media register-shift load-store-register-offset \
             load-store-post-index load-store-writeback \
             load-store-unprivileged extra-load-store \
             extra-load-store-register-offset unaligned \
             data-processing-opcode pc; do
    # At least one fixture per refused class; the pinned summary line above
    # still counts every fixture, so an addition or a removal is caught.
    if ! grep -qE "^refused ${class} fixtures=[1-9][0-9]* failed=0$" <<<"$out"; then
        echo "error: refused class '${class}' has no passing fixture" >&2
        exit 1
    fi
done

echo "interp-coverage: result=PASS"
