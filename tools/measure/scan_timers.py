"""Prints candidate timer-block alignments inside a melonDS state's NDSG section.

Usage: py -3 tools/measure/scan_timers.py <state.mln> [window]

The block NDS::DoSavestate writes is eight 16-byte Timer records (u16 Reload,
u16 Cnt, u32 Counter, u32 CycleShift). This prints, for offsets near the
expected start, the eight (reload, cnt, counter) triples so the alignment that
makes every Cnt use only bits 0-2 and 6-7 can be identified instead of assumed.
No state bytes are written anywhere.
"""
import struct
import sys

if len(sys.argv) < 2:
    print(__doc__)
    sys.exit(2)

path = sys.argv[1]
window = int(sys.argv[2]) if len(sys.argv) > 2 else 48

with open(path, "rb") as handle:
    data = handle.read()

assert data[:4] == b"MELN"
sections = []
at = 0x10
while at + 16 <= len(data):
    magic = data[at:at + 4]
    if magic == b"\x00\x00\x00\x00":
        break
    length = struct.unpack_from("<I", data, at + 4)[0]
    sections.append((magic, at + 16, length - 16))
    at += length
ndsg = next((s for s in sections if s[0] == b"NDSG"), None)
if ndsg is None:
    print("no NDSG section")
    sys.exit(1)

base = ndsg[1]
expected = (4 + 0x1000000 + 0x8000 + 0x10000 + 4 + 32 + 2 + 24 + 8 + 6 + 10 +
            152 + 8)
print("NDSG data at 0x%X, expected timer block at 0x%X" % (base, expected))


def sane(cnt):
    return (cnt & ~0x00C7) == 0


for delta in range(-window, window + 1):
    offset = expected + delta
    recs = []
    ok = True
    for i in range(8):
        rec = base + offset + i * 16
        if rec + 16 > len(data):
            ok = False
            break
        reload_, cnt, counter = struct.unpack_from("<HHI", data, rec)
        recs.append((reload_, cnt, counter))
        if not sane(cnt):
            ok = False
    if not ok:
        continue
    print("offset %+d (0x%X): " % (delta, offset) +
          " ".join("(%04X,%04X,%u)" % r for r in recs[:4]))
