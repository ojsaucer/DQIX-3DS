import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "m2" / "reset_walk.c"
BINARY = ROOT / "build" / "host" / "reset_walk"
PINNED_SHA1 = "c7bd3a50bb95fcd0f4b8469d509718c549ffabc1"


def host_path() -> str:
    parts = os.environ.get("PATH", "").split(os.pathsep)
    for directory in ("/c/msys64/ucrt64/bin", "/c/msys64/usr/bin"):
        if Path(directory + "/make.exe").exists():
            parts.insert(0, directory)
    return os.pathsep.join(parts)


class ResetWalkTests(unittest.TestCase):
    """The host reset walk (M2-135).

    The real image is the owner's local file and is never committed, so the
    real-image case runs only when DQIX_ARM9_BIN names it; the fixture and the
    identity refusal always run and are the gate for CI.
    """

    @classmethod
    def setUpClass(cls) -> None:
        env = dict(os.environ)
        env["PATH"] = host_path()
        # GCC on Windows inherits TMP/TEMP=C:\WINDOWS; give it the OS temp
        # folder without exporting TMP to the test itself.
        cls.build = subprocess.run(
            ["make", "-s", "-f", "Makefile.host", str(BINARY)],
            cwd=ROOT,
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )

    def run_tool(self, *args: str) -> subprocess.CompletedProcess[str]:
        env = dict(os.environ)
        env["PATH"] = host_path()
        return subprocess.run(
            [str(BINARY), *args],
            cwd=ROOT,
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )

    def test_build_succeeds(self) -> None:
        self.assertEqual(
            self.build.returncode, 0, self.build.stdout + self.build.stderr
        )

    def test_fixture_is_deterministic_and_host_only(self) -> None:
        first = self.run_tool("--fixture")
        second = self.run_tool("--fixture")
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertEqual(second.returncode, 0, second.stdout + second.stderr)
        self.assertEqual(first.stdout, second.stdout)
        self.assertEqual(first.stderr, second.stderr)
        self.assertIn("reset_walk: fixture result=PASS", first.stdout)
        self.assertIn("executed=3 next=bus", first.stdout)
        self.assertIn(
            "resolver=test-configured image=fixture host-only", first.stdout
        )

    def test_a_non_image_is_refused_by_identity(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "not-an-image.bin"
            path.write_bytes(b"not a ds image")
            run = self.run_tool("--arm9", str(path))
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("refused=image-identity image=", run.stdout)
        self.assertIn(f"expected={PINNED_SHA1}", run.stdout)
        # No walk ran: the refusal names no executable result.
        self.assertNotIn("host-only", run.stdout)
        self.assertNotIn("executed=", run.stdout)

    def test_a_missing_file_is_refused(self) -> None:
        run = self.run_tool("--arm9", str(ROOT / "no-such-arm9.bin"))
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("refused=image-open", run.stdout)

    def test_usage_without_an_input(self) -> None:
        run = self.run_tool()
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("usage: reset_walk", run.stderr)
        # The mode alone names no input, so it is a usage error too.
        run = self.run_tool("--no-resolver")
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("usage: reset_walk", run.stderr)

    def test_fixture_without_a_resolver_still_passes(self) -> None:
        first = self.run_tool("--fixture", "--no-resolver")
        second = self.run_tool("--fixture", "--no-resolver")
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertEqual(first.stdout, second.stdout)
        self.assertIn("reset_walk: fixture result=PASS", first.stdout)
        self.assertIn("executed=3 next=bus", first.stdout)
        self.assertIn("resolver=none image=fixture host-only", first.stdout)

    def test_without_a_resolver_the_walk_equals_the_console_stop(self) -> None:
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        first = self.run_tool("--arm9", image, "--no-resolver")
        second = self.run_tool("--arm9", image, "--no-resolver")
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertEqual(first.stdout, second.stdout)
        self.assertIn("executed=6 next=coprocessor", first.stdout)
        self.assertIn("next_pc=0x02000AB0 fault_pc=0x02000AB0", first.stdout)
        self.assertIn(f"resolver=none image={PINNED_SHA1} host-only", first.stdout)
        self.assertIn("reset_walk: console-stop=equal", first.stdout)
        self.assertIn("reset_walk: result=PASS", first.stdout)

    def test_real_image_progress_when_it_is_available(self) -> None:
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        run = self.run_tool("--arm9", image)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("reset_walk: result=PASS", run.stdout)
        self.assertIn(f"image={PINNED_SHA1} host-only", run.stdout)


if __name__ == "__main__":
    unittest.main()
