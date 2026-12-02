#!/usr/bin/env bash
# Build the CTR application with the official toolchain.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

: "${DEVKITPRO:=/opt/devkitpro}"
export DEVKITPRO
: "${DEVKITARM:=$DEVKITPRO/devkitARM}"
export DEVKITARM
export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"

for tool in arm-none-eabi-gcc 3dsxtool smdhtool; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "error: $tool not found. Install devkitARM + 3ds-dev (TOOLCHAIN.lock)." >&2
        exit 2
    fi
done

JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"
make -j"$JOBS"

for artefact in dqix3ds.3dsx dqix3ds.elf; do
    if [ -f "$artefact" ]; then
        echo "built $artefact ($(stat -c%s "$artefact") bytes)"
    else
        echo "error: $artefact missing" >&2
        exit 1
    fi
done

cat <<'EOF'

Install (homebrew launcher):
  copy dqix3ds.3dsx to sdmc:/3ds/dqix3ds/dqix3ds.3dsx
Report is written to sdmc:/3ds/dqix3ds/dqix3ds-report.json

Audio requires sdmc:/3ds/dspfirm.cdc (dump it from your own console once).
No game data is loaded by this M1 build.
EOF
