#!/usr/bin/env bash
# What per-instruction cost does an emitted bank actually carry?
#
# CTR-169 measured the emitter's cost options: cutting the per-instruction
# timing scaffolding (runtime_tick + runtime_mem_cycles) roughly halves the
# dynamic cost (192.8 -> 94.1 ARM instructions per guest instruction), and the
# yield/hook/unwind checks are worth another 11%. Those findings are only
# useful if the bank on the card was emitted with them; this script reads an
# emitted bank and says which shape it is, so "the optimisations are in the
# build" is checked instead of assumed.
#
# It counts call sites, not run time: a count proves the scaffolding is present
# or absent in the source that was compiled. It is not a performance result.
#
# Usage:
#   check_emitted_bank_cost.sh --bank build/bank/reset-both [--expect lean]
#
# Exit: 0 when the verdict matches --expect (or none was given), 1 on a
# mismatch, 2 on a usage or input error.
set -u

BANK=""
EXPECT=""

while [ $# -gt 0 ]; do
    case "$1" in
        --bank) BANK="${2:-}"; shift 2 ;;
        --expect) EXPECT="${2:-}"; shift 2 ;;
        -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done

if [ -z "$BANK" ] || [ ! -d "$BANK" ]; then
    echo "usage: $0 --bank <dir> [--expect lean|scaffolding]" >&2
    exit 2
fi
if [ -n "$EXPECT" ] && [ "$EXPECT" != "lean" ] && [ "$EXPECT" != "scaffolding" ]; then
    echo "--expect takes lean or scaffolding" >&2
    exit 2
fi

count_total() {
    local total=0 file n
    for file in "$@"; do
        [ -f "$file" ] || continue
        n=$(grep -c "$PATTERN" "$file")
        total=$((total + n))
    done
    echo "$total"
}

# Emitted bodies: ARM9 always, ITCM when the paired bank was built.
FILES="$BANK/arm9_block.c"
[ -f "$BANK/arm9_itcm.c" ] && FILES="$FILES $BANK/arm9_itcm.c"

if [ ! -f "$BANK/arm9_block.c" ]; then
    echo "no arm9_block.c in $BANK" >&2
    exit 2
fi

insns=0
for file in $FILES; do
    n=$(grep -c "++g_insn_count" "$file")
    insns=$((insns + n))
done

report() {
    local label="$1" pattern="$2"
    PATTERN="$pattern"
    # shellcheck disable=SC2086
    printf '%-26s %8s\n' "$label" "$(count_total $FILES)"
}

echo "bank: $BANK ($insns emitted guest instructions)"
report "insn counter"        "++g_insn_count"
report "yield check"         "runtime_should_yield()"
report "hook check"          "g_insn_hook_armed"
report "per-insn PC store"   "g_cpu.R\\[15\\] = 0x"
report "code timing"         "nds_code_numc("
report "data/mem timing"     "runtime_mem_cycles"
report "tick calls"          "runtime_tick"
report "block links"         "runtime_link_"
report "runtime dispatch"    "runtime_dispatch("

PATTERN="runtime_tick"
ticks=$(count_total $FILES)
PATTERN="runtime_mem_cycles"
memcyc=$(count_total $FILES)
PATTERN="runtime_should_yield()"
yield_checks=$(count_total $FILES)
PATTERN="++g_insn_count"
counter=$(count_total $FILES)

if [ "$ticks" -eq 0 ] && [ "$memcyc" -eq 0 ] && \
   [ "$yield_checks" -eq 0 ] && [ "$counter" -eq 0 ]; then
    verdict=lean
else
    verdict=scaffolding
fi

echo "verdict: $verdict"
if [ -n "$EXPECT" ] && [ "$EXPECT" != "$verdict" ]; then
    echo "expected $EXPECT: the bank on the card is not the shape this check was asked to confirm" >&2
    exit 1
fi
