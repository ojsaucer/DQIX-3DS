#!/usr/bin/env bash
# CTR-050 reset-path replay gate.
#
# Regenerates the reset bank from tools/ctr016/arm9_reset_seeds.json, verifies
# every recorded in-body branch escape against the image, and runs the
# exact-size boundary gate over the crt0 at 0x02000800. The stop is not
# edited by hand: the first run has no --stop, the generated side reports a
# dispatch miss at the first target outside the bank, and a second run stops
# both sides at that derived address so the whole reset path is compared.
#
# Usage:
#   tools/ctr016/check_reset_path.sh --arm9 /path/to/arm9.bin [--itcm /path/to/itcm.bin]
#       [--card /path/to/rom.nds] [--bios9 /path/to/bios9.bin]
#   (also accepted through DQIX_ARM9_BIN / DQIX_ITCM_BIN / DQIX_ROM / DQIX_BIOS9)
#
# --card supplies the owner's ROM header as a read-only card window, so the
# path's DMAMemcpySynchronous16Bit from 0x08000080 retires instead of being
# refused. The bytes are read from the local file at run time, never copied
# into the tree; without the option the address stays unmapped and the run
# keeps its previous refusing behaviour.
#
# Options are passed through to check_exact_size_boundary.sh (e.g. --keep).
# --stop is not accepted: the stop is derived from the dispatch miss.
#
# With DQIX_ITCM_BIN set, the ITCM module is generated from
# tools/ctr016/itcm_reset_seeds.json and linked as a second pinned bank, so
# the derived stop is the first target outside both banks and the ITCM code
# itself is compared. Without it, only the ARM9 bank runs.
#
# Environment: DQIX_ARM9_BIN (required), DQIX_ITCM_BIN (optional), PYTHON
# (optional).
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SEEDS="$REPO_ROOT/tools/ctr016/arm9_reset_seeds.json"
CONFIG="$REPO_ROOT/build/ctr016-reset/arm9_reset.toml"
ENTRY=0x02000800

# Paths may be given as options as well as through the environment; the
# environment is not reliably inherited by every runner this gate is started
# from, and a silently empty value reads as a missing image.
PASSTHROUGH=()
while [ "$#" -gt 0 ]; do
    case "$1" in
        --stop | --stop=*)
            printf 'error: --stop is derived from the dispatch miss; do not pass it
' >&2
            exit 2
            ;;
        --arm9)
            [ "$#" -ge 2 ] || { printf 'error: --arm9 needs a path
' >&2; exit 2; }
            DQIX_ARM9_BIN=$2
            shift 2
            ;;
        --itcm)
            [ "$#" -ge 2 ] || { printf 'error: --itcm needs a path
' >&2; exit 2; }
            DQIX_ITCM_BIN=$2
            shift 2
            ;;
        --arm9=*) DQIX_ARM9_BIN=${1#*=}; shift ;;
        --itcm=*) DQIX_ITCM_BIN=${1#*=}; shift ;;
        --card)
            [ "$#" -ge 2 ] || { printf 'error: --card needs a ROM path\n' >&2; exit 2; }
            DQIX_ROM=$2
            shift 2
            ;;
        --card=*) DQIX_ROM=${1#*=}; shift ;;
        --bios9)
            [ "$#" -ge 2 ] || { printf 'error: --bios9 needs a BIOS path
' >&2; exit 2; }
            DQIX_BIOS9=$2
            shift 2
            ;;
        --bios9=*) DQIX_BIOS9=${1#*=}; shift ;;
        *)
            PASSTHROUGH+=("$1")
            shift
            ;;
    esac
done
set -- "${PASSTHROUGH[@]}"

if [ -z "${DQIX_ARM9_BIN:-}" ]; then
    printf 'error: DQIX_ARM9_BIN must point at the decompressed ARM9 image\n' >&2
    exit 1
fi

# The card window is optional, but an explicitly given path must exist: a
# silently missing window would turn the DMA back into a refusal and look like
# a regression.
CARD_ARGS=()
if [ -n "${DQIX_ROM:-}" ]; then
    if [ ! -f "$DQIX_ROM" ]; then
        printf 'error: card image not found: %s\n' "$DQIX_ROM" >&2
        exit 1
    fi
    CARD_ARGS=(--card "$DQIX_ROM")
fi

# The ARM9 BIOS window (M2-221) is optional on the same terms.
BIOS_ARGS=()
if [ -n "${DQIX_BIOS9:-}" ]; then
    if [ ! -f "$DQIX_BIOS9" ]; then
        printf 'error: bios9 image not found: %s\n' "$DQIX_BIOS9" >&2
        exit 1
    fi
    BIOS_ARGS=(--bios9 "$DQIX_BIOS9")
fi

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
    --seeds "$SEEDS" --entry "$ENTRY" --out "$CONFIG" \
    --arm9 "$DQIX_ARM9_BIN"

EXPECTED_FUNCTIONS=$(
    "$PYTHON" - "$SEEDS" <<'EOF'
import json, sys
with open(sys.argv[1]) as f:
    print(len(json.load(f)["functions"]))
EOF
)

