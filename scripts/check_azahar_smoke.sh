#!/bin/sh
# Tier-3 emulator smoke (TEST_MATRIX tier 3): boot a .3dsx in Azahar and assert
# the CTR-047 digest the host twin prints.
#
#   sh scripts/check_azahar_smoke.sh
#   sh scripts/check_azahar_smoke.sh --artifact dist/dqix3ds.3dsx   # negative control
#   sh scripts/check_azahar_smoke.sh --scenario start-abort   # START mid-benchmark
#   sh scripts/check_azahar_smoke.sh --scenario touch         # CTR-061 crosshair
#   AZAHAR_BIN=/path/to/azahar sh scripts/check_azahar_smoke.sh
#
# The touch scenario asserts the CTR-061 calibration, so an artifact built
# before it (the 2026-12-02 dqix3ds-smoke.3dsx, sha 35282118…) is rejected by
# touch-1/touch-3 on purpose.
#
# This is `verified-emulator` evidence only. Azahar paces frames itself and its
# RPC server cannot report ARM11 cost, so no frame number from a run here may
# be cited as a result: tools/azahar/smoke.py refuses --timings outright.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)

# Same interpreter preference as Makefile.host: the Windows Store `python3`
# alias can fail while bootstrapping, and MSYS2's Python is stable here.
if [ -n "${PYTHON:-}" ]; then
    :
elif [ -x /c/msys64/ucrt64/bin/python.exe ]; then
    PYTHON=/c/msys64/ucrt64/bin/python.exe
elif command -v python3 >/dev/null 2>&1; then
    PYTHON=python3
else
    PYTHON=python
fi

exec "$PYTHON" "$ROOT/tools/azahar/smoke.py" --root "$ROOT" "$@"
