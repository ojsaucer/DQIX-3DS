#!/bin/sh
# Build the home-menu banner (build/banner.bnr) for the .cia.
#
# A .cia shows a banner from its ExeFS "banner" file; the SMDH has no banner
# field, so this is the only place the banner image can go. The image is
# `packaging/icon/banner.png` (256x128) with a one-second silent tune, because
# a homebrew banner must carry audio and shipping game music here would be
# neither ours nor licensed.
#
# bannertool is not part of devkitPro. Set BANNERTOOL to its path, or put it on
# PATH, or keep it at ~/tools/bannertool/bannertool(.exe). When it is missing
# this script exits 1 and prints where it looked; the .cia build then continues
# without a banner instead of silently shipping a stale one.
#
# Usage: scripts/make_banner.sh [output.bnr]
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
OUT=${1:-$ROOT/build/banner.bnr}

IMAGE=$ROOT/packaging/icon/banner.png
AUDIO=$ROOT/packaging/icon/banner-silence.wav
[ -f "$IMAGE" ] || { echo "error: missing $IMAGE" >&2; exit 1; }
[ -f "$AUDIO" ] || { echo "error: missing $AUDIO" >&2; exit 1; }

if [ -z "${BANNERTOOL:-}" ]; then
    for candidate in bannertool bannertool.exe \
        "$HOME/tools/bannertool/bannertool" \
        "$HOME/tools/bannertool/bannertool.exe"; do
        if command -v "$candidate" >/dev/null 2>&1; then
            BANNERTOOL=$candidate
            break
        fi
    done
fi
if [ -z "${BANNERTOOL:-}" ] && [ -n "${USERPROFILE:-}" ]; then
    for candidate in "$(printf '%s' "$USERPROFILE" | tr '\\' '/')/tools/bannertool/bannertool.exe" \
                     /c/Users/*/tools/bannertool/bannertool.exe; do
        if [ -x "$candidate" ]; then
            BANNERTOOL=$candidate
            break
        fi
    done
fi
if [ -z "${BANNERTOOL:-}" ] || ! command -v "$BANNERTOOL" >/dev/null 2>&1; then
    echo "error: bannertool not found; set BANNERTOOL to its path" >&2
    exit 1
fi

mkdir -p "$(dirname -- "$OUT")"
"$BANNERTOOL" makebanner -i "$IMAGE" -a "$AUDIO" -o "$OUT"
ls -l "$OUT"
