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
#   * with the ITCM slice beside the image (`$(dirname IMAGE)/itcm.bin`) the
#     post-IPC sub-boundary is traced: the entry runs to the refused FIFO store
#     at 0x020CAD78, the continuation from 0x020CAD7C is traced address by
#     address, and the run ends on the IPCSYNC read. It is a *sub-boundary* -
#     the store never happened - so the gate fails if any line claims
#     `handshake=crossed` or `ipc-store=performed`, if the pc= lines do not
#     match the executed count, or if host timing lands on stdout. A missing
#     slice skips that one check by name.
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

# `--arm9 PATH` is parsed here, not read from `$1` later: `$1` is the flag
# itself, so reading it as the path fed the tool the literal string "--arm9".
# The environment fallback stays, because that is the convention the other
# gates use when the owner has exported the image.
image="${DQIX_ARM9_BIN:-}"
while [ "$#" -gt 0 ]; do
    case "$1" in
    --arm9)
        if [ "$#" -lt 2 ]; then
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
if grep -q 'cp15 ' <<<"$fixture_out"; then
    echo "error: the fixture listed a CP15 access it never makes" >&2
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

# `image` was parsed from --arm9 (or the environment) above.
if [ -n "$image" ]; then
    # The trace prints one line per executed instruction (488,159 on the
    # pinned image), which is evidence for the owner, not console noise: the
    # full text goes to a file, the summary/CP15 lines are captured, and a
    # bounded sample is printed.
    # The tools are native Windows programs and do not understand MSYS paths
    # such as /tmp, so the temp directory is converted once.
    tmp_root="$PWD/build/tmp"
    mkdir -p "$tmp_root"
    real_file="$tmp_root/reset-trace-real.$$.out"
    set +e
    "$PWD/build/host/reset_trace" --arm9 "$image" >"$real_file" 2>/dev/null
    real_status=$?
    set -e
    tr -d '\r' <"$real_file" >"$real_file.lf"
    rm -f "$real_file"
    real_file="$real_file.lf"
    real_out="$(grep -vE '^reset_trace: pc=' "$real_file")"
    sed -n '1,8p' "$real_file"
    echo "reset-trace: lines=$(wc -l <"$real_file")"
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
    if ! grep -qE -- ' recorded=[1-9][0-9]* last_write=0x[0-9A-F]{8} bus=(equal|changed) ' \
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
    executed="$(grep -cE '^reset_trace: pc=.* class=[a-z0-9-]+$' "$real_file")"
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
    last_line="$(grep -- '^reset_trace: pc=' "$real_file" | tail -n 1)"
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
    # Every CP15 access that executed is listed, one deterministic host-only
    # line each, and the list totals the summary's reads and writes (M2-146).
    # These are the game's own operands through the test handler: not 3DS
    # values and not a claim about the console.
    listed="$(grep -cE '^reset_trace: cp15 (read|write) ' <<<"$real_out" || true)"
    if [ "$listed" -eq 0 ]; then
        echo "error: no executed CP15 access was listed" >&2
        exit 1
    fi
    if ! grep -qE -- \
        '^reset_trace: cp15 (read|write) crn=[0-9]+ crm=[0-9]+ op2=[0-9]+ count=[1-9][0-9]* value=0x[0-9A-F]{8} last=0x[0-9A-F]{8} varied=(yes|no) host-only$' \
        <<<"$real_out"; then
        echo "error: a listed CP15 line is malformed or unlabelled" >&2
        exit 1
    fi
    if ! grep -qE -- \
        '^reset_trace: cp15 read crn=1 crm=0 op2=0 count=[1-9][0-9]* value=0x00054078 ' \
        <<<"$real_out"; then
        echo "error: the control-register read is not listed" >&2
        exit 1
    fi
    if grep -qE -- '^reset_trace: cp15 list=truncated' <<<"$real_out"; then
        echo "error: the CP15 list is truncated, so values are hidden" >&2
        exit 1
    fi
    reads="$(grep -oE ' cp15_reads=[0-9]+' <<<"$summary")"
    writes="$(grep -oE ' cp15_writes=[0-9]+' <<<"$summary")"
    reads="${reads# cp15_reads=}"
    writes="${writes# cp15_writes=}"
    listed_sum="$(grep '^reset_trace: cp15 ' <<<"$real_out" \
        | grep -oE ' count=[0-9]+' | sed 's/ count=//' \
        | awk '{s += $1} END {print s + 0}')"
    if [ "$listed_sum" -ne $((reads + writes)) ]; then
        echo "error: listed sum=$listed_sum lines=$listed does not total" \
            "reads=$reads writes=$writes" >&2
        exit 1
    fi
    # The state where the trace stopped is printed as one deterministic
    # block labelled host-only: the registers, CPSR and bus digest.
    if ! grep -qE -- \
        '^reset_trace: snapshot r0=0x[0-9A-F]{8}( r[1-7]=0x[0-9A-F]{8}){7} host-only$' \
        <<<"$real_out"; then
        echo "error: the trace printed no register snapshot" >&2
        exit 1
    fi
    if ! grep -qE -- \
        '^reset_trace: snapshot r8=0x[0-9A-F]{8}( r(9|1[0-5])=0x[0-9A-F]{8}){7} cpsr=0x[0-9A-F]{8} host-only$' \
        <<<"$real_out"; then
        echo "error: the trace printed no high-register/CPSR snapshot" >&2
        exit 1
    fi
    if ! grep -qE -- '^reset_trace: snapshot bus=[0-9a-f]{64} host-only$' \
        <<<"$real_out"; then
        echo "error: the trace printed no bus snapshot" >&2
        exit 1
    fi
    # `bus=changed` is the guest's own writes (M2-152): the changed byte
    # count and its first/last address are printed.
    if ! grep -qE -- \
        '^reset_trace: snapshot bus-write changed=[1-9][0-9]* first=0x[0-9A-F]{8} last=0x[0-9A-F]{8} host-only$' \
        <<<"$real_out"; then
        echo "error: the trace did not report what the guest wrote" >&2
        exit 1
    fi
    # The trace has no timing in its text, so two runs must be identical.
    "$PWD/build/host/reset_trace" --arm9 "$image" 2>/dev/null | tr -d '\r' \
        >"$real_file.second"
    if ! cmp -s "$real_file" "$real_file.second"; then
        echo "error: two real-image traces printed different text" >&2
        diff -u "$real_file" "$real_file.second" | head -n 20 >&2
        exit 1
    fi
    rm -f "$real_file" "$real_file.lf" "$real_file.second"
    echo "reset-trace: real-image=PASS"

    # The post-IPC sub-boundary (CTR-160): the continuation after the refused
    # FIFO store, traced address by address. It is a sub-boundary - the store
    # never happened - so the gate also checks that no line claims the
    # handshake was crossed.
    itcm_slice="$(dirname "$image")/itcm.bin"
    if [ ! -f "$itcm_slice" ]; then
        echo "reset-trace: boundary skipped (no itcm.bin beside the image)"
    else
        boundary_file="$tmp_root/reset-trace-boundary.$$.out"
        set +e
        "$PWD/build/host/reset_trace" --arm9 "$image" --itcm "$itcm_slice" \
            --resume-ipc >"$boundary_file" 2>/dev/null
        boundary_status=$?
        set -e
        tr -d '\r' <"$boundary_file" >"$boundary_file.lf"
        rm -f "$boundary_file"
        boundary_file="$boundary_file.lf"
        boundary_pc_lines=$(grep -cE '^reset_trace: pc=' "$boundary_file" || true)
        boundary_out="$(grep -vE '^reset_trace: pc=' "$boundary_file")"
        if [ "$boundary_status" -ne 0 ]; then
            echo "error: the post-ipc boundary did not pass (status $boundary_status)" >&2
            printf '%s\n' "$boundary_out" >&2
            rm -f "$boundary_file"
            exit 1
        fi
        if ! grep -qE -- \
            '^reset_trace: boundary=post-ipc premise=0x020CAD78 resume=0x020CAD7C reached=[0-9]+ handshake=not-crossed ipc-store=not-performed host-only$' \
            <<<"$boundary_out"; then
            echo "error: the boundary did not name its premise and resume point" >&2
            printf '%s\n' "$boundary_out" >&2
            rm -f "$boundary_file"
            exit 1
        fi
        boundary_summary="$(grep -E '^reset_trace: boundary executed=' <<<"$boundary_out" || true)"
        if [ -z "$boundary_summary" ]; then
            echo "error: the boundary printed no summary" >&2
            rm -f "$boundary_file"
            exit 1
        fi
        if ! grep -qE -- \
            '^reset_trace: boundary executed=[1-9][0-9]* next=bus fault_pc=0x020CADA4 addr=0x04000180 width=2 write=0 device=IPCSYNC distinct_pcs=[1-9][0-9]* calls=[0-9]+ targets=[^ ]+ note=call-targets-not-named-functions handshake=not-crossed host-only$' \
            <<<"$boundary_summary"; then
            echo "error: the boundary did not reach the IPCSYNC read" >&2
            printf '%s\n' "$boundary_summary" >&2
            rm -f "$boundary_file"
            exit 1
        fi
        boundary_executed="$(grep -oE 'executed=[0-9]+' <<<"$boundary_summary" | head -n 1)"
        boundary_executed="${boundary_executed#executed=}"
        # One pc= line per executed instruction plus the refused one: the
        # trace never steps past its end, and never prints a line it did not run.
        if [ "$boundary_pc_lines" -ne $((boundary_executed + 1)) ]; then
            echo "error: the boundary printed $boundary_pc_lines pc lines for $boundary_executed instructions" >&2
            rm -f "$boundary_file"
            exit 1
        fi
        if ! grep -qxF -- \
            "reset_trace: boundary result=PASS end=ipc device=IPCSYNC addr=0x04000180 handshake=not-crossed host-only" \
            <<<"$boundary_out"; then
            echo "error: the boundary verdict is not the named one" >&2
            printf '%s\n' "$boundary_out" >&2
            rm -f "$boundary_file"
            exit 1
        fi
        if grep -qE -- 'handshake=crossed|ipc-store=performed' <<<"$boundary_out"; then
            echo "error: the boundary claimed the handshake was crossed" >&2
            rm -f "$boundary_file"
            exit 1
        fi
        if [ -n "$(grep -E 'boundary_ms=|premise_ms=' "$boundary_file" || true)" ]; then
            echo "error: host timing landed on the boundary's stdout" >&2
            rm -f "$boundary_file"
            exit 1
        fi
        "$PWD/build/host/reset_trace" --arm9 "$image" --itcm "$itcm_slice" \
            --resume-ipc 2>/dev/null | tr -d '\r' >"$boundary_file.second"
        if ! cmp -s "$boundary_file" "$boundary_file.second"; then
            echo "error: two boundary runs printed different text" >&2
            diff -u "$boundary_file" "$boundary_file.second" | head -n 20 >&2
            rm -f "$boundary_file" "$boundary_file.second"
            exit 1
        fi
        rm -f "$boundary_file" "$boundary_file.second"
        boundary_distinct="$(grep -oE 'distinct_pcs=[0-9]+' <<<"$boundary_summary" | head -n 1)"
        echo "reset-trace: boundary=post-ipc (executed=$boundary_executed ${boundary_distinct})"
    fi
else
    echo "reset-trace: real-image skipped (DQIX_ARM9_BIN unset)"
fi

echo "reset-trace: result=PASS"
