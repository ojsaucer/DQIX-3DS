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


def main() -> int:
    out = Path(sys.argv[1] if len(sys.argv) > 1 else "build/host/fixtures")
    out.mkdir(parents=True, exist_ok=True)
    (out / "sample.dqx3").write_bytes(build_pack())
    (out / "synthetic.nds").write_bytes(build_rom())
    print(f"wrote fixtures to {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
