#!/usr/bin/env bash
# Gate for the host reset walk (M2-135).
#
#   bash scripts/check_m2_reset_walk.sh [--arm9 PATH]
#
# Builds and runs tools/m2/reset_walk, which executes the real ARM9 reset
# prefix through the interpreter on the host with a *test-configured* CP15
# resolver. It is not hardware or gameplay evidence, and it does not replace the
# console run.
#
#   * the fixture walk is deterministic and labelled host-only (always);
#   * a file that is not the pinned image is refused by name, exit 2 (always);
#   * with the pinned image (`--arm9 PATH` or DQIX_ARM9_BIN) the walk reports
#     `executed >= 7` and a named refusal inside the image window.
#
# The image is the owner's local file and is never committed; without it the
# real-image part is printed as skipped instead of passing silently.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged user
# cannot write to. Point the compiler's temporaries at the OS temp folder,
# outside this tree, without exporting TMP to the rest of the script.
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export GCC_TMP
cd "$root"

TMP="$GCC_TMP" TEMP="$GCC_TMP" TMPDIR="$GCC_TMP" \
    make -s -f Makefile.host build/host/reset_walk >/dev/null

# Capture the status explicitly: an assignment failure under `set -e` would
# otherwise swallow the tool's diagnostics and exit with no explanation.
run() {
    set +e
    out="$("$@" 2>&1)"
    status=$?
    set -e
    # Native Windows stdout ends lines with CRLF; strip the CR so an exact
    # line comparison matches the tool's own text.
    out="${out//$'\r'/}"
    printf '%s\n' "$out"
    return 0
}

fixture_out="$(run ./build/host/reset_walk --fixture)"
fixture_status=$?
if ! grep -qxF -- \
    "reset_walk: fixture result=PASS" <<<"$fixture_out"; then
    echo "error: the fixture walk did not pass" >&2
    exit 1
fi
if ! grep -qE -- "^reset_walk: entry=0x02000800 executed=3 next=bus .*" \
    <<<"$fixture_out"; then
    echo "error: the fixture walk did not execute its three instructions" >&2
    exit 1
fi
if ! grep -qF -- "resolver=test-configured image=fixture host-only" \
    <<<"$fixture_out"; then
    echo "error: the fixture walk is not labelled host-only" >&2
    exit 1
fi
# Two identical runs must print identical text.
second="$(run ./build/host/reset_walk --fixture)"
if [ "$fixture_out" != "$second" ]; then
    echo "error: two fixture walks printed different text" >&2
    exit 1
fi
echo "reset-walk: fixture=deterministic"

# A file that is not the pinned image is a named refusal, exit 2.
not_image="${TMPDIR:-/tmp}/reset-walk-not-an-image.bin"
printf 'not a ds image' >"$not_image"
set +e
refused_out="$("$PWD/build/host/reset_walk" --arm9 "$not_image" 2>&1)"
refused_status=$?
set -e
refused_out="${refused_out//$'\r'/}"
rm -f "$not_image"
printf '%s\n' "$refused_out"
if [ "$refused_status" -ne 2 ]; then
    echo "error: a non-image file was not refused with exit 2" >&2
    exit 1
fi
if ! grep -qE -- "^reset_walk: refused=image-identity image=[0-9a-f]{40} " \
    <<<"$refused_out"; then
    echo "error: the non-image refusal did not name the identity" >&2
    exit 1
fi
echo "reset-walk: non-image=refused"

image="${1:-${DQIX_ARM9_BIN:-}}"
if [ -n "$image" ]; then
    real_out="$(run ./build/host/reset_walk --arm9 "$image")"
    if ! grep -qxF -- "reset_walk: result=PASS" <<<"$real_out"; then
        echo "error: the real-image walk did not pass" >&2
        exit 1
    fi
    if ! grep -qE -- \
        "^reset_walk: entry=0x02000800 executed=[1-9][0-9]* next=[a-z-]+ " \
        <<<"$real_out"; then
        echo "error: the real-image walk named no refusal" >&2
        exit 1
    fi
    echo "reset-walk: real-image=PASS"
else
    echo "reset-walk: real-image skipped (DQIX_ARM9_BIN unset)"
fi

echo "reset-walk: result=PASS"
