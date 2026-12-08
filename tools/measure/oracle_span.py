"""Answers whether an address is inside a bank's entry points.

Usage: py -3 tools/measure/oracle_span.py <bank.toml> <pc-hex> [<pc-hex> ...]

The differential can only compare two runs at the same instruction. A melonDS
state's pc is comparable only if the generated bank actually contains that
address, so this prints, for each address, the entry it falls in or the measured
extent of every entry that was checked. Addresses come from the TOML's
[[entry_point]] blocks (addr, size, name), which the bank generator writes from
the decompilation's symbol table.
"""
import re
import sys

if len(sys.argv) < 3:
    print(__doc__)
    sys.exit(2)

path = sys.argv[1]
addresses = [int(a, 16) for a in sys.argv[2:]]

entries = []
current = {}
with open(path, "r", encoding="utf-8") as handle:
    for line in handle:
        line = line.strip()
        if line == "[[entry_point]]":
            if current:
                entries.append(current)
            current = {}
            continue
        match = re.match(r'^(\w+)\s*=\s*(.+)$', line)
        if not match:
            continue
        key, value = match.group(1), match.group(2).strip()
        if key == "addr":
            current["addr"] = int(value, 0)
        elif key == "size":
            current["size"] = int(value, 0)
        elif key == "name":
            current["name"] = value.strip('"')
if current:
    entries.append(current)

entries = [e for e in entries if "addr" in e and "size" in e]
if not entries:
    print("no entry points in", path)
    sys.exit(1)

lo = min(e["addr"] for e in entries)
hi = max(e["addr"] + e["size"] for e in entries)
total = sum(e["size"] for e in entries)
print("bank: %d entries, %d bytes of code, span 0x%08X..0x%08X"
      % (len(entries), total, lo, hi))

status = 0
for address in addresses:
    hit = None
    for entry in entries:
        if entry["addr"] <= address < entry["addr"] + entry["size"]:
            hit = entry
            break
    if hit is None:
        print("0x%08X: outside every entry (nearest covered range is "
              "0x%08X..0x%08X)" % (address, lo, hi))
        status = 1
    else:
        print("0x%08X: inside %s (0x%08X..0x%08X)"
              % (address, hit.get("name", "?"), hit["addr"],
                 hit["addr"] + hit["size"]))
sys.exit(status)
