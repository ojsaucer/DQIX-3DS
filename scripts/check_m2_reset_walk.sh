#!/usr/bin/env bash
# Gate for the host reset walk (M2-135, extended by CTR-157/M2-166).
#
#   bash scripts/check_m2_reset_walk.sh [--arm9 PATH]
#
# Builds and runs tools/m2/reset_walk, which executes the real ARM9 reset
# prefix through the interpreter on the host with a *test-configured* CP15
# resolver. It is not hardware or gameplay evidence, and it does not replace the
# console run.
#
#   * the fixture walk is deterministic and labelled host-only (always);
#   * the fixture-window walk still writes exactly one byte, inside the
#     attached window, and leaves main RAM equal (always);
#   * a file that is not the pinned image is refused by name, exit 2 (always);
#   * with the pinned image (`--arm9 PATH` or DQIX_ARM9_BIN`) the walk reports
#     `executed > 15` (past the DTCM configuration write CTR-126 stopped on)
#     reaching a *named* refusal, a test-configured write recorder that
#     recorded at least one write, an unchanged bus digest, and a reported
#     elapsed time; a budget end is the caller's limit and fails; and with
#     `--no-resolver` it reports *exactly* the console's stop (executed=6,
#     next=coprocessor, fault_pc=0x02000AB0) or fails;
#   * with the pinned image the walk ends at 0x01FFD364, an unimplemented
#     instruction inside the ITCM's zeroed BSS, which is why the next check
#     places the ITCM bank;
#   * with the ITCM slice beside the image (`$(dirname IMAGE)/itcm.bin`,
#     5,952 B) `--itcm` places the bank and the prefix runs further, ending on
#     the IPC device: `stop=ipc device=IPCFIFOCNT addr=0x04000184
#     peer=unmodeled` then `result=PASS`.
#
# The IPC end is a *named end*, not a modelled device. The map names the
# registers (IPCSYNC 0x04000180, IPCFIFOCNT 0x04000184, IPCFIFOSEND
# 0x04000188) and this model refuses them on purpose: answering them needs a
# documented peer nibble sequence and its timing, which this project may not
# invent. The walk prints the name so a refusal is not mistaken for an unknown
# address, and `--fixture-io` is the negative control that keeps the new PASS
# from being vacuous: a synthetic store to a *different* I/O address (TIMER1)
# must still end `UNEXPECTED ... reason=no-named-refusal` and must never print
# `stop=ipc`.
#
# Every number here is host execution of the owner's image through the
# interpreter. None of it is hardware evidence, a frame, or a timing claim.
#
# The image is the owner's local file and is never committed; without it the
# real-image part is printed as skipped instead of passing silently. A missing
# ITCM slice skips only the ITCM check, never the rest of the gate.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged user
# cannot write to. Point the compiler's temporaries at the OS temp folder,
# outside this tree, without exporting TMP to the rest of the script.
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export GCC_TMP
cd "$root"

# `--arm9 PATH` is parsed here, not read from `$1` later: `$1` is the flag
# itself, so the earlier form fed the walk the literal string "--arm9" and the
# real-image branch failed on an identity refusal nobody could explain. The
# environment fallback stays, because that is the convention the other gates
# use when the owner has exported the image.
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
    make -s -f Makefile.host build/host/reset_walk >/dev/null

# Capture the status explicitly: an assignment failure under `set -e` would
# otherwise swallow the tool's diagnostics and exit with no explanation.
run() {
    set +e
    out="$("$@" 2>&1)"
    status=$?
    set -e
    # Native Windows stdout ends lines with CRLF; strip the CR so an exact
    # line comparison matches the tool's own text.
    out="${out//$'\r'/}"
    printf '%s\n' "$out"
    return 0
}

# The same capture, but quiet: the gate prints its own verdict lines, and a
# captured run's text is only dumped when one of its checks fails.
capture() {
    set +e
    cap_out="$("$@" 2>/dev/null)"
    cap_status=$?
    set -e
    cap_out="${cap_out//$'\r'/}"
    return 0
}

fixture_out="$(run ./build/host/reset_walk --fixture)"
fixture_status=$?
if ! grep -qxF -- \
    "reset_walk: fixture result=PASS" <<<"$fixture_out"; then
    echo "error: the fixture walk did not pass" >&2
    exit 1
