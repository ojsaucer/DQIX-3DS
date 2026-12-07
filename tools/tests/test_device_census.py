"""Tests for tools/ctr016/device_census.py (AGENT_QUEUE M2-171).

Every case here is a synthetic ARM image written by the test: no game, no ROM,
no hardware. The census is a static lower bound, so these tests check the
decoder's narrow forms and the honesty lines, not "what the game does".
"""

import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "ctr016" / "device_census.py"
SCRIPT = ROOT / "scripts" / "check_device_census.sh"

LOAD = 0x02000000

sys.path.insert(0, str(TOOL.parent))
import device_census  # noqa: E402


def image_with(words: dict[int, int], size: int = 0x1000) -> bytes:
    data = bytearray(size)
    for offset, word in words.items():
        data[offset:offset + 4] = word.to_bytes(4, "little")
    return bytes(data)


def run_tool(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(TOOL), *args],
        cwd=ROOT, capture_output=True, text=True, check=False,
    )


class FixtureTests(unittest.TestCase):
    def test_fixture_names_one_modeled_and_one_refused_device(self) -> None:
        run = run_tool("--fixture")
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn(
            "device-census: image=synthetic functions=3 touching=2 clean=1 "
            "distinct-devices=2",
            run.stdout,
        )
        self.assertIn(
            "device-census: function=0x02000000 name=fixture_ipc_literal "
            "at=0x02000000 device=0x04000180 modeled=IPCSYNC",
            run.stdout,
        )
        self.assertIn(
            "device-census: function=0x02000020 name=fixture_dispcnt_mov "
            "at=0x02000020 device=0x04000000 modeled=DISPCNT",
            run.stdout,
        )
        # The clean function is never listed.
        self.assertNotIn("function=0x02000010 ", run.stdout)
        # The limit is part of the contract, not a footnote.
        self.assertIn(
            "device-census: limit=pc-relative-literals-only "
            "runtime-computed-addresses-not-seen",
            run.stdout,
        )
        self.assertIn("device-census: result=PASS", run.stdout)

    def test_fixture_is_deterministic(self) -> None:
        first = run_tool("--fixture")
        second = run_tool("--fixture")
        self.assertEqual(first.returncode, 0)
        self.assertEqual(first.stdout, second.stdout)

    def test_no_input_is_a_usage_error(self) -> None:
        run = run_tool()
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("--arm9 PATH or --fixture is required", run.stderr)


class DecoderTests(unittest.TestCase):
    """The narrow forms, including the one that was wrong once."""

    def test_positive_pc_relative_load_reads_the_pool_word(self) -> None:
        # `ldr r3,[pc,#128]` (U=1) whose pool word is IPCSYNC. An earlier mask
        # folded bit 23 into the pattern and decoded this as a downward load,
        # reading a code word as the literal and reporting no device at all.
        words = {0x00: 0xE59F3080, 0x04: 0xE12FFF1E}
        words[0x88] = 0x04000180  # pc(+8)+128 from 0x02000000
        image = image_with(words)
        closure = {
            "load_address": LOAD,
            "functions": [{"addr": LOAD, "size": 0x90, "name": "upward_pool"}],
        }
        with tempfile.TemporaryDirectory() as temp:
            arm9 = Path(temp) / "arm9.bin"
            arm9.write_bytes(image)
            manifest = Path(temp) / "closure.json"
            manifest.write_text(json.dumps(closure), encoding="utf-8")
            run = run_tool("--arm9", str(arm9), "--closure", str(manifest))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("device=0x04000180 modeled=IPCSYNC", run.stdout)
        self.assertIn("touching=1 clean=0", run.stdout)

    def test_a_literal_that_is_not_a_device_is_not_reported(self) -> None:
        # The pool address itself is inside the image; the *word* it loads is
        # 0x02000000, so the function names no device.
        image = image_with({0x00: 0xE59F0000, 0x04: 0xE12FFF1E,
                            0x08: LOAD})
        closure = {
            "load_address": LOAD,
            "functions": [{"addr": LOAD, "size": 12, "name": "pool_is_ram"}],
        }
        with tempfile.TemporaryDirectory() as temp:
            arm9 = Path(temp) / "arm9.bin"
            arm9.write_bytes(image)
            manifest = Path(temp) / "closure.json"
            manifest.write_text(json.dumps(closure), encoding="utf-8")
            run = run_tool("--arm9", str(arm9), "--closure", str(manifest))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("touching=0 clean=1 distinct-devices=0", run.stdout)

    def test_movw_cannot_name_a_device_and_is_not_claimed_to(self) -> None:
        # movw builds 16 bits, so it can never form 0x04000000; the tool says
        # so in its docstring instead of carrying a branch that cannot fire.
        # This image is `movw r1,#0x4000` and names no device.
        image = image_with({0x00: 0xE3041001, 0x04: 0xE12FFF1E})
        closure = {
            "load_address": LOAD,
            "functions": [{"addr": LOAD, "size": 8, "name": "movw_form"}],
        }
        with tempfile.TemporaryDirectory() as temp:
            arm9 = Path(temp) / "arm9.bin"
            arm9.write_bytes(image)
            manifest = Path(temp) / "closure.json"
            manifest.write_text(json.dumps(closure), encoding="utf-8")
            run = run_tool("--arm9", str(arm9), "--closure", str(manifest))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("touching=0 clean=1", run.stdout)


