import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASH = shutil.which("bash")
SMOKE = ROOT / "scripts" / "check_m2_smoke.sh"
REPLAY = ROOT / "scripts" / "check_m2_replay.sh"


def write_bank(root: Path, header: str) -> Path:
    """A synthetic bank directory: only the files the selection reads."""

    (root / "arm9_block.c").write_text("/* synthetic */\n", encoding="utf-8")
    (root / "arm9_block.h").write_text(header, encoding="utf-8")
    return root


@unittest.skipIf(BASH is None, "bash is not installed")
class BankSelectionTests(unittest.TestCase):
    """The checks must not silently use whichever `/tmp` bank is newest.

    The ITCM, boundary and wide banks share `/tmp/ctr016-exact.*`, so a
    default that takes the newest directory once dispatched into the ITCM
    bank and failed with `state=fault-dispatch`. Both scripts now require a
    header marker and refuse an explicit bank that lacks it before anything
    is compiled.
    """

    def run_script(self, script: Path,
                   *args: str) -> subprocess.CompletedProcess[str]:
        # These cases are about the script's own selection and refusal paths,
        # which run before anything is compiled. check_m2_replay.sh defaults
        # its image from DQIX_ARM9_BIN and its bank from DQIX_BANK_DIR, so an
        # exported image made the "missing image" case run the real replay
        # (exit 1) instead of refusing (exit 2). The environment is isolated
        # here so each case exercises the path it names; an explicit --arm9 or
        # --bank still wins inside the script.
        env = dict(os.environ)
        env.pop("DQIX_ARM9_BIN", None)
        env.pop("DQIX_BANK_DIR", None)
        return subprocess.run(
            [BASH, str(script), *args], cwd=ROOT, env=env,
            capture_output=True, text=True, encoding="utf-8",
            errors="replace")

    def test_smoke_refuses_a_bank_without_the_recorded_entry(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            bank = write_bank(
                Path(temp),
                "/* Total functions: 1 */\n"
                "void arm9_block_func_01ff8000(void);  /* 0x01FF8000 arm */\n")
            result = self.run_script(SMOKE, "--bank", str(bank))
        self.assertEqual(result.returncode, 2)
        self.assertIn("is not the pinned ARM9 boundary bank", result.stderr)
        self.assertIn("0x0208D9E8", result.stderr)

    def test_replay_refuses_a_bank_that_is_not_the_wide_bank(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            bank = write_bank(
                root,
                "/* Total functions: 2 */\n"
                "void arm9_block_func_0208d994(void);  /* 0x0208D994 arm */\n")
            arm9 = root / "arm9.bin"
            arm9.write_bytes(b"\x00" * 4)
            result = self.run_script(REPLAY, "--bank", str(bank),
                                     "--arm9", str(arm9))
        self.assertEqual(result.returncode, 2)
        self.assertIn("is not the recorded CTR-016 wide bank", result.stderr)
        # Refused by the script, not by the replay binary after compiling:
        # replay.cpp's own wording for a wrong bank is different.
        self.assertNotIn("emitted functions, expected", result.stderr)

    def test_replay_accepts_the_recorded_wide_header(self) -> None:
        # A header that records 27 functions passes the selection; the run
        # then stops on the missing references/image, never on the bank.
        with tempfile.TemporaryDirectory() as temp:
            bank = write_bank(Path(temp), "/* Total functions: 27 */\n")
            result = self.run_script(REPLAY, "--bank", str(bank))
        self.assertEqual(result.returncode, 2)
        self.assertNotIn("is not the recorded CTR-016 wide bank", result.stderr)


if __name__ == "__main__":
    unittest.main()
