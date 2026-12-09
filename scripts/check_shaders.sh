#!/usr/bin/env bash
# Gate for compiled shader output tables (CTR-369).
#
# A PICA200 output component that the DVLE output table configures must be
# written exactly once by the program. tools/dump_shbin.py reads the compiled
# SHBIN table and compares its mask with the components the .pica source writes.
# This gate fails the build on any mismatch, so the class of fault that stalled
# the project shader cannot come back silently.
#
#   bash scripts/check_shaders.sh [BUILD_DIR]
#
# BUILD_DIR defaults to build/gpulab and must hold the four compiled .shbin
# files the lab build produces.
set -u

root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build/gpulab}

# Pick an interpreter that actually runs. The Windows Store "python" alias
# exists but fails, so each candidate is executed before it is trusted.
PY=""
for candidate in "${PYTHON:-}" python3 py "py -3" python; do
    [ -n "$candidate" ] || continue
    if $candidate -c 'import sys' >/dev/null 2>&1; then
        PY=$candidate
        break
    fi
done
if [ -z "$PY" ]; then
    echo "shader-check: no working python interpreter (set PYTHON)"
    exit 2
fi

pairs=(
    "$build/model.shbin:$root/src/ctr/shaders/model.v.pica"
    "$build/example.shbin:$root/src/gpulab/shaders/example.v.pica"
    "$build/single.shbin:$root/src/gpulab/shaders/single.v.pica"
    "$build/textured.shbin:$root/src/gpulab/shaders/textured.v.pica"
)

status=0
checked=0
for pair in "${pairs[@]}"; do
    bin=${pair%%:*}
    pica=${pair#*:}
    name=$(basename "$bin" .shbin)
    if [ ! -f "$bin" ]; then
        echo "shader-check: $name missing ($bin)"
        status=1
        continue
    fi
    if ! $PY "$root/tools/dump_shbin.py" "$bin" --pica "$pica"; then
        status=1
    fi
    checked=$((checked + 1))
done

if [ "$status" -ne 0 ]; then
    echo "shader-check: result=FAIL shaders=$checked"
else
    echo "shader-check: result=PASS shaders=$checked"
fi
exit "$status"
