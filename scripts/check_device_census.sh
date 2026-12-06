#!/usr/bin/env bash
# Gate for the post-IPC device census (CTR-161).
#
#   bash scripts/check_device_census.sh [--arm9 PATH]
#
# `tools/ctr016/device_census.py` asks, of every function in the closure rooted
# at the post-IPC boundary, whether its code *names* a DS device address. The
# answer is a **lower bound**: only PC-relative literals and mov/movw/ADR
# immediates are seen, so `clean` never means "runs without a device". The
# tool prints that limit itself and this gate requires the line to be there.
#
#   * the synthetic three-function fixture always runs (no image needed) and
#     must report one modeled and one named-refused device, one clean function,
#     the limit line and result=PASS;
#   * two fixture runs must print identical text;
#   * with `--arm9 PATH` (or DQIX_ARM9_BIN) the real closure is censused: 491
#     functions, the two IPC registers named as refused, and the same limit.
#
# No game byte, string or instruction word is printed by the tool; the image is
# the owner's local file and is never committed. Without it the real-image part
# prints a named skip instead of passing silently.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

export PATH="/c/msys64/ucrt64/bin:/c/msys64/usr/bin:$PATH"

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

tool="python tools/ctr016/device_census.py"

# Capture, stripping the CR a native Windows Python may append.
run() {
    set +e
    out="$("$@" 2>&1)"
    status=$?
    set -e
    out="${out//$'\r'/}"
    printf '%s\n' "$out"
    return 0
}

fixture_out="$(run $tool --fixture)"
fixture_status=$?
if [ "$fixture_status" -ne 0 ]; then
    echo "error: the fixture census exited $fixture_status" >&2
    printf '%s\n' "$fixture_out" >&2
    exit 1
fi
for line in \
    "device-census: image=synthetic functions=3 touching=2 clean=1 distinct-devices=2" \
    "device-census: function=0x02000000 name=fixture_ipc_literal at=0x02000000 device=0x04000180 named-refused=IPCSYNC" \
    "device-census: function=0x02000020 name=fixture_dispcnt_mov at=0x02000020 device=0x04000000 modeled=DISPCNT" \
    "device-census: limit=pc-relative-literals-only runtime-computed-addresses-not-seen" \
    "device-census: result=PASS"; do
    if ! grep -qxF -- "$line" <<<"$fixture_out"; then
        echo "error: the fixture census did not print: $line" >&2
        printf '%s\n' "$fixture_out" >&2
        exit 1
    fi
done
# A clean function must never be reported as a device.
if grep -qE '^device-census: function=0x02000010 ' <<<"$fixture_out"; then
    echo "error: the clean fixture function was reported as touching a device" >&2
    exit 1
fi

fixture_second="$(run $tool --fixture)"
if [ "$fixture_out" != "$fixture_second" ]; then
    echo "error: two fixture censuses printed different text" >&2
    exit 1
fi
echo "device-census: fixture=PASS"

if [ -z "$image" ]; then
    echo "device-census: real-image skipped (no --arm9 and DQIX_ARM9_BIN unset)"
    echo "device-census: result=PASS"
    exit 0
fi
if [ ! -f "$image" ]; then
    echo "error: no such image: $image" >&2
    exit 1
fi

real_out="$(run $tool --arm9 "$image")"
real_status=$?
if [ "$real_status" -ne 0 ]; then
    echo "error: the real-image census exited $real_status" >&2
    printf '%s\n' "$real_out" >&2
    exit 1
fi
if ! grep -qE -- \
    '^device-census: image=[0-9a-f]{40} functions=[0-9]+ touching=[0-9]+ clean=[0-9]+ distinct-devices=[0-9]+$' \
    <<<"$real_out"; then
    echo "error: the real-image census summary is malformed" >&2
    printf '%s\n' "$real_out" >&2
    exit 1
fi
summary="$(grep -E '^device-census: image=[0-9a-f]{40} ' <<<"$real_out")"
functions="$(sed -E 's/.* functions=([0-9]+) .*/\1/' <<<"$summary")"
touching="$(sed -E 's/.* touching=([0-9]+) .*/\1/' <<<"$summary")"
clean="$(sed -E 's/.* clean=([0-9]+) .*/\1/' <<<"$summary")"
# Functions outside the one image this run can decode are counted, not
# guessed, so they are neither touching nor clean.
skipped="$(grep -cE '^device-census: skipped=outside-image' <<<"$real_out" || true)"
if [ "$functions" -ne $((touching + clean + skipped)) ]; then
    echo "error: touching+clean+skipped does not equal functions ($touching+$clean+$skipped != $functions)" >&2
    exit 1
fi
# The two registers the post-IPC path itself uses are named, and named as
# refused: they are devices this model deliberately does not answer.
if ! grep -qE -- '^device-census: device=0x04000180 named-refused=IPCSYNC functions=[0-9]+$' <<<"$real_out"; then
    echo "error: the census did not name IPCSYNC as a refused device" >&2
    printf '%s\n' "$real_out" >&2
    exit 1
fi
if ! grep -qE -- '^device-census: device=0x04000184 named-refused=IPCFIFOCNT functions=[0-9]+$' <<<"$real_out"; then
    echo "error: the census did not name IPCFIFOCNT as a refused device" >&2
    printf '%s\n' "$real_out" >&2
    exit 1
fi
if ! grep -qxF -- \
    "device-census: limit=pc-relative-literals-only runtime-computed-addresses-not-seen" \
    <<<"$real_out"; then
    echo "error: the real-image census did not state its limit" >&2
    exit 1
fi

real_second="$(run $tool --arm9 "$image")"
if [ "$real_out" != "$real_second" ]; then
    echo "error: two real-image censuses printed different text" >&2
    exit 1
fi
echo "device-census: real-image=PASS (functions=$functions touching=$touching clean=$clean)"
echo "device-census: result=PASS"
