#!/usr/bin/env bash
# CTR-384: one memory for the ARM7 mask word, tested in both directions.
#
# The service wrote 0x027FFF8C into a buffer of its own and the guest read a
# copy beside its own memory. This test fails if the two ever separate again:
# a store through the service must be visible to the guest load, and a guest
# store must be what the service reads back.
set -euo pipefail
cd "$(dirname "$0")/.."

ARM9=${DQIX_ARM9_BIN:-build/tmp/extract-usa/arm9/arm9.bin}
BIN=build/m2_diff/diff

[ -f "$ARM9" ] || { echo "skip: no ARM9 image at $ARM9" >&2; exit 2; }
[ -x "$BIN" ] || { echo "skip: build the harness first ($BIN)" >&2; exit 2; }

"$BIN" "$ARM9" --mask-test | tee build/tmp/mask-test.txt
printf 'mask-test: %s\n' "$(grep -c ' PASS$' build/tmp/mask-test.txt) of 2 directions PASS"
