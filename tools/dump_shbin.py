#!/usr/bin/env python3
"""Dump the real tables of a compiled PICA200 SHBIN and check the output map.

The SHBIN (DVLB) layout used here is the documented one:

  DVLB  0x0 "DVLB", 0x4 u16 DVLE count, 0x8 u32 DVLE offset[count]
  DVLE  0x0 "DVLE", 0x4 u16 version, 0x6 u8 shader type
        0x8 u32 main offset (words), 0xC u32 end-main offset (words)
        0x18 u32 const table offset (+0x1C size, 0x14-byte entries)
        0x20 u32 label table offset (+0x24 size, 0x10-byte entries)
        0x28 u32 output table offset (+0x2C size, 8-byte entries)
        0x30 u32 uniform table offset (+0x34 size, 8-byte entries)
        0x38 u32 symbol table offset (+0x3C size, bytes)

  out entry    u16 type, u16 regID, u8 mask, u8 unk[3]
  uniform      u32 symbolOffset, u16 startReg, u16 endReg

The output type and every field name is checked against libctru's public
`include/3ds/gpu/shbin.h` (DVLE_outEntry_s, DVLE_uniformEntry_s).

Why the check exists: the PICA200 requires each output component that the DVLE
output table configures to be written exactly once by the program. A table mask
of 0x0F with a source that writes only `.xy` is a mismatch, and it is visible
here without a console.

  dump_shbin.py FILE.shbin [--pica FILE.pica]

With --pica the source write set is counted per output alias and compared with
the compiled mask. That source count is a text count, labelled as such; the
mask it is compared against is read from the compiled SHBIN.
"""

from __future__ import annotations

import struct
import sys

OUT_NAMES = {
    0x0: "position",
    0x1: "normalquat",
    0x2: "color",
    0x3: "texcoord0",
    0x4: "texcoord0w",
    0x5: "texcoord1",
    0x6: "texcoord2",
    0x8: "view",
    0x9: "dummy",
}

COMPONENTS = "xyzw"


def u16(data: bytes, off: int) -> int:
    return struct.unpack_from("<H", data, off)[0]


def u32(data: bytes, off: int) -> int:
    return struct.unpack_from("<I", data, off)[0]


def float24(raw: int) -> float:
    """DVLE float24: sign(1) exp(7) mantissa(16), bias 63 (checked on the
    compiled myconst(0,1,-1,0) entry: 0x3F0000 -> 1.0, 0xBF0000 -> -1.0)."""
    sign = -1.0 if raw & 0x800000 else 1.0
    exp = (raw >> 16) & 0x7F
    mant = raw & 0xFFFF
    if exp == 0 and mant == 0:
        return 0.0
    return sign * (1.0 + mant / 65536.0) * (2.0 ** (exp - 63))


def mask_bits(mask: int) -> str:
    if mask == 0:
        return "(none)"
    return "".join(c for i, c in enumerate(COMPONENTS) if mask & (1 << i))


def parse_pica_writes(path: str) -> dict[str, dict[int, int]]:
    """Count source writes per output alias and component."""
    writes: dict[str, dict[int, int]] = {}
    aliases: set[str] = set()
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        lines = handle.readlines()
    for raw in lines:
        line = raw.split(";", 1)[0].strip()
        if not line:
            continue
        parts = line.split()
        if parts[0] == ".out" and len(parts) >= 3:
            aliases.add(parts[1])
            continue
        if parts[0].startswith(".") or len(parts) < 2:
            continue
        dst = parts[1].rstrip(",")
        name, _, mask = dst.partition(".")
        if name not in aliases:
            continue
        width = mask if mask else COMPONENTS
        for i, c in enumerate(COMPONENTS):
            if c in width:
                writes.setdefault(name, {}).setdefault(i, 0)
                writes[name][i] += 1
    return writes


