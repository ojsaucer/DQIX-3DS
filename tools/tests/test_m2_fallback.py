import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASH = shutil.which("bash")
SCRIPT = ROOT / "scripts" / "check_m2_fallback.sh"
COMPILERS = (
    Path("/c/Program Files/LLVM/bin/clang.exe"),
    Path("/c/msys64/ucrt64/bin/gcc.exe"),
)


def have_compiler() -> bool:
    return any(path.exists() for path in COMPILERS) or shutil.which("cc")


@unittest.skipIf(BASH is None, "bash is not installed")
@unittest.skipUnless(have_compiler(), "no C compiler is available")
class FallbackResumeTests(unittest.TestCase):
    """The interpreter fallback's resume path must be exercised by a real run.

    `check_m2_fallback.sh` compiles the bridge and the reference interpreter
    with a stub bank and runs the replay's hand-written self-test: a pure run
    (skip), a mixed run (resume, `PASS-WITH-FALLBACK`), a deliberate mismatch
    (`FAIL`) and a fallback that never resumes (limit reported). Without this,
    the resume path and the mismatch check were implemented but never run.
    """

    def test_fallback_resume_paths(self) -> None:
        result = subprocess.run(
            [BASH, str(SCRIPT)], cwd=ROOT, capture_output=True, text=True,
            encoding="utf-8", errors="replace", timeout=900)
        self.assertEqual(result.returncode, 0,
                         msg=f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}")
        self.assertIn("fallback: result=PASS", result.stdout)
        self.assertIn("mixed=PASS-WITH-FALLBACK", result.stdout)
        self.assertIn("mismatch=FAIL", result.stdout)


if __name__ == "__main__":
    unittest.main()
