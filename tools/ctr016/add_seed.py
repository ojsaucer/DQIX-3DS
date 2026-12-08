#!/usr/bin/env python3
"""Insert one function into a seed manifest, keeping the list sorted by address.

Used for a function the reset path actually reaches but the decompilation has no
symbol for. The extent must come from the code itself (a prologue plus its
matching return), never from a guess; the caller records that evidence.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("manifest")
    ap.add_argument("--name", required=True)
    ap.add_argument("--addr", required=True, type=lambda s: int(s, 0))
    ap.add_argument("--size", required=True, type=lambda s: int(s, 0))
    ap.add_argument("--mode", default="arm", choices=("arm", "thumb"))
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    path = Path(args.manifest)
    data = json.loads(path.read_text())
    functions = data["functions"]
    for f in functions:
        if f["addr"] == args.addr:
            print(f"already present: {f['name']} at {args.addr:#010x}")
            return 0
        if f["addr"] < args.addr < f["addr"] + f["size"]:
            print(
                f"refused: {args.addr:#010x} lies inside {f['name']} "
                f"({f['addr']:#010x}+{f['size']:#x})"
            )
            return 1
    functions.append(
        {"name": args.name, "addr": args.addr, "size": args.size, "mode": args.mode}
    )
    functions.sort(key=lambda f: f["addr"])
    text = json.dumps(data, indent=1) + "\n"
    if args.dry_run:
        print(f"would add {args.name} at {args.addr:#010x} size {args.size:#x}")
        return 0
    path.write_text(text)
    print(f"added {args.name} at {args.addr:#010x} size {args.size:#x}; {len(functions)} functions")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
