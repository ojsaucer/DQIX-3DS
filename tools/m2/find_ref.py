#!/usr/bin/env python3
"""Find every place an image can name one address.

Two questions, two answers, so a "no caller" result is not a guess:

  literal  a 32-bit word equal to the address (or the address minus the
           segment load address) anywhere in the file, at any offset.
  branch   an ARM `b`/`bl`, a Thumb `b`/`bl` pair, or an ARM `ldr pc,[pc,#imm]`
           literal load whose target is the address.

Usage:
    find_ref.py ADDR FILE:BASE [FILE:BASE ...]

BASE is the address the first byte of FILE is loaded at. The address is a guest
address: for `arm9.bin` (load 0x02000000) a branch to 0x020CAD04 is a branch
relocation to 0x000CAD04 inside the file.
"""

from __future__ import annotations

import struct
import sys


def words(data: bytes):
    for off in range(0, len(data) - 3, 4):
        yield off, struct.unpack_from("<I", data, off)[0]


def scan(name: str, data: bytes, base: int, addr: int) -> None:
    raw = addr & 0xFFFFFFFF
    rel = (addr - base) & 0xFFFFFFFF
    print(f"--- {name} base=0x{base:08X} bytes={len(data)}")

    hits = 0
    for off, w in words(data):
        if w == raw:
            print(f"literal  file+0x{off:06X} pc=0x{base + off:08X} = 0x{raw:08X}")
            hits += 1
        elif w == rel:
            print(f"literal  file+0x{off:06X} pc=0x{base + off:08X} = 0x{rel:08X} (address - base)")
            hits += 1
    if hits == 0:
        print("literal  none")

    # Unaligned literal pools are legal in ARM data, so scan every byte too.
    needle = struct.pack("<I", raw)
    unaligned = [i for i in range(len(data) - 3) if i % 4 and data[i:i + 4] == needle]
    for off in unaligned:
        print(f"literal* file+0x{off:06X} unaligned = 0x{raw:08X}")

    branches = 0
    for off, w in words(data):
        at = base + off
        # ARM b/bl, cond bits not 1111, bits 27:25 = 101
        if (w >> 25) & 0x7 == 0x5 and (w >> 28) != 0xF:
            imm = w & 0x00FFFFFF
            if imm & 0x00800000:
                imm -= 0x01000000
            target = (at + 8 + (imm << 2)) & 0xFFFFFFFF
            if target == raw:
                kind = "bl" if (w >> 24) & 1 else "b"
                print(f"branch   pc=0x{at:08X} ARM {kind} -> 0x{target:08X}")
                branches += 1
        # ARM ldr pc,[pc,#+/-imm] : cond 010 P=1 U=1 B=0 W=0 L=1 Rn=15 Rd=15
        if (w & 0x0F7F0000) == 0x051F0000 and ((w >> 12) & 0xF) == 0xF:
            off12 = w & 0xFFF
            delta = off12 if (w >> 23) & 1 else -off12
            lit = at + 8 + delta
            if 0 <= lit - base <= len(data) - 4:
                value = struct.unpack_from("<I", data, lit - base)[0]
                if value == raw:
                    print(f"branch   pc=0x{at:08X} ARM ldr pc,=0x{lit:08X} holds 0x{raw:08X}")
                    branches += 1

    # Thumb b/bl pairs: halfwords 11110xxxxxxxxxxx.
    for off in range(0, len(data) - 3, 2):
        h1, h2 = struct.unpack_from("<HH", data, off)
        if (h1 & 0xF800) != 0xF000 or (h2 & 0xE800) != 0xE800:
            continue
        s = (h1 >> 10) & 1
        imm10 = h1 & 0x03FF
        j1 = (h2 >> 13) & 1
        j2 = (h2 >> 11) & 1
        imm11 = h2 & 0x07FF
        i1 = 1 - (j1 ^ s)
        i2 = 1 - (j2 ^ s)
        val = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
        if s:
            val -= 1 << 25
        target = (base + off + 4 + val) & 0xFFFFFFFF
        if target == raw:
            kind = "bl" if (h2 & 0x0800) else "blx/b"
            print(f"branch   pc=0x{base + off:08X} Thumb {kind} -> 0x{target:08X}")
            branches += 1
    if branches == 0 and hits == 0:
        print("branch   none")


def main(argv: list[str]) -> int:
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    addr = int(argv[1], 0)
    for spec in argv[2:]:
        name, _, base_text = spec.rpartition(":")
        try:
            base = int(base_text, 0)
        except ValueError:
            print(f"error: {spec}: BASE must be an integer", file=sys.stderr)
            return 2
        with open(name, "rb") as handle:
            scan(spec, handle.read(), base, addr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
