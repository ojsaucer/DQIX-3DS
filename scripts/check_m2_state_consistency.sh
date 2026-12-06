#!/usr/bin/env bash
# Cross-tool gate: the host reset walk and the executed-address trace must
# observe the same stop (M2-150).
#
#   bash scripts/check_m2_state_consistency.sh [--arm9 PATH]
#
# Both tools run the real ARM9 reset prefix through the interpreter on the
# host, each with its own interpreter binding, and each reports a stop. This
# gate fails unless they agree on the executed count, the next refusal class,
# the next PC and every snapshot line, and unless the text they agree on is
# labelled host-only. It is not hardware or gameplay evidence, and it does
# not replace the console run.
#
# The refusal class and PC are not pinned here: another task may move them,
# and this gate is about the two tools agreeing, not about a particular stop.
#
# The image is the owner's local file and is never committed; without it the
# cross-check is printed as skipped instead of passing silently.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged user
# cannot write to. Point the compiler's temporaries at the OS temp folder,
# outside this tree, without exporting TMP to the rest of the script.
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export GCC_TMP
cd "$root"

TMP="$GCC_TMP" TEMP="$GCC_TMP" TMPDIR="$GCC_TMP" \
    make -s -f Makefile.host build/host/reset_walk build/host/reset_trace \
    >/dev/null

image=""
while [ $# -gt 0 ]; do
    case "$1" in
    --arm9)
        if [ $# -lt 2 ] || [ -z "$2" ]; then
            echo "error: --arm9 needs a path" >&2
            exit 2
        fi
        image="$2"
        shift 2
        ;;
    *)
        echo "error: unknown argument: $1" >&2
        exit 2
        ;;
    esac
done
image="${image:-${DQIX_ARM9_BIN:-}}"

if [ -z "$image" ]; then
    echo "state-consistency: real-image skipped (DQIX_ARM9_BIN unset)"
    echo "state-consistency: result=skipped"
    exit 0
fi

# The tools are native Windows programs that do not understand MSYS paths
# such as /tmp, so the files live in the ignored build tree and are removed
# on every exit.
tmp_root="$PWD/build/tmp"
mkdir -p "$tmp_root"
walk_out="$tmp_root/state-walk.$$.out"
trace_out="$tmp_root/state-trace.$$.out"
walk_again="$tmp_root/state-walk-again.$$.out"
trace_again="$tmp_root/state-trace-again.$$.out"
cleanup() { rm -f "$walk_out" "$trace_out" "$walk_again" "$trace_again"; }
trap cleanup EXIT

# Capture the status explicitly so a failure names the tool that failed.
set +e
./build/host/reset_walk --arm9 "$image" >"$walk_out" 2>/dev/null
walk_status=$?
./build/host/reset_trace --arm9 "$image" >"$trace_out" 2>/dev/null
trace_status=$?
set -e
if [ "$walk_status" -ne 0 ]; then
    echo "error: the walk failed with exit $walk_status" >&2
    exit 1
fi
if [ "$trace_status" -ne 0 ]; then
    echo "error: the trace failed with exit $trace_status" >&2
    exit 1
fi

# Exactly one summary line from each tool, both labelled host-only.
walk_summary="$(grep -m1 '^reset_walk: entry=' "$walk_out" || true)"
trace_summary="$(grep -m1 '^reset_trace: count=' "$trace_out" || true)"
if [ -z "$walk_summary" ]; then
    echo "error: the walk printed no summary" >&2
    exit 1
fi
if [ -z "$trace_summary" ]; then
    echo "error: the trace printed no summary" >&2
    exit 1
fi
if ! grep -qE -- ' host-only$' <<<"$walk_summary"; then
    echo "error: the walk summary is not labelled host-only" >&2
    exit 1
fi
if ! grep -qE -- ' host-only$' <<<"$trace_summary"; then
    echo "error: the trace summary is not labelled host-only" >&2
    exit 1
fi

# field <line> <name>: the last NAME=value token on the line.
field() {
    sed -E "s/.* $2=([^ ]+).*/\1/" <<<"$1"
}

walk_executed="$(field "$walk_summary" executed)"
walk_next="$(field "$walk_summary" next)"
walk_next_pc="$(field "$walk_summary" next_pc)"
trace_executed="$(field "$trace_summary" count)"
trace_next="$(field "$trace_summary" refusal)"
trace_next_pc="$(field "$trace_summary" last_pc)"

