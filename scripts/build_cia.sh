#!/bin/sh
# Build dist/dqix3ds.cia from the linked ELF.
#
# Works on Linux, macOS and Windows devkitPro/MSYS2. Requires DEVKITPRO and
# DEVKITARM (devkitPro's MSYS2 shell sets both), smdhtool from devkitPro tools,
# and makerom (scripts/fetch_makerom.sh installs the right OS release).
# No banner is embedded (TASKS CTR-029).
#
# Usage: scripts/build_cia.sh
set -eu

# Optional first argument: package a differently named target, e.g.
#   scripts/build_cia.sh dqix3ds-smoke
TARGET_NAME=${1:-dqix3ds}

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

# Find devkitPro the same way the Makefile does: a plain Git Bash window has
# no DEVKITPRO/DEVKITARM (or a stale one) while devkitPro is installed at
# /c/devkitPro, and smdhtool comes from $(DEVKITPRO)/tools/bin.
if [ ! -f "${DEVKITPRO:-}/devkitARM/3ds_rules" ] && [ -f /c/devkitPro/devkitARM/3ds_rules ]; then
    DEVKITPRO=/c/devkitPro
fi
if [ ! -f "${DEVKITARM:-}/3ds_rules" ] && [ -n "${DEVKITPRO:-}" ] && [ -f "$DEVKITPRO/devkitARM/3ds_rules" ]; then
    DEVKITARM=$DEVKITPRO/devkitARM
fi
: "${DEVKITPRO:?set DEVKITPRO (devkitPro shell) }"
: "${DEVKITARM:?set DEVKITARM}"
PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
export PATH

# FBI's QR install fetches a URL, so the QR points at the hosted package.
# Override the base URL if the install page moves.
INSTALL_URL=${INSTALL_URL:-https://dqix-3ds-test-install-80nx6c-preview.freebuff.site}

# Windows devkitPro ships makerom.exe; allow an explicit override either way.
MAKEROM=${MAKEROM:-$HOME/tools/makerom/makerom}
if [ ! -x "$MAKEROM" ] && [ -x "$MAKEROM.exe" ]; then
    MAKEROM="$MAKEROM.exe"
fi
[ -x "$MAKEROM" ] || {
    echo "makerom not found at $MAKEROM; run scripts/fetch_makerom.sh" >&2
    exit 1
}

PYTHON=${PYTHON:-python3}
command -v "$PYTHON" >/dev/null 2>&1 || PYTHON=python

cd "$ROOT"
[ -f "$TARGET_NAME.elf" ] || {
    if [ "$TARGET_NAME" = dqix3ds ]; then
        make -j2
    else
        echo "missing $TARGET_NAME.elf; build it before packaging" >&2
        exit 1
    fi
}

if [ "$TARGET_NAME" = dqix3ds ]; then
    DESCRIPTION="Native Dragon Quest IX port - M1 platform test"
else
    DESCRIPTION="Native Dragon Quest IX port - M2 target smoke"
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT INT TERM

"$PYTHON" packaging/make_icon.py "$work/icon.png"
smdhtool --create "DQIX-3DS" \
    "$DESCRIPTION" \
    "DQIX-3DS project" "$work/icon.png" "$work/dqix3ds.smdh"

# makerom signs the ticket and the TMD with a freshly generated RSA key on
# every run (its generator is seeded from the wall clock), so two builds of
# the same inputs never match. scripts/normalize_cia.py zeroes those
# signature fields; build twice a second apart and publish only when both
# builds normalize to the same bytes, so a makerom change that moves a
# field fails here instead of shipping a package that changes every run.
build_cia() {
    "$MAKEROM" -f cia -target t -exefslogo \
        -elf "$ROOT/$TARGET_NAME.elf" \
        -icon "$work/dqix3ds.smdh" \
        -rsf "$ROOT/packaging/dqix3ds.rsf" \
        -o "$1"
    "$PYTHON" "$ROOT/scripts/normalize_cia.py" "$1"
}

mkdir -p "$ROOT/dist"
build_cia "$work/first.cia"
sleep 1  # the second build must take its key seed from another second
build_cia "$work/second.cia"
if ! cmp -s "$work/first.cia" "$work/second.cia"; then
    echo "two builds don't normalize to the same bytes; update" >&2
    echo "scripts/normalize_cia.py for this makerom" >&2
    exit 1
fi
cp "$work/first.cia" "$ROOT/dist/$TARGET_NAME.cia"

# The M1 target keeps dist/ self-contained and refreshes the published hashes.
# Any other target is a standalone file: it must never overwrite the tracked M1
# artifacts or the preview-site copies.
if [ "$TARGET_NAME" = dqix3ds ]; then
    cp "$ROOT/dqix3ds.3dsx" "$ROOT/dist/dqix3ds.3dsx"
    if command -v sha256sum >/dev/null 2>&1; then
        ( cd "$ROOT/dist" && sha256sum dqix3ds.3dsx dqix3ds.cia > SHA256SUMS )
    else
        ( cd "$ROOT/dist" && shasum -a 256 dqix3ds.3dsx dqix3ds.cia > SHA256SUMS )
    fi
    if [ -d "$ROOT/site/public" ] && [ -f "$ROOT/dist/dqix3ds.3dsx" ]; then
        cp "$ROOT/dist/dqix3ds.cia" "$ROOT/site/public/dqix3ds.cia"
        cp "$ROOT/dist/dqix3ds.3dsx" "$ROOT/site/public/dqix3ds.3dsx"
    fi

    # The QR belongs to the package: dist/qr-install.png points at the hosted
    # CIA so FBI can scan it.
    if "$PYTHON" -c 'import segno' >/dev/null 2>&1; then
        "$PYTHON" "$ROOT/scripts/make_qr.py" \
            "$INSTALL_URL/dqix3ds.cia" "$ROOT/dist/qr-install.png"
        if [ -d "$ROOT/site/public" ]; then
            cp "$ROOT/dist/qr-install.png" "$ROOT/site/public/qr-install.png"
        fi
    else
        echo "note: segno is missing; the QR was not regenerated:" >&2
        echo "      python3 -m pip install segno" >&2
    fi
    echo "built:"
    cat "$ROOT/dist/SHA256SUMS"
else
    echo "built: $ROOT/dist/$TARGET_NAME.cia"
fi
