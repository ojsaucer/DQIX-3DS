#!/usr/bin/env python3
"""Generate ROM-free fixtures for the host test suite.

Everything here is synthetic. Packages are written through tools/dqx3.py, the
same writer used by tools/dqixpack.py, so the C reader is cross-validated
against the production host implementation on every test run.
"""
import struct
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[2] / "tools"
sys.path.insert(0, str(TOOLS))

import dqx3  # noqa: E402


def build_pack() -> bytes:
    tiles = bytes(i & 0xFF for i in range(128))
    return dqx3.write_pack(
        dqx3.Pack(
            rom_sha1=bytes(range(20)),
            build_id=b"m1fix",
            entries=[
                dqx3.Entry("ui/font.bin", dqx3.TYPE_IDS["ui"], 2, b"ui-font-fixture"),
                dqx3.Entry("textures/tiles.bin", dqx3.TYPE_IDS["texture"], 6, tiles),
                dqx3.Entry("audio/silence.pcm", dqx3.TYPE_IDS["audio"], 1, b"\x00" * 64),
            ],
        )
    )


def build_rom() -> bytes:
    rom = bytearray(b"\xFF" * 0x4218)
    rom[0:0x200] = b"\x00" * 0x200
    rom[0x00:0x0C] = b"DRAGON QUEST"
    rom[0x0C:0x10] = b"YDQE"
    rom[0x10:0x12] = b"YJ"
    rom[0x12] = 0
    rom[0x13] = 0
    rom[0x14] = 0x0A
    for offset, value in (
        (0x20, 0x4000), (0x24, 0x02000800), (0x28, 0x02000000), (0x2C, 0x100),
        (0x30, 0x4100), (0x34, 0x02380000), (0x38, 0x02380000), (0x3C, 0x80),
        (0x40, 0x4200), (0x44, 0x10), (0x48, 0x4210), (0x4C, 0x08),
        (0x6C, 0x4218), (0x70, 0x4000),
    ):
        struct.pack_into("<I", rom, offset, value)
    return bytes(rom)


def build_nitrofs_rom() -> bytes:
    """A synthetic ROM with a real two-directory NitroFS tree and FAT.

    Root holds one file and the sub-directory; the sub-directory holds two
    files. Layout follows GBATEK: main table 8 bytes per directory, sub-tables
    terminated by 00h, FAT entries absolute start/end pairs.
    """
    arm9_off, arm9 = 0x200, b"\x00" * 0x20
    arm7_off, arm7 = 0x220, b"\x00" * 0x20
    fnt_off = 0x240

    root_sub = bytearray()
    for name in (b"root.bin",):
        root_sub += bytes([len(name)]) + name
    root_sub += bytes([0x80 | len(b"data")]) + b"data" + struct.pack("<H", 0xF001)
    root_sub += b"\x00"

    data_off = 16 + len(root_sub)
    data_sub = bytearray()
    for name in (b"a.bin", b"b.bin"):
        data_sub += bytes([len(name)]) + name
    data_sub += b"\x00"

    main = struct.pack("<IHH", 16, 0, 2) + struct.pack("<IHH", data_off, 1, 0xF000)
    fnt = bytes(main) + bytes(root_sub) + bytes(data_sub)

    fat_off = (fnt_off + len(fnt) + 3) & ~3
    blobs = (b"ROOT", b"AAAA", b"BBBBBB")
    img = fat_off + 8 * len(blobs)
    fat = bytearray()
    cursor = img
    for blob in blobs:
        fat += struct.pack("<II", cursor, cursor + len(blob))
        cursor += len(blob)

    rom = bytearray(b"\xFF" * cursor)
    rom[0:0x0C] = b"DRAGON QUEST"
    rom[0x0C:0x10] = b"YDQE"
    rom[0x10:0x12] = b"YJ"
    rom[0x14] = 0x0A
    fields = (
        (0x20, arm9_off), (0x24, 0x02000800), (0x28, 0x02000000), (0x2C, len(arm9)),
        (0x30, arm7_off), (0x34, 0x02380000), (0x38, 0x02380000), (0x3C, len(arm7)),
        (0x40, fnt_off), (0x44, len(fnt)), (0x48, fat_off), (0x4C, len(fat)),
        (0x50, 0), (0x54, 0), (0x6C, len(rom)), (0x70, 0x200),
    )
    for offset, value in fields:
        struct.pack_into("<I", rom, offset, value)
    rom[arm9_off:arm9_off + len(arm9)] = arm9
    rom[arm7_off:arm7_off + len(arm7)] = arm7
    rom[fnt_off:fnt_off + len(fnt)] = fnt
    rom[fat_off:fat_off + len(fat)] = fat
    cursor = img
    for blob in blobs:
        rom[cursor:cursor + len(blob)] = blob
        cursor += len(blob)
    return bytes(rom)


def _block(payload: bytes) -> bytes:
    """A raw (method 0) Level-5 block."""
    return struct.pack("<I", len(payload) << 3) + payload


