import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tests" / "fixtures"))

import dqx3  # noqa: E402
import dqixfs  # noqa: E402
import dqixgpc  # noqa: E402
import dqixnarc  # noqa: E402
import dqixnat  # noqa: E402
import dqixopcodes  # noqa: E402
import dqixscript  # noqa: E402
import dqixprobe  # noqa: E402
import l5compress  # noqa: E402
import dqixrom  # noqa: E402
import gen_fixtures  # noqa: E402


class RomIdentifierTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.rom = Path(self.tmp.name) / "synthetic.nds"
        self.rom.write_bytes(gen_fixtures.build_rom())

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixrom.py"), *args],
            capture_output=True,
            text=True,
        )

    def test_json_identity(self):
        result = self.run_tool(str(self.rom), "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        info = json.loads(result.stdout)
        self.assertEqual(info["game_code"], "YDQE")
        self.assertEqual(info["region"], "USA")
        self.assertTrue(info["is_dqix"])
        self.assertEqual(info["arm9"]["entry"], 0x02000800)
        self.assertEqual(info["title"], "DRAGON QUEST")
        self.assertEqual(len(info["sha1"]), 40)

    def test_rejects_non_rom(self):
        bad = Path(self.tmp.name) / "bad.nds"
        bad.write_bytes(b"\x00" * 0x100)
        result = self.run_tool(str(bad))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("error", result.stderr)

    def test_expect_sha1(self):
        digest = __import__("hashlib").sha1(self.rom.read_bytes()).hexdigest()
        self.assertEqual(self.run_tool(str(self.rom), "--expect-sha1", digest).returncode, 0)
        self.assertNotEqual(
            self.run_tool(str(self.rom), "--expect-sha1", "00" * 20).returncode, 0
        )


class NitroFsInventoryTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.rom = gen_fixtures.build_nitrofs_rom()
        self.path = Path(self.tmp.name) / "nitrofs.nds"
        self.path.write_bytes(self.rom)

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args, rom=None):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixfs.py"), str(rom or self.path), *args],
            capture_output=True,
            text=True,
        )

    def test_tree_and_fat(self):
        inv = dqixfs.inventory(self.rom)
        self.assertEqual(
            {entry.path: entry.size for entry in inv.files},
            {"root.bin": 4, "data/a.bin": 4, "data/b.bin": 6},
        )
        self.assertEqual([entry.file_id for entry in inv.files], [0, 1, 2])
        self.assertEqual(len(inv.dirs), 2)
        self.assertEqual(inv.overlays, [])
        self.assertEqual(len(inv.fingerprint), 64)

    def test_summary_cli(self):
        result = self.run_tool("--summary")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("files        3", result.stdout)
        self.assertIn("directories  2", result.stdout)
        self.assertIn("data/a.bin", self.run_tool("--list").stdout)

    def test_json_cli(self):
        result = self.run_tool("--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        data = json.loads(result.stdout)
        self.assertEqual(len(data["files"]), 3)
        self.assertEqual(data["fingerprint"], dqixfs.inventory(self.rom).fingerprint)

    def test_coverage_and_unnamed(self):
        inv = dqixfs.inventory(self.rom)
        self.assertEqual(inv.fat_entries, 3)
        unique, overlapped = dqixfs._coverage(inv.files)
        self.assertEqual(unique, 14)
        self.assertEqual(overlapped, 0)
        self.assertTrue(dqixfs._coverage([]) == (0, 0))

    def test_coverage_detects_overlap(self):
        entries = [
            dqixfs.FileEntry("a", 0, 0, 10),
            dqixfs.FileEntry("b", 1, 5, 10),
            dqixfs.FileEntry("c", 2, 20, 10),
        ]
        unique, overlapped = dqixfs._coverage(entries)
        # [0,10) and [5,15) merge to 15 bytes; [20,30) adds 10; 30 - 25 = 5.
        self.assertEqual((unique, overlapped), (25, 5))

    def test_summary_reports_coverage(self):
        result = self.run_tool("--summary")
        self.assertIn("coverage", result.stdout)
        self.assertIn("without a name", result.stdout)
        self.assertIn("past hdr     0 files", result.stdout)
        self.assertIn("not a limit", result.stdout)
        self.assertNotIn("used", result.stdout.split("header used", 1)[0])

    def test_rejects_file_beyond_rom(self):
        info = dqixrom.parse(self.rom)
        bad = bytearray(self.rom)
        struct.pack_into("<I", bad, info["fat"]["offset"] + 4, len(bad) + 1)
        with self.assertRaises(dqixfs.FsError):
            dqixfs.inventory(bytes(bad))

    def test_rejects_unknown_directory(self):
        bad = bytearray(self.rom)
        struct.pack_into("<H", bad, bad.index(b"data") + 4, 0xF0FF)
        with self.assertRaises(dqixfs.FsError):
            dqixfs.inventory(bytes(bad))

    def test_rejects_invalid_name(self):
        bad = bytearray(self.rom)
        bad[bad.index(b"root.bin")] = ord("/")
        with self.assertRaises(dqixfs.FsError):
            dqixfs.inventory(bytes(bad))

    def test_cli_reports_errors(self):
        tampered = Path(self.tmp.name) / "bad.nds"
        tampered.write_bytes(b"\x00" * 0x100)
        result = self.run_tool(rom=tampered)
        self.assertEqual(result.returncode, 2)
        self.assertIn("error:", result.stderr)


class ExtractTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.rom = self.root / "nitrofs.nds"
        self.rom.write_bytes(gen_fixtures.build_nitrofs_rom())

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixextract.py"), str(self.rom), *args],
            capture_output=True,
            text=True,
        )

    def test_dry_run_lists_without_writing(self):
        result = self.run_tool("--dry-run")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("3 files", result.stdout)
        self.assertIn("data/a.bin", result.stdout)
        self.assertFalse((self.root / "extract").exists())

    def test_extract_subtree_and_manifest(self):
        out = self.root / "extract"
        result = self.run_tool("--out", str(out), "--only", "data")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((out / "data" / "a.bin").read_bytes(), b"AAAA")
        self.assertEqual((out / "data" / "b.bin").read_bytes(), b"BBBBBB")
        self.assertFalse((out / "root.bin").exists())
        manifest = json.loads((out / "manifest.json").read_text())
        self.assertEqual(manifest["file_count"], 2)
        self.assertEqual(manifest["rom_sha1"], __import__("hashlib").sha1(
            self.rom.read_bytes()).hexdigest())
        self.assertEqual(manifest["files"][0]["size"], 4)
        self.assertEqual(len(manifest["files"][0]["sha256"]), 64)

    def test_no_match_is_an_error(self):
        result = self.run_tool("--dry-run", "--only", "nope")
        self.assertEqual(result.returncode, 1)
        self.assertIn("no files match", result.stderr)

    def test_out_required_without_dry_run(self):
        result = self.run_tool("--only", "data")
        self.assertNotEqual(result.returncode, 0)


class ProbeTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.root.joinpath("a.evt").write_bytes(
            b"EVT\x00" + b"TOP-SECRET-DIALOGUE" + b"\x00" * 77
        )
        self.root.joinpath("b.evt").write_bytes(
            b"EVT\x00" + b"\x00" * 96 + b"\x0a\x00\x00\x00"
        )
        self.root.joinpath("c.bin").write_bytes(b"BIN\x00" + b"\x11" * 60)

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixprobe.py"), *args],
            capture_output=True,
            text=True,
        )

    def test_dir_report_aggregates_only(self):
        result = self.run_tool("--dir", str(self.root))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("files        3", result.stdout)
        self.assertIn("0x45565400 'EVT.' x2", result.stdout)
        # The probe must never echo contents beyond the 4-byte magic.
        self.assertNotIn("TOP-SECRET", result.stdout)

    def test_field_classification(self):
        samples = [
            dqixprobe.Sample("x", 100, b"EVT\x00" + struct.pack("<I", 100), b"\x00" * 4),
            dqixprobe.Sample("y", 100, b"EVT\x00" + struct.pack("<I", 8), b"\x00" * 4),
            dqixprobe.Sample("z", 100, b"EVT\x00" + struct.pack("<I", 500), b"\x00" * 4),
        ]
        report = dqixprobe.summarize(samples)
        field = report["fields"][1]
        self.assertEqual(field["offset"], 0x04)
        self.assertEqual(field["equal_size"], 1)
        self.assertEqual(field["within_size"], 1)
        self.assertEqual(field["beyond_size"], 1)

    def test_rom_mode_with_prefix(self):
        rom = Path(self.tmp.name) / "nitrofs.nds"
        rom.write_bytes(gen_fixtures.build_nitrofs_rom())
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixprobe.py"),
             "--rom", str(rom), "--only", "data"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("files        2", result.stdout)
        self.assertIn("x2", result.stdout)

    def test_extension_filter(self):
        self.root.joinpath("d.stb").write_bytes(b"SB2\x00" + b"\x11" * 60)
        result = self.run_tool("--dir", str(self.root), "--ext", "stb")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("files        1", result.stdout)

    def test_empty_directory_errors(self):
        empty = Path(self.tmp.name) / "empty"
        empty.mkdir()
        result = self.run_tool("--dir", str(empty))
        self.assertEqual(result.returncode, 2)
        self.assertIn("no files to probe", result.stderr)


class GpcTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.raw = self.root / "raw.gp2"
        self.raw.write_bytes(gen_fixtures.build_gpc2(raw=True))
        self.blocked = self.root / "blocked.gp2"
        self.blocked.write_bytes(gen_fixtures.build_gpc2(raw=False))

    def tearDown(self):
        self.tmp.cleanup()

    def test_parse_raw_archive(self):
        archive = dqixgpc.parse(self.raw.read_bytes())
        self.assertTrue(archive.raw)
        self.assertEqual([e.name for e in archive.entries], ["a.bin", "b.bin", "sub/c.bin"])
        self.assertEqual([e.size for e in archive.entries], [4, 6, 2])
        self.assertEqual({e.method for e in archive.entries}, {"stored"})

    def test_parse_blocked_entries(self):
        archive = dqixgpc.parse(self.blocked.read_bytes())
        self.assertFalse(archive.raw)
        self.assertEqual([e.size for e in archive.entries], [4, 6, 2])
        self.assertEqual({e.method for e in archive.entries}, {"raw"})

    def test_lz10_back_reference(self):
        block = struct.pack("<I", 6 << 3 | 1) + bytes([0x40, ord("A"), 0x20, 0x00])
        self.assertEqual(l5compress.decompress(block), (b"AAAAAA", len(block)))

    def test_rle_run(self):
        block = struct.pack("<I", 5 << 3 | 4) + bytes([0x82, 0x42])
        self.assertEqual(l5compress.decompress(block), (b"BBBBB", len(block)))

    def test_rejects_non_gpc2(self):
        with self.assertRaises(dqixgpc.GpcError):
            dqixgpc.parse(b"NARC" + b"\x00" * 60)

    def test_accepts_binary_search_step_nibble(self):
        data = bytearray(gen_fixtures.build_gpc2(raw=True))
        struct.pack_into("<H", data, 0x04, 3 | 0x9 << 12)
        archive = dqixgpc.parse(bytes(data))
        self.assertEqual(len(archive.entries), 3)

    def test_empty_archive_is_valid(self):
        archive = dqixgpc.parse(gen_fixtures.build_empty_gpc2(), "empty.gp2")
        self.assertEqual(archive.entries, [])

    def test_extract_writes_entries_and_manifest(self):
        out = self.root / "out"
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixgpc.py"),
             str(self.blocked), "--extract", str(out)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((out / "blocked" / "a.bin").read_bytes(), b"AAAA")
        self.assertEqual((out / "blocked" / "sub" / "c.bin").read_bytes(), b"CC")
        manifest = json.loads((out / "manifest.json").read_text())
        self.assertEqual(manifest["entries"], 3)
        self.assertEqual(manifest["total_bytes"], 12)
        self.assertEqual(len(manifest["files"][0]["sha256"]), 64)

    def test_verify_decodes_every_entry(self):
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixgpc.py"),
             str(self.blocked), "--verify"],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("verified     3 entries decoded, 0 failed", result.stdout)

    def test_verify_reports_stream_that_does_not_expand(self):
        # LZ10 stream yields 6 bytes but the header claims 9, so decoding must
        # fail rather than be trusted.
        stream = struct.pack("<I", 9 << 3 | 1) + bytes([0x40, ord("A"), 0x20, 0x00])
        archive = dqixgpc.Archive(
            path="x.gp2",
            raw=False,
            data=stream,
            entries=[dqixgpc.Entry("a.bin", 0, 0, len(stream), 9, "lz10")],
        )
        ok, problems = dqixgpc.verify_archive(archive)
        self.assertEqual(ok, 0)
        self.assertEqual(len(problems), 1)
        self.assertIn("x.gp2:a.bin", problems[0])

    def test_cli_summary_and_list(self):
        summary = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixgpc.py"), str(self.raw), "--summary"],
            capture_output=True, text=True,
        )
        self.assertEqual(summary.returncode, 0, summary.stderr)
        self.assertIn("archives     1 (0 failed, 0 empty)", summary.stdout)
        self.assertIn("entries      3", summary.stdout)
        self.assertIn("methods      stored 3", summary.stdout)
        listing = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixgpc.py"), str(self.raw), "--list"],
            capture_output=True, text=True,
        )
        self.assertIn("sub/c.bin", listing.stdout)


class NarcTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.narc = self.root / "sample.narc"
        self.narc.write_bytes(gen_fixtures.build_narc())

    def tearDown(self):
        self.tmp.cleanup()

    def test_parse_tree_and_fat(self):
        archive = dqixnarc.parse(self.narc.read_bytes())
        self.assertTrue(archive.named)
        self.assertEqual(
            {entry.path: entry.size for entry in archive.entries},
            {"a.bin": 4, "sub/b.bin": 6},
        )
        first = archive.entries[0]
        self.assertEqual(self.narc.read_bytes()[first.offset:first.offset + first.size], b"AAAA")

    def test_rejects_non_narc(self):
        with self.assertRaises(dqixnarc.NarcError):
            dqixnarc.parse(b"GPC2" + b"\x00" * 60)

    def test_cli_summary_and_list(self):
        summary = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixnarc.py"), str(self.narc)],
            capture_output=True, text=True,
        )
        self.assertEqual(summary.returncode, 0, summary.stderr)
        self.assertIn("archives     1 (0 failed)", summary.stdout)
        self.assertIn("entries      2", summary.stdout)
        self.assertIn("named        1/1 archives", summary.stdout)
        listing = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixnarc.py"), str(self.narc), "--list"],
            capture_output=True, text=True,
        )
        self.assertIn("sub/b.bin", listing.stdout)


class NatTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.nat = self.root / "sample.nat"
        self.nat.write_bytes(gen_fixtures.build_nat())

    def tearDown(self):
        self.tmp.cleanup()

    def test_parse_entries(self):
        nat = dqixnat.parse(self.nat.read_bytes())
        self.assertEqual([entry.index for entry in nat.entries], [1, 2, 3])
        self.assertEqual([entry.length for entry in nat.entries], [5, 2, 0])
        self.assertEqual(nat.string_bytes, 10)
        self.assertEqual(nat.trailing, 0)

    def test_rejects_offset_outside_section(self):
        data = bytearray(gen_fixtures.build_nat())
        struct.pack_into("<I", data, 8, 0x1000)
        with self.assertRaises(dqixnat.NatError):
            dqixnat.parse(bytes(data))

    def test_cli_summary(self):
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixnat.py"), str(self.nat)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("files        1 (0 failed)", result.stdout)
        self.assertIn("entries      3", result.stdout)
        self.assertIn("length       min 0  median 2  max 5", result.stdout)
        self.assertNotIn("Hello", result.stdout)


class ScriptTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.script = self.root / "sample-script.bin"
        self.script.write_bytes(gen_fixtures.build_script())

    def tearDown(self):
        self.tmp.cleanup()

    def test_parse_instructions_and_refs(self):
        script = dqixscript.parse(self.script.read_bytes())
        self.assertEqual(script.instructions, 2)
        self.assertEqual(dict(script.opcodes), {1: 1, 2: 1})
        self.assertEqual(dict(script.params), {"int": 1, "string": 1})
        self.assertEqual(script.string_refs, 1)
        self.assertEqual(script.data_bytes, 6)

    def test_rejects_data_offset_off_by_one(self):
        data = bytearray(gen_fixtures.build_script())
        struct.pack_into("<I", data, 4, struct.unpack_from("<I", data, 4)[0] + 1)
        with self.assertRaises(dqixscript.ScriptError):
            dqixscript.parse(bytes(data))

    def _with_gap(self, gap: bytes) -> bytes:
        base = gen_fixtures.build_script()
        data_offset = struct.unpack_from("<I", base, 4)[0]
        data = bytearray(base[:data_offset]) + bytearray(gap) + bytearray(base[data_offset:])
        struct.pack_into("<I", data, 4, data_offset + len(gap))
        return bytes(data)

    def test_accepts_ff_padding_before_data(self):
        for size in (4, 8, 12):
            script = dqixscript.parse(self._with_gap(b"\xff" * size))
            self.assertEqual(script.instructions, 2)
            self.assertEqual(script.string_refs, 1)

    def test_rejects_non_ff_gap(self):
        with self.assertRaises(dqixscript.ScriptError):
            dqixscript.parse(self._with_gap(b"\xff\xff\x00\xff"))

    def test_rejects_gap_of_16_bytes(self):
        with self.assertRaises(dqixscript.ScriptError):
            dqixscript.parse(self._with_gap(b"\xff" * 16))

    def test_accepts_null_string_reference(self):
        data = bytearray(gen_fixtures.build_script())
        struct.pack_into("<I", data, 28, 0xFFFFFFFF)
        script = dqixscript.parse(bytes(data))
        self.assertEqual(script.string_refs, 0)
        self.assertEqual(script.null_string_refs, 1)

    def test_rejects_string_offset_outside_section(self):
        data = bytearray(gen_fixtures.build_script())
        struct.pack_into("<I", data, 28, 0xFFFF)
        with self.assertRaises(dqixscript.ScriptError):
            dqixscript.parse(bytes(data))

    def test_cli_summary(self):
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixscript.py"), str(self.script)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("scripts      1 (0 failed)", result.stdout)
        self.assertIn("instructions 2", result.stdout)
        self.assertIn("string refs  1", result.stdout)
        self.assertNotIn("Hello", result.stdout)

    def test_cli_dir_skips_extraction_manifest(self):
        (self.root / "manifest.json").write_text("{}")
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixscript.py"),
             "--dir", str(self.root)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("scripts      1 (0 failed)", result.stdout)

    def _extract(self, out: Path, *paths):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixscript.py"),
             *paths, "--strings", str(out)],
            capture_output=True, text=True,
        )

    def test_extract_writes_hex_strings_and_manifest(self):
        out_tmp = tempfile.TemporaryDirectory()
        self.addCleanup(out_tmp.cleanup)
        out = Path(out_tmp.name) / "strings"
        result = self._extract(out, "--dir", str(self.root))
        self.assertEqual(result.returncode, 0, result.stderr)
        target = out / "sample-script.json"
        payload = json.loads(target.read_text(encoding="utf-8"))
        self.assertEqual(payload["strings"], [b"Hello".hex()])
        self.assertEqual(payload["null_refs"], 0)
        manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["encoding"], "hex")
        self.assertEqual(manifest["scripts"], 1)
        self.assertEqual(manifest["refs"], 1)
        self.assertEqual(manifest["strings"], 1)
        self.assertEqual(manifest["distinct"], 1)
        self.assertEqual(manifest["string_bytes"], 5)
        self.assertEqual(manifest["length"], {"min": 5, "median": 5, "max": 5})
        self.assertEqual(
            manifest["files"][0]["sha256"],
            hashlib.sha256(target.read_bytes()).hexdigest(),
        )
        self.assertNotIn("Hello", result.stdout)
        self.assertNotIn(b"Hello".hex(), result.stdout)

    def test_extract_counts_null_references(self):
        data = bytearray(gen_fixtures.build_script())
        struct.pack_into("<I", data, 28, 0xFFFFFFFF)
        self.script.write_bytes(bytes(data))
        out_tmp = tempfile.TemporaryDirectory()
        self.addCleanup(out_tmp.cleanup)
        out = Path(out_tmp.name) / "strings"
        result = self._extract(out, str(self.script))
        self.assertEqual(result.returncode, 0, result.stderr)
        payload = json.loads((out / "sample-script.json").read_text(encoding="utf-8"))
        self.assertEqual(payload["strings"], [])
        self.assertEqual(payload["null_refs"], 1)
        manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["refs"], 0)
        self.assertEqual(manifest["null_refs"], 1)

    def test_extract_dedupes_repeated_offsets(self):
        first = bytearray(struct.pack("<HBB", 1, 1, 0x00)) + struct.pack("<I", 0)
        second = bytearray(struct.pack("<HBB", 1, 1, 0x00)) + struct.pack("<I", 0)
        instructions = bytes(first) + bytes(second)
        header = struct.pack("<IIII", 2, 0x10 + len(instructions), 6, 1)
        self.script.write_bytes(header + instructions + b"Hello\x00")
        out_tmp = tempfile.TemporaryDirectory()
        self.addCleanup(out_tmp.cleanup)
        out = Path(out_tmp.name) / "strings"
        result = self._extract(out, str(self.script))
        self.assertEqual(result.returncode, 0, result.stderr)
        payload = json.loads((out / "sample-script.json").read_text(encoding="utf-8"))
        self.assertEqual(payload["strings"], [b"Hello".hex()])
        manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["refs"], 2)
        self.assertEqual(manifest["strings"], 1)

    def test_extract_refuses_project_tree(self):
        out = ROOT / "build" / "script-strings-refused"
        result = self._extract(out, str(self.script))
        self.assertEqual(result.returncode, 2)
        self.assertIn("refusing", result.stderr)
        self.assertFalse(out.exists())

    def test_json_never_contains_string_bytes(self):
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixscript.py"),
             str(self.script), "--json"],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("Hello", result.stdout)
        self.assertNotIn(b"Hello".hex(), result.stdout)


class OpcodeTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.script = self.root / "sample-script.bin"
        self.script.write_bytes(gen_fixtures.build_script())

    def tearDown(self):
        self.tmp.cleanup()

    def test_signatures_are_recorded(self):
        script = dqixscript.parse(self.script.read_bytes())
        self.assertEqual(dict(script.signatures), {"0x0001 i": 1, "0x0002 s": 1})

    def test_names_talk_tags_and_parameters(self):
        _, _, params = dqixopcodes.describe("talk", 0x0001, "iiis")
        self.assertEqual(params, ("stage_lo", "stage_hi", "label", "text"))
        _, _, debug_params = dqixopcodes.describe(
            "talk_debug_quest", 0x0002, "iiiis"
        )
        self.assertEqual(
            debug_params, ("quest", "state_test", "time", "label", "text")
        )

    def test_unmatched_arity_falls_back_to_value_names(self):
        name, _, params = dqixopcodes.describe("talk", 0x0002, "iiiss")
        self.assertEqual(name, "talk.quest_line")
        self.assertEqual(
            params, ("value0", "value1", "value2", "value3", "value4")
        )

    def test_unknown_tag_is_not_named(self):
        name, evidence, params = dqixopcodes.describe("talk", 0x0123, "is")
        self.assertEqual(name, "unknown")
        self.assertEqual(evidence, "no reading")
        self.assertEqual(params, ("value0", "value1"))

    def _message_script(self) -> bytes:
        count = struct.pack("<HBB", 0x0066, 1, 0x01) + struct.pack("<I", 2)
        entry = (
            struct.pack("<HBB", 0x0067, 3, 0x05)
            + struct.pack("<III", 152, 15200, 0)
        )
        body = count + entry
        header = struct.pack("<IIII", 2, 0x10 + len(body), 3, 1)
        return header + body + b"Hi\x00"

    def test_message_bank_names_count_and_entries(self):
        script = dqixscript.parse(self._message_script())
        report = dqixopcodes.summarize([script], [])
        self.assertEqual(report["families"], {"message_bank": 1})
        rows = {(row["opcode"], row["family"]): row for row in report["opcodes"]}
        count = rows[("0x0066", "message_bank")]
        self.assertEqual(count["name"], "message.count")
        self.assertEqual(count["signatures"][0]["params"], ["count"])
        self.assertIn("135/135", count["evidence"])
        entry = rows[("0x0067", "message_bank")]
        self.assertEqual(entry["name"], "message.entry")
        self.assertEqual(
            entry["signatures"][0]["params"], ["quest", "message_id", "text"]
        )
        _, _, page_params = dqixopcodes.describe("message_bank", 0x0067, "is")
        self.assertEqual(page_params, ("page", "text"))

    def test_bookshelf_names_fields_and_recipes(self):
        name, evidence, params = dqixopcodes.describe(
            "message_entries", 0x0066, "iiiisss"
        )
        self.assertEqual(name, "bookshelf.entry")
        self.assertEqual(
            params,
            ("map", "bookcase", "book_type", "recipe_book",
             "text0", "text1", "text2"),
        )
        self.assertIn("Bookshelves", evidence)
        _, _, long_params = dqixopcodes.describe(
            "message_entries", 0x0066, "iiiisssiiiiii"
        )
        self.assertEqual(len(long_params), 13)
        self.assertEqual(long_params[-1], "recipe5")

    def test_questmsg_names_every_slot(self):
        name, evidence, params = dqixopcodes.describe(
            "message_bank", 0x0067, "issssssssssss"
        )
        self.assertEqual(name, "message.entry")
        self.assertEqual(
            params,
            ("quest", "name", "offer",
             "progress1", "progress2", "progress3", "progress4",
             "progress5", "progress6", "progress7", "progress8",
             "clear", "hint"),
        )
        self.assertIn("questmsg accessors", evidence)

    def test_comment_records_name_gender_variants(self):
        name, evidence, params = dqixopcodes.describe(
            "message_bank", 0x0067, "iss"
        )
        self.assertEqual(name, "message.entry")
        self.assertEqual(params, ("id", "male_text", "female_text"))
        self.assertIn("chosen by sex", evidence)

    def test_cli_summary_never_prints_text(self):
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixopcodes.py"),
             "--dir", str(self.root)],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("talk.substage_line", result.stdout)
        self.assertIn("0x0001", result.stdout)
        self.assertNotIn("Hello", result.stdout)

    def test_cli_json(self):
        result = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixopcodes.py"),
             "--dir", str(self.root), "--json"],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        rows = {(row["opcode"], row["family"]): row for row in report["opcodes"]}
        self.assertEqual(
            rows[("0x0001", "talk")]["name"], "talk.substage_line"
        )
        self.assertEqual(
            rows[("0x0002", "talk")]["signatures"][0]["types"], "s"
        )

    def test_loader_rejects_missing_directory(self):
        with self.assertRaises(dqixscript.LoadError):
            dqixscript.load_scripts(directory=self.root / "missing")


class PackageTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        (self.root / "assets").mkdir(parents=True)
        (self.root / "assets" / "tiles.bin").write_bytes(bytes(range(64)))
        (self.root / "assets" / "font.bin").write_bytes(b"font")
        self.manifest = self.root / "manifest.json"
        self.manifest.write_text(
            json.dumps(
                {
                    "rom_sha1": "ab" * 20,
                    "build_id": "test",
                    "entries": [
                        {"name": "textures/tiles.bin", "path": "tiles.bin",
                         "type": "texture", "align_log2": 6},
                        {"name": "ui/font.bin", "path": "font.bin",
                         "type": "ui", "align_log2": 2},
                    ],
                }
            )
        )
        self.package = self.root / "out" / "test.dqx3"

    def tearDown(self):
        self.tmp.cleanup()

    def run_tool(self, *args):
        return subprocess.run(
            [sys.executable, str(ROOT / "tools" / "dqixpack.py"), *args],
            capture_output=True,
            text=True,
        )

    def test_roundtrip(self):
        result = self.run_tool(
            "build", str(self.manifest), str(self.root / "assets"), "-o", str(self.package)
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(self.package.exists())
        pack = dqx3.read_pack(self.package.read_bytes())
        self.assertEqual(pack.rom_sha1, bytes.fromhex("ab" * 20))
        self.assertEqual(len(pack.entries), 2)
        self.assertEqual(pack.entries[0].payload, bytes(range(64)))
        self.assertEqual(pack.entries[0].type, dqx3.TYPE_IDS["texture"])
        self.assertEqual(pack.entries[1].offset % 4, 0)
        self.assertEqual(self.run_tool("verify", str(self.package)).returncode, 0)
        self.assertEqual(self.run_tool("list", str(self.package)).returncode, 0)

    def test_corruption_detected(self):
        self.run_tool(
            "build", str(self.manifest), str(self.root / "assets"), "-o", str(self.package)
        )
        data = bytearray(self.package.read_bytes())
        pack = dqx3.read_pack(bytes(data))
        data[pack.entries[0].offset] ^= 0xFF
        self.package.write_bytes(bytes(data))
        result = self.run_tool("verify", str(self.package))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("crc mismatch", result.stdout)

    def test_c_reader_fixture_is_python_written(self):
        # The C test suite reads sample.dqx3, produced by the same writer.
        blob = gen_fixtures.build_pack()
        pack = dqx3.read_pack(blob)
        self.assertEqual(len(pack.entries), 3)
        self.assertEqual(dqx3.verify(blob), [])


if __name__ == "__main__":
    unittest.main()