class ManifestTests(unittest.TestCase):
    def test_a_function_outside_the_image_is_skipped_not_guessed(self) -> None:
        image = image_with({0x00: 0xE1A00000})
        closure = {
            "load_address": LOAD,
            "functions": [
                {"addr": 0x02F00000, "size": 8, "name": "elsewhere"},
                {"addr": LOAD, "size": 4, "name": "here"},
            ],
        }
        with tempfile.TemporaryDirectory() as temp:
            arm9 = Path(temp) / "arm9.bin"
            arm9.write_bytes(image)
            manifest = Path(temp) / "closure.json"
            manifest.write_text(json.dumps(closure), encoding="utf-8")
            run = run_tool("--arm9", str(arm9), "--closure", str(manifest))
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("device-census: skipped=outside-image function=0x02F00000",
                      run.stdout)
        self.assertIn("functions=2 touching=0 clean=1", run.stdout)
        self.assertIn("device-census: result=PASS", run.stdout)

    def test_a_closure_for_another_image_is_refused(self) -> None:
        image = image_with({0x00: 0xE1A00000})
        closure = {"load_address": LOAD, "image_sha1": "00" * 20,
                   "functions": [{"addr": LOAD, "size": 4, "name": "here"}]}
        with tempfile.TemporaryDirectory() as temp:
            arm9 = Path(temp) / "arm9.bin"
            arm9.write_bytes(image)
            manifest = Path(temp) / "closure.json"
            manifest.write_text(json.dumps(closure), encoding="utf-8")
            run = run_tool("--arm9", str(arm9), "--closure", str(manifest))
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("closure is for image", run.stderr)


class TableMirrorTests(unittest.TestCase):
    """The hardcoded tables must stay in step with src/core/ds_mmio.c."""

    def _source(self, name: str) -> str:
        return (ROOT / "src" / "core" / name).read_text(encoding="utf-8")

    def test_modeled_and_refused_tables_match_ds_mmio(self) -> None:
        header = (ROOT / "include" / "dqix3ds" / "ds_mmio.h").read_text(
            encoding="utf-8"
        )
        defines = dict(
            re.findall(r"#define\s+(DQ_DS_REG_\w+)\s+(0x[0-9A-Fa-f]+)u",
                       header)
        )
        source = self._source("ds_mmio.c")

        def table(name: str) -> list[tuple[int, int, str]]:
            body = re.search(
                name + r"\[\]\s*=\s*\{(?P<body>.*?)\n\};", source, re.S
            )
            if body is None and name == "DS_REFUSED_REGISTERS":
                # Every register in this page is modeled now (M2-198), so the
                # table is gone and the mirror must be empty.
                return []
            self.assertIsNotNone(body, name)
            rows = []
            for entry in re.finditer(
                r"\{\s*(0x[0-9A-Fa-f]+|DQ_DS_REG_\w+)u?\s*,\s*(\d+)u\s*,\s*"
                r"\"([A-Z0-9]+)\"\s*\}",
                body.group("body"),
            ):
                key = entry.group(1)
                address = int(key, 0) if key.startswith("0x") else int(
                    defines[key], 0
                )
                rows.append((address, int(entry.group(2)), entry.group(3)))
            return rows

        self.assertEqual(table("DS_REGISTERS"), list(device_census.MODELED))
        self.assertEqual(table("DS_REFUSED_REGISTERS"),
                         list(device_census.REFUSED))


class ScriptTests(unittest.TestCase):
    def _run_script(self, *args: str) -> subprocess.CompletedProcess[str]:
        import os

        env = dict(os.environ)
        env.pop("DQIX_ARM9_BIN", None)  # the no-image case must stay no-image
        return subprocess.run(
            ["bash", str(SCRIPT), *args], cwd=ROOT, env=env,
            capture_output=True, text=True, check=False,
        )

    def test_the_script_passes_without_an_image(self) -> None:
        run = self._run_script()
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("device-census: fixture=PASS", run.stdout)
        self.assertIn("device-census: real-image skipped", run.stdout)
        self.assertIn("device-census: result=PASS", run.stdout)
        self.assertNotIn("real-image=PASS", run.stdout)

    def test_the_script_rejects_an_unknown_argument(self) -> None:
        run = self._run_script("--nonsense")
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("unknown argument", run.stderr)


if __name__ == "__main__":
    unittest.main()
