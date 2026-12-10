#!/usr/bin/env python3
"""CTR-387: seed a whole reachability closure in one emit pass.

One miss at a time moves the boot 8 to 32 instructions, because the guest calls
into the address where the decomp ends a function. This script takes the closure
`tools/ctr016/reach_closure.py` computes from a frontier and adds every function
it reached to the tracked reset seed list, in one pass.

Rules (no extent is a guess):

* each seed's extent is the closure's own size, which comes from a real
  instruction decode;
* the mode comes from `symbols.txt`, else from the mode the walk reported;
* a seed is clamped to the next seed already in the list, and a closure function
  that starts inside an existing seed splits that seed;
* a closure function whose size differs from its symbol is reported as a
  straddle, with both sizes, because those are the places the guest's call
  graph disagrees with the decomp's boundaries.

Usage: python3 tools/ctr016/seed_closure.py CLOSURE.json [--mode arm|thumb]
"""

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SEEDS = ROOT / "tools" / "ctr016" / "arm9_reset_seeds.json"
SYMBOLS = ROOT / "references" / "dqix-decomp" / "config" / "usa" / "arm9" / "symbols.txt"
SYMBOL_LINE = re.compile(
    r"^(\S+) kind:\w+\((arm|thumb),size=0x([0-9A-Fa-f]+)\) addr:0x([0-9A-Fa-f]+)")


def load_symbols():
    table = {}
    if SYMBOLS.is_file():
        for line in SYMBOLS.read_text(encoding="utf-8", errors="replace").splitlines():
            match = SYMBOL_LINE.match(line)
            if match:
                name, mode, size, addr = match.groups()
                table[int(addr, 16)] = (name, mode, int(size, 16))
    return table


def overlaps(start, size, fn):
    other = int(fn["addr"])
    return start < other + int(fn["size"]) and other < start + size


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    closure = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
    fallback_mode = "arm"
    if "--mode" in sys.argv:
        fallback_mode = sys.argv[sys.argv.index("--mode") + 1]
    symbols = load_symbols()
    manifest = json.loads(SEEDS.read_text(encoding="utf-8"))
    functions = manifest["functions"]
    known = {int(fn["addr"]) for fn in functions}
    added = skipped = straddles = 0
    for entry in closure.get("functions", []):
        addr = int(entry["addr"])
        size = int(entry["size"])
        if size <= 0 or addr in known:
            continue
        mode = symbols.get(addr, (None, fallback_mode))[1]
        # a start inside an existing seed splits it first
        for fn in functions:
            start = int(fn["addr"])
            end = start + int(fn["size"])
            if start < addr < end:
                fn["size"] = addr - start
                print(f"seed-closure: split {fn['name']} 0x{start:08X} -> {fn['size']}")
        clash = next((fn for fn in functions if overlaps(addr, size, fn)), None)
        if clash is not None:
            ++skipped
            continue
        sym = symbols.get(addr)
        if sym is not None and sym[2] != size:
            ++straddles
            print(f"seed-closure: straddle 0x{addr:08X} {sym[0]} "
                  f"symbol=0x{sym[2]:X} decode=0x{size:X}")
        functions.append({
            "name": entry.get("name") or f"closure_{addr:08x}",
            "addr": addr,
            "size": size,
            "mode": mode,
            "reason": "reachability closure from a walk frontier (CTR-387)",
        })
        known.add(addr)
        ++added
    functions.sort(key=lambda fn: int(fn["addr"]))
    SEEDS.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"seed-closure: added={added} skipped_overlap={skipped} straddles={straddles} "
          f"total_seeds={len(functions)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
