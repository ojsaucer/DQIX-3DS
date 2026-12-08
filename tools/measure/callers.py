"""Finds the call sites of an ARM function in an ARM9 image.

Usage: py -3 tools/measure/callers.py <arm9.bin> <target-hex> [<base-hex>]

Decodes ARM `BL` (A1, conditional) and `BLX` (immediate) at every 4-byte
aligned word and prints the addresses whose target is the one asked for.
Encoding, from the ARM Architecture Reference Manual (ARMv5TE, A4.1.5 BL and
A4.1.6 BLX):
  BL  cond 1011 imm24        target = pc + 8 + SignExtend(imm24:'00')
  BLX 1111 101H imm24        target = pc + 8 + SignExtend(imm24:'H0')
Only addresses are printed; the image is read, never written, and nothing from
it is copied into the repository.
"""
import struct
import sys

if len(sys.argv) < 3:
    print(__doc__)
    sys.exit(2)

path = sys.argv[1]
target = int(sys.argv[2], 16)
base = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0x02000000

with open(path, "rb") as handle:
    image = handle.read()

hits = []
for offset in range(0, len(image) - 3, 4):
    word = struct.unpack_from("<I", image, offset)[0]
    address = base + offset
    if (word & 0x0F000000) == 0x0B000000:  # BL, any condition
        imm = word & 0x00FFFFFF
        if imm & 0x00800000:
            imm -= 0x01000000
        candidate = (address + 8 + (imm << 2)) & 0xFFFFFFFF
        if candidate == (target & 0xFFFFFFFC):
            hits.append((address, "bl", word >> 28))
    elif (word & 0xFE000000) == 0xFA000000:  # BLX (immediate)
        imm = word & 0x00FFFFFF
        if imm & 0x00800000:
            imm -= 0x01000000
        h = (word >> 24) & 1
        candidate = (address + 8 + (imm << 2) + (h << 1)) & 0xFFFFFFFF
        if (candidate & 0xFFFFFFFC) == (target & 0xFFFFFFFC):
            hits.append((address, "blx", 0xF))

print("image: %d bytes, base 0x%08X, target 0x%08X" % (len(image), base, target))
if not hits:
    print("callers: none")
else:
    print("callers: %d" % len(hits))
    for address, kind, cond in hits:
        print("  0x%08X %s cond=0x%X" % (address, kind, cond))
