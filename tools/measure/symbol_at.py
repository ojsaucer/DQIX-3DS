"""Names the function that contains an address, from the decompilation's symbols.

Usage: py -3 tools/measure/symbol_at.py <symbols.txt> <addr-hex> [<addr-hex> ...]

The symbols file is the one the bank generator reads (kind:function(arm,size=0xN)
addr:0x...). An address that falls inside no function is reported as such — that
is a real answer, not a miss to paper over.
"""
import re
import sys

if len(sys.argv) < 3:
    print(__doc__)
    sys.exit(2)

pattern = re.compile(r'^(\S+)\s+kind:function\((\w+),size=0x([0-9a-fA-F]+)\)\s+addr:0x([0-9a-fA-F]+)')
functions = []
with open(sys.argv[1], "r", encoding="utf-8", errors="replace") as handle:
    for line in handle:
        match = pattern.match(line)
        if match:
            functions.append((int(match.group(4), 16), int(match.group(3), 16),
                              match.group(1), match.group(2)))

print("symbols: %d functions, %d bytes" % (len(functions),
                                           sum(f[1] for f in functions)))
status = 0
for text in sys.argv[2:]:
    address = int(text, 16)
    hits = [f for f in functions if f[0] <= address < f[0] + f[1]]
    if not hits:
        below = [f for f in functions if f[0] <= address]
        above = [f for f in functions if f[0] > address]
        nearest = (below[-1] if below else None, above[0] if above else None)
        print("0x%08X: inside no function (nearest below %s at 0x%08X, next %s at 0x%08X)"
              % (address,
                 nearest[0][2] if nearest[0] else "-",
                 nearest[0][0] if nearest[0] else 0,
                 nearest[1][2] if nearest[1] else "-",
                 nearest[1][0] if nearest[1] else 0))
        status = 1
        continue
    for addr, size, name, mode in hits:
        print("0x%08X: inside %s (%s, 0x%08X..0x%08X, %d bytes)"
              % (address, name, mode, addr, addr + size, size))
sys.exit(status)
