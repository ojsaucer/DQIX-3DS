#!/usr/bin/env bash
# Gate for the host executed-address trace (M2-138).
#
#   bash scripts/check_m2_reset_trace.sh [--arm9 PATH]
#
# Builds and runs tools/m2/reset_trace, which steps the real ARM9 reset prefix
# through the interpreter on the host with a *test-configured* CP15 resolver and
# prints one line per executed instruction. It is not hardware or gameplay
# evidence, and it does not replace the console run.
#
#   * the fixture trace is deterministic, prints exactly its three instructions
#     and then the bus refusal at 0 (always);
#   * a file that is not the pinned image is refused by name, exit 2, with no
#     trace line (always);
#   * with the pinned image (`--arm9 PATH` or DQIX_ARM9_BIN) the trace reports
#     `count > 15` (past the DTCM configuration write CTR-126 stopped on)
#     ending in a *named* refusal (the finite memory-init loop ends at
#     `load-store-post-index`, CTR-133), records at least one write, leaves the
#     bus digest unchanged, its executed lines match the count (it never steps
#     past the end) and the last line is the refusal PC; a budget end is the
#     caller's limit and fails.
#
# The image is the owner's local file and is never committed; without it the
# real-image part is printed as skipped instead of passing silently.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged user
# cannot write to. Point the compiler's temporaries at the OS temp folder,
# outside this tree, without exporting TMP to the rest of the script.
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export GCC_TMP
cd "$root"

TMP="$GCC_TMP" TEMP="$GCC_TMP" TMPDIR="$GCC_TMP" \
    make -s -f Makefile.host build/host/reset_trace >/dev/null

run() {
    set +e
    out="$("$@" 2>&1)"
    set -e
    # Native Windows stdout ends lines with CRLF; strip the CR so an exact
    # line comparison matches the tool's own text.
    out="${out//$'\r'/}"
    printf '%s\n' "$out"
}

fixture_out="$(run ./build/host/reset_trace --fixture)"
if ! grep -qxF -- "reset_trace: fixture result=PASS" <<<"$fixture_out"; then
    echo "error: the fixture trace did not pass" >&2
    exit 1
fi
for pc in 0x02000800 0x02000804 0x02000808; do
    if ! grep -qE -- \
        "^reset_trace: pc=$pc word=0x[0-9A-F]{8} class=(data-processing|branch|load-store|cp15-transfer)$" \
        <<<"$fixture_out"; then
        echo "error: the fixture trace did not print $pc" >&2
        exit 1
    fi
done
if ! grep -qE -- \
    "^reset_trace: pc=0x00000000 word=\(unreadable\) class=fetch-bus count=3$" \
    <<<"$fixture_out"; then
    echo "error: the fixture trace did not stop at the bus refusal" >&2
    exit 1
fi
if ! grep -qF -- "resolver=test-configured image=fixture host-only" \
    <<<"$fixture_out"; then
    echo "error: the fixture trace is not labelled host-only" >&2
    exit 1
fi
# The executed lines are exactly the three the fixture has, never a fourth
# step past the refusal.
executed="$(grep -cE '^reset_trace: pc=.* class=[a-z0-9-]+$' <<<"$fixture_out")"
if [ "$executed" -ne 3 ]; then
    echo "error: the fixture trace printed $executed executed lines" >&2
    exit 1
fi
second="$(run ./build/host/reset_trace --fixture)"
if [ "$fixture_out" != "$second" ]; then
    echo "error: two fixture traces printed different text" >&2
    exit 1
fi
echo "reset-trace: fixture=deterministic"

# A file that is not the pinned image is a named refusal, exit 2, and no trace
# line was printed.
not_image="${TMPDIR:-/tmp}/reset-trace-not-an-image.bin"
printf 'not a ds image' >"$not_image"
set +e
refused_out="$("$PWD/build/host/reset_trace" --arm9 "$not_image" 2>&1)"
refused_status=$?
set -e
refused_out="${refused_out//$'\r'/}"
rm -f "$not_image"
printf '%s\n' "$refused_out"
if [ "$refused_status" -ne 2 ]; then
    echo "error: a non-image file was not refused with exit 2" >&2
    exit 1