def check_outputs(out_entries, pica_writes, pica_name) -> int:
    failures = 0
    seen_types = {}
    seen_regs = {}
    for kind, reg, mask in out_entries:
        name = OUT_NAMES.get(kind, f"type{kind}")
        if mask == 0:
            print(f"check: {name} has an empty component mask")
            failures += 1
        if kind in seen_types:
            print(f"check: {name} appears twice in the output table")
            failures += 1
        seen_types[kind] = True
        if reg in seen_regs:
            print(f"check: register {reg} is used by {seen_regs[reg]} and {name}")
            failures += 1
        seen_regs[reg] = name
    pos = [(k, r, m) for k, r, m in out_entries if k == 0]
    if not pos:
        print("check: no position output")
        failures += 1
    elif pos[0][2] != 0xF:
        print(f"check: position mask 0x{pos[0][2]:02X} is not 0x0F")
        failures += 1

    if pica_writes is None:
        return failures

    print(f"source: {pica_name} write set (text count, not decoded code)")
    by_alias = pica_writes
    # The .pica alias for each output type is found by the directive order in
    # the source, not by the table, so compare by type using the directive.
    for kind, reg, mask in out_entries:
        name = OUT_NAMES.get(kind, f"type{kind}")
        alias = ALIAS_BY_TYPE.get(kind)
        counts = by_alias.get(alias, {}) if alias else {}
        written = {i: n for i, n in counts.items() if n}
        want = {i for i in range(4) if mask & (1 << i)}
        got = set(written)
        detail = ", ".join(f"{COMPONENTS[i]}x{n}" for i, n in sorted(written.items()))
        if got != want:
            print(f"check: {name} mask 0x{mask:02X} wants {mask_bits(mask)}, "
                  f"source writes {detail or '(nothing)'} -> MISMATCH")
            failures += 1
        elif any(n != 1 for n in written.values()):
            print(f"check: {name} components written more than once: {detail}")
            failures += 1
        else:
            print(f"check: {name} mask 0x{mask:02X} = {mask_bits(mask)}, "
                  f"source writes each once -> ok")
    return failures


ALIAS_BY_TYPE: dict[int, str] = {}


def scan_out_directives(path: str) -> None:
    ALIAS_BY_TYPE.clear()
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        for raw in handle:
            line = raw.split(";", 1)[0].strip()
            parts = line.split()
            if len(parts) >= 3 and parts[0] == ".out":
                type_name = parts[2].split(".", 1)[0]
                for kind, name in OUT_NAMES.items():
                    if name == type_name:
                        ALIAS_BY_TYPE[kind] = parts[1]


def dump(path: str, pica: str | None) -> int:
    with open(path, "rb") as handle:
        data = handle.read()
    if data[:4] != b"DVLB":
        print(f"error: {path}: no DVLB magic", file=sys.stderr)
        return 2
    count = u16(data, 4)
    print(f"file: {path} bytes={len(data)} dvle={count}")
    failures = 0
    for index in range(count):
        offset = u32(data, 8 + index * 4)
        if data[offset:offset + 4] != b"DVLE":
            print(f"error: DVLE {index} at 0x{offset:X} has no magic", file=sys.stderr)
            return 2
        shader_type = data[offset + 6]
        main = u32(data, offset + 0x8)
        end = u32(data, offset + 0xC)
        const_off = u32(data, offset + 0x18)
        const_n = u32(data, offset + 0x1C)
        out_off = u32(data, offset + 0x28)
        out_n = u32(data, offset + 0x2C)
        uni_off = u32(data, offset + 0x30)
        uni_n = u32(data, offset + 0x34)
        sym_off = u32(data, offset + 0x38)
        sym_n = u32(data, offset + 0x3C)
        print(f"dvle {index}: at=0x{offset:X} type={shader_type} "
              f"main={main} end={end} words={end - main}")
        symbols = data[offset + sym_off:offset + sym_off + sym_n]
        for i in range(const_n):
            at = offset + const_off + i * 0x14
            ctype, cid = u16(data, at), u16(data, at + 2)
            raw = [u32(data, at + 4 + j * 4) for j in range(4)]
            shown = ", ".join(f"{float24(v):.6g}" for v in raw)
            print(f"  const[{i}] type={ctype} id=0x{cid:02X} = ({shown})")
        for i in range(uni_n):
            at = offset + uni_off + i * 8
            sym = u32(data, at)
            start, end_reg = u16(data, at + 4), u16(data, at + 6)
            name = symbols[sym:].split(b"\x00", 1)[0].decode("ascii", "replace")
            print(f"  uniform[{i}] {name} regs=0x{start:X}..0x{end_reg:X}")
        out_entries = []
        for i in range(out_n):
            at = offset + out_off + i * 8
            kind, reg = u16(data, at), u16(data, at + 2)
            mask = data[at + 4]
            name = OUT_NAMES.get(kind, f"type{kind}")
            print(f"  out[{i}] {name} reg={reg} mask=0x{mask:02X} "
                  f"({mask_bits(mask)})")
            out_entries.append((kind, reg, mask))
        pica_writes = None
        if pica:
            scan_out_directives(pica)
            pica_writes = parse_pica_writes(pica)
        failures += check_outputs(out_entries, pica_writes,
                                  pica.split("/")[-1] if pica else "")
    print(f"result: {'FAIL' if failures else 'ok'} mismatches={failures}")
    return 1 if failures else 0


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    pica = None
    if "--pica" in argv:
        at = argv.index("--pica")
        pica = argv[at + 1]
        del argv[at:at + 2]
    return dump(argv[1], pica)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