for value in "$walk_executed" "$walk_next" "$walk_next_pc" \
    "$trace_executed" "$trace_next" "$trace_next_pc"; do
    if [ -z "$value" ] || [ "$value" = "$walk_summary" ] || \
        [ "$value" = "$trace_summary" ]; then
        echo "error: a compared field is missing from a summary" >&2
        exit 1
    fi
done

mismatch=0
compare() { # compare <what> <walk value> <trace value>
    if [ "$2" != "$3" ]; then
        echo "error: the $1 differs: walk=$2 trace=$3" >&2
        mismatch=1
    fi
}
compare executed "$walk_executed" "$trace_executed"
compare next-class "$walk_next" "$trace_next"
compare next-pc "$walk_next_pc" "$trace_next_pc"

# The trace's last line is the stop, and it is not an executed line: the
# executed lines are exactly the reported count.
trace_last="$(grep '^reset_trace: pc=' "$trace_out" | tail -n 1 || true)"
if ! grep -qF -- "pc=$trace_next_pc " <<<"$trace_last"; then
    echo "error: the trace's last line is not at the summary's PC" >&2
    mismatch=1
fi
if ! grep -qF -- "class=$trace_next refused" <<<"$trace_last"; then
    echo "error: the trace's last line does not name the refusal" >&2
    mismatch=1
fi
executed_lines="$(grep -cE '^reset_trace: pc=.* class=[a-z0-9-]+$' \
    "$trace_out" || true)"
if [ "$executed_lines" -ne "$trace_executed" ]; then
    echo "error: $executed_lines executed lines but count=$trace_executed" >&2
    mismatch=1
fi

# The snapshot block: the same lines from both tools, four of them (the
# registers, the CPSR, the bus digest and what the guest wrote), each
# labelled host-only, identical after the tool's own prefix.
walk_snapshots="$(sed -n 's/^reset_walk: //p' "$walk_out" | grep '^snapshot ' \
    || true)"
trace_snapshots="$(sed -n 's/^reset_trace: //p' "$trace_out" \
    | grep '^snapshot ' || true)"
walk_snapshot_count="$(grep -c '^snapshot ' <<<"$walk_snapshots" || true)"
trace_snapshot_count="$(grep -c '^snapshot ' <<<"$trace_snapshots" || true)"
if [ "$walk_snapshot_count" -ne 4 ] || [ "$trace_snapshot_count" -ne 4 ]; then
    echo "error: the snapshot block is not four lines: walk=" \
        "$walk_snapshot_count trace=$trace_snapshot_count" >&2
    mismatch=1
fi
if [ "$walk_snapshots" != "$trace_snapshots" ]; then
    echo "error: the walk and the trace snapshot different state" >&2
    diff -u <(printf '%s\n' "$walk_snapshots") \
        <(printf '%s\n' "$trace_snapshots") >&2 || true
    mismatch=1
fi
if grep -vE ' host-only$' <<<"$walk_snapshots" | grep -q .; then
    echo "error: a snapshot line is not labelled host-only" >&2
    mismatch=1
fi

# Both tools must have passed their own gate, or the comparison is empty.
if ! grep -qxF -- "reset_walk: result=PASS" "$walk_out"; then
    echo "error: the walk did not pass" >&2
    mismatch=1
fi
if ! grep -qxF -- "reset_trace: result=PASS" "$trace_out"; then
    echo "error: the trace did not pass" >&2
    mismatch=1
fi
if [ "$mismatch" -ne 0 ]; then
    exit 1
fi

# Two runs of the pair must print the same text. Neither tool prints timing
# on stdout, so a difference is real nondeterminism.
./build/host/reset_walk --arm9 "$image" >"$walk_again" 2>/dev/null
./build/host/reset_trace --arm9 "$image" >"$trace_again" 2>/dev/null
if ! cmp -s "$walk_out" "$walk_again"; then
    echo "error: two walks printed different text" >&2
    diff -u "$walk_out" "$walk_again" | head -n 20 >&2 || true
    exit 1
fi
if ! cmp -s "$trace_out" "$trace_again"; then
    echo "error: two traces printed different text" >&2
    diff -u "$trace_out" "$trace_again" | head -n 20 >&2 || true
    exit 1
fi

echo "state-consistency: executed=$walk_executed next=$walk_next" \
    "next_pc=$walk_next_pc host-only"
echo "state-consistency: snapshots=$walk_snapshot_count equal host-only"
echo "state-consistency: determinism=equal"
echo "state-consistency: result=PASS"
