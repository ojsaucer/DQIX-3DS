import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import dqixoverlay  # noqa: E402

HEADER = 0x200
TABLE_OFF = 0x400
FAT_OFF = 0x900
DATA_OFF = 0x1000
ROM_SIZE = 0x4000
TINY_IDS = {7, 18, 22, 32}


def _entry_size(index: int) -> int:
    return 0x20 if index in TINY_IDS else 0x100


def build_rom(mutate=None) -> bytes:
    data = bytearray(ROM_SIZE)
    data[0:12] = b"DRAGON QUEST"
    data[0x0C:0x10] = b"YDQE"
    data[0x10:0x12] = b"01"
    data[0x14] = 11
    struct.pack_into("<I", data, 0x20, HEADER)
    struct.pack_into("<I", data, 0x24, 0x02000000)
    struct.pack_into("<I", data, 0x28, 0x02000000)
    struct.pack_into("<I", data, 0x2C, 4)
    struct.pack_into("<I", data, 0x30, HEADER + 0x10)
    struct.pack_into("<I", data, 0x34, 0x02380000)
    struct.pack_into("<I", data, 0x38, 0x02380000)
    struct.pack_into("<I", data, 0x3C, 4)
    struct.pack_into("<I", data, 0x40, HEADER + 0x20)
    struct.pack_into("<I", data, 0x44, 8)
    struct.pack_into("<I", data, 0x48, FAT_OFF)
    struct.pack_into("<I", data, 0x4C, 35 * 8)
    struct.pack_into("<I", data, 0x50, TABLE_OFF)
    struct.pack_into("<I", data, 0x54, 35 * 32)
    struct.pack_into("<I", data, 0x6C, ROM_SIZE - 1)
    struct.pack_into("<I", data, 0x70, HEADER)

    cursor = DATA_OFF
    for index in range(35):
        size = _entry_size(index)
        start, end = cursor, cursor + size
        struct.pack_into("<II", data, FAT_OFF + index * 8, start, end)
        ram = 0x02100000 + index * 0x1000
        struct.pack_into(
            "<8I",
            data,
            TABLE_OFF + index * 32,
            index,
            ram,
            size,
            0,
            ram,
            ram + 4,
            index,
            0x01000000 | size,
        )
        data[start:end] = bytes([index]) * size
        cursor = end

    if mutate:
        mutate(data)
    return bytes(data)


class OverlayTableTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.rom_path = self.root / "synthetic.nds"
        self.rom_path.write_bytes(build_rom())

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixoverlay.py"), *args],
            capture_output=True,
            text=True,
        )

    def test_valid_table(self):
        table = dqixoverlay.parse(self.rom_path.read_bytes())
        self.assertEqual(table.count, 35)
        self.assertEqual([entry.overlay_id for entry in table.entries], list(range(35)))
        self.assertTrue(all(entry.compressed for entry in table.entries))
        self.assertEqual(len(table.table_sha256), 64)
        self.assertEqual(len(table.fingerprint), 64)
        self.assertEqual(table.fat_entries, 35)
        self.assertEqual(
            [entry.overlay_id for entry in table.entries if entry.ram_size == 0x20],
            [7, 18, 22, 32],
        )

    def test_35_entries_are_not_the_31_large_overlays(self):
        table = dqixoverlay.parse(self.rom_path.read_bytes())
        # The table count comes from the 0x54 byte size / 32.  Four entries are
        # 0x20-byte units; the other 31 are larger.  A summary must not
        # silently report the large-overlay subset as the table count.
        self.assertEqual(table.count, 35)
        self.assertEqual(sum(1 for entry in table.entries if entry.ram_size > 0x20), 31)

    def test_zero_sinit_is_valid(self):
        def mutate(data):
            struct.pack_into("<II", data, TABLE_OFF + 16, 0, 0)

        table = dqixoverlay.parse(build_rom(mutate))
        self.assertFalse(table.entries[0].has_sinit)

    def test_uncompressed_entry_is_accepted(self):
        def mutate(data):
            flags = struct.unpack_from("<I", data, TABLE_OFF + 28)[0]
            struct.pack_into("<I", data, TABLE_OFF + 28, flags & ~0x01000000)

        table = dqixoverlay.parse(build_rom(mutate))
        self.assertFalse(table.entries[0].compressed)

    def test_rejects_reserved_flags(self):
        def mutate(data):
            flags = struct.unpack_from("<I", data, TABLE_OFF + 28)[0]
            struct.pack_into("<I", data, TABLE_OFF + 28, flags | 0x02000000)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "reserved flag"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_missing_fat_id(self):
        def mutate(data):
            struct.pack_into("<I", data, TABLE_OFF + 24, 35)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "no FAT entry"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_bss_overflow(self):
        def mutate(data):
            struct.pack_into("<II", data, TABLE_OFF + 4, 0xFFFFFFF0, 0x100)
            struct.pack_into("<I", data, TABLE_OFF + 12, 0x100)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "overflows"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_bad_fat_extent(self):
        def mutate(data):
            struct.pack_into("<I", data, FAT_OFF + 4, ROM_SIZE + 1)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "FAT extent"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_bad_sinit_range(self):
        def mutate(data):
            ram = struct.unpack_from("<I", data, TABLE_OFF + 4)[0]
            struct.pack_into("<II", data, TABLE_OFF + 16, ram - 4, ram + 4)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "SInit range"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_overlapping_sinit_ranges(self):
        def mutate(data):
            first = struct.unpack_from("<8I", data, TABLE_OFF)
            second = list(struct.unpack_from("<8I", data, TABLE_OFF + 32))
            second[1] = first[1]
            second[2] = first[2]
            second[4] = first[4]
            second[5] = first[5]
            struct.pack_into("<8I", data, TABLE_OFF + 32, *second)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "SInit range overlaps"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_duplicate_overlay_id(self):
        def mutate(data):
            struct.pack_into("<I", data, TABLE_OFF + 32, 0)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "duplicate overlay id"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_malformed_table_size(self):
        def mutate(data):
            struct.pack_into("<I", data, 0x54, 33)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "multiple of 32"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_table_outside_rom(self):
        def mutate(data):
            struct.pack_into("<I", data, 0x50, ROM_SIZE - 8)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "overlay table outside"):
            dqixoverlay.parse(build_rom(mutate))

    def test_rejects_flags_size_mismatch(self):
        def mutate(data):
            flags = struct.unpack_from("<I", data, TABLE_OFF + 28)[0]
            struct.pack_into("<I", data, TABLE_OFF + 28, flags + 1)

        with self.assertRaisesRegex(dqixoverlay.OverlayError, "does not match FAT"):
            dqixoverlay.parse(build_rom(mutate))

    def test_cli_summary_and_json(self):
        summary = self.run_tool(str(self.rom_path))
        self.assertEqual(summary.returncode, 0, summary.stderr)
        self.assertIn("entries 35", summary.stdout)
        self.assertIn("compressed    35/35", summary.stdout)
        self.assertIn("count note", summary.stdout)

        result = self.run_tool(str(self.rom_path), "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        payload = json.loads(result.stdout)
        self.assertEqual(payload["overlay_table"]["count"], 35)
        self.assertEqual(len(payload["entries"]), 35)
        self.assertEqual(payload["entries"][0]["overlay_id"], 0)
        self.assertEqual(payload["size_classes"]["<=0x20"], 4)

    def test_cli_error_has_no_traceback(self):
        bad = self.root / "bad.nds"
        bad.write_bytes(b"\x00" * 0x100)
        result = self.run_tool(str(bad))
        self.assertEqual(result.returncode, 2)
        self.assertIn("error:", result.stderr)
        self.assertNotIn("Traceback", result.stderr)


if __name__ == "__main__":
    unittest.main()
