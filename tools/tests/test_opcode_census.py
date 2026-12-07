import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BINARY = ROOT / "build" / "host" / "opcode_census"


def host_path() -> str:
    parts = os.environ.get("PATH", "").split(os.pathsep)
    for directory in ("/c/msys64/ucrt64/bin", "/c/msys64/usr/bin"):
        if Path(directory + "/make.exe").exists():
            parts.insert(0, directory)
    return os.pathsep.join(parts)


def run_tool(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(BINARY), *args],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=False,
    )


class OpcodeCensusTests(unittest.TestCase):
    """The whole-image sweep (M2-174).

    Everything here is synthetic: the four-word fixture needs no image and no
    game bytes. The real image is the owner's local file, so it is exercised by
    scripts/check_opcode_census.sh, not by this test.
    """

    @classmethod
    def setUpClass(cls) -> None:
        env = dict(os.environ)
        env["PATH"] = host_path()
        build = subprocess.run(
            # Relative target: the Makefile rules are keyed on repo-relative
            # paths, so an absolute one has no rule in a fresh clone.
            ["make", "-s", "-f", "Makefile.host",
             BINARY.relative_to(ROOT).as_posix()],
            cwd=ROOT,
            env=env,
            capture_output=True,
            text=True,
            check=False,
        )
        assert build.returncode == 0, build.stdout + build.stderr
        run = run_tool("--fixture")
        cls.status = run.returncode
        cls.out = run.stdout + run.stderr

    def test_fixture_summary(self) -> None:
        self.assertEqual(self.status, 0, self.out)
        self.assertIn(
            "opcode-census: image=synthetic words=4 supported=2 refused=2 "
            "bus=0 swi=1",
            self.out,
        )
        self.assertIn("opcode-census: result=PASS", self.out)

    def test_refusals_are_named_by_the_interpreter(self) -> None:
        # The names come from dq_interp_unsupported_name, not from this tool:
        # a class renamed in the interpreter must show up here.
        self.assertIn("opcode-census: refused class=undefined count=1", self.out)
        # G4: a SWI is refused under its own class now, not as coprocessor.
        self.assertIn("opcode-census: refused class=swi count=1", self.out)
        self.assertNotIn("refused class=coprocessor", self.out)

    def test_swi_is_counted_from_its_encoding(self) -> None:
        self.assertIn(
            "opcode-census: swi number=0x000012 count=1 at=0x02000008",
            self.out,
        )
        self.assertIn("swi=1", self.out)

    def test_fixture_has_no_bus_fault_and_the_counts_add_up(self) -> None:
        self.assertIn("bus=0", self.out)
        match = re.search(r"words=(\d+) supported=(\d+) refused=(\d+) bus=(\d+)", self.out)
        self.assertIsNotNone(match)
        words, supported, refused, bus = (int(value) for value in match.groups())
        self.assertEqual(supported + refused + bus, words)

    def test_no_instruction_word_is_printed(self) -> None:
        # The policy is addresses and class names only. The fixture words are
        # known here, so their absence is checkable.
        lowered = self.out.lower()
        for word in ("e1a00000", "f0000000", "ef000012"):
            self.assertNotIn(word, lowered)

    def test_unknown_argument_is_a_usage_error(self) -> None:
        run = run_tool("--nonsense")
        self.assertEqual(run.returncode, 2)
        self.assertIn("usage:", run.stdout + run.stderr)

    def test_code_list_restricts_the_sweep(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "image.bin"
            image.write_bytes(
                b"\x00\x00\xa0\xe1"  # mov r0, r0
                b"\x00\x00\xa0\xe1"  # mov r0, r0
                b"\x00\x00\x00\xf0"  # cond 1111: undefined
            )
            code = Path(tmp) / "code.txt"
            code.write_text("0x02000008\n", encoding="utf-8")
            run = run_tool("--arm9", str(image), "--code-list", str(code))
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn(
                "words=1 supported=0 refused=1 bus=0 swi=0", run.stdout
            )
            self.assertIn(
                "opcode-census: limit=restricted-to-1-listed-addresses",
                run.stdout,
            )

    def test_code_list_address_outside_the_image_is_refused(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "image.bin"
            image.write_bytes(b"\x00\x00\xa0\xe1" * 3)
            code = Path(tmp) / "code.txt"
            code.write_text("0x03000000\n", encoding="utf-8")
            run = run_tool("--arm9", str(image), "--code-list", str(code))
            self.assertEqual(run.returncode, 2)
            self.assertIn("refused=code-list-address", run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
