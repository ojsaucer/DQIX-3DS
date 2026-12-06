#!/usr/bin/env bash
# Gate for the whole-image opcode census (M2-174).
#
#   bash scripts/check_opcode_census.sh [--arm9 PATH]
#
# The synthetic half needs no file and always runs. `--arm9 PATH` (or
# DQIX_ARM9_BIN) adds the sweep of the real image.
#
# Builds and runs tools/m2/opcode_census, which decodes every 4-byte word of an
# image through `dq_interp_step` itself: one throwaway CPU per word, registers
# pointing into a sandbox scratch area. There is no second decoder, so the tool
# and the interpreter cannot disagree about what an encoding is.
#
# What this gate fixes:
#
#   * the fixture reports exactly one supported word, one `undefined` refusal,
#     one `coprocessor` refusal and one SWI, with `bus=0` (a sandbox bus fault
#     on a synthetic word is a tool bug);
#   * the tool never prints an instruction word, so a fixture word cannot
#     appear in its output;
#   * with the pinned image the sweep completes and its own invariant holds:
#     supported + refused + bus == words. `bus` is deliberately NOT required to
#     be zero here: the sandbox sets registers to arbitrary values, so a
#     negative or register-offset address can leave the 128 MiB window. Those
#     words are counted and excluded from both class tallies, and the tool says
#     so in its `limit=` line. Requiring `bus=0` would be a claim about the
#     sandbox that the sandbox cannot make.
#
# The sweep is linear, so its refused addresses are candidates: an image's
# literal pools and tables decode as instructions too. `--code-list` exists for
# a caller that already has a proven code address set.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

arg_image=""
while [ "$#" -gt 0 ]; do
    case "$1" in
    --arm9)
        if [ "$#" -lt 2 ] || [ -z "$2" ]; then
            echo "error: --arm9 needs a path" >&2
            exit 2
        fi
        arg_image="$2"
        shift 2
        ;;
    *)
        echo "usage: $0 [--arm9 PATH]" >&2
        exit 2
        ;;
    esac
done

# GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged user
# cannot write to. Point the compiler's temporaries at the OS temp folder,
# outside this tree, without exporting TMP to the rest of the script.
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export GCC_TMP
cd "$root"

TMP="$GCC_TMP" TEMP="$GCC_TMP" TMPDIR="$GCC_TMP" \
    make -s -f Makefile.host build/host/opcode_census >/dev/null

# Capture the status explicitly: an assignment failure under `set -e` would
# otherwise swallow the tool's diagnostics and exit with no explanation.
set +e
out="$(./build/host/opcode_census --fixture 2>&1)"
status=$?
set -e
# Native Windows stdout ends lines with CRLF; strip the CR so an exact line
# comparison matches the tool's own text.
out="${out//$'\r'/}"
printf '%s\n' "$out"
if [ "$status" -ne 0 ]; then
    echo "error: opcode_census --fixture exited $status" >&2
    exit 1
fi

expect() {
    if ! grep -qxF -- "$1" <<<"$out"; then
        echo "error: missing expected output: $1" >&2
        exit 1
    fi
}

expect "opcode-census: image=synthetic words=4 supported=2 refused=2 bus=0 swi=1"
expect "opcode-census: refused class=undefined count=1"
expect "opcode-census: refused class=coprocessor count=1"
expect "opcode-census: swi number=0x000012 count=1 at=0x02000008"
expect "opcode-census: result=PASS"
if ! grep -qF -- "opcode-census: limit=linear-sweep-includes-data" <<<"$out"; then
    echo "error: the fixture does not state the sweep's limit" >&2
    exit 1
fi

# The four fixture words must not appear: the tool reports addresses and class
# names only, never an instruction word.
for word in e1a00000 f0000000 ef000012; do
    if grep -qiF -- "$word" <<<"$out"; then
        echo "error: the tool printed the word $word" >&2
        exit 1
    fi
done
echo "opcode-census: fixture=PASS"

# --- the real image ---------------------------------------------------
image="${arg_image:-${DQIX_ARM9_BIN:-}}"
if [ -z "$image" ] || [ ! -f "$image" ]; then
    echo "opcode-census: real-image skipped (no --arm9 and DQIX_ARM9_BIN unset)"
else
    set +e
    sweep_out="$(./build/host/opcode_census --arm9 "$image" 2>&1)"
    sweep_status=$?
    set -e
    sweep_out="${sweep_out//$'\r'/}"
    printf '%s\n' "$sweep_out" | grep -E '^opcode-census: (image=|refused class=)' || true
    if [ "$sweep_status" -ne 0 ]; then
        echo "error: the sweep exited $sweep_status" >&2
        exit 1
    fi
    if ! grep -qxF -- "opcode-census: result=PASS" <<<"$sweep_out"; then
        echo "error: the sweep did not pass" >&2
        exit 1
    fi
    # The tool's own invariant, re-checked here from its summary line: every
    # word is exactly one of supported, refused or bus.
    summary="$(grep -E '^opcode-census: image=[0-9a-f]{40} words=' <<<"$sweep_out" | tail -1)"
    if [ -z "$summary" ]; then
        echo "error: the sweep printed no summary line" >&2
        exit 1
    fi
    read -r words supported refused bus swi < <(
        sed -E 's/.*words=([0-9]+) supported=([0-9]+) refused=([0-9]+) bus=([0-9]+) swi=([0-9]+).*/\1 \2 \3 \4 \5/' <<<"$summary"
    )
    if [ $((supported + refused + bus)) -ne "$words" ]; then
        echo "error: supported+refused+bus != words ($supported+$refused+$bus != $words)" >&2
        exit 1
    fi
    # A refused class named in the summary must also have a per-class line, so
    # a class can never be counted without being named.
    if [ "$refused" -gt 0 ] && ! grep -qE '^opcode-census: refused class=[a-z-]+ count=[1-9]' <<<"$sweep_out"; then
        echo "error: refusals were counted but no class was named" >&2
        exit 1
    fi
    echo "opcode-census: real-image=PASS words=$words refused=$refused bus=$bus swi=$swi"
fi

echo "opcode-census: result=PASS"