fi
if ! grep -qE -- "^reset_trace: refused=image-identity image=[0-9a-f]{40} " \
    <<<"$refused_out"; then
    echo "error: the non-image refusal did not name the identity" >&2
    exit 1
fi
if grep -q -- "^reset_trace: pc=" <<<"$refused_out"; then
    echo "error: the refused file still produced a trace line" >&2
    exit 1
fi
echo "reset-trace: non-image=refused"

image="${1:-${DQIX_ARM9_BIN:-}}"
if [ -n "$image" ]; then
    set +e
    real_out="$("$PWD/build/host/reset_trace" --arm9 "$image" 2>&1)"
    real_status=$?
    set -e
    real_out="${real_out//$'\r'/}"
    printf '%s\n' "$real_out"
    if [ "$real_status" -ne 0 ]; then
        echo "error: the real-image trace did not pass" >&2
        exit 1
    fi
    if ! grep -qxF -- "reset_trace: result=PASS" <<<"$real_out"; then
        echo "error: the real-image trace printed no PASS" >&2
        exit 1
    fi
    summary="$(grep -E '^reset_trace: count=[0-9]+ ' <<<"$real_out")"
    if [ -z "$summary" ]; then
        echo "error: the real-image trace printed no summary" >&2
        exit 1
    fi
    count="${summary#reset_trace: count=}"
    count="${count%% *}"
    if ! [ "$count" -gt 15 ]; then
        echo "error: the trace executed only $count instructions" >&2
        exit 1
    fi
    if ! grep -qE -- ' recorded=[1-9][0-9]* last_write=0x[0-9A-F]{8} bus=equal ' \
        <<<"$summary"; then
        echo "error: the trace recorded no write or the bus changed" >&2
        printf '%s\n' "$summary" >&2
        exit 1
    fi
    if ! grep -qE -- '^reset_trace: count=[0-9]+ last_pc=0x[0-9A-F]{8} ' \
        <<<"$summary"; then
        echo "error: the summary did not name the refusal PC" >&2
        exit 1
    fi
    # The executed lines are exactly the reported count: the trace never
    # stepped past the refusal.
    executed="$(grep -cE '^reset_trace: pc=.* class=[a-z0-9-]+$' <<<"$real_out")"
    if [ "$executed" -ne "$count" ]; then
        echo "error: $executed executed lines but count=$count" >&2
        exit 1
    fi
    # The last trace line is the end, at the summary's PC: a refusal line at
    # the finite memory-init loop's end (CTR-133). The bound is the caller's
    # limit, so a budget end fails instead of printing a refusal that did not
    # happen.
    last_pc="$(grep -oE 'last_pc=0x[0-9A-F]{8}' <<<"$summary")"
    last_pc="${last_pc#last_pc=}"
    last_line="$(grep -- '^reset_trace: pc=' <<<"$real_out" | tail -n 1)"
    if ! grep -qF -- "pc=$last_pc " <<<"$last_line"; then
        echo "error: the last trace line is not the end PC $last_pc" >&2
        exit 1
    fi
    if grep -qE -- ' refusal=none ' <<<"$summary"; then
        echo "error: the trace hit its raised budget instead of a refusal" >&2
        exit 1
    fi
    if ! grep -qE -- ' refusal=[a-z0-9-]+ ' <<<"$summary"; then
        echo "error: the summary named no refusal class" >&2
        exit 1
    fi
    echo "reset-trace: real-image=PASS"
else
    echo "reset-trace: real-image skipped (DQIX_ARM9_BIN unset)"
fi

echo "reset-trace: result=PASS"
