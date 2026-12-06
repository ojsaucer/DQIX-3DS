import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))

import dqixarm9  # noqa: E402


class Arm9Tests(unittest.TestCase):
    def rom(self, payload: bytes, size: int | None = None) -> bytes:
        header = bytearray(0x1000)
        header[0x00:0x04] = b"TEST"
        header[0x20:0x24] = (0x4000).to_bytes(4, "little")
        header[0x24:0x28] = (0x02000800).to_bytes(4, "little")
        header[0x28:0x2C] = (0x02000000).to_bytes(4, "little")
        header[0x2C:0x30] = (
            len(payload) if size is None else size
        ).to_bytes(4, "little")
        return bytes(header) + b"\x00" * (0x4000 - len(header)) + payload

    def test_reads_header_fields(self) -> None:
        image, fields = dqixarm9.read_arm9(self.rom(b"CODE1234"))
        self.assertEqual(image, b"CODE1234")
        self.assertEqual(fields["offset"], 0x4000)
        self.assertEqual(fields["entry"], 0x02000800)
        self.assertEqual(fields["load"], 0x02000000)
        self.assertEqual(fields["size"], 8)

    def test_takes_the_declared_region(self) -> None:
        image, _ = dqixarm9.read_arm9(self.rom(b"ABCDEFGH", size=5))
        self.assertEqual(image, b"ABCDE")

    def test_rejects_compressed_stream(self) -> None:
        stream = bytearray(0x1000 + 4)
        header = bytearray(0x1000)
        header[0x20:0x24] = (0x4000).to_bytes(4, "little")
        header[0x24:0x28] = (0x02000800).to_bytes(4, "little")
        header[0x2C:0x30] = (0x10).to_bytes(4, "little")
        stream = bytes(header) + b"\x00" * (0x4000 - 0x1000)
        payload = bytes([0x10]) + (0x10).to_bytes(3, "little")
        payload += (0x10).to_bytes(4, "little") + (0x100).to_bytes(4, "little")
        payload += b"\x00" * 4
        with self.assertRaisesRegex(dqixarm9.Arm9Error, "stored compressed"):
            dqixarm9.read_arm9(stream + payload)

    def test_rejects_misaligned_entry(self) -> None:
        rom = bytearray(self.rom(b"\x00" * 4))
        rom[0x24:0x28] = (0x02000802).to_bytes(4, "little")
        with self.assertRaisesRegex(dqixarm9.Arm9Error, "not 4-byte aligned"):
            dqixarm9.read_arm9(bytes(rom))

    def test_rejects_offset_inside_header(self) -> None:
        rom = bytearray(self.rom(b"\x00" * 4))
        rom[0x20:0x24] = (0x10).to_bytes(4, "little")
        with self.assertRaisesRegex(dqixarm9.Arm9Error, "outside the dump"):
            dqixarm9.read_arm9(bytes(rom))

    def test_rejects_size_past_the_dump(self) -> None:
        rom = bytearray(self.rom(b"\x00" * 4))
        rom[0x2C:0x30] = (0x100).to_bytes(4, "little")
        with self.assertRaisesRegex(dqixarm9.Arm9Error, "size 0x100"):
            dqixarm9.read_arm9(bytes(rom))

    def test_itcm_slice(self) -> None:
        image = bytes(range(64))
        self.assertEqual(dqixarm9.slice_itcm(image, 32, 16), bytes(range(32, 48)))
        with self.assertRaisesRegex(dqixarm9.Arm9Error, "outside the image"):
            dqixarm9.slice_itcm(image, 60, 16)


if __name__ == "__main__":
    unittest.main()
