#!/usr/bin/env bash
# Toolchain bootstrap.
#
# Two distinct tools are involved:
#
# 1. Official devkitARM + libctru + citro3d + 3ds-tools
#    Required to LINK the .3dsx/.cia. Install from devkitPro:
#      https://devkitpro.org/wiki/Getting_Started
#      (Linux: pacman -S devkitARM 3ds-dev, or the devkitpro/devkitarm image)
#    Then: export DEVKITPRO=/opt/devkitpro DEVKITARM=$DEVKITPRO/devkitARM
#    Pinned versions live in TOOLCHAIN.lock.
#
# 2. A plain ARM EABI GCC (xpack build), used only to compile the code for
#    ARMv6K, audit the emitted instructions and validate libctru header usage
#    when devkitARM is unavailable. It cannot link a 3DS executable.
#
# This script installs (2) into $HOME/toolchains. It deliberately refuses to
# fetch the official devkitPro packages from mirrors: provenance matters for a
# compiler that produces the shipped binary.
set -euo pipefail

VERSION="15.2.1-1.1"
SHA256_PLACEHOLDER="da6a49ad4003944b823c6c93702a8787c922ab34bd7e918ec0eaf6933a9b1ff6"
URL="https://github.com/xpack-dev-tools/arm-none-eabi-gcc-xpack/releases/download/v${VERSION}/xpack-arm-none-eabi-gcc-${VERSION}-linux-x64.tar.gz"
DEST="${HOME}/toolchains"

if command -v arm-none-eabi-gcc >/dev/null 2>&1 && [ -z "${FORCE_XPACK:-}" ]; then
    echo "arm-none-eabi-gcc already on PATH: $(command -v arm-none-eabi-gcc)"
    exit 0
fi

mkdir -p "$DEST"
archive="$DEST/xpack-arm-none-eabi-gcc-${VERSION}.tar.gz"

if [ ! -f "$archive" ]; then
    echo "downloading $URL"
    curl -fsSL -o "$archive" "$URL"
fi

actual="$(sha256sum "$archive" | cut -d' ' -f1)"
if [ "$SHA256_PLACEHOLDER" != "__SHA256__" ] && [ "$actual" != "$SHA256_PLACEHOLDER" ]; then
    echo "error: sha256 mismatch: $actual" >&2
    exit 1
fi

tar -xzf "$archive" -C "$DEST"
echo "installed $("$DEST"/xpack-arm-none-eabi-gcc-*/bin/arm-none-eabi-gcc --version | head -1)"
echo "add to PATH: export PATH=\"$DEST/xpack-arm-none-eabi-gcc-${VERSION}/bin:\$PATH\""
