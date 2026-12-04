#!/usr/bin/env bash
# Corpus gate for the save writer (CTR-052).
#
#   scripts/check_save_corpus.sh [CORPUS_DIR]
#
# The reader/writer is host-tested on synthetic images; this gate runs it over
# the owner's whole legitimate corpus instead. For every raw 64 KiB save:
#
#   * `--verify` must accept both proven CRC windows;
#   * `--copy <tmp>/copy.sav` must write the input byte for byte;
#   * `--copy <tmp>/resealed.sav --reseal` must also reproduce the input,
#     since a correct image is already sealed;
#   * the input must keep its SHA-256 and mtime, so a "copy" cannot have been
#     written in place.
#
# Every write goes to a temporary directory outside the repository, and the
# refusal below proves `--copy` will not accept a destination inside it.
# The corpus is game data: it is read from the ignored `testdata/` tree and is
# never copied, printed or committed. This script prints counts only.
#
# Without the corpus the gate reports that and exits 0: that is a skip (nothing
# was verified), not a pass, and the verdict line says so.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

TOOL="tools/dqixsave.py"
CORPUS="${1:-${DQIX_SAVE_CORPUS:-testdata/dq9-tools/saves}}"

find_python() {
    local candidate
    for candidate in "${PYTHON:-}" python3 python \
                     /c/msys64/ucrt64/bin/python.exe; do
        if [ -n "$candidate" ] && "$candidate" -c 'import sys' \
                >/dev/null 2>&1; then
            printf '%s' "$candidate"
            return 0
        fi
    done
    return 1
}

PYTHON_BIN="$(find_python || true)"
if [ -z "$PYTHON_BIN" ]; then
    echo "error: no working python interpreter found" >&2
    exit 2
fi

# A native interpreter cannot open a POSIX /tmp path; hand it a Windows one.
native_path() {
    if command -v cygpath >/dev/null 2>&1; then
        cygpath -m "$1"
    else
        printf '%s' "$1"
    fi
}

shopt -s nullglob
files=("$CORPUS"/*.sav)
if [ ! -d "$CORPUS" ] || [ "${#files[@]}" -eq 0 ]; then
    echo "corpus not present: $CORPUS"
    echo "save corpus gate SKIPPED (no corpus; nothing was verified)"
    exit 0
fi

TMP="$(mktemp -d "${TMPDIR:-/tmp}/dqix-save-corpus.XXXXXX")"
TMP_NATIVE="$(native_path "$TMP")"
cleanup() {
    rm -rf "$TMP"
    # Only a broken tool could have created this; remove it either way.
    rm -f "$ROOT/build/save-corpus-refusal.sav"
}
trap cleanup EXIT

# `--copy` must refuse a destination inside the repository: a gate that could
# write into the tree it is checking would be no gate at all.
refusal_log="$TMP/refusal.log"
if "$PYTHON_BIN" "$TOOL" "${files[0]}" \
        --copy "$ROOT/build/save-corpus-refusal.sav" >"$refusal_log" 2>&1; then
    echo "error: --copy accepted a destination inside the repository" >&2
    exit 1
fi
if ! grep -qF 'refusing to write inside the repository' "$refusal_log"; then
    echo "error: --copy failed without the expected refusal:" >&2
    cat "$refusal_log" >&2
    exit 1
fi
echo "refusal       $(sed -n 's/^error: //p' "$refusal_log" | head -1)"

fail() {
    local name=$1
    shift
    echo "FAIL          $name: $*"
    failures=$((failures + 1))
}

count=0
verified=0
roundtripped=0
failures=0
for file in "${files[@]}"; do
    count=$((count + 1))
    name="$(basename "$file")"
    log="$(printf '%s/%03d.log' "$TMP" "$count")"

    before_hash="$(sha256sum "$file" | cut -d' ' -f1)"
    before_mtime="$(stat -c %Y "$file")"

    if ! "$PYTHON_BIN" "$TOOL" "$file" --verify >"$log" 2>&1 \
            || ! grep -qF 'verify        PASS' "$log"; then
        fail "$name" "verify did not pass"
        grep -E 'error:|verify ' "$log" | tail -3 | sed 's/^/              /'
        continue
    fi
    verified=$((verified + 1))

    if ! "$PYTHON_BIN" "$TOOL" "$file" \
            --copy "$TMP_NATIVE/copy.sav" >"$log" 2>&1; then
        fail "$name" "--copy failed"
        tail -1 "$log" | sed 's/^/              /'
        continue
    fi
    if ! cmp -s "$file" "$TMP/copy.sav"; then
        fail "$name" "copied image differs from the input"
        continue
    fi

    if ! "$PYTHON_BIN" "$TOOL" "$file" \
            --copy "$TMP_NATIVE/resealed.sav" --reseal >"$log" 2>&1; then
        fail "$name" "--copy --reseal failed"
        tail -1 "$log" | sed 's/^/              /'
        continue
    fi
    if ! cmp -s "$file" "$TMP/resealed.sav"; then
        fail "$name" "resealed image differs from the input"
        continue
    fi
    roundtripped=$((roundtripped + 1))

    after_hash="$(sha256sum "$file" | cut -d' ' -f1)"
    after_mtime="$(stat -c %Y "$file")"
    if [ "$before_hash" != "$after_hash" ] \
            || [ "$before_mtime" != "$after_mtime" ]; then
        fail "$name" "the input image was modified"
    fi
done

echo "files         $count"
echo "verified      $verified"
echo "round-tripped $roundtripped"
echo "failures      $failures"
if [ "$failures" -ne 0 ] || [ "$roundtripped" -ne "$count" ]; then
    echo "save corpus gate FAIL (files=$count verified=$verified" \
         "round-tripped=$roundtripped failures=$failures)"
    exit 1
fi
echo "save corpus gate PASS (files=$count verified=$verified" \
     "round-tripped=$roundtripped failures=0)"