def build_gpc2(raw: bool = True) -> bytes:
    """A synthetic GPC2 archive with three entries, raw or block-wrapped."""
    names_list = ("a.bin", "b.bin", "sub/c.bin")
    payloads = (b"AAAA", b"BBBBBB", b"CC")
    stored = [p if raw else _block(p) for p in payloads]
    padded = [(len(blob) + 3) & ~3 for blob in stored]

    names = b"".join(name.encode() + b"\x00" for name in names_list)
    name_offsets = []
    cursor = 0
    for name in names_list:
        name_offsets.append(cursor)
        cursor += len(name) + 1

    table_block_len = 4 + 12 * len(names_list)
    names_block = _block(names)
    data_base = (0x14 + table_block_len + len(names_block) + 3) & ~3

    table = bytearray()
    data = bytearray()
    for index, blob in enumerate(stored):
        offset_words = len(data) // 4
        low = name_offsets[index] & 0xFF
        high = name_offsets[index] >> 8
        table += struct.pack(
            "<III",
            0x100 + index,
            (low << 24) | offset_words,
            (high << 24) | len(blob),
        )
        data += blob + b"\x00" * (padded[index] - len(blob))

    header = bytearray(0x14)
    header[0:4] = b"GPC2"
    struct.pack_into("<H", header, 0x04, len(names_list))
    struct.pack_into("<I", header, 0x10, 0x10000000 if raw else 0)

    out = bytearray(header)
    out += _block(bytes(table))
    out += names_block
    out += b"\x00" * (data_base - len(out))
    out += data
    return bytes(out)


def build_empty_gpc2() -> bytes:
    """A 0x1C-byte GPC2 with no entries, as seen in the real dump."""
    header = bytearray(0x14)
    header[0:4] = b"GPC2"
    return bytes(header) + _block(b"") + _block(b"")


def build_narc() -> bytes:
    """A synthetic NARC with one root file and one file in a sub-directory."""
    files = (("a.bin", b"AAAA"), ("sub/b.bin", b"BBBBBB"))

    root_sub = bytearray()
    root_sub += bytes([len(b"a.bin")]) + b"a.bin"
    root_sub += bytes([0x80 | len(b"sub")]) + b"sub" + struct.pack("<H", 1)
    root_sub += b"\x00"

    sub_off = 16 + len(root_sub)
    sub_sub = bytearray()
    sub_sub += bytes([len(b"b.bin")]) + b"b.bin"
    sub_sub += b"\x00"

    main = struct.pack("<IHH", 16, 0, 2) + struct.pack("<IHH", sub_off, 1, 0)
    fnt = bytes(main) + bytes(root_sub) + bytes(sub_sub)

    btaf_size = 12 + 8 * len(files)
    btfn_size = 8 + len(fnt)
    data = b"".join(blob for _, blob in files)
    gmif_size = 8 + len(data)
    total = 0x10 + btaf_size + btfn_size + gmif_size

    header = bytearray(0x10)
    header[0:4] = b"NARC"
    struct.pack_into("<HHIHH", header, 0x04, 0xFFFE, 0x0100, total, 0x10, 3)

    btaf = bytearray(b"BTAF")
    btaf += struct.pack("<IHH", btaf_size, len(files), 0)
    cursor = 0
    for _, blob in files:
        btaf += struct.pack("<II", cursor, cursor + len(blob))
        cursor += len(blob)

    btfn = b"BTNF" + struct.pack("<I", btfn_size) + fnt
    gmif = b"GMIF" + struct.pack("<I", gmif_size) + data
    return bytes(header) + bytes(btaf) + btfn + gmif


def build_nat(strings: tuple[str, ...] = ("Hello", "Hi", "")) -> bytes:
    """A synthetic NAT string list: control word, table, string section."""
    section = bytearray()
    offsets = []
    for text in strings:
        offsets.append(len(section))
        section += text.encode("ascii") + b"\x00"

    control = len(strings) | (len(section) << 12)
    out = bytearray(struct.pack("<I", control))
    for index, offset in enumerate(offsets, start=1):
        out += struct.pack("<hH I", index, 0, offset)
    out += section
    return bytes(out)


def build_script() -> bytes:
    """Two instructions: one int parameter, one string parameter."""
    first = bytearray(struct.pack("<HBB", 1, 1, 0x01)) + struct.pack("<i", 7)
    second = bytearray(struct.pack("<HBB", 2, 1, 0x00)) + struct.pack("<I", 0)
    instructions = bytes(first) + bytes(second)
    data_offset = 0x10 + len(instructions)
    header = struct.pack("<IIII", 2, data_offset, 6, 1)
    return header + instructions + b"Hello\x00"


def main() -> int:
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "build/host/fixtures")
    out.mkdir(parents=True, exist_ok=True)
    (out / "sample.dqx3").write_bytes(build_pack())
    (out / "synthetic.nds").write_bytes(build_rom())
    (out / "nitrofs.nds").write_bytes(build_nitrofs_rom())
    (out / "sample.gp2").write_bytes(build_gpc2(raw=True))
    (out / "sample-blocked.gp2").write_bytes(build_gpc2(raw=False))
    (out / "empty.gp2").write_bytes(build_empty_gpc2())
    (out / "sample.narc").write_bytes(build_narc())
    (out / "sample.nat").write_bytes(build_nat())
    (out / "sample-script.bin").write_bytes(build_script())
    print(f"wrote fixtures to {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
