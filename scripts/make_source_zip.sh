#!/bin/sh
# Build dist/dqix3ds-source.zip from the working tree.
#
# Uses tracked files plus untracked files that are not git-ignored, so a tool
# added in the same change cannot be left out of the archive. dist/ itself is
# excluded (the archive lives there).
#
# Usage: scripts/make_source_zip.sh [output.zip]
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
OUT=${1:-$ROOT/dist/dqix3ds-source.zip}

cd "$ROOT"
mkdir -p "$(dirname "$OUT")"
list=$(mktemp)
trap 'rm -f "$list" "$OUT.tmp"' EXIT INT TERM

git ls-files --cached --others --exclude-standard \
    | grep -vE '^dist/' \
    | grep -vE '\.(nds|cia|3dsx|zip)$' > "$list"

# Build beside the target, then move, so a failed run never leaves a half zip.
rm -f "$OUT.tmp"
zip -q -X -@ "$OUT.tmp" < "$list"
mv "$OUT.tmp" "$OUT"

echo "wrote $OUT"
if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$OUT"
else
    shasum -a 256 "$OUT"
fi
