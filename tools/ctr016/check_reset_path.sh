#!/usr/bin/env bash
# CTR-050 reset-path replay gate.
#
# Regenerates the reset bank from tools/ctr016/arm9_reset_seeds.json and runs
# the exact-size boundary gate over the crt0 at 0x02000800, stopping at the
# first target outside the bank. Both sides therefore end at the same guest PC
# and the comparison covers the whole reset path. Without --stop the generated
# side would report a dispatch miss at that target while the interpreter runs
# on through game init.
#
# Usage:
#   DQIX_ARM9_BIN=/path/to/arm9.bin tools/ctr016/check_reset_path.sh [options]
#
# Options are passed through to check_exact_size_boundary.sh (e.g. --keep).
# Environment: DQIX_ARM9_BIN (required), PYTHON (optional).
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SEEDS="$REPO_ROOT/tools/ctr016/arm9_reset_seeds.json"
CONFIG="$REPO_ROOT/build/ctr016-reset/arm9_reset.toml"
ENTRY=0x02000800
# The first call outside the bank. The run now executes __sinit_020e5920,
# `_fadd` (which returns on this path; its out-of-symbol `bmi 0x0200CAB0`
# branch is not taken), func_02012200 and its func_02099898 call, and stops
# at func_02012200's second call.
STOP=0x0200F3A4

if [ -z "${PYTHON:-}" ]; then
    if command -v python3 >/dev/null 2>&1; then
        PYTHON=python3
    elif [ -x /c/msys64/ucrt64/bin/python.exe ]; then
        PYTHON=/c/msys64/ucrt64/bin/python.exe
    else
        printf 'error: no Python 3 (set PYTHON)\n' >&2
        exit 1
    fi
fi

mkdir -p "$(dirname "$CONFIG")"
"$PYTHON" "$REPO_ROOT/tools/ctr016/gen_wide_bank.py" \
    --seeds "$SEEDS" --entry "$ENTRY" --out "$CONFIG"

EXPECTED_FUNCTIONS=$(
    "$PYTHON" - "$SEEDS" <<'EOF'
import json, sys
with open(sys.argv[1]) as f:
    print(len(json.load(f)["functions"]))
EOF
)

exec bash "$REPO_ROOT/tools/ctr016/check_exact_size_boundary.sh" \
    --config "$CONFIG" \
    --expected-functions "$EXPECTED_FUNCTIONS" \
    --no-32 \
    --start "$ENTRY" \
    --stop "$STOP" \
    "$@"
