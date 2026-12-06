#!/usr/bin/env bash
# Build the normalizer bisect variants (diagnostic packages for OA-018).
#
# Resolved 2026-12-05: the published package is now the normalized two-step
# build (fixed content ID + title key), which installs (TASKS.md CTR-098).
# These variants remain a diagnostic tool only.
#
# The console installs makerom's raw package and refuses the fully normalized
# one, so some zeroed group is what AM checks. Each variant here zeroes only
# the groups named in its file name; installing them in the printed order
# finds the group with the fewest installs (see README.txt in the output).
#
# These packages are for the console only: they are not published, not in
# dist/SHA256SUMS, and not referenced by dist/update.json.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

if [ -n "${MAKEROM:-}" ]; then
    :
elif [ -x "$HOME/tools/makerom/makerom" ]; then
    MAKEROM="$HOME/tools/makerom/makerom"
else
    echo "makerom not found; run scripts/fetch_makerom.sh" >&2
    exit 1
fi

PYTHON=${PYTHON:-python3}
command -v "$PYTHON" >/dev/null 2>&1 || PYTHON=python
SMDHTOOL=${SMDHTOOL:-}
if [ -z "$SMDHTOOL" ]; then
    if command -v smdhtool >/dev/null 2>&1; then
        SMDHTOOL=smdhtool
    else
        SMDHTOOL=/c/devkitPro/tools/bin/smdhtool.exe
    fi
fi

[ -f dqix3ds.elf ] || { echo "missing dqix3ds.elf; run make first" >&2; exit 1; }

OUT="$ROOT/build/tmp/variants"
mkdir -p "$OUT"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT INT TERM

"$PYTHON" packaging/make_icon.py "$work/icon.png"
"$SMDHTOOL" --create "DQIX-3DS" \
    "Native Dragon Quest IX port - M1 platform test" \
    "DQIX-3DS project" "$work/icon.png" "$work/dqix3ds.smdh"

"$MAKEROM" -f cia -target t -exefslogo \
    -elf "$ROOT/dqix3ds.elf" \
    -icon "$work/dqix3ds.smdh" \
    -rsf "$ROOT/packaging/dqix3ds.rsf" \
    -o "$work/raw.cia"

variant() {
    local name="$1" groups="$2"
    cp "$work/raw.cia" "$OUT/$name.cia"
    "$PYTHON" "$ROOT/scripts/normalize_cia.py" --groups "$groups" \
        "$OUT/$name.cia"
    printf '%-22s %s\n' "$name.cia" "$groups"
}

{
    echo "Normalizer bisect variants (diagnostic only, not published)"
    echo
    echo "Install in this order and stop at the first AM refusal:"
    echo "  1. a-ticket-only.cia    ticket-sig + ticket-id zeroed"
    echo "  2. b-tmd-meta-only.cia  tmd-sig + tmd-records + meta zeroed"
    echo "  If (1) failed: install c-ticket-id-only.cia. A refusal there"
    echo "  names ticket-id; an install names ticket-sig."
    echo "  If (1) installed and (2) failed: install d-tmd-records-only.cia."
    echo "  A refusal there names tmd-records; an install names tmd-sig or meta,"
    echo "  so finish with e-tmd-sig-only.cia / f-meta-only.cia."
    echo
    echo "Every package is built from dqix3ds.elf and differs only in which"
    echo "volatile groups are zeroed; the raw package (g-raw.cia) is the"
    echo "control that is known to install."
} > "$OUT/README.txt"

variant a-ticket-only "ticket-sig,ticket-id"
variant b-tmd-meta-only "tmd-sig,tmd-records,meta"
variant c-ticket-id-only "ticket-id"
variant d-tmd-records-only "tmd-records"
variant e-tmd-sig-only "tmd-sig"
variant f-meta-only "meta"
# g-raw is the raw control: makerom's output, nothing zeroed.
cp "$work/raw.cia" "$OUT/g-raw.cia"
printf '%-22s %s\n' "g-raw.cia" "(nothing zeroed)"

( cd "$OUT" && sha256sum *.cia > SHA256SUMS )
echo
echo "wrote $OUT"
cat "$OUT/README.txt"
cat "$OUT/SHA256SUMS"
