import json
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import dqixsave  # noqa: E402

MARKER = b"DRAGON QUEST IX\x00"
SLOT = 32768
DATA = 28508
TAG = b"testtag\x00"


def build_slot(
    data=None,
    tag=TAG,
    version=0x0100,
    field16=0x1234,
    field20=0x00000000,
    marker=True,
):
    if data is None:
        data = bytes(DATA)
    slot = bytearray(SLOT)
    slot[0:16] = MARKER if marker else b"\xff" * 16
    struct.pack_into("<H", slot, 0x14, version)
    struct.pack_into("<H", slot, 0x16, field16)
    slot[0x18:0x20] = tag
    struct.pack_into("<I", slot, 0x20, field20)
    slot[0x88:0x88 + DATA] = data
    slot[0x6FE4:0x6FF4] = bytes(16)
    slot[0x6FF4:] = b"\xff" * (SLOT - 0x6FF4)
    struct.pack_into("<I", slot, 0x10, zlib.crc32(slot[0x14:0x24]))
    struct.pack_into("<I", slot, 0x24, zlib.crc32(slot[0x28:0x84]))
    struct.pack_into("<I", slot, 0x84, zlib.crc32(slot[0x88:0x88 + DATA]))
    return bytes(slot)


def build(slot0=None, slot1=None):
    return ((build_slot() if slot0 is None else slot0)
            + (build_slot(marker=False) if slot1 is None else slot1))


class SaveParseTests(unittest.TestCase):
    def test_minimal_image(self):
        image = dqixsave.parse(build(), "minimal.sav")
        self.assertEqual(image.size, 65536)
        self.assertEqual(len(image.slots), 2)
        self.assertEqual(image.active, (0,))
        self.assertTrue(image.crc_ok)
        self.assertTrue(image.slots[0].marker)
        self.assertFalse(image.slots[1].marker)
        self.assertEqual(image.slots[0].header.version, 0x0100)
        self.assertEqual(image.slots[0].header.field_16, 0x1234)
        self.assertEqual(image.slots[0].header.field_20, 0x00000000)
        self.assertEqual(image.slots[0].header.tag, TAG)
        self.assertIsNone(image.slots[0].data_last_nonzero)

    def test_all_three_windows_are_checked(self):
        slot = dqixsave.parse(build()).slots[0]
        self.assertTrue(slot.header_crc)
        self.assertTrue(slot.data_crc)
        self.assertTrue(slot.reserved_crc)
        self.assertTrue(slot.trailer_zero)
        self.assertTrue(slot.padding_ff)

    def test_last_nonzero_offset(self):
        data = bytearray(DATA)
        data[10] = 0xAA
        data[100] = 0xBB
        image = dqixsave.parse(build(slot0=build_slot(data=bytes(data))))
        self.assertEqual(image.slots[0].data_last_nonzero, 0x88 + 100)

    def test_second_slot_crcs_are_reported(self):
        slot1 = build_slot(marker=False)
        corrupt = bytearray(slot1)
        corrupt[0x88 + 3] ^= 0xFF
        image = dqixsave.parse(build(slot1=bytes(corrupt)))
        self.assertFalse(image.slots[1].marker)
        self.assertFalse(image.slots[1].data_crc)
        self.assertTrue(image.slots[1].header_crc)

    def test_rejects_wrong_size(self):
        with self.assertRaisesRegex(dqixsave.SaveError, "65536"):
            dqixsave.parse(build()[:-1])

    def test_rejects_missing_marker(self):
        both_blank = build_slot(marker=False) * 2
        with self.assertRaisesRegex(dqixsave.SaveError, "marker"):
            dqixsave.parse(both_blank)

    def test_verify_fails_on_data_byte(self):
        corrupt = bytearray(build())
        corrupt[0x88 + 0x100] ^= 0x01
        image = dqixsave.parse(bytes(corrupt))
        self.assertFalse(image.slots[0].data_crc)
        self.assertFalse(image.crc_ok)

    def test_verify_fails_on_header_field(self):
        corrupt = bytearray(build())
        corrupt[0x16] ^= 0x01
        image = dqixsave.parse(bytes(corrupt))
        self.assertFalse(image.slots[0].header_crc)
        self.assertFalse(image.crc_ok)


class SaveCliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.good = self.root / "good.sav"
        self.good.write_bytes(build())

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixsave.py"), *args],
            capture_output=True,
            text=True,
        )

    def test_structure_reports_fields_not_data(self):
        result = self.run_tool(str(self.good))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("slots         2 (active: 0)", result.stdout)
        self.assertIn("marker=yes", result.stdout)
        self.assertIn("marker=no", result.stdout)
        self.assertIn(TAG.hex(), result.stdout)
        self.assertNotIn("testtag", result.stdout)

    def test_verify_passes(self):
        result = self.run_tool(str(self.good), "--verify")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("verify        PASS", result.stdout)

    def test_verify_fails(self):
        corrupt = bytearray(self.good.read_bytes())
        corrupt[0x88 + 5] ^= 0xFF
        self.good.write_bytes(bytes(corrupt))
        result = self.run_tool(str(self.good), "--verify")
        self.assertEqual(result.returncode, 1)
        self.assertIn("verify        FAIL", result.stdout)

    def test_copy_is_byte_identical_and_keeps_input(self):
        before = self.good.read_bytes()
        out = self.root / "copy.sav"
        result = self.run_tool(str(self.good), "--copy", str(out))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(out.read_bytes(), before)
        self.assertEqual(self.good.read_bytes(), before)
        self.assertIn("wrote", result.stdout)

    def test_reseal_restores_a_stored_crc(self):
        original = self.good.read_bytes()
        corrupt = bytearray(original)
        struct.pack_into("<I", corrupt, 0x84, 0xDEADBEEF)
        self.good.write_bytes(bytes(corrupt))
        result = self.run_tool(str(self.good), "--copy",
                               str(self.root / "resealed.sav"), "--reseal")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.root / "resealed.sav").read_bytes(), original)
        self.assertEqual(self.good.read_bytes(), bytes(corrupt))

    def test_reseal_does_not_touch_data(self):
        data = bytearray(DATA)
        data[0] = 0x7F
        self.good.write_bytes(build(slot0=build_slot(data=bytes(data))))
        corrupt = bytearray(self.good.read_bytes())
        corrupt[0x88 + 100] = 0x55
        self.good.write_bytes(bytes(corrupt))
        result = self.run_tool(str(self.good), "--copy",
                               str(self.root / "resealed.sav"), "--reseal")
        self.assertEqual(result.returncode, 0, result.stderr)
        resealed = (self.root / "resealed.sav").read_bytes()
        self.assertEqual(resealed[0x88 + 100], 0x55)
        self.assertEqual(dqixsave.parse(resealed).crc_ok, True)

    def test_reseal_requires_copy(self):
        result = self.run_tool(str(self.good), "--reseal")
        self.assertEqual(result.returncode, 2)
        self.assertIn("--reseal requires --copy", result.stderr)

    def test_refuses_destination_inside_repository(self):
        inside = ROOT / "dist" / "dqixsave-test.sav"
        result = self.run_tool(str(self.good), "--copy", str(inside))
        self.assertEqual(result.returncode, 2)
        self.assertIn("inside the repository", result.stderr)
        self.assertFalse(inside.exists())

    def test_refuses_to_overwrite_input(self):
        result = self.run_tool(str(self.good), "--copy", str(self.good))
        self.assertEqual(result.returncode, 2)
        self.assertIn("refusing", result.stderr)

    def test_json_report(self):
        result = self.run_tool(str(self.good), "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["size"], 65536)
        self.assertEqual(report["active"], [0])
        self.assertTrue(report["crc_ok"])
        self.assertEqual(report["slots"][0]["header"]["version"], 0x0100)

    def test_bad_file_returns_parse_error(self):
        bad = self.root / "bad.sav"
        bad.write_bytes(b"not a save image")
        result = self.run_tool(str(bad))
        self.assertEqual(result.returncode, 2)
        self.assertIn("error:", result.stderr)


def write_corpus(directory, blocks):
    directory.mkdir(parents=True, exist_ok=True)
    for index, data in enumerate(blocks):
        (directory / ("%03d.sav" % index)).write_bytes(
            build(slot0=build_slot(data=data)))


def map_of(*blocks):
    return dqixsave.build_map("corpus", [bytes(block) for block in blocks])


class SaveMapTests(unittest.TestCase):
    def test_varying_runs_split_at_constant_bytes(self):
        first = bytearray(DATA)
        second = bytearray(DATA)
        second[5] = 0x11
        second[7] = 0x22
        field_map = map_of(first, second)
        self.assertEqual(field_map.images, 2)
        self.assertEqual(field_map.distinct, 2)
        self.assertEqual(field_map.varying_bytes, 2)
        self.assertEqual(
            [(run.start, run.length) for run in field_map.varying],
            [(5, 1), (7, 1)])
        self.assertEqual(field_map.varying[0].minimum, 0x00)
        self.assertEqual(field_map.varying[0].maximum, 0x11)
        self.assertEqual(field_map.varying[0].distinct, 2)
        self.assertIsNone(field_map.varying[0].fill)

    def test_constant_runs_shorter_than_eight_are_hidden(self):
        first = bytearray(DATA)
        second = bytearray(DATA)
        second[5] = 0x11
        second[7] = 0x22
        field_map = map_of(first, second)
        self.assertEqual(
            [(run.start, run.length) for run in field_map.constant],
            [(8, DATA - 8)])
        self.assertEqual(field_map.constant[0].fill, 0x00)
        self.assertEqual(field_map.constant[0].distinct, 1)

    def test_constant_fill_value_is_reported(self):
        first = bytearray(b"\x01" * DATA)
        second = bytearray(first)
        second[0] = 0x00
        field_map = map_of(first, second)
        self.assertEqual(
            [(run.start, run.length, run.fill)
             for run in field_map.constant],
            [(1, DATA - 1, 0x01)])

    def test_a_mixed_constant_stretch_splits_by_byte_value(self):
        block = bytearray((b"\xff" * 10 + b"\x0f" * 10) * (DATA // 20)
                          + b"\xff" * (DATA % 20))
        field_map = map_of(block, bytearray(block))
        self.assertEqual(field_map.varying, ())
        runs = [(run.start, run.length, run.fill)
                for run in field_map.constant]
        self.assertEqual(runs[:2], [(0, 10, 0xFF), (10, 10, 0x0F)])
        self.assertTrue(all(run.fill is not None
                            for run in field_map.constant))

    def test_identical_images_have_no_varying_run(self):
        field_map = map_of(bytearray(DATA), bytearray(DATA))
        self.assertEqual(field_map.varying, ())
        self.assertEqual(field_map.varying_bytes, 0)
        self.assertEqual(field_map.distinct, 1)
        self.assertEqual((field_map.progress_bits, field_map.cleared_bits),
                         (0, 0))

    def test_text_runs_are_reported_and_counted(self):
        first = bytearray(DATA)
        second = bytearray(DATA)
        for block in (first, second):
            block[10:15] = b"\x21\x22\x23\x24\x00"
        field_map = map_of(first, second)
        self.assertEqual(
            [(run.start, run.length, run.files, run.distinct)
             for run in field_map.text],
            [(10, 4, 2, 1)])
        self.assertEqual(field_map.text_runs, 1)

    def test_a_lone_text_run_is_not_in_half_the_images(self):
        first = bytearray(DATA)
        first[10:15] = b"\x21\x22\x23\x24\x00"
        field_map = map_of(first, bytearray(DATA), bytearray(DATA))
        self.assertEqual(field_map.text_runs, 1)
        self.assertEqual(field_map.text, ())

    def test_varying_text_run_has_no_preview(self):
        first = bytearray(DATA)
        second = bytearray(DATA)
        for block, char in ((first, 0x21), (second, 0x22)):
            block[10:14] = bytes([char]) * 4
            block[14] = 0x00
        field_map = map_of(first, second)
        self.assertEqual(len(field_map.varying), 1)
        run = field_map.varying[0]
        self.assertEqual((run.start, run.length), (10, 4))
        self.assertTrue(run.text)
        self.assertEqual(run.preview, b"")
        self.assertIn("text\n", dqixsave.format_map(field_map) + "\n")

    def test_plain_data_run_keeps_a_bounded_preview(self):
        first = bytearray(DATA)
        second = bytearray(DATA)
        second[10:16] = b"\x80\x81\x82\x83\x84\x85"
        field_map = map_of(first, second)
        run = field_map.varying[0]
        self.assertFalse(run.text)
        self.assertEqual(run.preview, bytes.fromhex("00000000"))
        self.assertEqual(len(run.preview), dqixsave.PREVIEW_BYTES)

    def test_progress_bits_only_count_one_way_changes(self):
        first = bytearray(DATA)
        second = bytearray(DATA)
        second[20] = 0x01
        first[21] = 0x01
        field_map = map_of(first, second)
        self.assertEqual(field_map.progress_bits, 1)
        self.assertEqual(field_map.cleared_bits, 1)

    def test_a_bit_that_flips_back_is_not_counted(self):
        blocks = [bytearray(DATA) for _ in range(3)]
        blocks[0][20] = 0x01
        blocks[1][20] = 0x00
        blocks[2][20] = 0x01
        field_map = map_of(*blocks)
        self.assertEqual((field_map.progress_bits, field_map.cleared_bits),
                         (0, 0))

    def test_map_requires_two_images(self):
        with self.assertRaisesRegex(dqixsave.SaveError, "at least two"):
            dqixsave.build_map("corpus", [bytes(DATA)])

    def test_map_rejects_a_wrong_block_size(self):
        with self.assertRaisesRegex(dqixsave.SaveError, "data block"):
            dqixsave.build_map("corpus", [b"\x00" * 16, b"\x00" * 16])

    def test_map_json_shape(self):
        first = bytearray(DATA)
        second = bytearray(DATA)
        second[5] = 0x11
        report = dqixsave.map_json(map_of(first, second))
        self.assertEqual(report["images"], 2)
        self.assertEqual(report["data_block"], [0x88, DATA])
        self.assertEqual(report["varying"][0]["start"], 5)
        self.assertEqual(report["varying"][0]["preview"], "00")
        self.assertEqual(report["constant"][0]["fill"], 0)

    def test_corpus_reads_the_current_slot_only(self):
        first = bytearray(DATA)
        second = bytearray(DATA)
        second[5] = 0x11
        with tempfile.TemporaryDirectory() as tmp:
            write_corpus(Path(tmp), [first, second])
            blocks = dqixsave.corpus(Path(tmp))
        self.assertEqual(len(blocks), 2)
        self.assertEqual(blocks[0][1], bytes(first))
        self.assertEqual(blocks[1][1], bytes(second))

    def test_corpus_rejects_a_single_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            write_corpus(Path(tmp), [bytearray(DATA)])
            with self.assertRaisesRegex(dqixsave.SaveError, "at least two"):
                dqixsave.corpus(Path(tmp))

    def test_corpus_rejects_an_empty_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(dqixsave.SaveError, "at least two"):
                dqixsave.corpus(Path(tmp))

    def test_corpus_rejects_a_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "one.sav"
            path.write_bytes(build())
            with self.assertRaisesRegex(dqixsave.SaveError, "not a directory"):
                dqixsave.corpus(path)


class SaveMapCliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.corpus = self.root / "saves"
        first = bytearray(DATA)
        second = bytearray(DATA)
        second[5] = 0x11
        first[10:15] = b"\x21\x21\x21\x21\x00"
        second[10:15] = b"\x22\x22\x22\x22\x00"
        write_corpus(self.corpus, [first, second])

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixsave.py"), *args],
            capture_output=True,
            text=True,
        )

    def test_map_prints_the_header_and_runs(self):
        result = self.run_tool("--map", str(self.corpus))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("images        2 (distinct data blocks: 2)",
                      result.stdout)
        self.assertIn("varying       5 B in 2 runs", result.stdout)
        self.assertIn("0x0005..0x0005", result.stdout)
        self.assertIn("0x000A..0x000D", result.stdout)
        self.assertIn("text-style runs", result.stdout)
        self.assertIn("0x000A..0x000D", result.stdout)

    def test_map_json_report(self):
        result = self.run_tool("--map", str(self.corpus), "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["images"], 2)
        self.assertEqual(report["varying_bytes"], 5)
        self.assertEqual(report["varying"][0]["start"], 5)
        self.assertEqual(report["text"][0]["files"], 2)

    def test_map_writes_nothing(self):
        before = {path.name for path in self.corpus.iterdir()}
        result = self.run_tool("--map", str(self.corpus))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual({path.name for path in self.corpus.iterdir()}, before)

    def test_map_refuses_copy(self):
        result = self.run_tool("--map", str(self.corpus), "--copy",
                               str(self.root / "out.sav"))
        self.assertEqual(result.returncode, 2)
        self.assertIn("apply to one image", result.stderr)
        self.assertFalse((self.root / "out.sav").exists())

    def test_map_refuses_reseal(self):
        result = self.run_tool("--map", str(self.corpus), "--reseal")
        self.assertEqual(result.returncode, 2)
        self.assertIn("apply to one image", result.stderr)

    def test_map_refuses_verify(self):
        result = self.run_tool("--map", str(self.corpus), "--verify")
        self.assertEqual(result.returncode, 2)
        self.assertIn("apply to one image", result.stderr)

    def test_map_refuses_the_repository_root(self):
        result = self.run_tool("--map", str(ROOT))
        self.assertEqual(result.returncode, 2)
        self.assertIn("refusing to scan the repository", result.stderr)

    def test_map_rejects_a_single_image(self):
        lone = self.root / "lone"
        write_corpus(lone, [bytearray(DATA)])
        result = self.run_tool("--map", str(lone))
        self.assertEqual(result.returncode, 2)
        self.assertIn("at least two", result.stderr)

    def test_map_rejects_a_missing_directory(self):
        result = self.run_tool("--map", str(self.root / "missing"))
        self.assertEqual(result.returncode, 2)
        self.assertIn("not a directory", result.stderr)

    def test_requires_an_image_or_a_map(self):
        result = self.run_tool()
        self.assertEqual(result.returncode, 2)
        self.assertIn("give a save image or --map DIR", result.stderr)

    def test_refuses_an_image_and_a_map(self):
        result = self.run_tool(str(self.root / "one.sav"),
                               "--map", str(self.corpus))
        self.assertEqual(result.returncode, 2)
        self.assertIn("--map takes a directory and no image", result.stderr)

    def test_one_image_still_prints_structure(self):
        path = self.root / "one.sav"
        path.write_bytes(build())
        result = self.run_tool(str(path), "--verify")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("marker=yes", result.stdout)
        self.assertIn("verify        PASS", result.stdout)


class SavePairCliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.base = self.root / "base.sav"
        self.change = self.root / "change.sav"

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixsave.py"), *args],
            capture_output=True,
            text=True,
        )

    def image(self, *edits):
        data = bytearray(DATA)
        for offset, value in edits:
            data[offset:offset + len(value)] = value
        return build(slot0=build_slot(data=bytes(data)))

    def write_pair(self, *edits):
        self.base.write_bytes(self.image())
        self.change.write_bytes(self.image(*edits))

    def run_pair(self):
        return self.run_tool("--pair", str(self.base), str(self.change))

    def test_pair_reports_a_one_byte_delta(self):
        self.base.write_bytes(self.image((0x100, b"\x0c")))
        self.change.write_bytes(self.image((0x100, b"\x0d")))
        result = self.run_pair()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("slot 0  header-crc=ok data-crc=ok", result.stdout)
        self.assertIn("differing     1 B in 1 runs", result.stdout)
        self.assertIn("0x0100..0x0100", result.stdout)
        self.assertIn("0x0c -> 0x0d", result.stdout)
        self.assertIn("(delta +1)", result.stdout)

    def test_pair_reports_a_two_byte_delta(self):
        self.base.write_bytes(self.image((0x1D14, b"\xf4\x55")))
        self.change.write_bytes(self.image((0x1D14, b"\x02\x56")))
        result = self.run_pair()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0x55f4 -> 0x5602", result.stdout)
        self.assertIn("(delta +14)", result.stdout)

    def test_pair_hides_a_text_style_run(self):
        self.base.write_bytes(self.image((0x0A, b"\x21\x21\x21\x21\x00")))
        self.change.write_bytes(self.image((0x0A, b"\x22\x22\x22\x22\x00")))
        result = self.run_pair()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("text-style (not shown)", result.stdout)
        self.assertNotIn("0x21", result.stdout)
        self.assertNotIn("0x22", result.stdout)

    def test_pair_hides_a_long_run_values(self):
        self.base.write_bytes(self.image((0x800, b"\x55" * 10)))
        self.change.write_bytes(self.image((0x800, b"\x56" * 10)))
        result = self.run_pair()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0x0800..0x0809", result.stdout)
        self.assertIn("values not shown (over 8 B)", result.stdout)
        self.assertNotIn("->", result.stdout)

    def test_pair_of_identical_images_has_no_run(self):
        self.write_pair()
        result = self.run_pair()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("differing     0 B in 0 runs", result.stdout)

    def test_pair_refuses_a_crc_broken_image(self):
        self.write_pair()
        broken = bytearray(self.change.read_bytes())
        broken[0x88 + 0x100] ^= 0x01
        self.change.write_bytes(bytes(broken))
        result = self.run_pair()
        self.assertEqual(result.returncode, 2)
        self.assertIn("data-crc=BAD", result.stdout)
        self.assertIn("not computed", result.stdout)
        self.assertIn("does not match", result.stderr)

    def test_pair_refuses_a_missing_marker(self):
        self.write_pair()
        self.change.write_bytes(build_slot(marker=False) * 2)
        result = self.run_pair()
        self.assertEqual(result.returncode, 2)
        self.assertIn("marker", result.stderr)

    def test_pair_refuses_another_mode(self):
        self.write_pair()
        out = self.root / "out.sav"
        result = self.run_tool("--pair", str(self.base), str(self.change),
                               "--copy", str(out))
        self.assertEqual(result.returncode, 2)
        self.assertIn("no other mode", result.stderr)
        self.assertFalse(out.exists())

    def test_pair_refuses_a_third_image(self):
        self.write_pair()
        result = self.run_tool(str(self.base), "--pair", str(self.base),
                               str(self.change))
        self.assertEqual(result.returncode, 2)
        self.assertIn("no other mode", result.stderr)


if __name__ == "__main__":
    unittest.main()
