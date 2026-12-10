#!/usr/bin/env python3
"""CTR-386: turn a walk's missing bank targets into seeds, with real extents.

The walk prints `emit: missing-target 0xADDR mode=arm|thumb insns=N` when the
guest reaches code the bank does not hold. This script adds each target to the
tracked reset seed list. The extent is not a guess:

1. if `symbols.txt` names the target, use that symbol's own name, mode and size;
2. else if a later symbol starts after the target, run to that start;
3. else fall back to one instruction (4 bytes ARM, 2 bytes Thumb).

Every extent is clamped to the next seed already in the list, so a new seed can
never overlap an old one. A target inside an existing seed splits that seed
first, because the guest needs an entry at the address it jumped to.

Usage:
  python3 tools/ctr016/absorb_missing_targets.py WALK_LOG [--dry-run]
                                                    [--symbols PATH]
"""

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SEEDS = ROOT / "tools" / "ctr016" / "arm9_reset_seeds.json"
SYMBOLS = ROOT / "references" / "dqix-decomp" / "config" / "usa" / "arm9" / "symbols.txt"
PATTERN = re.compile(
    r"emit: missing-target 0x([0-9A-Fa-f]{8}) mode=(arm|thumb) insns=(\d+)")
SYMBOL_LINE = re.compile(
    r"^(\S+) kind:\w+\((arm|thumb),size=0x([0-9A-Fa-f]+)\) addr:0x([0-9A-Fa-f]+)")


def load_symbols(path):
    table = {}
    if not path.is_file():
        return table
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = SYMBOL_LINE.match(line)
        if match:
            name, mode, size, addr = match.groups()
            table[int(addr, 16)] = (name, mode, int(size, 16))
    return table


def split_container(functions, addr):
    """End the seed that contains `addr` there, so a new seed can start."""
    for fn in functions:
        start = int(fn["addr"])
        end = start + int(fn["size"])
        if start < addr < end:
            fn["size"] = addr - start
            print(f"absorb: split {fn['name']} 0x{start:08X} -> size {fn['size']}")
            return True
    return False


def extent_for(addr, mode, symbols, functions):
    """Return (name, mode, size) for a seed starting at `addr`."""
    next_seed = min((int(fn["addr"]) for fn in functions
                     if int(fn["addr"]) > addr), default=None)
    limit = None if next_seed is None else next_seed - addr
    if addr in symbols:
        name, sym_mode, size = symbols[addr]
        mode = sym_mode
    else:
        name = f"walk_{addr:08x}"
        later = [a for a in symbols if a > addr]
        size = (min(later) - addr) if later else (4 if mode == "arm" else 2)
    if limit is not None and limit > 0:
        size = min(size, limit)
    if size <= 0:
        size = 4 if mode == "arm" else 2
    return name, mode, size


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    log = Path(sys.argv[1])
    dry = "--dry-run" in sys.argv
    symbols_path = SYMBOLS
    if "--symbols" in sys.argv:
        symbols_path = Path(sys.argv[sys.argv.index("--symbols") + 1])
    text = log.read_text(encoding="utf-8", errors="replace")
    found = PATTERN.findall(text)
    if not found:
        print("absorb: no missing-target lines")
        return 0
    symbols = load_symbols(symbols_path)
    batch = 0
    if "--batch-bytes" in sys.argv:
        batch = int(sys.argv[sys.argv.index("--batch-bytes") + 1], 0)
    manifest = json.loads(SEEDS.read_text(encoding="utf-8"))
    functions = manifest["functions"]
    known = {int(fn["addr"]) for fn in functions}
    added = []
    if batch > 0 and found:
        # CTR-386: one pass per function is a treadmill. A miss also seeds every
        # symbol that starts in the next `batch` bytes, so one emit covers many
        # calls. Each symbol keeps its own name, mode and size; nothing is
        # invented and nothing is stretched past its own boundary.
        horizon = max(int(a, 16) for a, _m, _i in found) + batch
        for addr in sorted(a for a in symbols
                           if min(int(a0, 16) for a0, _m, _i in found) <= a < horizon):
            if addr in known:
                continue
            name, mode, size = extent_for(addr, symbols[addr][1], symbols, functions)
            known.add(addr)
            functions.append({
                "name": name,
                "addr": addr,
                "size": size,
                "mode": mode,
                "reason": "symbol inside the batch window of a walk miss (CTR-386)",
            })
            added.append((addr, mode, size, 0))
            print(f"absorb: batch seed 0x{addr:08X} name={name} mode={mode} "
                  f"size=0x{size:X}")
    for addr_s, mode, insns in found:
        addr = int(addr_s, 16)
        if addr in known:
            print(f"absorb: 0x{addr:08X} already seeded")
            continue
        split_container(functions, addr)
        known.add(addr)
        name, seed_mode, size = extent_for(addr, mode, symbols, functions)
        functions.append({
            "name": name,
            "addr": addr,
            "size": size,
            "mode": seed_mode,
            "reason": (f"reached by the canonical walk at instruction {insns}; "
                       f"extent from {'symbols.txt' if addr in symbols else 'the next symbol start'} "
                       f"(CTR-386)"),
        })
        added.append((addr, seed_mode, size, insns))
        print(f"absorb: seed 0x{addr:08X} name={name} mode={seed_mode} "
              f"size=0x{size:X} insns={insns}")
    if not added:
        return 0
    functions.sort(key=lambda fn: int(fn["addr"]))
    if dry:
        print("absorb: dry run, nothing written")
        return 0
    SEEDS.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"absorb: wrote {SEEDS.relative_to(ROOT)} (+{len(added)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
