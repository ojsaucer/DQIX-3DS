import os
import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "check_m2_state_consistency.sh"
WALK = ROOT / "build" / "host" / "reset_walk"
TRACE = ROOT / "build" / "host" / "reset_trace"


def built_binary(path: Path) -> Path | None:
    """The binary `make` produced for `path`, or None.

    On Windows the link step writes `reset_walk.exe`, while the script runs
    `./build/host/reset_walk` and lets the shell add the suffix. Checking the
    extensionless path alone passed only while a stale file from an earlier
    build sat there, so both names are tried and the result is the path that
    actually exists.
    """

    for candidate in (path, path.with_suffix(".exe")):
        if candidate.exists():
            return candidate
    return None


def host_path() -> str:
    parts = os.environ.get("PATH", "").split(os.pathsep)
    for directory in ("/c/msys64/ucrt64/bin", "/c/msys64/usr/bin"):
        if Path(directory + "/make.exe").exists():
            parts.insert(0, directory)
    return os.pathsep.join(parts)


class StateConsistencyTests(unittest.TestCase):
    """The walk/trace cross-check (M2-150).

    The real image is the owner's local file and is never committed, so the
    cross-check runs only when DQIX_ARM9_BIN names it; without an image the
    script must print a named skip, never a pass.
    """

    @classmethod
    def setUpClass(cls) -> None:
        env = dict(os.environ)
        env["PATH"] = host_path()
        cls.build = subprocess.run(
            [
                "make",
                "-s",
                "-f",
                "Makefile.host",
                str(WALK),
                str(TRACE),
            ],
            cwd=ROOT,
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )

    def run_script(self, with_image: bool) -> subprocess.CompletedProcess[str]:
        env = dict(os.environ)
        env["PATH"] = host_path()
        env.pop("DQIX_ARM9_BIN", None)
        if with_image:
            image = os.environ.get("DQIX_ARM9_BIN")
            if not image:
                self.skipTest("DQIX_ARM9_BIN unset")
            env["DQIX_ARM9_BIN"] = image
        return subprocess.run(
            ["bash", str(SCRIPT)],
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

    def test_without_an_image_is_a_named_skip(self) -> None:
        run = self.run_script(with_image=False)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn(
            "state-consistency: real-image skipped (DQIX_ARM9_BIN unset)",
            run.stdout,
        )
        self.assertIn("state-consistency: result=skipped", run.stdout)
        self.assertNotIn("state-consistency: result=PASS", run.stdout)

    def test_the_walk_and_the_trace_agree(self) -> None:
        run = self.run_script(with_image=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("state-consistency: result=PASS", run.stdout)
        # Four snapshots, not three: CTR-154/M2-163 added the write report as
        # a fourth compared line (the registers, the CPSR, the bus digest and
        # what the guest wrote). The count is the gate's own requirement, not
        # this test's: check_m2_state_consistency.sh refuses any other number
        # (`-ne 4` for each tool) and then requires both tools' blocks to be
        # byte-identical, so every snapshot is still compared for equality.
        self.assertIn("state-consistency: snapshots=4 equal host-only",
                      run.stdout)
        self.assertIn("state-consistency: determinism=equal", run.stdout)
        summary = [
            line
            for line in run.stdout.splitlines()
            if line.startswith("state-consistency: executed=")
        ]
        self.assertEqual(len(summary), 1, run.stdout)
        self.assertRegex(
            summary[0],
            r"^state-consistency: executed=\d+ next=[a-z0-9-]+ "
            r"next_pc=0x[0-9A-F]{8} host-only$",
        )
        # The comparison is the two tools', never one compared with itself.
        walk = built_binary(WALK)
        trace = built_binary(TRACE)
        self.assertIsNotNone(
            walk, f"neither {WALK} nor {WALK}.exe exists\n{run.stdout}")
        self.assertIsNotNone(
            trace, f"neither {TRACE} nor {TRACE}.exe exists\n{run.stdout}")
        self.assertNotEqual(walk, trace, run.stdout)

    def test_two_runs_are_identical(self) -> None:
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        first = self.run_script(with_image=True)
        second = self.run_script(with_image=True)
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertEqual(second.returncode, 0, second.stdout + second.stderr)
        self.assertEqual(first.stdout, second.stdout)

    def test_a_mismatch_is_reported_on_stderr(self) -> None:
        # The script can only fail on real state, so this checks the failure
        # text and the comparison calls exist rather than inventing a
        # difference.
        source = SCRIPT.read_text(encoding="utf-8")
        self.assertIn(
            "error: the walk and the trace snapshot different state", source
        )
        self.assertIn('echo "error: the $1 differs: walk=$2 trace=$3" >&2',
                      source)
        for compared in ("executed", "next-class", "next-pc"):
            self.assertIn(f"compare {compared} ", source)


if __name__ == "__main__":
    unittest.main()
