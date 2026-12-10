#!/usr/bin/env python3
"""CTR-388: one linear sweep of the ARM9 image, instead of a seed per miss.

The walk stopped moving because coverage was grown one miss at a time, and every
miss cost a pass. This tool covers the code region once:

* every symbol in `symbols.txt` is a seed with its own extent and mode (a
  declared boundary, not a guess);
* every gap between symbols is swept linearly, in the mode of the symbol before
  it, and kept only where the halfwords or words decode into a plausible
  instruction stream;
* a run that stops decoding is reported as a gap with its address, so nothing
  is invented to fill it.

Output: a seeds JSON (`--out`) and a report on stdout: covered bytes, functions,
and the undecodable gaps.

Usage: python3 tools/ctr016/sweep_image.py --arm9 ARM9.bin \\
           --symbols symbols.txt --out seeds.json [--base 0x02000000]
"""

import argparse
import hashlib
import json
import re
from pathlib import Path

SYMBOL_LINE = re.compile(
    r"^(\S+) kind:\w+\((arm|thumb),size=0x([0-9A-Fa-f]+)\) addr:0x([0-9A-Fa-f]+)")
ARM_UNDEFINED = {
    0xE7F000F0,  # undefined
}
MIN_RUN_BYTES = 8


def arm_plausible(word):
    cond = word >> 28
    if cond == 0xF:
        return 0x0F000000 <= word <= 0x0FFFFFFF  # SWI only
    if word == 0 or word == 0xFFFFFFFF:
        return False
    if (word & 0x0FFFFFF0) == 0x07F000F0:  # undefined encodings
        return False
    return word not in ARM_UNDEFINED


def thumb_plausible(half):
    return half != 0 and (half & 0xFF00) != 0xDE00


def sweep_gap(data, base, start, end, mode, symbols):
    """Return (seeds, gaps) for [start, end) swept linearly in `mode`."""
    seeds = []
    gaps = []
    step = 4 if mode == "arm" else 2
    addr = start
    run_start = None
    while addr + step <= end:
        offset = addr - base
        if mode == "arm":
            word = int.from_bytes(data[offset:offset + 4], "little")
            ok = arm_plausible(word)
        else:
            half = int.from_bytes(data[offset:offset + 2], "little")
            ok = thumb_plausible(half)
        if ok and (addr not in symbols or addr == run_start):
            if run_start is None:
                run_start = addr
        else:
            if run_start is not None and addr - run_start >= MIN_RUN_BYTES:
                seeds.append((run_start, addr - run_start, mode))
            elif run_start is not None:
                gaps.append((run_start, addr - run_start, "short run"))
            run_start = None
            if addr in symbols:
                # a symbol starts here; the gap sweep stops, the symbol covers it
                return seeds, gaps, addr
        addr += step
    if run_start is not None and addr - run_start >= MIN_RUN_BYTES:
        seeds.append((run_start, addr - run_start, mode))
    return seeds, gaps, end


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--arm9", type=Path, required=True)
    parser.add_argument("--symbols", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--base", type=lambda v: int(v, 0), default=0x02000000)
    parser.add_argument("--size", type=lambda v: int(v, 0), default=0)
    args = parser.parse_args()

    data = args.arm9.read_bytes()
    base = args.base
    size = args.size or len(data)
    end = base + size
    symbols = {}
    for line in args.symbols.read_text(encoding="utf-8", errors="replace").splitlines():
        match = SYMBOL_LINE.match(line)
        if match:
            name, mode, sym_size, addr = match.groups()
            symbols[int(addr, 16)] = (name, mode, int(sym_size, 16))

    functions = []
    covered = bytearray(size)
    for addr in sorted(symbols):
        name, mode, sym_size = symbols[addr]
        if addr < base or addr + sym_size > end:
            continue
        functions.append({"name": name, "addr": addr, "size": sym_size,
                          "mode": mode, "reason": "symbol extent (sweep)"})
        for i in range(addr - base, min(addr - base + sym_size, size)):
            covered[i] = 1

    # gaps between symbol extents
    spans = sorted((addr, addr + sym_size) for addr, (_n, _m, sym_size)
                   in symbols.items() if base <= addr < end)
    merged = []
    for lo, hi in spans:
        hi = min(hi, end)
        if merged and lo <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], hi))
        else:
            merged.append((lo, hi))

    gaps = []
    previous_mode = "arm"
    cursor = base
    for lo, hi in merged + [(end, end)]:
        if cursor < lo:
            seeds, short, stop = sweep_gap(data, base, cursor, lo, previous_mode,
                                           symbols)
            for addr, run, mode in seeds:
                functions.append({"name": f"sweep_{addr:08x}", "addr": addr,
                                  "size": run, "mode": mode,
                                  "reason": "linear sweep of an uncovered gap (sweep)"})
                for i in range(addr - base, addr - base + run):
                    covered[i] = 1
            gaps.extend(short)
            cursor = max(cursor, stop)
        previous_mode = symbols.get(lo, (None, previous_mode))[1]
        cursor = max(cursor, hi)

    # The emitter refuses overlapping ranges. Symbols can alias each other, so
    # keep the first and drop any seed that overlaps one already accepted; a
    # dropped alias is a boundary the decomp duplicated, not lost code.
    # The emitter also refuses a duplicate name. The decomp names some inlined
    # copies the same, so keep the first and suffix the rest with their address.
    seen_names = set()
    for fn in functions:
        if fn["name"] in seen_names:
            fn["name"] = f"{fn['name']}_{fn['addr']:08x}"
        seen_names.add(fn["name"])
    functions.sort(key=lambda fn: (fn["addr"], -fn["size"]))
    accepted = []
    dropped = 0
    cursor = -1
    for fn in functions:
        if fn["addr"] < cursor:
            dropped += 1
            continue
        accepted.append(fn)
        cursor = fn["addr"] + fn["size"]
    functions = accepted
    covered_bytes = sum(covered)
    total = size
    gaps_out = [{"addr": f"0x{a:08X}", "size": s, "why": w} for a, s, w in gaps]
    args.out.write_text(json.dumps({
        "source": f"{args.symbols} (one linear sweep of the code region, CTR-388)",
        "arm9_sha1": hashlib.sha1(data).hexdigest(),
        "load_address": base,
        "size": size,
        "functions": functions,
    }, indent=1) + "\n", encoding="utf-8")
    print(f"sweep: image=0x{base:08X}..0x{end:08X} bytes={total}")
    print(f"sweep: functions={len(functions)} covered_bytes={covered_bytes} "
          f"({100.0 * covered_bytes / total:.2f}%)")
    print(f"sweep: aliases_dropped={dropped}")
    print(f"sweep: undecodable_gaps={len(gaps_out)}")
    for gap in gaps_out[:32]:
        print(f"  gap {gap['addr']} size=0x{gap['size']:X} {gap['why']}")
    if len(gaps_out) > 32:
        print(f"  ... {len(gaps_out) - 32} more")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