run_gate() {
    bash "$REPO_ROOT/tools/ctr016/check_exact_size_boundary.sh" \
        --config "$CONFIG" \
        --arm9 "$DQIX_ARM9_BIN" \
        --expected-functions "$EXPECTED_FUNCTIONS" \
        --no-32 \
        --start "$ENTRY" \
        "${CARD_ARGS[@]}" \
        "${BIOS_ARGS[@]}" \
        "$@"
}

# The ITCM is a separate module the loader copies to 0x01FF8000. It gets
# its own pinned bank (and dispatch table) instead of being merged into the
# ARM9 image, whose entry points must stay inside the program image. Both
# runs link it, so the derived stop is the first target outside both banks
# and the comparison covers the ITCM code itself.
ITCM_ARGS=()
if [ -n "${DQIX_ITCM_BIN:-}" ]; then
    ITCM_CONFIG="$REPO_ROOT/build/ctr016-reset/itcm_reset.toml"
    "$PYTHON" "$REPO_ROOT/tools/ctr016/gen_wide_bank.py" \
        --seeds "$REPO_ROOT/tools/ctr016/itcm_reset_seeds.json" \
        --entry 0x01FF8000 --out "$ITCM_CONFIG" \
        --arm9 "$DQIX_ITCM_BIN"
    ITCM_FUNCTIONS=$(
        "$PYTHON" - "$REPO_ROOT/tools/ctr016/itcm_reset_seeds.json" <<'EOF'
import json, sys
with open(sys.argv[1]) as f:
    print(len(json.load(f)["functions"]))
EOF
    )
    ITCM_ARGS=(--itcm-config "$ITCM_CONFIG" --itcm-bin "$DQIX_ITCM_BIN" \
        --expected-itcm-functions "$ITCM_FUNCTIONS")
fi

LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT

# The no-stop run is expected to fail with a dispatch miss; that miss is the
# first call outside the bank and the stop for the comparing run.
set +e
# The probe has no derived stop yet, so it cannot assert an entry count; the
# comparison run below uses the count this probe measured.
run_gate --expected-entries any "${ITCM_ARGS[@]}" "$@" >"$LOG" 2>&1
STATUS=$?
set -e
if [ "$STATUS" -eq 0 ]; then
    # A matched bounded wait (M2-206) is already a comparing run: the harness
    # ran both sides to the same bound and arrived at the same PC, so there is
    # no dispatch stop to feed back. Name it instead of implying completion.
    WAIT_INSNS=$(sed -n 's/^wait: step-limit insns=\([0-9][0-9]*\) pc=0x[0-9A-Fa-f][0-9A-Fa-f]*$/\1/p' \
        "$LOG" | head -n 1)
    WAIT_PC=$(sed -n 's/^wait: step-limit insns=[0-9][0-9]* pc=0x\([0-9A-Fa-f][0-9A-Fa-f]*\)$/\1/p' \
        "$LOG" | head -n 1)
    if [ -n "$WAIT_PC" ]; then
        printf 'reset-path gate: bounded wait at 0x%s after %s instructions; both sides stopped at the same bound, so no comparing stop is derived\n' \
            "$WAIT_PC" "$WAIT_INSNS"
    fi
    cat "$LOG"
    exit 0
fi
STOP=$(sed -n 's/.*dispatch miss: pc=0x\([0-9A-Fa-f][0-9A-Fa-f]*\).*/0x\1/p' \
    "$LOG" | head -n 1)
if [ -z "$STOP" ]; then
    # With both banks linked, the path can stay inside them until it touches
    # a device the documented I/O model does not map (VCOUNT and IME only,
    # docs/re/ARM9_ENTRY.md section 4). That access is where the run ends,
    # so its PC is the stop instead of a dispatch miss.
    STOP=$(sed -n \
        's/^unmapped io: addr=0x[0-9A-Fa-f]* pc=0x\([0-9A-Fa-f][0-9A-Fa-f]*\).*/0x\1/p' \
        "$LOG" | head -n 1)
fi
if [ -z "$STOP" ]; then
    # A BIOS SWI is a named service boundary: both sides stop at the
    # instruction after it (the port has no recompiled BIOS), so that PC is the
    # stop and the comparing run must use it.
    STOP=$(sed -n \
        's/^service boundary: swi=0x[0-9A-Fa-f]* at=0x[0-9A-Fa-f]* pc=0x\([0-9A-Fa-f][0-9A-Fa-f]*\).*/0x\1/p' \
        "$LOG" | head -n 1)
fi
# The same run resolves the bank's runtime dispatch entries; the comparing
# run must resolve the same count, so it is derived rather than asserted.
ENTRIES=$(sed -n 's/.*dispatch:.*entries=\([0-9][0-9]*\).*/\1/p' \
    "$LOG" | head -n 1)
if [ -z "$STOP" ] || [ -z "$ENTRIES" ]; then
    cat "$LOG"
    exit "$STATUS"
fi
printf 'reset-path gate: derived stop %s and %s dispatch entries from the miss run\n' \
    "$STOP" "$ENTRIES"

run_gate --stop "$STOP" --expected-entries "$ENTRIES" \
    "${ITCM_ARGS[@]}" "$@"
