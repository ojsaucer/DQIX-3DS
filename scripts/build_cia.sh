#!/bin/sh
# Build dist/dqix3ds.cia from the linked ELF.
#
# Works on Linux, macOS and Windows devkitPro/MSYS2. Requires DEVKITPRO and
# DEVKITARM (devkitPro's MSYS2 shell sets both), smdhtool from devkitPro tools,
# and makerom (scripts/fetch_makerom.sh installs the right OS release).
# No banner is embedded (TASKS CTR-029).
#
# Usage: scripts/build_cia.sh
set -eu

# Optional first argument: package a differently named target, e.g.
#   scripts/build_cia.sh dqix3ds-smoke
TARGET_NAME=${1:-dqix3ds}

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

# Find devkitPro the same way the Makefile does: a plain Git Bash window has
# no DEVKITPRO/DEVKITARM (or a stale one) while devkitPro is installed at
# /c/devkitPro, and smdhtool comes from $(DEVKITPRO)/tools/bin.
if [ ! -f "${DEVKITPRO:-}/devkitARM/3ds_rules" ] && [ -f /c/devkitPro/devkitARM/3ds_rules ]; then
    DEVKITPRO=/c/devkitPro
fi
if [ ! -f "${DEVKITARM:-}/3ds_rules" ] && [ -n "${DEVKITPRO:-}" ] && [ -f "$DEVKITPRO/devkitARM/3ds_rules" ]; then
    DEVKITARM=$DEVKITPRO/devkitARM
fi
: "${DEVKITPRO:?set DEVKITPRO (devkitPro shell) }"
: "${DEVKITARM:?set DEVKITARM}"
PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
export PATH

