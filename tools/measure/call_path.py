"""Walks callers upward from one function, bounded by symbol extents.

Usage: py -3 tools/measure/call_path.py <arm9.bin> <symbols.txt> <addr-hex>
                                         [--depth N] [--out seeds.json]

Each step scans the image for ARM BL/BLX instructions whose target lies inside a
function already in the set, then adds the function containing that call site.
Every function's extent comes from the decompilation's symbol table (name, addr,
size), so a seed is always extent-bounded; overlapping extents are refused
rather than merged. Nothing from the image is copied out: only names, addresses,
sizes and the call-site addresses are printed or written.
"""
import json
import re
import struct
import sys

SYMBOL = re.compile(
    r'^(\S+)\s+kind:function\((\w+),size=0x([0-9a-fA-F]+)\)\s+addr:0x([0-9a-fA-F]+)')
BASE = 0x02000000


def load_symbols(path):
    functions = []
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        for line in handle:
            match = SYMBOL.match(line)
            if match:
                functions.append({
                    "name": match.group(1),
                    "mode": match.group(2),
                    "size": int(match.group(3), 16),
                    "addr": int(match.group(4), 16),
                })
    return functions


def containing(functions, address):
    for function in functions:
        if function["addr"] <= address < function["addr"] + function["size"]:
            return function
    return None


def branches(image):
    """Every ARM BL/BLX target in the image, with the call site's address."""
    for offset in range(0, len(image) - 3, 4):
        word = struct.unpack_from("<I", image, offset)[0]
        address = BASE + offset
        if (word & 0x0F000000) == 0x0B000000:  # BL
            imm = word & 0x00FFFFFF
            if imm & 0x00800000:
                imm -= 0x01000000
            yield address, (address + 8 + (imm << 2)) & 0xFFFFFFFF
        elif (word & 0xFE000000) == 0xFA000000:  # BLX immediate
            imm = word & 0x00FFFFFF
            if imm & 0x00800000:
                imm -= 0x01000000
            h = (word >> 24) & 1
            yield address, (address + 8 + (imm << 2) + (h << 1)) & 0xFFFFFFFF


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) < 3:
        print(__doc__)
        return 2
    image_path, symbols_path, start_text = args[0], args[1], args[2]
    depth_limit = 1
    out_path = None
    if "--depth" in sys.argv:
        depth_limit = int(sys.argv[sys.argv.index("--depth") + 1])
    if "--out" in sys.argv:
        out_path = sys.argv[sys.argv.index("--out") + 1]
    forward = "--forward" in sys.argv

    with open(image_path, "rb") as handle:
        image = handle.read()
    functions = load_symbols(symbols_path)
    start = int(start_text, 16)
    root = containing(functions, start)
    if root is None:
        print("0x%08X is inside no function in %s" % (start, symbols_path))
        return 1

    chosen = {root["addr"]: root}
    frontier = [(root, 0)]
    edges = []
    while frontier:
        function, depth = frontier.pop(0)
        if depth >= depth_limit:
            continue
        low = function["addr"]
        high = low + function["size"]
        for site, target in branches(image):
            if forward:
                # A callee: the branch lives in this function and lands in it.
                if not (low <= site < high):
                    continue
                callee = containing(functions, target & 0xFFFFFFFC)
                if callee is None:
                    edges.append((function["name"], site, None))
                    continue
                edges.append((function["name"], site, callee["name"]))
                if callee["addr"] not in chosen:
                    chosen[callee["addr"]] = callee
                    frontier.append((callee, depth + 1))
                continue
            if not (low <= target < high) or (target & 0xFFFFFFFC) == 0:
                continue
            caller = containing(functions, site)
            if caller is None:
                edges.append((function["name"], site, None))
                continue
            edges.append((function["name"], site, caller["name"]))
            if caller["addr"] not in chosen:
                chosen[caller["addr"]] = caller
                frontier.append((caller, depth + 1))

    ordered = sorted(chosen.values(), key=lambda f: f["addr"])
    total = sum(f["size"] for f in ordered)
    print("root: %s (0x%08X, %d bytes)" % (root["name"], root["addr"], root["size"]))
    print("call path: %d function(s) reached %s, %d bytes"
          % (len(ordered), "downward" if forward else "upward", total))
    for function in ordered:
        print("  0x%08X %-24s %5d bytes" % (function["addr"], function["name"], function["size"]))
    for target_name, site, caller_name in edges:
        if forward:
            # edges are (function, site, callee): the branch is in `function`.
            print("  call at 0x%08X in %s lands in %s"
                  % (site, target_name, caller_name or "no function (data or unmapped)"))
        else:
            print("  call at 0x%08X reaches %s (from %s)"
                  % (site, target_name, caller_name or "no function (data or unmapped)"))

    # Refuse overlapping extents instead of silently merging them.
    for index, first in enumerate(ordered):
        for second in ordered[index + 1:]:
            if first["addr"] + first["size"] > second["addr"]:
                print("refused: %s and %s overlap" % (first["name"], second["name"]))
                return 1

    if out_path:
        payload = {
            "source": ("references/dqix-decomp/config/usa/arm9/symbols.txt via "
                       "tools/measure/call_path.py, walking %s from 0x%08X"
                       % ("down" if forward else "up", start)),
            "arm9_sha1": "c7bd3a50bb95fcd0f4b8469d509718c549ffabc1",
            "load_address": BASE,
            "size": len(image),
            "functions": [
                {"name": f["name"], "addr": f["addr"], "size": f["size"],
                 "mode": f["mode"]}
                for f in ordered
            ],
        }
        with open(out_path, "w", encoding="utf-8") as handle:
            json.dump(payload, handle, indent=1)
            handle.write("\n")
        print("wrote %s: %d functions, %d bytes" % (out_path, len(ordered), total))
    return 0


if __name__ == "__main__":
    sys.exit(main())
