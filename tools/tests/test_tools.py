import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tests" / "fixtures"))

import dqx3  # noqa: E402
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
