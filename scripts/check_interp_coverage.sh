#!/usr/bin/env bash
# Gate for the interpreter's class coverage (M2-136).
#
#   bash scripts/check_interp_coverage.sh [--arm9 PATH] [--itcm PATH]
#
# The synthetic half needs no file and always runs. `--arm9 PATH` (or
# DQIX_ARM9_BIN) adds the measured census of the real reset prefix, which
# reports the refusal class the prefix actually reaches instead of the
# project guessing which class to implement next.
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

arg_image=""
arg_itcm=""
while [ "$#" -gt 0 ]; do
    case "$1" in
        --arm9|--itcm)
            if [ "$#" -lt 2 ] || [ -z "$2" ]; then
                echo "error: $1 needs a path" >&2
                exit 2
            fi
            case "$1" in
                --arm9) arg_image="$2" ;;
                --itcm) arg_itcm="$2" ;;
            esac
            shift 2
            ;;
        *) echo "usage: $0 [--arm9 PATH] [--itcm PATH]" >&2; exit 2 ;;
    esac
done
if [ -n "$arg_itcm" ] && [ -z "$arg_image" ]; then
    echo "usage: --itcm needs --arm9" >&2
    exit 2
fi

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

expect "interp-coverage: image=none covered=3 refused=19 fixtures=50"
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
             data-processing-opcode pc swi; do
    # At least one fixture per refused class; the pinned summary line above
    # still counts every fixture, so an addition or a removal is caught.
    if ! grep -qE "^refused ${class} fixtures=[1-9][0-9]* failed=0$" <<<"$out"; then
        echo "error: refused class '${class}' has no passing fixture" >&2
        exit 1
    fi
done

# --- the measured census on the real reset prefix -------------------
# Optional: with the pinned image the tool reports which refusal class the
# prefix actually reaches, instead of the project guessing. The census is a
# single run by design, so a class count is never above 1 and the tool says so
# in its own `limit=` line; a run that ends on a device reports class=none
# rather than rounding to a class it did not reach.
image="${arg_image:-${DQIX_ARM9_BIN:-}}"
if [ -z "$image" ] || [ ! -f "$image" ]; then
    echo "interp-census: real-image skipped (no --arm9 and DQIX_ARM9_BIN unset)"
else
    itcm="${arg_itcm:-${DQIX_ITCM_BIN:-$(dirname "$image")/itcm.bin}}"
    census_args=(--arm9 "$image")
    if [ -f "$itcm" ]; then
        census_args+=(--itcm "$itcm")
    fi
    set +e
    census_out="$(./build/host/interp_coverage "${census_args[@]}" 2>&1)"
    census_status=$?
    set -e
    census_out="${census_out//$'\r'/}"
    printf '%s\n' "$census_out" | grep '^census:' || true
    if [ "$census_status" -ne 0 ]; then
        echo "error: the census exited $census_status" >&2
        exit 1
    fi
    if ! grep -qxF -- "census: result=PASS" <<<"$census_out"; then
        echo "error: the census did not pass" >&2
        exit 1
    fi
    # One measured class per run, and the run must say what it stopped on.
    summary_re='^census: summary class=[a-z-]+ refusals=[01] measured=single-run'
    if ! grep -qE -- "$summary_re" <<<"$census_out"; then
        echo "error: the census summary is missing or claims a tally" >&2
        exit 1
    fi
    limit_line="census: limit=stops-at-the-first-refusal nothing-allowed nothing-stepped-over"
    if ! grep -qxF -- "$limit_line" <<<"$census_out"; then
        echo "error: the census does not state its limit" >&2
        exit 1
    fi
    # With the bank placed the run must not be flagged as an artifact.
    if grep -qF -- "artifact=missing-itcm" <<<"$census_out"; then
        echo "error: the census reports an artifact with the bank placed" >&2
        exit 1
    fi

    # Without the bank the prefix runs into zeroed memory. An `undefined`
    # refusal there is the missing slice, not a game instruction, so the tool
    # must flag it and FAIL rather than name it as the next class to build.
    set +e
    bare_out="$(./build/host/interp_coverage --arm9 "$image" 2>&1)"
    bare_status=$?
    set -e
    bare_out="${bare_out//$'\r'/}"
    if [ "$bare_status" -eq 0 ]; then
        echo "error: a bank-less census passed; the artifact is not flagged" >&2
        exit 1
    fi
    if ! grep -qF -- "artifact=missing-itcm" <<<"$bare_out"; then
        echo "error: a bank-less census did not flag the artifact" >&2
        exit 1
    fi
    if ! grep -qxF -- "census: result=FAIL" <<<"$bare_out"; then
        echo "error: a bank-less census did not FAIL" >&2
        exit 1
    fi
    echo "interp-census: artifact-flagged-without-bank"
fi

echo "interp-coverage: result=PASS"