# FBI's QR install fetches a URL, so the QR points at the hosted package.
# Override the base URL if the install page moves.
INSTALL_URL=${INSTALL_URL:-https://dqix-3ds-test-install-80nx6c-preview.freebuff.site}

# Windows devkitPro ships makerom.exe; allow an explicit override either way.
MAKEROM=${MAKEROM:-$HOME/tools/makerom/makerom}
# Git Bash on Windows reports $HOME as /home/<user> while the tool lives
# under the Windows profile, so the default falls back to it.
if [ ! -x "$MAKEROM" ] && [ ! -x "$MAKEROM.exe" ] && \
   [ -n "${USERPROFILE:-}" ]; then
    # USERPROFILE is a Windows path (C:\Users\name); make it POSIX first.
    MAKEROM="$(printf '%s' "$USERPROFILE" | tr '\\' '/')/tools/makerom/makerom"
fi
if [ ! -x "$MAKEROM" ] && [ ! -x "$MAKEROM.exe" ]; then
    # A devkitPro shell can drop USERPROFILE/USERNAME, so probe the profile
    # folders too instead of failing on an env var.
    for candidate in /c/Users/*/tools/makerom/makerom \
                     /c/Users/*/tools/makerom/makerom.exe; do
        if [ -x "$candidate" ]; then
            MAKEROM=$candidate
            break
        fi
    done
fi
if [ ! -x "$MAKEROM" ] && [ -x "$MAKEROM.exe" ]; then
    MAKEROM="$MAKEROM.exe"
fi
[ -x "$MAKEROM" ] || {
    echo "makerom not found at $MAKEROM; run scripts/fetch_makerom.sh" >&2
    exit 1
}

PYTHON=${PYTHON:-python3}
command -v "$PYTHON" >/dev/null 2>&1 || PYTHON=python

cd "$ROOT"
# Always build the main target: an existing `dqix3ds.elf` proves only that some
# earlier tree linked, and packaging a stale ELF is the same stale-green-pass
# failure the host gate refuses. `make` is incremental, so this costs a relink
# at most.
if [ "$TARGET_NAME" = dqix3ds ]; then
    make -j2
    # And prove the link actually happened: a source newer than the ELF means
    # make did not replace it, so the package would not be this tree.
    newest=$(ls -t src/core/*.c src/ctr/*.c include/dqix3ds/*.h 2>/dev/null |
             head -n 1)
    if [ -n "$newest" ] && [ "$newest" -nt "$TARGET_NAME.elf" ]; then
        echo "error: $TARGET_NAME.elf is older than $newest; refusing to package" >&2
        exit 1
    fi
elif [ ! -f "$TARGET_NAME.elf" ]; then
    echo "missing $TARGET_NAME.elf; build it before packaging" >&2
    exit 1
fi

if [ "$TARGET_NAME" = dqix3ds ]; then
    DESCRIPTION="Native Dragon Quest IX port - M1 platform test"
else
    DESCRIPTION="Native Dragon Quest IX port - M2 target smoke"
fi

# Native makerom only resolves paths relative to its working directory here
# (MSYS2 path conversion is disabled in this environment), so the scratch
# directory is project-relative and lives under build/.
mkdir -p build
work=$(mktemp -d "build/cia-XXXXXX")
trap 'rm -rf "$work"' EXIT INT TERM

"$PYTHON" packaging/make_icon.py "$work/icon.png"

# The home-menu banner lives in the ExeFS, not the SMDH (CTR-269). Without
# bannertool the package still builds, with the default banner, and says so.
BANNER_ARG=
if sh "$ROOT/scripts/make_banner.sh" "$work/banner.bnr" >/dev/null 2>&1; then
    BANNER_ARG="-banner $work/banner.bnr"
else
    echo "note: no banner embedded (scripts/make_banner.sh: bannertool missing)" >&2
fi

smdhtool --create "DQIX-3DS" \
    "$DESCRIPTION" \
    "DQIX-3DS project" "$work/icon.png" "$work/dqix3ds.smdh"

# The published package is byte-reproducible and installable (2026-12-05).
#
# makerom 0.19 generates a random content ID unless one is given and a
# random title key unless -titlekey is given; both feed the TMD's
# content-info hashes, which AM verifies. The build is therefore two-step:
# an NCCH (already deterministic), then a CIA with a fixed content ID and a
# fixed test title key. After that, zeroing only the volatile signature and
# identity fields (ticket signature, ticket identity, TMD signature, meta)
# makes two builds byte-identical - and the console installed that
# normalized package, so reproducibility and installability now hold
# together. The two-build check below is the gate.
SAFE_GROUPS=ticket-sig,ticket-id,tmd-sig,meta
# Fixed inputs, not secrets: a public content ID and a test title key.
CONTENT_ID=00000000
TITLE_KEY=000102030405060708090a0b0c0d0e0f

build_cia() {
    "$MAKEROM" -f ncch -target t \
        -o "$work/app.ncch" \
        -elf "$ROOT/$TARGET_NAME.elf" \
        -icon "$work/dqix3ds.smdh" \
        $BANNER_ARG \
        -rsf "$ROOT/packaging/dqix3ds.rsf"
    "$MAKEROM" -f cia -target t \
        -o "$1" \
        -rsf "$ROOT/packaging/dqix3ds.rsf" \
        -content "$work/app.ncch:0:$CONTENT_ID" \
        -titlekey "$TITLE_KEY"
    cp "$1" "$1.normalized"
    "$PYTHON" "$ROOT/scripts/normalize_cia.py" \
        --groups "$SAFE_GROUPS" "$1.normalized"
}

mkdir -p "$ROOT/dist"
build_cia "$work/first.cia"
sleep 1  # the second build must take its key seed from another second
build_cia "$work/second.cia"
if ! cmp -s "$work/first.cia.normalized" "$work/second.cia.normalized"; then
    echo "error: two builds normalize differently; packaging is not" >&2
    echo "reproducible - find the remaining volatile input first" >&2
    exit 1
fi
cp "$work/first.cia.normalized" "$ROOT/dist/$TARGET_NAME.cia"

# Everything in dist/ is something the owner may copy, so SHA256SUMS lists all
# of it: a smoke build must not drop the M1 entry, and the M1 build must not
# drop the smoke pair.
refresh_sums() {
    ( cd "$ROOT/dist"
      # Globbed, not listed: whatever shipping package is in dist/ gets a hash.
      # The smoke packages are excluded on purpose: they were withdrawn from
      # distribution (CTR-167) because they carry recompiled code generated from
      # the owner's ROM, and a hash row is an advertisement for a file the
      # project must not hand out (compliance audit F3, 2026-12-08).
      # Bank packages are excluded for the same reason as the smoke ones: they
      # carry recompiled code generated from the owner's ROM and must not be
      # advertised (objective 11, CTR-269).
      FILES=$(printf '%s\n' *.3dsx *.cia | grep -v -- '-smoke\.' | grep -v -- '-bank\.') 
      if command -v sha256sum >/dev/null 2>&1; then
          sha256sum $FILES > SHA256SUMS
      else
          shasum -a 256 $FILES > SHA256SUMS
      fi )
}

# The M1 target keeps dist/ self-contained and refreshes the published hashes.
# Any other target never overwrites the M1 artifacts or the preview-site copies,
# but it does add its own entry to SHA256SUMS.
if [ "$TARGET_NAME" = dqix3ds ]; then
    cp "$ROOT/dqix3ds.3dsx" "$ROOT/dist/dqix3ds.3dsx"
    refresh_sums
    if [ -d "$ROOT/site/public" ] && [ -f "$ROOT/dist/dqix3ds.3dsx" ]; then
        cp "$ROOT/dist/dqix3ds.cia" "$ROOT/site/public/dqix3ds.cia"
        cp "$ROOT/dist/dqix3ds.3dsx" "$ROOT/site/public/dqix3ds.3dsx"
    fi

    # The QR belongs to the package: dist/qr-install.png points at the hosted
    # CIA so FBI can scan it.
    if "$PYTHON" -c 'import segno' >/dev/null 2>&1; then
        "$PYTHON" "$ROOT/scripts/make_qr.py" \
            "$INSTALL_URL/dqix3ds.cia" "$ROOT/dist/qr-install.png"
        if [ -d "$ROOT/site/public" ]; then
            cp "$ROOT/dist/qr-install.png" "$ROOT/site/public/qr-install.png"
        fi
    else
        echo "note: segno is missing; the QR was not regenerated:" >&2
        echo "      python3 -m pip install segno" >&2
    fi
    # The in-app updater reads site/public/update.json: the version comes
    # from version.h and the build id from the git short hash, the same string
    # the Makefile compiles in as DQIX3DS_BUILD_ID, so a check from the app
    # compares like for like (CTR-176: the hash wins over build-id.txt, which is
    # a zip-build fallback only). It is written after the two-build
    # reproducibility gate, from the bytes that were just published.
    VERSION=$(sed -n 's/^#define DQIX3DS_VERSION "\(.*\)"$/\1/p' \
        "$ROOT/include/dqix3ds/version.h")
    if git -C "$ROOT" rev-parse --git-dir >/dev/null 2>&1; then
        BUILD_ID=$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null \
            || echo local)
        # Same rule as the Makefile: the stamp names the source tree, so the
        # build outputs this script is about to rewrite do not count as dirty.
        if [ -n "$(git -C "$ROOT" status --porcelain --untracked-files=no \
                -- ':(exclude,top)dqix3ds.elf' ':(exclude,top)dqix3ds.3dsx' \
                   ':(exclude,top)dqix3ds.smdh' ':(exclude,top)dist/' 2>/dev/null)" ]; then
            BUILD_ID="$BUILD_ID-dirty"
        fi
    else
        BUILD_ID=$(sed -n '1s/[[:space:]]*$//p' "$ROOT/build-id.txt" 2>/dev/null)
        if [ -z "$BUILD_ID" ]; then
            BUILD_ID="local"
        fi
    fi
    if [ -z "$VERSION" ]; then
        echo "warning: no DQIX3DS_VERSION in version.h; update.json skipped" >&2
    else
        "$PYTHON" "$ROOT/scripts/make_update_manifest.py" \
            "$ROOT/dist/update.json" "$VERSION" "$BUILD_ID" \
            "$INSTALL_URL" "$ROOT/dist/dqix3ds.cia" \
            "$ROOT/dist/dqix3ds.3dsx"
        if [ -d "$ROOT/site/public" ]; then
            cp "$ROOT/dist/update.json" "$ROOT/site/public/update.json"
        fi
    fi
else
    if [ -f "$ROOT/$TARGET_NAME.3dsx" ]; then
        cp "$ROOT/$TARGET_NAME.3dsx" "$ROOT/dist/$TARGET_NAME.3dsx"
    fi
    refresh_sums
fi

echo "built:"
cat "$ROOT/dist/SHA256SUMS"
