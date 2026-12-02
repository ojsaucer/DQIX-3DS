import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import dqixsb2  # noqa: E402


def build(
    entries=None,
    data=b"\x00" * 16,
    entry_offset=None,
    magic=b"SB2\x00",
    header_size=0x40,
):
    if entries is None:
        entries = [(1, 0)]
    table_count = len(entries)
    data_offset = 0x40 + 8 * table_count
    if entry_offset is None:
        entry_offset = data_offset
    header = (
        magic
        + struct.pack("<IIII", entry_offset, data_offset, header_size, table_count)
        + b"\x00" * 0x2C
    )
    table = b"".join(
        struct.pack("<II", entry_id, data_offset + relative)
        for entry_id, relative in entries
    )
    return header + table + data


class Sb2ParseTests(unittest.TestCase):
    def test_minimal_container(self):
        archive = dqixsb2.parse(build(), "minimal.stb")
        self.assertEqual(archive.table_count, 1)
        self.assertEqual(archive.entries[0].id, 1)
        self.assertEqual(archive.entries[0].offset, 0x48)
        self.assertEqual(archive.entry_offset, 0x48)
        self.assertEqual(archive.data_offset, 0x48)
        self.assertEqual(archive.data_bytes, 16)

    def test_unsorted_ids_and_zero_are_allowed(self):
        blob = build(
            entries=[(9, 0), (0, 16), (3, 32)],
            data=b"\x00" * 64,
        )
        archive = dqixsb2.parse(blob)
        self.assertEqual([entry.id for entry in archive.entries], [9, 0, 3])
        self.assertEqual(
            [entry.offset for entry in archive.entries], [0x58, 0x68, 0x78]
        )

    def test_entry_offset_may_differ_from_data_offset(self):
        blob = build(
            entries=[(5, 0)],
            data=b"\x00" * 32,
            entry_offset=0x50,
        )
        archive = dqixsb2.parse(blob)
        self.assertEqual(archive.entry_offset, 0x50)
        self.assertEqual(archive.data_offset, 0x48)
        self.assertNotEqual(archive.entry_offset, archive.data_offset)

    def test_title_gyalel_shape_is_accepted(self):
        data = b"\x00" * 0x11000
        blob = build(
            entries=[(1, 0x11000 - 0x48)],
            data=data,
            entry_offset=0x10FA4,
        )
        archive = dqixsb2.parse(blob, "title_gyalel.stb")
        self.assertEqual(archive.table_count, 1)
        self.assertEqual(archive.entry_offset, 0x10FA4)
        self.assertEqual(archive.entries[0].offset, 0x11000)

    def test_32_entries(self):
        data = b"\x00" * (16 * 32)
        entries = [(index, index * 16) for index in range(32)]
        archive = dqixsb2.parse(build(entries=entries, data=data))
        self.assertEqual(archive.table_count, 32)
        self.assertEqual(len(archive.entries), 32)
        self.assertEqual(archive.data_bytes, 16 * 32)

    def test_rejects_wrong_magic(self):
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "magic"):
            dqixsb2.parse(build(magic=b"SB3\x00"))

    def test_rejects_header_size(self):
        blob = bytearray(build())
        struct.pack_into("<I", blob, 0x0C, 0x44)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "header_size"):
            dqixsb2.parse(bytes(blob))

    def test_rejects_zero_table_count(self):
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "table_count"):
            dqixsb2.parse(build(entries=[]))

    def test_rejects_data_offset_mismatch(self):
        blob = bytearray(build())
        struct.pack_into("<I", blob, 0x08, 0x50)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "data_offset"):
            dqixsb2.parse(bytes(blob))

    def test_rejects_table_past_eof(self):
        blob = build(entries=[(1, 0), (2, 16)], data=b"\x00" * 32)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "past end"):
            dqixsb2.parse(blob[:0x4C])

    def test_rejects_entry_offset_outside_data(self):
        blob = bytearray(build())
        struct.pack_into("<I", blob, 0x04, len(blob) + 4)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "entry_offset"):
            dqixsb2.parse(bytes(blob))

    def test_rejects_unaligned_entry_offset(self):
        blob = bytearray(build())
        struct.pack_into("<I", blob, 0x04, 0x49)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "entry_offset"):
            dqixsb2.parse(bytes(blob))

    def test_rejects_table_offset_below_data(self):
        blob = bytearray(build())
        struct.pack_into("<I", blob, 0x44, 0x44)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "outside the data"):
            dqixsb2.parse(bytes(blob))

    def test_rejects_table_offset_at_eof(self):
        blob = bytearray(build())
        struct.pack_into("<I", blob, 0x44, len(blob))
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "outside the data"):
            dqixsb2.parse(bytes(blob))

    def test_rejects_unaligned_table_offset(self):
        blob = bytearray(build())
        struct.pack_into("<I", blob, 0x44, 0x49)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "not 4-byte"):
            dqixsb2.parse(bytes(blob))

    def test_rejects_duplicate_ids(self):
        blob = build(entries=[(1, 0), (1, 16)], data=b"\x00" * 32)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "duplicate"):
            dqixsb2.parse(blob)

    def test_rejects_non_multiple_of_four_file_size(self):
        blob = build() + b"\x00"
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "4-byte"):
            dqixsb2.parse(blob)

    def test_rejects_data_region_not_multiple_of_16(self):
        blob = build(data=b"\x00" * 20)
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "multiple of 16"):
            dqixsb2.parse(blob)

    def test_rejects_reserved_header_bytes(self):
        blob = bytearray(build())
        blob[0x14] = 1
        with self.assertRaisesRegex(dqixsb2.Sb2Error, "reserved"):
            dqixsb2.parse(bytes(blob))


class Sb2CliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.good = self.root / "good.stb"
        self.good.write_bytes(build())
        self.bad = self.root / "bad.stb"
        self.bad.write_bytes(b"not an sb2 container")

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixsb2.py"), *args],
            capture_output=True,
            text=True,
        )

    def test_single_file_reports_structure_only(self):
        result = self.run_tool(str(self.good))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("table_count 1", result.stdout)
        self.assertIn("data_offset 0x48", result.stdout)
        self.assertNotIn("secret", result.stdout)

    def test_directory_aggregate_and_json(self):
        result = self.run_tool("--dir", str(self.root))
        self.assertEqual(result.returncode, 1)
        self.assertIn("files        2 (1 failed)", result.stdout)
        self.assertIn("entries      1", result.stdout)
        self.assertNotIn("secret", result.stdout)

        good_only = self.root / "only-good"
        good_only.mkdir()
        (good_only / "good.stb").write_bytes(self.good.read_bytes())
        result = self.run_tool("--dir", str(good_only), "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["files"], 1)
        self.assertEqual(report["entries"], 1)
        self.assertEqual(report["failed"], 0)

    def test_bad_file_returns_parse_error(self):
        result = self.run_tool(str(self.bad))
        self.assertEqual(result.returncode, 2)
        self.assertIn("error:", result.stderr)


if __name__ == "__main__":
    unittest.main()