fi
if ! grep -qE -- "^reset_walk: entry=0x02000800 executed=3 next=bus .*" \
    <<<"$fixture_out"; then
    echo "error: the fixture walk did not execute its three instructions" >&2
    exit 1
fi
if grep -q 'cp15 ' <<<"$fixture_out"; then
    echo "error: the fixture listed a CP15 access it never makes" >&2
    exit 1
fi
if ! grep -qE -- 'resolver=test-configured image=fixture host-only' \
    <<<"$fixture_out"; then
    echo "error: the fixture walk is not labelled host-only" >&2
    exit 1
fi
# Two identical runs must print identical text.
second="$(run ./build/host/reset_walk --fixture)"
if [ "$fixture_out" != "$second" ]; then
    echo "error: two fixture walks printed different text" >&2
    exit 1
fi
echo "reset-walk: fixture=deterministic"

# The window fixture proves the digest and the write report cover an attached
# window that sits below main RAM (CTR-154/M2-163). Its exact line is the
# contract: one changed byte at the window base, main RAM equal.
capture ./build/host/reset_walk --fixture-window
if [ "$cap_status" -ne 0 ]; then
    echo "error: the fixture-window walk did not pass (status $cap_status)" >&2
    printf '%s\n' "$cap_out" >&2
    exit 1
fi
if ! grep -qxF -- \
    "reset_walk: fixture-window result=PASS executed=5 changed=1 first=0x01FF8000 main=equal" \
    <<<"$cap_out"; then
    echo "error: the fixture-window walk printed a different result" >&2
    printf '%s\n' "$cap_out" >&2
    exit 1
fi
window_first="$cap_out"
capture ./build/host/reset_walk --fixture-window
if [ "$window_first" != "$cap_out" ]; then
    echo "error: two fixture-window walks printed different text" >&2
    exit 1
fi
echo "reset-walk: fixture-window=deterministic"

# A file that is not the pinned image is a named refusal, exit 2.
not_image="${TMPDIR:-/tmp}/reset-walk-not-an-image.bin"
printf 'not a ds image' >"$not_image"
set +e
refused_out="$("$PWD/build/host/reset_walk" --arm9 "$not_image" 2>&1)"
refused_status=$?
set -e
refused_out="${refused_out//$'\r'/}"
rm -f "$not_image"
printf '%s\n' "$refused_out"
if [ "$refused_status" -ne 2 ]; then
    echo "error: a non-image file was not refused with exit 2" >&2
    exit 1
fi
if ! grep -qE -- "^reset_walk: refused=image-identity image=[0-9a-f]{40} " \
    <<<"$refused_out"; then
    echo "error: the non-image refusal did not name the identity" >&2
    exit 1
fi
echo "reset-walk: non-image=refused"

