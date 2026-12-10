#!/usr/bin/env python3
"""CTR-388: trim sweep seeds at the first branch that leaves the image.

`gen_wide_bank.py` refuses a function with an in-body branch that leaves it:

    error: undeclared in-body branches leave their function:
      func_02005ea0 0x02006494 -> 0x0315a058, ...

A branch to an address outside the loaded image is proof that the bytes after it
are not code. So the seed is cut at that branch, which is a real decode decision,
never a guessed size. A seed that would shrink below one instruction is dropped.

Usage: python3 tools/ctr016/trim_seeds.py SEEDS.json EMIT_LOG
"""

import json
import re
import sys
from pathlib import Path

LINE = re.compile(r"([A-Za-z_][\w.$]*)\s+0x([0-9A-Fa-f]+)\s+->\s+0x([0-9A-Fa-f]+)")
BASE = 0x02000000
END = 0x02000000 + 0x000F2E60


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    seeds_path, log_path = Path(sys.argv[1]), Path(sys.argv[2])
    manifest = json.loads(seeds_path.read_text(encoding="utf-8"))
    by_name = {fn["name"]: fn for fn in manifest["functions"]}
    log = log_path.read_text(encoding="utf-8", errors="replace")
    hit = {}
    added = 0
    for match in LINE.finditer(log):
        name, pc, target = match.groups()
        target = int(target, 16)
        if BASE <= target < END:
            # A branch target inside the image is a code boundary. If no seed
            # covers it, declare it: it runs to the next seed start.
            if any(fn["addr"] <= target < fn["addr"] + fn["size"]
                   for fn in manifest["functions"]):
                continue
            following = sorted(fn["addr"] for fn in manifest["functions"]
                               if fn["addr"] > target)
            size = (following[0] if following else END) - target
            if size < 2:
                continue
            manifest["functions"].append({
                "name": f"brt_{target:08x}", "addr": target, "size": size,
                "mode": "arm",
                "reason": "in-image branch target reported by the emitter (CTR-388)",
            })
            added += 1
            continue
        hit.setdefault(name, int(pc, 16))
    trimmed = dropped = 0
    for name, pc in hit.items():
        fn = by_name.get(name)
        if fn is None:
            continue
        new_size = pc - fn["addr"]
        align = 4 if fn["mode"] == "arm" else 2
        new_size -= new_size % align
        if new_size < align:
            fn["drop"] = True
            dropped += 1
        else:
            fn["size"] = new_size
            fn["reason"] += "; cut at the first branch that leaves the image (CTR-388)"
            trimmed += 1
    before = len(manifest["functions"])
    manifest["functions"] = [fn for fn in manifest["functions"] if not fn.get("drop")]
    seeds_path.write_text(json.dumps(manifest, indent=1) + "\n", encoding="utf-8")
    print(f"trim: offenders={len(hit)} trimmed={trimmed} dropped={dropped} "
          f"targets_added={added} functions={before} -> {len(manifest['functions'])}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
