#!/bin/sh
# M2-113 — verify the pinned melonDS oracle asset and run the host checks.
#
# The oracle itself is melonDS (GPL-3.0) as a SEPARATE process, never
# linked into our binary (ADR-013). This PC has cmake but no host C++
# compiler, so building it is a named refusal (`build`), not a silent stub.
#
# Usage:
#   scripts/m2_oracle.sh verify     check the pinned asset's SHA-256
#   scripts/m2_oracle.sh selftest   run the oracle host tests
#   scripts/m2_oracle.sh build      build build/tmp/nds_oracle.exe
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

# ADR-013: melonDS 1.1, Windows x86_64 asset.
PIN_SHA256=9f3f8a244103be20b5b657af5b0ed1b2a66bb20a7181476a6d294c9a53d4f8c8
ASSET=build/tmp/melonds/melonDS-1.1-windows-x86_64.zip

PYTHON=${PYTHON:-python3}
command -v "$PYTHON" >/dev/null 2>&1 || PYTHON=python

case ${1:-verify} in
verify)
    if [ ! -f "$ASSET" ]; then
        echo "refused: asset-missing ($ASSET); download it from the pinned release" >&2
        exit 2
    fi
    actual=$("$PYTHON" - "$ASSET" <<'EOF'
import hashlib
import sys
print(hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest())
EOF
)
    if [ "$actual" != "$PIN_SHA256" ]; then
        echo "refused: pin-mismatch (asset sha256 $actual, pinned $PIN_SHA256)" >&2
        exit 1
    fi
    echo "pin: verified melonDS 1.1 ($PIN_SHA256)"
    ;;
selftest)
    "$PYTHON" -m unittest discover -s tools/tests -p "test_m2_oracle.py" -v
    ;;
build)
    # Links tools/m2/nds_oracle.cpp against the pinned melonDS 1.1 core
    # (local unshipped patch in src/oracle_counters.h + NDS.cpp/GPU.cpp
    # counters). Never linked into our binary.
    GXX=${CXX:-g++}
    CMAKE=${CMAKE:-cmake}
    command -v "$GXX" >/dev/null 2>&1 || {
        echo "refused: host-cxx-missing: set CXX (the oracle needs a host C++ compiler)" >&2
        exit 2
    }
    command -v "$CMAKE" >/dev/null 2>&1 || {
        echo "refused: cmake-missing: set CMAKE (only needed if the core is not built)" >&2
        exit 2
    }
    if [ ! -d build/tmp/melonds-src ]; then
        echo "refused: melonds-source-missing: clone the pinned tag first:" >&2
        echo "  git clone --depth 1 --branch 1.1 https://github.com/melonDS-emu/melonDS.git build/tmp/melonds-src" >&2
        echo "  git clone --depth 1 https://github.com/wheremyfoodat/Teakra.git build/tmp/melonds-src/teakra" >&2
        exit 2
    fi
    CORE=build/tmp/melonds-build/src/libcore.a
    TEAKRA=build/tmp/melonds-build/src/teakra/src/libteakra.a
    if [ ! -f build/tmp/melonds-build/Makefile ]; then
        "$CMAKE" -B build/tmp/melonds-build -S build/tmp/melonds-src \
            -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release \
            -DBUILD_QT_SDL=OFF -DUSE_VCPKG=OFF \
            -DENABLE_OGLRENDERER=OFF -DENABLE_JIT=ON >/dev/null || exit 2
    fi
    # Always build the core: linking an existing libcore.a skips the local
    # counter patch, and the binary then reports zeros for the counters it
    # has not compiled in. Incremental, so an unchanged tree is quick.
    "$CMAKE" --build build/tmp/melonds-build --target core -j 8 >/dev/null || exit 2
    if [ ! -f "$CORE" ] || [ ! -f "$TEAKRA" ]; then
        echo "refused: core-build-missing ($CORE or $TEAKRA)" >&2
        exit 2
    fi
    # Same definitions as the core: a mismatch changes NDSArgs/NDS layout
    # and the frontend reads garbage.
    DEFS="-DARCHITECTURE_x86_64=1 -DGDBSTUB_ENABLED -DJIT_ENABLED -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=_WIN32_WINNT_WIN8"
    mkdir -p build/tmp
    # The MSYS TMP (/tmp) is not a Windows path, and GCC then tries
    # C:\\WINDOWS for its response file and fails. Give the native tools
    # an in-tree scratch directory instead.
    SCRATCH=build/tmp/gcc-tmp
    mkdir -p "$SCRATCH"
    if command -v cygpath >/dev/null 2>&1; then
        SCRATCH=$(cygpath -w "$SCRATCH")
    fi
    export TMP="$SCRATCH" TEMP="$SCRATCH" TMPDIR="$SCRATCH"
    # shellcheck disable=SC2086
    "$GXX" -std=gnu++17 -O2 -w -static $DEFS \
        -I build/tmp/melonds-src/src -I build/tmp/melonds-build/src \
        -o build/tmp/nds_oracle.exe tools/m2/nds_oracle.cpp \
        "$CORE" "$TEAKRA" -lonecore || exit 2
    echo "built: build/tmp/nds_oracle.exe (melonDS 1.1 core, oracle evidence only)"
    ;;
*)
    echo "usage: $0 [verify|selftest|build]" >&2
    exit 2
    ;;
esac
