#!/usr/bin/env python3
"""Reconcile the emitted bank and its dispatch table with the seed manifest.

    python3 tools/ctr016/reconcile_dispatch.py \
        --bank build/bank/reset-both \
        --seeds tools/ctr016/arm9_reset_seeds.json \
        --frontier 0x020C9C24

Reads only build output and tracked metadata: no ROM bytes, no game data in the
report. Three lists come out:

  - manifest functions with no emitted code (a gap: the manifest claims a
    function the bank does not carry);
  - emitted functions the manifest does not name (bank code with no seed);
  - every function the manifest covers, with its emitted size and end address.

With --frontier, it also prints which emitted function covers that address, its
end address, and whether the dispatch table has an entry for it: that is the
"does the bank execute this function, or only enter it" question.
"""
import argparse
import json
import os
import re
import sys

BLOCK_RE = re.compile(r"/\*\s*(0x[0-9A-Fa-f]+)\s+mode=(\w+)\s+end=(0x[0-9A-Fa-f]+)")
DISPATCH_RE = re.compile(r"\{\s*(0x[0-9A-Fa-f]+)u,\s*[01]u,\s*(\w+),")
FUNC_RE = re.compile(r"\bvoid\s+(arm9_block_\w+)\s*\(")


def parse_addr(value):
    if isinstance(value, int):
        return value
    if isinstance(value, str):
        return int(value, 16) if value.lower().startswith("0x") else int(value, 0)
    return None


def read_emitted(bank):
    """Return {name: (start, end, file, line)} from the emitted block comments."""
    emitted = {}
    for name in sorted(os.listdir(bank)):
        if not (name.startswith("arm9_block") and name.endswith(".c")):
            continue
        path = os.path.join(bank, name)
        with open(path, "r", encoding="utf-8", errors="replace") as fp:
            lines = fp.readlines()
        pending = None
        for index, line in enumerate(lines):
            match = BLOCK_RE.search(line)
            if match:
                pending = (parse_addr(match.group(1)), parse_addr(match.group(3)), name,
                           index + 1)
                continue
            func = FUNC_RE.search(line)
            if func and pending is not None:
                emitted[func.group(1)] = pending
                pending = None
    return emitted


def read_dispatch(bank):
    covered = set()
    path = os.path.join(bank, "arm9_block_dispatch.c")
    if not os.path.isfile(path):
        return covered
    with open(path, "r", encoding="utf-8", errors="replace") as fp:
        for line in fp:
            match = DISPATCH_RE.search(line)
            if match:
                covered.add(parse_addr(match.group(1)))
    return covered


def read_seeds(path):
    with open(path, "r", encoding="utf-8") as fp:
        doc = json.load(fp)
    entries = []
    for item in doc.get("functions", []):
        addr = None
        for key in ("addr", "start", "address", "offset"):
            if key in item:
                addr = parse_addr(item[key])
                break
        size = item.get("size")
        name = item.get("name") or item.get("symbol") or "?"
        entries.append({"name": name, "addr": addr, "size": size})
    return entries


def emitted_name_for(emitted, addr):
    for name, (start, end, _src, _line) in emitted.items():
        if start is not None and start <= addr <= end:
            return name, start, end
    return None, None, None


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("--bank", required=True)
    parser.add_argument("--seeds", required=True)
    parser.add_argument("--frontier", default=None)
    args = parser.parse_args(argv)

    emitted = read_emitted(args.bank)
    dispatch = read_dispatch(args.bank)
    seeds = read_seeds(args.seeds)

    named = set()
    gaps = []
    for seed in seeds:
        hit = None
        for name, (start, _end, _src, _line) in emitted.items():
            if seed["name"] and seed["name"] in name:
                hit = name
                break
        if hit is None and seed["addr"] is not None:
            hit, _s, _e = emitted_name_for(emitted, seed["addr"])
        if hit is None:
            gaps.append(seed)
        else:
            named.add(hit)

    print("manifest functions: %d" % len(seeds))
    print("emitted functions: %d" % len(emitted))
    print("dispatch entries: %d distinct addresses" % len(dispatch))
    print("manifest functions without emitted code: %d" % len(gaps))
    for seed in gaps[:20]:
        print("  gap name=%s addr=%s" % (seed["name"], seed["addr"]))
    orphans = [n for n in emitted if n not in named]
    print("emitted functions the manifest does not name: %d" % len(orphans))
    for name in sorted(orphans)[:20]:
        start, end, src, line = emitted[name]
        print("  orphan %s 0x%08X..0x%08X (%s:%d)" % (name, start, end, src, line))

    if args.frontier:
        addr = parse_addr(args.frontier)
        name, start, end = emitted_name_for(emitted, addr)
        print("frontier 0x%08X:" % addr)
        if name is None:
            print("  no emitted function covers this address")
            return 1
        print("  emitted %s 0x%08X..0x%08X size=%d" % (name, start, end, end - start))
        print("  dispatch entry present: %s" % ("yes" if addr in dispatch else "no"))
        if addr not in dispatch:
            print("  nearest dispatch starts below: 0x%08X"
                  % (max((a for a in dispatch if a < addr), default=0)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