# `image` was parsed from --arm9 (or the environment) above.
if [ -n "$image" ]; then
    # Timing goes to stderr; capturing the streams separately keeps a stderr
    # byte from landing inside a buffered stdout line.
    # The tool is a native Windows program and does not understand MSYS paths
    # such as /tmp, so the temp directory is converted once.
    tmp_root="$PWD/build/tmp"
    mkdir -p "$tmp_root"
    real_err="$tmp_root/reset-walk-timing.$$.txt"
    set +e
    real_out="$(./build/host/reset_walk --arm9 "$image" 2>"$real_err")"
    real_status=$?
    set -e
    real_out="${real_out//$'\r'/}"
    if ! grep -qxF -- "reset_walk: result=PASS" <<<"$real_out"; then
        echo "error: the real-image walk did not pass" >&2
        exit 1
    fi
    # A refusal class can carry digits (`cp15-config`), so the class pattern
    # accepts them; the class is the interpreter's own name, never invented.
    if ! grep -qE -- \
        "^reset_walk: entry=0x02000800 executed=[1-9][0-9]* next=[a-z0-9-]+ " \
        <<<"$real_out"; then
        echo "error: the real-image walk named no end" >&2
        printf '%s\n' "$real_out" >&2
        exit 1
    fi
    # Past the DTCM configuration write (CTR-126's 15) the prefix runs a
    # finite memory-init loop and refuses by name (CTR-133). The bound is the
    # caller's limit, so a budget end means the raise was too small and fails.
    executed="$(grep -oE 'executed=[0-9]+' <<<"$real_out" | head -n 1)"
    executed="${executed#executed=}"
    if ! [ "$executed" -gt 15 ]; then
        echo "error: the walk refused at $executed, at or before the DTCM write" >&2
        exit 1
    fi
    if grep -qE -- ' next=budget ' <<<"$real_out"; then
        echo "error: the walk hit its raised budget instead of a refusal" >&2
        exit 1
    fi
    if ! grep -qE -- \
        ' recorded=[1-9][0-9]* last_write=0x[0-9A-F]{8} bus=(equal|changed) ' \
        <<<"$real_out"; then
        echo "error: the recorder recorded no write or the bus changed" >&2
        printf '%s\n' "$real_out" >&2
        exit 1
    fi
    # The elapsed time is host timing, so it is reported on its own stderr
    # line and must never appear in the summary the runs are compared on.
    if [ "$real_status" -ne 0 ]; then
        echo "error: the real-image walk did not pass" >&2
        exit 1
    fi
    if ! grep -qE -- '^reset_walk: timing elapsed_ms=[0-9]+\.[0-9]{2} host-only$' \
        <"$real_err"; then
        echo "error: the walk did not report its elapsed time on stderr" >&2
        exit 1
    fi
    if grep -E '^reset_walk: entry=' <<<"$real_out" | grep -q -- ' elapsed_ms='; then
        echo "error: the elapsed time leaked into the deterministic summary" >&2
        exit 1
    fi
    if ! grep -qE -- \
        ' resolver=test-configured image=[0-9a-f]{40} host-only$' \
        <<<"$real_out"; then
        echo "error: the real-image walk is not labelled host-only" >&2
        exit 1
    fi
    # Every CP15 access that executed is listed, one deterministic host-only
    # line each, and the list totals the summary's reads and writes (M2-146).
    # These are the game's own operands, executed through the test handler:
    # they are not 3DS values and not a claim about the console.
    listed="$(grep -cE '^reset_walk: cp15 (read|write) ' <<<"$real_out" || true)"
    if [ "$listed" -eq 0 ]; then
        echo "error: no executed CP15 access was listed" >&2
        exit 1
    fi
    if ! grep -qE -- \
        '^reset_walk: cp15 (read|write) crn=[0-9]+ crm=[0-9]+ op2=[0-9]+ count=[1-9][0-9]* value=0x[0-9A-F]{8} last=0x[0-9A-F]{8} varied=(yes|no) host-only$' \
        <<<"$real_out"; then
        echo "error: a listed CP15 line is malformed or unlabelled" >&2
        exit 1
    fi
    if ! grep -qE -- \
        '^reset_walk: cp15 read crn=1 crm=0 op2=0 count=[1-9][0-9]* value=0x00054078 ' \
        <<<"$real_out"; then
        echo "error: the control-register read is not listed" >&2
        exit 1
    fi
    if grep -qE -- '^reset_walk: cp15 list=truncated' <<<"$real_out"; then
        echo "error: the CP15 list is truncated, so values are hidden" >&2
        exit 1
    fi
    reads="$(grep -oE ' cp15_reads=[0-9]+' <<<"$real_out" | head -n 1)"
    writes="$(grep -oE ' cp15_writes=[0-9]+' <<<"$real_out" | head -n 1)"
    reads="${reads# cp15_reads=}"
    writes="${writes# cp15_writes=}"
    # Distinct lines are listed once with a count, and the counts total the
    # summary's reads and writes (the prefix writes CP15 37,094 times).
    listed_sum="$(grep '^reset_walk: cp15 ' <<<"$real_out" \
        | grep -oE ' count=[0-9]+' | sed 's/ count=//' \
        | awk '{s += $1} END {print s + 0}')"
    if [ "$listed_sum" -ne $((reads + writes)) ]; then
        echo "error: listed sum=$listed_sum lines=$listed does not total" \
            "reads=$reads writes=$writes" >&2
        exit 1
    fi
    # The state where the walk stopped is printed as one deterministic block
    # labelled host-only: the registers, CPSR and bus digest of the
    # interpreter's own CPU and bus, never presented as the console's.
    if ! grep -qE -- \
        '^reset_walk: snapshot r0=0x[0-9A-F]{8}( r[1-7]=0x[0-9A-F]{8}){7} host-only$' \
        <<<"$real_out"; then
        echo "error: the walk printed no register snapshot" >&2
        exit 1
    fi
    if ! grep -qE -- \
        '^reset_walk: snapshot r8=0x[0-9A-F]{8}( r(9|1[0-5])=0x[0-9A-F]{8}){7} cpsr=0x[0-9A-F]{8} host-only$' \
        <<<"$real_out"; then
        echo "error: the walk printed no high-register/CPSR snapshot" >&2
        exit 1
    fi
    if ! grep -qE -- '^reset_walk: snapshot bus=[0-9a-f]{64} host-only$' \
        <<<"$real_out"; then
        echo "error: the walk printed no bus snapshot" >&2
        exit 1
    fi
    # `bus=changed` is the guest's own writes (M2-152): the changed byte
    # count and its first/last address are printed, so it cannot be read as
    # a regression and the addresses stay inside the guest window.
    if ! grep -qE -- \
        '^reset_walk: snapshot bus-write changed=[1-9][0-9]* first=0x[0-9A-F]{8} last=0x[0-9A-F]{8} host-only$' \
        <<<"$real_out"; then
        echo "error: the walk did not report what the guest wrote" >&2
        exit 1
    fi
    # Two runs of the same image must print the same stdout text; the timing
    # lives on stderr and cannot decide this check.
    second_out="$(./build/host/reset_walk --arm9 "$image" 2>/dev/null)"
    second_out="${second_out//$'\r'/}"
    if [ "$real_out" != "$second_out" ]; then
        echo "error: two resolver walks printed different text" >&2
        exit 1
    fi
    echo "reset-walk: real-image=PASS"

    # Without a registered resolver the app's own path must stop exactly
    # where the console stopped (CTR-122): 6 executed instructions and the
    # control-register read refused at 0x02000AB0 as `coprocessor`.
    no_resolver_err="$tmp_root/reset-walk-no-resolver-timing.$$.txt"
    no_resolver_out="$(./build/host/reset_walk --arm9 "$image" \
        --no-resolver 2>"$no_resolver_err")"
    no_resolver_out="${no_resolver_out//$'\r'/}"
    if ! grep -qE -- \
        "^reset_walk: entry=0x02000800 executed=6 next=coprocessor " \
        <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk did not print the console stop" >&2
        printf '%s\n' "$no_resolver_out" >&2
        exit 1
    fi
    if ! grep -qE -- " next_pc=0x02000AB0 fault_pc=0x02000AB0 " \
        <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk stopped at a different address" >&2
        exit 1
    fi
    if grep -q 'cp15 ' <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk listed a CP15 access" >&2
        exit 1
    fi
    if ! grep -qE -- ' resolver=none image=[0-9a-f]{40} host-only$' \
        <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk is not labelled as no resolver" >&2
        exit 1
    fi
    # The app's path has no writer: nothing may be recorded and the bus must
    # be unchanged.
    if ! grep -qE -- " recorded=0 last_write=0x00000000 bus=equal " \
        <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk recorded a write or changed the bus" >&2
        exit 1
    fi
    # The console stop's own state: the program counter and CPSR the
    # hardware report names, printed from the interpreter's own CPU.
    if ! grep -qE -- \
        '^reset_walk: snapshot r8=.* r15=0x02000AB0 cpsr=0x[0-9A-F]{8} host-only$' \
        <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk printed no state snapshot" >&2
        exit 1
    fi
    # The app's path writes nothing: the changed-byte report must be zero.
    if ! grep -qxF -- \
        'reset_walk: snapshot bus-write changed=0 first=0x00000000 last=0x00000000 host-only' \
        <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk reports a bus write" >&2
        exit 1
    fi
    if ! grep -qxF -- "reset_walk: console-stop=equal" \
        <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk did not equal the console stop" >&2
        exit 1
    fi
    if ! grep -qxF -- "reset_walk: result=PASS" <<<"$no_resolver_out"; then
        echo "error: the no-resolver walk did not pass" >&2
        exit 1
    fi
    second_no_resolver="$(./build/host/reset_walk --arm9 "$image" \
        --no-resolver 2>/dev/null)"
    second_no_resolver="${second_no_resolver//$'\r'/}"
    if [ "$no_resolver_out" != "$second_no_resolver" ]; then
        echo "error: two no-resolver walks printed different text" >&2
        exit 1
    fi
    echo "reset-walk: no-resolver=console-stop"

    # The IPC named end (CTR-157 / M2-166). The ITCM bank is not part of the
    # ARM9 body: the loader's autoload record copies it to 0x01FF8000, and
    # without it the prefix stops on the zeroed BSS (the 0x01FFD364 end the
    # checks above report). The slice is the extractor's own file beside the
    # image, so nothing is located by an absolute path or committed here.
    itcm_slice="$(dirname "$image")/itcm.bin"
    if [ ! -f "$itcm_slice" ]; then
        echo "reset-walk: ipc-end skipped (no itcm.bin beside the image)"
    else
        itcm_err="$tmp_root/reset-walk-itcm-timing.$$.txt"
        set +e
        itcm_out="$(./build/host/reset_walk --arm9 "$image" \
            --itcm "$itcm_slice" 2>"$itcm_err")"
        itcm_status=$?
        set -e
        itcm_out="${itcm_out//$'\r'/}"
        if [ "$itcm_status" -ne 0 ]; then
            echo "error: the itcm walk did not pass (status $itcm_status)" >&2
            printf '%s\n' "$itcm_out" >&2
            exit 1
        fi
        # The bank is placed, not assumed: the tool verifies the slice's shape
        # and SHA-1 before it is used, and says where it landed.
        if ! grep -qE -- \
            '^reset_walk: itcm placed=0x01FF8000 bytes=[0-9]+ sha1=[0-9a-f]{40} host-only$' \
            <<<"$itcm_out"; then
            echo "error: the itcm walk did not report placing the bank" >&2
            printf '%s\n' "$itcm_out" >&2
            exit 1
        fi
        # The stop itself is the contract and is asserted exactly: this is the
        # device the map names and the model refuses, at the address and width
        # the game's own store uses.
        if ! grep -qxF -- \
            "reset_walk: stop=ipc device=IPCFIFOCNT addr=0x04000184 peer=unmodeled host-only" \
            <<<"$itcm_out"; then
            echo "error: the itcm walk did not name the IPC end" >&2
            printf '%s\n' "$itcm_out" >&2
            exit 1
        fi
        if ! grep -qxF -- \
            "reset_walk: bus-refused addr=0x04000184 width=2 write=1 host-only" \
            <<<"$itcm_out"; then
            echo "error: the itcm walk refused a different access" >&2
            exit 1
        fi
        # The refusal names the device the map knows, so it is never read as
        # an address nobody recognises.
        if ! grep -qxF -- \
            "reset_walk: io refused addr=0x04000184 register=IPCFIFOCNT modeled=DISPCNT,VCOUNT,TIMER0,IME,IE,IF,DISPCNTSUB host-only" \
            <<<"$itcm_out"; then
            echo "error: the itcm walk did not name the refused register" >&2
            exit 1
        fi
        if ! grep -qxF -- "reset_walk: result=PASS" <<<"$itcm_out"; then
            echo "error: the itcm walk did not pass" >&2
            printf '%s\n' "$itcm_out" >&2
            exit 1
        fi
        # The count is not hardcoded: the bank is a real bank, so the prefix
        # must run strictly further than the same image without it. Pinning
        # 598,325 here would turn every honest interpreter fix into a gate
        # failure and invite someone to edit the number instead of the code.
        itcm_executed="$(grep -oE 'executed=[0-9]+' <<<"$itcm_out" | head -n 1)"
        itcm_executed="${itcm_executed#executed=}"
        if ! [ "$itcm_executed" -gt "$executed" ]; then
            echo "error: placing the ITCM bank did not advance the prefix" \
                "(itcm=$itcm_executed non-itcm=$executed)" >&2
            exit 1
        fi
        # Timing stays on stderr here too, so the summary compared below
        # cannot be decided by host speed.
        if ! grep -qE -- '^reset_walk: timing elapsed_ms=[0-9]+\.[0-9]{2} host-only$' \
            <"$itcm_err"; then
            echo "error: the itcm walk did not report its elapsed time on stderr" >&2
            exit 1
        fi
        if ! grep -qE -- ' resolver=test-configured image=[0-9a-f]{40} host-only$' \
            <<<"$itcm_out"; then
            echo "error: the itcm walk is not labelled host-only" >&2
            exit 1
        fi
        # Two runs must print the same text, as for every other mode.
        itcm_second="$(./build/host/reset_walk --arm9 "$image" \
            --itcm "$itcm_slice" 2>/dev/null)"
        itcm_second="${itcm_second//$'\r'/}"
        if [ "$itcm_out" != "$itcm_second" ]; then
            echo "error: two itcm walks printed different text" >&2
            exit 1
        fi
        echo "reset-walk: ipc-end=named (executed=$itcm_executed non-itcm=$executed)"

        # The post-IPC sub-boundary (CTR-160): continue from the instruction
        # after the refused FIFO store with the state the run itself reached.
        # It is a sub-boundary, so the gate also checks that nothing claims the
        # handshake was crossed and that the FIFO store was performed.
        boundary_out="$(./build/host/reset_walk --arm9 "$image" \
            --itcm "$itcm_slice" --resume-ipc 2>/dev/null)"
        boundary_status=$?
        boundary_out="${boundary_out//$'\r'/}"
        if [ "$boundary_status" -ne 0 ]; then
            echo "error: the post-ipc boundary did not pass (status $boundary_status)" >&2
            printf '%s\n' "$boundary_out" >&2
            exit 1
        fi
        if ! grep -qE -- \
            '^reset_walk: boundary=post-ipc premise=0x020CAD78 resume=0x020CAD7C reached=[0-9]+ handshake=not-crossed ipc-store=not-performed image=[0-9a-f]{40} host-only$' \
            <<<"$boundary_out"; then
            echo "error: the boundary did not name its premise and resume point" >&2
            printf '%s\n' "$boundary_out" >&2
            exit 1
        fi
        if ! grep -qE -- \
            '^reset_walk: boundary executed=[0-9]+ next=bus fault_pc=0x020CADA4 addr=0x04000180 width=2 write=0 device=IPCSYNC handshake=not-crossed host-only$' \
            <<<"$boundary_out"; then
            echo "error: the boundary did not reach the IPCSYNC read" >&2
            printf '%s\n' "$boundary_out" >&2
            exit 1
        fi
        if ! grep -qxF -- \
            "reset_walk: boundary result=PASS end=ipc device=IPCSYNC addr=0x04000180 handshake=not-crossed host-only" \
            <<<"$boundary_out"; then
            echo "error: the boundary verdict is not the named one" >&2
            printf '%s\n' "$boundary_out" >&2
            exit 1
        fi
        boundary_second="$(./build/host/reset_walk --arm9 "$image" \
            --itcm "$itcm_slice" --resume-ipc 2>/dev/null)"
        boundary_second="${boundary_second//$'\r'/}"
        if [ "$boundary_out" != "$boundary_second" ]; then
            echo "error: two boundary runs printed different text" >&2
            exit 1
        fi
        # The boundary must never describe itself as the handshake happening.
        if grep -qE -- 'handshake=crossed|ipc-store=performed' <<<"$boundary_out"; then
            echo "error: the boundary claimed the handshake was crossed" >&2
            exit 1
        fi
        boundary_executed="$(grep -oE 'boundary executed=[0-9]+' <<<"$boundary_out" | head -n 1)"
        echo "reset-walk: boundary=post-ipc (${boundary_executed#boundary })"
    fi

    # The negative control that keeps the line above from being vacuous: the
    # same walker, a synthetic store to a *different* I/O address (TIMER1 at
    # 0x04000104), must still end UNEXPECTED and must never print stop=ipc.
    # Without this, "the IPC end passes" could be satisfied by any bus fault.
    capture ./build/host/reset_walk --fixture-io
    if [ "$cap_status" -ne 1 ]; then
        echo "error: the fixture-io control exited $cap_status, expected 1" >&2
        printf '%s\n' "$cap_out" >&2
        exit 1
    fi
    if ! grep -qxF -- \
        "reset_walk: result=UNEXPECTED executed=19 next=bus fault_pc=0x0200084C reason=no-named-refusal" \
        <<<"$cap_out"; then
        echo "error: the fixture-io control did not stay an unnamed refusal" >&2
        printf '%s\n' "$cap_out" >&2
        exit 1
    fi
    if grep -q -- 'stop=ipc' <<<"$cap_out"; then
        echo "error: the fixture-io control claimed the IPC end" >&2
        exit 1
    fi
    if ! grep -qxF -- \
        "reset_walk: io refused addr=0x04000104 register=unmodeled modeled=DISPCNT,VCOUNT,TIMER0,IME,IE,IF,DISPCNTSUB host-only" \
        <<<"$cap_out"; then
        echo "error: the fixture-io control did not name TIMER1 as unnamed" >&2
        exit 1
    fi
    echo "reset-walk: ipc-end=negative-control-refused"
else
    echo "reset-walk: real-image skipped (DQIX_ARM9_BIN unset)"
    echo "reset-walk: ipc-end skipped (DQIX_ARM9_BIN unset)"
fi

echo "reset-walk: result=PASS"
