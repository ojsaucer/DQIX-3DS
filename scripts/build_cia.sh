#!/bin/sh
# Build dist/dqix3ds.cia from the linked ELF.
#
# Requires the devkitARM tree (see scripts/fetch_image_toolchain.sh) and
# makerom (see scripts/fetch_makerom.sh), plus smdhtool from devkitPro tools.
# The ELF is rebuilt if missing. No banner is embedded: no maintained banner
# tool was available in this environment (TASKS CTR-029).
#
# Usage: scripts/build_cia.sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${DEVKITPRO:?set DEVKITPRO (see TOOLCHAIN.lock)}"
: "${DEVKITARM:?set DEVKITARM}"
PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
export PATH

MAKEROM=${MAKEROM:-$HOME/tools/makerom/makerom}
[ -x "$MAKEROM" ] || { echo "makerom not found at $MAKEROM; run scripts/fetch_makerom.sh" >&2; exit 1; }

cd "$ROOT"
[ -f dqix3ds.elf ] || make -j2

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT INT TERM

python3 packaging/make_icon.py
# make_icon.py writes /tmp/dqix3ds-icon.png; keep the tool's output local.
smdhtool --create "DQIX-3DS" \
    "Native Dragon Quest IX port - M1 platform test" \
    "DQIX-3DS project" /tmp/dqix3ds-icon.png "$work/dqix3ds.smdh"

"$MAKEROM" -f cia -target t -exefslogo \
    -elf "$ROOT/dqix3ds.elf" \
    -icon "$work/dqix3ds.smdh" \
    -rsf "$ROOT/packaging/dqix3ds.rsf" \
    -o "$ROOT/dist/dqix3ds.cia"

# Keep the deployable copy in step with dist/.
mkdir -p "$ROOT/site/public"
cp "$ROOT/dist/dqix3ds.cia" "$ROOT/site/public/dqix3ds.cia"
cp "$ROOT/dist/dqix3ds.3dsx" "$ROOT/site/public/dqix3ds.3dsx"
sha256sum "$ROOT/dist/dqix3ds.3dsx" "$ROOT/dist/dqix3ds.cia" > "$ROOT/dist/SHA256SUMS"
echo "built:"
cat "$ROOT/dist/SHA256SUMS"
