#!/usr/bin/env bash
# Query the local DQ9 code-intelligence server. See docs/tools/DQ9_CODE_INTEL.md.
#
#   tools/dq9-code.sh --version usa functions SetGameSpeed
#   tools/dq9-code.sh --version usa references src/World/Object3D.cpp 40 5
#
# The tool, its clangd and its caches live in the git-ignored .tools/ tree.
# Host-specific binaries are resolved here so callers do not repeat the env.
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
tool=$root/.tools/dq9/dq9-code

if [ ! -f "$tool/dq9-code.py" ]; then
    echo "dq9-code is not installed under $root/.tools/dq9; see docs/tools/DQ9_CODE_INTEL.md" >&2
    exit 2
fi

win() {
    if command -v cygpath >/dev/null 2>&1; then
        cygpath -w "$1"
    else
        printf '%s' "$1"
    fi
}

# Set a DQ9_* override only when the caller has not provided one and the
# candidate exists; otherwise leave it alone so the tool can search PATH.
use() {
    variable=$1
    shift
    eval "current=\${$variable:-}"
    if [ -n "$current" ]; then
        return 0
    fi
    for candidate in "$@"; do
        if [ -e "$candidate" ]; then
            eval "export $variable=\"\$(win \"\$candidate\")\""
            return 0
        fi
    done
    return 0
}

use DQ9_GCC /c/msys64/ucrt64/bin/gcc.exe
use DQ9_GXX /c/msys64/ucrt64/bin/g++.exe
use DQ9_RG "$root/.tools/bin/rg/ripgrep-16.0.0-x86_64-pc-windows-msvc/rg.exe"

scripts=$(py -3 -c 'import sysconfig; print(sysconfig.get_path("scripts"))' 2>/dev/null || true)
if [ -n "$scripts" ]; then
    use DQ9_CMAKE "$(cygpath -u "$scripts" 2>/dev/null || printf '%s' "$scripts")/cmake.exe"
    use DQ9_NINJA "$(cygpath -u "$scripts" 2>/dev/null || printf '%s' "$scripts")/ninja.exe"
fi

exec py -3 "$tool/dq9-code.py" "$@"
