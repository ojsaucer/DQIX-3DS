#!/usr/bin/env python3
"""CTR-381: turn a walk's missing bank targets into seeds, in one emit pass.

The walk prints `emit: missing-target 0xADDR mode=arm|thumb insns=N` when the
guest reaches code the bank does not hold. This script adds those targets to
the tracked reset seed list, so the next emit pass holds an entry there and the
walk continues.

A target inside an existing seed is a second entry point into that range (for
example the `swi 0x0B` halfword after a `bx lr` thunk). The containing seed is
shortened to end at the target and the target becomes its own seed: the bank
needs an entry at the address the guest jumped to, not only at the range start.

Usage: python3 tools/ctr016/absorb_missing_targets.py WALK_LOG [--dry-run]
"""

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SEEDS = ROOT / "tools" / "ctr016" / "arm9_reset_seeds.json"
PATTERN = re.compile(
    r"emit: missing-target 0x([0-9A-Fa-f]{8}) mode=(arm|thumb) insns=(\d+)")


def split_container(functions, addr):
    """End the seed that contains `addr` there, so a new seed can start."""
    for fn in functions:
        start = int(fn["addr"])
        end = start + int(fn["size"])
        if start < addr < end:
            fn["size"] = addr - start
            print(f"absorb: split {fn['name']} 0x{start:08X} -> size {fn['size']} "
                  f"(entry 0x{addr:08X} becomes its own seed)")
            return True
    return False


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    log = Path(sys.argv[1])
    dry = "--dry-run" in sys.argv
    text = log.read_text(encoding="utf-8", errors="replace")
    found = PATTERN.findall(text)
    if not found:
        print("absorb: no missing-target lines")
        return 0
    manifest = json.loads(SEEDS.read_text(encoding="utf-8"))
    functions = manifest["functions"]
    known = {int(fn["addr"]) for fn in functions}
    added = []
    for addr_s, mode, insns in found:
        addr = int(addr_s, 16)
        if addr in known:
            print(f"absorb: 0x{addr:08X} already seeded")
            continue
        split_container(functions, addr)
        known.add(addr)
        size = 2 if mode == "thumb" else 4
        functions.append({
            "name": f"walk_{addr:08x}",
            "addr": addr,
            "size": size,
            "mode": mode,
            "reason": (f"reached by the canonical walk at instruction {insns} "
                       f"and absent from the bank (CTR-381)"),
        })
        added.append((addr, mode, insns))
        print(f"absorb: seed 0x{addr:08X} mode={mode} size={size} insns={insns}")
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
