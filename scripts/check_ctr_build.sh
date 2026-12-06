#!/usr/bin/env bash
# Build gate for the CTR application (M2-127).
#
#   bash scripts/check_ctr_build.sh
#
# Builds the app with the official toolchain (devkitARM) and checks the
# artifacts that build produced: both exist and are newer than the build start,
# the ELF is ARMv6K / VFPv2 / hard-float, nothing undefined is a strong
# symbol, the reset-entry wiring is linked, and both artifacts are ignored by
# git so they cannot be committed. `dist/` is not touched: `dist/dqix3ds.3dsx`
# is an intentional tracked release artifact.
#
# This is build evidence only: a linked build is `implemented-unverified`, not
# hardware evidence, and the app is not run here.
set -euo pipefail
cd "$(dirname "$0")/.."

ELF=dqix3ds.elf
APP=dqix3ds.3dsx

# The Makefile falls back to C:/devkitPro, but the gate names the skip itself
# so a host without the toolchain reports it instead of failing the build.
DEVKITARM_DIR="${DEVKITARM:-}"
if [ -z "$DEVKITARM_DIR" ] || [ ! -f "$DEVKITARM_DIR/3ds_rules" ]; then
    DEVKITARM_DIR=""
    for candidate in /c/devkitPro/devkitARM C:/devkitPro/devkitARM; do
        if [ -f "$candidate/3ds_rules" ]; then
            DEVKITARM_DIR="$candidate"
            break
        fi
    done
fi
if [ -z "$DEVKITARM_DIR" ]; then
    echo "skipped: no-devkitARM (set DEVKITARM or install devkitPro; see TOOLCHAIN.lock)"
    echo "ctr-build: skipped"
    exit 0
fi

PREFIX="$DEVKITARM_DIR/bin"
READELF="$PREFIX/arm-none-eabi-readelf"
NM="$PREFIX/arm-none-eabi-nm"
for tool in "$READELF" "$NM"; do
    if [ ! -x "$tool" ]; then
        echo "error: tool-missing ($tool)" >&2
        exit 2
    fi
done

# A stale artifact must not read as this build's output, so the previous files
# are removed before the build and the new mtimes are checked afterwards.
rm -f "$ELF" "$APP"
START="$(date +%s)"
echo "== build (devkitARM at $DEVKITARM_DIR) =="
make -j8

for artifact in "$ELF" "$APP"; do
    if [ ! -s "$artifact" ]; then
        echo "error: artifact-missing ($artifact)" >&2
        exit 2
    fi
    mtime="$(stat -c %Y "$artifact")"
    if [ "$mtime" -lt "$START" ]; then
        echo "error: stale-artifact ($artifact is older than the build)" >&2
        exit 2
    fi
    echo "artifact $artifact  $(stat -c %s "$artifact") bytes  mtime $mtime"
done

echo "== ELF attributes =="
attributes="$("$READELF" -A "$ELF")"
echo "$attributes" | grep -E "Tag_CPU_arch|Tag_FP_arch|Tag_ABI_VFP_args"
echo "$attributes" | grep -q "Tag_CPU_arch: v6K" || {
    echo "error: not-v6k" >&2
    exit 1
}
echo "$attributes" | grep -q "Tag_FP_arch: VFPv2" || {
    echo "error: not-vfpv2" >&2
    exit 1
}
echo "$attributes" | grep -q "Tag_ABI_VFP_args: VFP registers" || {
    echo "error: not-hard-float" >&2
    exit 1
}
"$READELF" -h "$ELF" | grep -q "Machine:.*ARM" || {
    echo "error: not-arm" >&2
    exit 1
}

echo "== undefined symbols =="
strong=0
weak=0
# `nm -u` prints "<kind> <name>"; a weak kind (w/W/v) is allowed and named,
# anything else would be a link defect. A `nm` failure is a named failure.
if ! undefined="$("$NM" -u "$ELF" 2>&1)"; then
    echo "error: nm-failed ($undefined)" >&2
    exit 2
fi
while read -r kind symbol; do
    [ -n "${kind:-}" ] || continue
    case "$kind" in
    w | W | v)
        weak=$((weak + 1))
        echo "   weak undefined: $symbol"
        ;;
    *)
        strong=$((strong + 1))
        echo "error: undefined-strong ($symbol)" >&2
        ;;
    esac
done <<EOF
$undefined
EOF
if [ "$strong" -ne 0 ]; then
    exit 1
fi
echo "   $weak weak, 0 strong"

echo "== boot wiring =="
if ! "$NM" "$ELF" | grep -q " T dq_game_runtime_enter_interpreted"; then
    echo "error: reset-entry-not-linked" >&2
    exit 1
fi
echo "   dq_game_runtime_enter_interpreted linked"

echo "== artifacts are not committable =="
if ! command -v git >/dev/null 2>&1; then
    echo "   skipped: no-git (cannot check the ignore rules)"
else
    for artifact in "$ELF" "$APP"; do
        if ! git check-ignore -q "$artifact"; then
            echo "error: artifact-not-ignored ($artifact can be committed)" >&2
            exit 1
        fi
    done
    echo "   both artifacts are git-ignored"
fi

echo "ctr-build: PASS"
