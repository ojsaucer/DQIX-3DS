#!/bin/sh
# Fetch the pinned makerom release used to build dist/dqix3ds.cia.
#
# makerom is a build tool, not part of the shipped app. Each OS asset is pinned
# by sha256 so a changed binary cannot slip in silently.
#
# Usage: scripts/fetch_makerom.sh [dest-dir]   (default $HOME/tools/makerom)
set -eu

DEST=${1:-$HOME/tools/makerom}
VERSION=0.19.0

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        ASSET=makerom-v${VERSION}-win_x86_64.zip
        SHA256=88df4455e60556374e202d507f54ee03fac7493ec9554ab853157524b6d69db0
        BIN=makerom.exe
        ;;
    Darwin)
        if [ "$(uname -m)" = "arm64" ]; then
            ASSET=makerom-v${VERSION}-macos_arm64.zip
            SHA256=ea222647bf362d1aa0d8b7570dc65e7968ce6b3d7b103e9cc815a99698d930e0
        else
            ASSET=makerom-v${VERSION}-macos_x86_64.zip
            SHA256=a52563e5549cd2dd84e9b8d1cb0d1fdf15ea9bd0f6241e2e178fe4e4bf3a9277
        fi
        BIN=makerom
        ;;
    Linux)
        ASSET=makerom-v${VERSION}-ubuntu_x86_64.zip
        SHA256=287b809dec064e0ad597e3d272c49ecb7eed41693d5ee6fef9d8a8aa24c2497e
        BIN=makerom
        ;;
    *)
        echo "unsupported OS: $(uname -s); fetch makerom manually from Project_CTR" >&2
        exit 1
        ;;
esac

if [ -x "$DEST/$BIN" ]; then
    echo "makerom already present: $DEST/$BIN"
    exit 0
fi

check_sha() {
    if command -v sha256sum >/dev/null 2>&1; then
        echo "$1  $2" | sha256sum -c -
    else
        echo "$1  $2" | shasum -a 256 -c -
    fi
}

URL="https://github.com/3DSGuy/Project_CTR/releases/download/makerom-v${VERSION}/${ASSET}"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

echo "fetching makerom ${VERSION} (${ASSET})"
curl -fsSL -o "$tmp/$ASSET" "$URL"
check_sha "$SHA256" "$tmp/$ASSET"
mkdir -p "$DEST"
unzip -q -o "$tmp/$ASSET" -d "$DEST"
chmod +x "$DEST/$BIN" 2>/dev/null || true
echo "installed $DEST/$BIN"
