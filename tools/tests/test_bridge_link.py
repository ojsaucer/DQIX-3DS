import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "ctr016" / "check_bridge_link.sh"


def run_check(*arguments: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        ["bash", str(SCRIPT), *arguments],
        cwd=ROOT,
        capture_output=True,
        text=True,
        timeout=600,
    )


class BridgeLinkTests(unittest.TestCase):
    """M2_RUNTIME section 3 step 1: the synthetic bank against the bridge.

    Host/compile evidence only: no game boot, no real generated code and no
    hardware result. The ARMv6K section is skipped loudly when no
    arm-none-eabi-gcc is available; the host probe always runs.
    """

    def test_synthetic_bank_resolves_and_the_guest_window_is_clean(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            result = run_check("--out", str(Path(temp) / "bridge"))
            output = result.stdout + result.stderr
            self.assertEqual(result.returncode, 0, output)
            self.assertFalse(
                any(line.startswith("FAIL") for line in output.splitlines()),
                output,
            )
            # The ARMv6K section may only be absent when it says so.
            self.assertTrue(
                "abi=pass bank_references=" in output or "abi=skipped" in output,
                output,
            )
            self.assertIn("scan=pass", output)
            self.assertIn("probe=pass", output)
            # Every symbol the synthetic bank references is resolved by the
            # bridge; the only undefined symbols left in the whole link are the
            # documented newlib intrinsics.
            if "abi=pass bank_references=" in output:
                line = next(
                    item for item in output.splitlines()
                    if item.startswith("abi=pass bank_references="))
                references = int(line.split("bank_references=", 1)[1].split()[0])
                self.assertGreaterEqual(references, 1, line)
                whole = line.split("whole_undefined=", 1)[1]
                # `rom_window.c` is part of the bridge now, so its stdio calls
                # are documented newlib dependencies exactly like memset and
                # memcpy (CTR-253).
                libc = {"none", "memset", "memcpy", "fopen", "fread",
                        "fclose", "fseek", "ftell"}
                for symbol in whole.split():
                    self.assertTrue(
                        symbol in libc or symbol.startswith("__aeabi_"),
                        line,
                    )

    def test_an_unresolved_symbol_fails_loudly(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            result = run_check(
                "--out", str(Path(temp) / "bridge"), "--inject-unresolved")
            output = result.stdout + result.stderr
            if result.returncode == 3:
                self.skipTest("no arm-none-eabi-gcc for the negative control")
            self.assertNotEqual(result.returncode, 0, output)
            self.assertIn("dq_never_defined", output)
            self.assertIn("abi=FAIL", output)

    def test_host_probe_scans_the_whole_window(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            result = run_check("--out", str(Path(temp) / "bridge"))
            self.assertEqual(result.returncode, 0, result.stderr)
            line = next(
                item for item in result.stdout.splitlines()
                if item.startswith("bridge_probe: host_addresses="))
            scanned = int(line.split("scanned_words=", 1)[1].split()[0])
            # 4 MiB main RAM plus the modeled mirror, one 32-bit word each.
            self.assertEqual(scanned, 2 * (0x00400000 // 4))
            self.assertIn("hits=0", line)


if __name__ == "__main__":
    unittest.main()
