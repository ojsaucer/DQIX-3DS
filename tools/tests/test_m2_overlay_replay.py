import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASH = shutil.which("bash")
SCRIPT = ROOT / "scripts" / "check_m2_overlay_replay.sh"


def write_bank(root: Path, header: str, rows: list[str]) -> Path:
    root.mkdir(parents=True, exist_ok=True)
    (root / "arm9_block.c").write_text("/* synthetic */\n", encoding="utf-8")
    (root / "arm9_block.h").write_text(header, encoding="utf-8")
    body = "\n".join(f"    {{0x{row}u, 0u, fn, 0}}," for row in rows)
    (root / "arm9_block_dispatch.c").write_text(
        "const NdsDispatchEntry g_dispatch_arm9_block[] = {\n"
        f"{body}\n}};\n",
        encoding="utf-8")
    return root


@unittest.skipIf(BASH is None, "bash is not installed")
class OverlayReplaySelectionTests(unittest.TestCase):
    """The overlay replay must refuse a bank that is not this overlay's.

    The same failure the ARM9 checks had: taking a bank unconditionally
    replayed the ITCM bank as the ARM9 bank. Both refusals happen before
    anything is compiled, so no compiler or reference header is required.
    """

    def run_script(self, *args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [BASH, str(SCRIPT), *args], cwd=ROOT, capture_output=True,
            text=True, encoding="utf-8", errors="replace")

    def test_refuses_a_bank_with_a_different_function_count(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = root / "ov030.bin"
            overlay.write_bytes(b"\x00" * 16)
            bank = write_bank(root / "bank", "/* Total functions: 3 */",
                              ["021D8A40"])
            result = self.run_script("--overlay", str(overlay),
                                     "--load-address", "0x021D8A40",
                                     "--bank", str(bank),
                                     "--expected-functions", "11")
        self.assertEqual(result.returncode, 2)
        self.assertIn("is not this overlay's bank", result.stderr)
        self.assertIn("3 functions, the overlay has 11", result.stderr)

    def test_refuses_a_dispatch_row_outside_the_overlay(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = root / "ov030.bin"
            overlay.write_bytes(b"\x00" * 16)
            bank = write_bank(root / "bank", "/* Total functions: 2 */",
                              ["021D8A40", "DEADBEEF"])
            result = self.run_script("--overlay", str(overlay),
                                     "--load-address", "0x021D8A40",
                                     "--bank", str(bank),
                                     "--expected-functions", "2")
        self.assertEqual(result.returncode, 2)
        self.assertIn("dispatch row 0xDEADBEEF lies outside", result.stderr)

    def test_refuses_a_bank_without_a_recorded_count(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = root / "ov030.bin"
            overlay.write_bytes(b"\x00" * 16)
            bank = write_bank(root / "bank", "/* generated */", ["021D8A40"])
            result = self.run_script("--overlay", str(overlay),
                                     "--load-address", "0x021D8A40",
                                     "--bank", str(bank),
                                     "--expected-functions", "1")
        self.assertEqual(result.returncode, 2)
        self.assertIn("does not record its function count", result.stderr)


    def test_refuses_an_unknown_fallback_mode(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = root / "ov030.bin"
            overlay.write_bytes(b"\x00" * 16)
            bank = write_bank(root / "bank", "/* Total functions: 1 */",
                              ["021D8A40"])
            result = self.run_script("--overlay", str(overlay),
                                     "--load-address", "0x021D8A40",
                                     "--bank", str(bank),
                                     "--expected-functions", "1",
                                     "--fallback", "sometimes")
        self.assertEqual(result.returncode, 2)
        self.assertIn("--fallback takes none or interpreter", result.stderr)

    def test_refuses_a_non_numeric_fallback_limit(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = root / "ov030.bin"
            overlay.write_bytes(b"\x00" * 16)
            bank = write_bank(root / "bank", "/* Total functions: 1 */",
                              ["021D8A40"])
            result = self.run_script("--overlay", str(overlay),
                                     "--load-address", "0x021D8A40",
                                     "--bank", str(bank),
                                     "--expected-functions", "1",
                                     "--fallback-steps", "lots")
        self.assertEqual(result.returncode, 2)
        self.assertIn("fallback limits must be positive integers",
                      result.stderr)

    def test_fallback_does_not_bypass_the_bank_check(self) -> None:
        # Enabling the fallback must not weaken the overlay check: a bank
        # for another overlay is still refused before anything compiles.
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = root / "ov030.bin"
            overlay.write_bytes(b"\x00" * 16)
            bank = write_bank(root / "bank", "/* Total functions: 3 */",
                              ["021D8A40"])
            result = self.run_script("--overlay", str(overlay),
                                     "--load-address", "0x021D8A40",
                                     "--bank", str(bank),
                                     "--expected-functions", "11",
                                     "--fallback", "interpreter")
        self.assertEqual(result.returncode, 2)
        self.assertIn("is not this overlay's bank", result.stderr)


@unittest.skipIf(BASH is None, "bash is not installed")
class MultiImageLoadTests(unittest.TestCase):
    """`--load ADDR:PATH` is checked before anything compiles.

    Loading another image only says the bytes are present; it is not a
    claim about which overlay the game maps (a load base is shared by
    several overlays).
    """

    def run_script(self, *args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [BASH, str(SCRIPT), *args], cwd=ROOT, capture_output=True,
            text=True, encoding="utf-8", errors="replace")

    def overlay(self, root: Path, size: int = 16) -> Path:
        image = root / "ov030.bin"
        image.write_bytes(b"\x00" * size)
        return image

    def test_refuses_a_load_overlapping_the_overlay(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = self.overlay(root)
            extra = root / "arm9.bin"
            extra.write_bytes(b"\x00" * 16)
            result = self.run_script(
                "--overlay", str(overlay), "--load-address", "0x021D8A40",
                "--load", f"0x021D8A40:{extra}")
        self.assertEqual(result.returncode, 2)
        self.assertIn("overlaps the overlay image", result.stderr)

    def test_refuses_an_unaligned_load_address(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = self.overlay(root)
            extra = root / "arm9.bin"
            extra.write_bytes(b"\x00" * 16)
            result = self.run_script(
                "--overlay", str(overlay), "--load-address", "0x021D8A40",
                "--load", f"0x02000002:{extra}")
        self.assertEqual(result.returncode, 2)
        self.assertIn("is not 4-byte aligned", result.stderr)

    def test_refuses_an_empty_load_image(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = self.overlay(root)
            extra = root / "empty.bin"
            extra.write_bytes(b"")
            result = self.run_script(
                "--overlay", str(overlay), "--load-address", "0x021D8A40",
                "--load", f"0x02000000:{extra}")
        self.assertEqual(result.returncode, 2)
        self.assertIn("--load image is empty", result.stderr)

    def test_refuses_two_loads_that_overlap_each_other(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = self.overlay(root)
            first = root / "a.bin"
            second = root / "b.bin"
            first.write_bytes(b"\x00" * 32)
            second.write_bytes(b"\x00" * 32)
            result = self.run_script(
                "--overlay", str(overlay), "--load-address", "0x021D8A40",
                "--load", f"0x02000000:{first}",
                "--load", f"0x02000010:{second}")
        self.assertEqual(result.returncode, 2)
        self.assertIn("overlap", result.stderr)

    def test_accepts_a_non_overlapping_pair(self) -> None:
        # A valid pair passes load validation and stops at the next cheap
        # check (no bank), so it is not rejected as a bad load.
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            overlay = self.overlay(root)
            extra = root / "arm9.bin"
            extra.write_bytes(b"\x00" * 64)
            result = self.run_script(
                "--overlay", str(overlay), "--load-address", "0x021D8A40",
                "--load", f"0x02000000:{extra}")
        self.assertEqual(result.returncode, 2)
        self.assertIn("no generated bank", result.stderr)
        self.assertNotIn("--load", result.stderr.splitlines()[0])


if __name__ == "__main__":
    unittest.main()
