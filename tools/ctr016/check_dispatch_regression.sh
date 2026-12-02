#!/usr/bin/env bash
# CTR-016 dispatch gate regression.
#
# Usage: check_dispatch_regression.sh HARNESS ARM9.bin
#
# The normal run must exit 0 with dispatch=PASS. The injected-miss run must
# exit nonzero, report misses=1, and report dispatch=FAIL. This catches the
# old behavior where a dispatch failure could still exit 0.
set -u

if [ "$#" -ne 2 ]; then
    echo "usage: $0 HARNESS ARM9.bin" >&2
    exit 2
fi

harness=$1
image=$2

normal=$("$harness" "$image" 2>&1)
status=$?
if [ "$status" -ne 0 ] || ! grep -q 'dispatch=PASS' <<<"$normal"; then
    echo "normal harness run failed (exit $status)" >&2
    printf '%s\n' "$normal" >&2
    exit 1
fi

injected=$("$harness" "$image" --inject-dispatch-miss 2>&1)
status=$?
if [ "$status" -eq 0 ]; then
    echo "injected dispatch miss incorrectly exited 0" >&2
    printf '%s\n' "$injected" >&2
    exit 1
fi
if ! grep -q 'dispatch=FAIL' <<<"$injected" ||
   ! grep -q 'misses=1' <<<"$injected"; then
    echo "injected dispatch miss did not report the expected failure" >&2
    printf '%s\n' "$injected" >&2
    exit 1
fi

echo "normal: dispatch=PASS"
echo "injected: exit $status, misses=1, dispatch=FAIL"
