#!/bin/sh
# Fetch the pinned makerom release used to build dist/dqix3ds.cia.
#
# makerom is a build tool, not part of the shipped app. The release asset is
# pinned by sha256 so a changed binary cannot slip in silently.
#
# Usage: scripts/fetch_makerom.sh [dest-dir]   (default $HOME/tools/makerom)
set -eu

DEST=${1:-$HOME/tools/makerom}
VERSION=0.19.0
ASSET=makerom-v${VERSION}-ubuntu_x86_64.zip
SHA256=287b809dec064e0ad597e3d272c49ecb7eed41693d5ee6fef9d8a8aa24c2497e
URL="https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v${VERSION}/${ASSET}"

if [ -x "$DEST/makerom" ]; then
    echo "makerom already present: $DEST/makerom"
    exit 0
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM
echo "fetching makerom ${VERSION}"
curl -fsSL -o "$tmp/$ASSET" "$URL"
echo "$SHA256  $tmp/$ASSET" | sha256sum -c -
mkdir -p "$DEST"
unzip -q -o "$tmp/$ASSET" -d "$DEST"
chmod +x "$DEST/makerom"
"$DEST/makerom" -help >/dev/null 2>&1 || true
echo "installed $DEST/makerom"
