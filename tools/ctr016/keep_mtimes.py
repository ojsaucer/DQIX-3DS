#!/usr/bin/env python3
"""Keep timestamps of regenerated files whose contents did not change.

`make` decides by timestamp, and the emitter rewrites every shard each run, so a
byte-identical shard still recompiles. `record` takes a digest+time snapshot
before the emitter runs; `restore` puts the old time back on files whose bytes
are unchanged and forgets the ones that changed. An unchanged shard then keeps
its object file (CTR-266).

    python3 tools/ctr016/keep_mtimes.py record  --dir build/bank/reset-both --state build/tmp/mtimes.json
    ... emit ...
    python3 tools/ctr016/keep_mtimes.py restore --dir build/bank/reset-both --state build/tmp/mtimes.json

Exit status: 0 ok, 2 usage or missing input.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from pathlib import Path


def entries(directory: Path) -> dict[str, dict]:
    out = {}
    for path in sorted(directory.iterdir()):
        if not path.is_file():
            continue
        data = path.read_bytes()
        out[path.name] = {
            "sha256": hashlib.sha256(data).hexdigest(),
            "mtime_ns": path.stat().st_mtime_ns,
        }
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("action", choices=("record", "restore"))
    ap.add_argument("--dir", required=True)
    ap.add_argument("--state", required=True)
    args = ap.parse_args(argv)

    directory = Path(args.dir)
    state = Path(args.state)
    if not directory.is_dir():
        print("error: no directory " + str(directory), file=sys.stderr)
        return 2

    if args.action == "record":
        state.parent.mkdir(parents=True, exist_ok=True)
        state.write_text(json.dumps(entries(directory), indent=0))
        print(f"times: recorded {len(entries(directory))} file(s)")
        return 0

    if not state.is_file():
        print("error: no snapshot at " + str(state), file=sys.stderr)
        return 2
    old = json.loads(state.read_text())
    kept = changed = 0
    changed_names: list[str] = []
    for path in sorted(directory.iterdir()):
        if not path.is_file():
            continue
        data = path.read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        before = old.get(path.name)
        if before is not None and before["sha256"] == digest:
            os.utime(path, ns=(before["mtime_ns"], before["mtime_ns"]))
            kept += 1
        else:
            changed += 1
            changed_names.append(path.name)
    print(f"times: {kept} unchanged (timestamps restored), {changed} changed")
    if changed_names:
        print("times: changed: " + ", ".join(changed_names))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
