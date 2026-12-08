"""Writes a synthetic native DQSS savestate blob for exercising oracle_blob.

Usage: py -3 tools/make_native_blob.py <out> <pc-hex> <cpsr-hex>

The layout is the one include/dqix3ds/savestate.h documents: a 0x24 header with
magic, version, flags, cpu_bytes, depth, bank id length, payload and total
bytes, CRC-32 over [0x00,0x20) plus the 180-byte CPU payload, then the CPU words
(r[16], cpsr, banked_sp[6], banked_lr[6], banked_spsr[6], r8_12_user[5],
r8_12_fiq[5]). This is a synthetic blob used to exercise the reader; it is not
evidence about any run.
"""
import struct
import sys
import zlib

if len(sys.argv) != 4:
    print(__doc__)
    sys.exit(2)

out_path = sys.argv[1]
pc = int(sys.argv[2], 16)
cpsr = int(sys.argv[3], 16)

payload = 180
total = 0x24 + payload
header = struct.pack(
    "<4sIIIIIIII",
    b"DQSS",
    1,      # version
    1,      # flags
    180,    # cpu_bytes
    0,      # return depth
    0,      # bank id length
    payload,
    total,
    0,      # crc placeholder
)
words = list(range(0x200, 0x210))
words[15] = pc
words.append(cpsr)
words.extend([0] * (45 - len(words)))
body = b"".join(struct.pack("<I", w) for w in words)
assert len(body) == payload
crc = zlib.crc32(header[:0x20] + body) & 0xFFFFFFFF
blob = header[:0x20] + struct.pack("<I", crc) + body
with open(out_path, "wb") as handle:
    handle.write(blob)
print("wrote", out_path, len(blob), "bytes, crc 0x%08X" % crc)
