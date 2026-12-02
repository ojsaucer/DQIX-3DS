#!/bin/sh
# Export the official devkitPro 3DS toolchain from its container image.
#
# Why this exists: devkitPro's package hosts (pkg/downloads/apt.devkitpro.org)
# and ghcr.io return HTTP 403 from this environment, while Docker Hub is
# reachable. The image contains devkitARM, libctru and the 3ds tools, which is
# enough to build and link `dqix3ds.3dsx`.
#
# Usage: scripts/fetch_image_toolchain.sh [image] [dest]
#   image  default devkitpro/devkitarm:latest
#   dest   default $HOME/devkitpro  (contains devkitARM/, libctru/, tools/)
#
# Requires: curl, tar, and a host that can run the crane binary (linux x86_64
# in the pinned release below). Nothing is installed system-wide.
set -eu

IMAGE=${1:-devkitpro/devkitarm:latest}
DEST=${2:-$HOME/devkitpro}
CRANE_VERSION=0.22.1
# Digest of the image used for the M1 test build. Update deliberately.
EXPECTED_DIGEST=${EXPECTED_DIGEST:-sha256:15b79ce75822c289538d8153da5fa7aafe5e6adc32ad8a575a197beca0f0761b}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT INT TERM

if ! command -v crane >/dev/null 2>&1; then
    url="https://github.com/google/go-containerregistry/releases/download/v${CRANE_VERSION}/go-containerregistry_Linux_x86_64.tar.gz"
    echo "fetching crane ${CRANE_VERSION}"
    curl -fsSL -o "$work/crane.tar.gz" "$url"
    tar -xzf "$work/crane.tar.gz" -C "$work" crane
    PATH="$work:$PATH"
    export PATH
fi

digest=$(crane digest --platform linux/amd64 "$IMAGE")
echo "image digest: $digest"
if [ "$digest" != "$EXPECTED_DIGEST" ]; then
    echo "WARNING: expected $EXPECTED_DIGEST" >&2
    echo "The image changed. Build once, re-run the audit, then update this" >&2
    echo "script and TOOLCHAIN.lock deliberately (EXPECTED_DIGEST=... to override)." >&2
    [ "${ALLOW_DIGEST_CHANGE:-0}" = "1" ] || exit 1
fi

echo "exporting $IMAGE -> $DEST"
rm -rf "$DEST"
mkdir -p "$DEST"
crane export --platform linux/amd64 "$IMAGE" - | tar -x -C "$work" opt/devkitpro
mv "$work/opt/devkitpro/." "$DEST/"
rmdir "$work/opt/devkitpro" "$work/opt" 2>/dev/null || true

echo "done."
echo "  export DEVKITPRO=$DEST"
echo "  export DEVKITARM=$DEST/devkitARM"
echo "  export PATH=\$DEVKITARM/bin:\$DEVKITPRO/tools/bin:\$PATH"
echo "Then run: make"
