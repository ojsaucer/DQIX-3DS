#!/usr/bin/env bash
# Pins the reference checkouts the audits read (M2-116).
#
#   bash scripts/bootstrap_references.sh          fetch/verify the pins
#   bash scripts/bootstrap_references.sh --check  verify only, no network
#
# REFERENCES.md is the authority for the repositories, commits and licenses;
# this script only fetches the pins it names, into the git-ignored
# `references/` tree, and never writes anywhere else.
#
# The audit compiles `src/ctr` against
# `references/libctru/libctru/include` (scripts/check_arm.sh), so libctru is
# checked out at that nested path rather than `references/libctru/include`.
# Until this runs, that audit prints `skipped: references/libctru not
# present` and the CTR sources are not compile-checked at all.
#
# citro3d, citro2d and picasso are pinned for the M3 renderer work; no
# audit compiles against them yet, so they are fetched and verified here but
# their absence does not affect scripts/check_arm.sh.
#
# Every failure is a named refusal with a non-zero exit: a missing git, an
# unreachable github.com, a commit that cannot be fetched, a checkout whose
# HEAD is not the pinned commit, or a pin whose include directory is absent.
# It never reports success for a checkout it did not verify.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

mode="fetch"
case "${1:-}" in
    --check) mode="check" ;;
    "") ;;
    *) echo "usage: $0 [--check]" >&2; exit 2 ;;
esac

# The ARM GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged
# shell cannot write to. Point its temporary files at the OS temp folder.
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export TMP="$GCC_TMP" TEMP="$GCC_TMP" TMPDIR="$GCC_TMP"

# One shared pin table (M2-121): scripts/references.pins.tsv. The ARM audit
# reads the same rows, so a pin change cannot drift between the two scripts.
PINS_TABLE="scripts/references.pins.tsv"
if [ ! -f "$PINS_TABLE" ]; then
    echo "refused: pins-table-missing ($PINS_TABLE)" >&2
    exit 2
fi
pin_rows() {
    { grep -vE '^[[:space:]]*(#|$)' "$PINS_TABLE" || true; }
}

if ! command -v git >/dev/null 2>&1; then
    echo "refused: no-git (a pinned checkout needs git)" >&2
    exit 2
fi

fetch_pin() {
    local name="$1" url="$2" commit="$3" path="$4"
    local dir="references/$path"

    if [ -d "$dir/.git" ]; then
        local have
        have="$(git -C "$dir" rev-parse HEAD 2>/dev/null || true)"
        if [ "${have#"$commit"}" != "$have" ]; then
            echo "   $name already at $commit"
            return 0
        fi
        echo "   $name at ${have:-unknown}; fetching $commit"
    else
        mkdir -p "$dir"
        git -C "$dir" init -q
        git -C "$dir" remote add origin "$url" 2>/dev/null ||
            git -C "$dir" remote set-url origin "$url"
    fi

    # A commit is not a ref: try the pin directly, else fetch the branch
    # history and let checkout resolve it.
    if ! git -C "$dir" fetch -q --depth 1 origin "$commit" 2>/dev/null; then
        if ! git -C "$dir" fetch -q origin 2>/dev/null; then
            echo "refused: fetch-failed ($url; github.com unreachable or" \
                 "the pin is not fetchable)" >&2
            return 2
        fi
    fi
    if ! git -C "$dir" checkout -q --detach "$commit" 2>/dev/null; then
        echo "refused: commit-not-found ($name $commit)" >&2
        return 2
    fi
    echo "   $name $commit"
}

while IFS=$'\t' read -r name lang url commit path include header; do
    if [ -z "$name" ] || [ -z "$url" ] || [ -z "$commit" ] ||
       [ -z "$path" ] || [ -z "$include" ]; then
        echo "refused: pins-table-columns ($PINS_TABLE)" >&2
        exit 2
    fi
    if [ "$mode" = "fetch" ]; then
        fetch_pin "$name" "$url" "$commit" "$path" || exit $?
    elif [ ! -d "references/$path/.git" ]; then
        echo "refused: not-cloned ($name; run without --check)" >&2
        exit 1
    fi

    have="$(git -C "references/$path" rev-parse HEAD 2>/dev/null || true)"
    if [ "${have#"$commit"}" = "$have" ]; then
        echo "refused: wrong-commit ($name ${have:-unknown}, want $commit)" >&2
        exit 1
    fi
    if [ ! -d "references/$include" ]; then
        echo "refused: include-missing (references/$include)" >&2
        exit 1
    fi
    echo "ok       $name $have ($include)"
done <<EOF
$(pin_rows)
EOF

echo "references pinned; next: sh scripts/check_arm.sh"
