import os
import re
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / "include" / "dqix3ds" / "guest_interp.h"
SOURCE = ROOT / "src" / "core" / "guest_interp.c"
TOOL = ROOT / "tools" / "m2" / "interp_coverage.c"
BINARY = ROOT / "build" / "host" / "interp_coverage"


def function_body(text: str, name: str) -> str:
    start = text.index(f"const char *{name}(")
    end = text.index("\n}", start)
    return text[start:end]


def case_names(text: str, function: str) -> dict[str, str]:
    """The enum identifier -> string pairs a name function returns."""
    body = function_body(text, function)
    cases = [
        match
        for match in re.finditer(r"case (DQ_INTERP_[A-Z_]+):", body)
        if not match.group(1).endswith("_COUNT")
    ]
    names = list(re.finditer(r'return "([a-z-]+)"', body))
    pairs = {}
    for index, case in enumerate(cases):
        limit = cases[index + 1].start() if index + 1 < len(cases) else len(body)
        match = next((n for n in names if case.end() <= n.start() < limit), None)
        if match is not None:
            pairs[case.group(1)] = match.group(1)
    return pairs


def enum_identifiers(text: str, enum: str) -> list[str]:
    start = text.index(f"typedef enum {enum} {{")
    end = text.index("}", start)
    body = text[start:end]
    return [
        name
        for name in re.findall(r"(DQ_INTERP_[A-Z_]+)", body)
        if not name.endswith("_COUNT")
    ]


def host_path() -> str:
    parts = os.environ.get("PATH", "").split(os.pathsep)
    for directory in ("/c/msys64/ucrt64/bin", "/c/msys64/usr/bin"):
        if Path(directory + "/make.exe").exists():
            parts.insert(0, directory)
    return os.pathsep.join(parts)


class InterpCoverageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        header = HEADER.read_text(encoding="utf-8")
        source = SOURCE.read_text(encoding="utf-8")
        cls.covered = case_names(source, "dq_interp_class_name")
        cls.refused = case_names(source, "dq_interp_unsupported_name")
        cls.covered_enums = enum_identifiers(header, "dq_interp_class")
        cls.refused_enums = enum_identifiers(header, "dq_interp_unsupported")
        env = dict(os.environ)
        env["PATH"] = host_path()
        subprocess.run(
            # A relative target, not the absolute path: a fresh clone has no
            # build/host/interp_coverage yet, and the Makefile has no rule for
            # an absolute target.
            ["make", "-s", "-f", "Makefile.host",
             BINARY.relative_to(ROOT).as_posix()],
            cwd=ROOT,
            env=env,
            check=True,
        )
        run = subprocess.run(
            [str(BINARY)], cwd=ROOT, capture_output=True, text=True, check=False
        )
        cls.status = run.returncode
        cls.out = run.stdout + run.stderr

    def test_every_name_function_case_is_covered(self) -> None:
        self.assertEqual(set(self.covered_enums), set(self.covered))
        self.assertEqual(set(self.refused_enums), set(self.refused))
        self.assertEqual(len(self.covered), 3)
        self.assertEqual(len(self.refused), 18)

    def test_tool_passes_and_covers_every_class(self) -> None:
        self.assertEqual(self.status, 0, self.out)
        self.assertIn(f"covered={len(self.covered)} refused={len(self.refused)}", self.out)
        for name in list(self.covered.values()) + list(self.refused.values()):
            self.assertEqual(
                len(re.findall(rf"^(covered|refused) {re.escape(name)} ", self.out, re.M)),
                1,
                f"{name} must have exactly one fixture",
            )
        self.assertIn("uncovered_classes=0", self.out)
        self.assertIn("unknown_fixtures=0", self.out)
        self.assertIn("resolver=none", self.out)
        self.assertIn("result=PASS", self.out)

    def test_cp15_write_fixture(self) -> None:
        # CTR-129's registered write handler must be covered like the reads:
        # the test-configured recorder executes the DTCM configuration write
        # and leaves the 4 KiB bus byte-unchanged, and with no recorder the
        # same write refuses exactly as it does today.
        self.assertEqual(self.status, 0, self.out)
        self.assertIn(
            "cp15-write fixture=test-configured result=PASS "
            "recorded=0x00000000 crn=6 bus=unchanged",
            self.out,
        )
        self.assertIn(
            "cp15-write unregistered=refused class=coprocessor "
            "executed=0 bus=unchanged",
            self.out,
        )
        # The fixture registers a caller test configuration, not a 3DS value,
        # and it never writes the bus.
        text = TOOL.read_text(encoding="utf-8")
        start = text.index("static dq_cp15_result record_test_write(")
        end = text.index("\n}", start)
        self.assertIn('\"test-configured\"', text)
        self.assertNotIn("dq_bus_write", text[start:end])

    def test_no_argument_run_reads_no_image(self) -> None:
        # The tool grew an opt-in `--arm9` census, so the premise is now
        # narrower and stronger: with no argument it still opens no file and
        # prints no census. (It used to be "the source contains no fopen at
        # all"; that stopped being true when the census landed.)
        self.assertIn("image=none", self.out)
        self.assertNotIn("census:", self.out)
        text = TOOL.read_text(encoding="utf-8")
        self.assertIn("int main(int argc, char **argv)", text)
        self.assertIn("if (arm9 != NULL)", text)
        # The image path cannot be reached by accident: --itcm alone is a
        # usage error, and nothing registers a CP15 resolver in this run.
        self.assertIn("resolver=none", self.out)
        run = subprocess.run(
            [str(BINARY), "--itcm", "x"],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)

    def test_no_argument_run_cannot_open_a_file(self) -> None:
        # A truncated image path must not be reachable without --arm9: the
        # only argument this tool accepts by default is none at all.
        run = subprocess.run(
            [str(BINARY), "--nonsense"],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertNotIn("census:", run.stdout)

    def census_args(self) -> list[str]:
        image = ROOT / "build" / "tmp" / "extract-usa" / "arm9" / "arm9.bin"
        if not image.exists():
            self.skipTest("the pinned image is not present")
        args = ["--arm9", str(image)]
        itcm = image.parent / "itcm.bin"
        if itcm.exists():
            args += ["--itcm", str(itcm)]
        return args

    def test_census_measures_the_real_prefix(self) -> None:
        args = self.census_args()
        run = subprocess.run(
            [str(BINARY)] + args, cwd=ROOT, capture_output=True, text=True,
            check=False,
        )
        out = run.stdout + run.stderr
        self.assertEqual(run.returncode, 0, out)
        # The census names what it measured and where it stopped.
        self.assertRegex(
            out,
            r"(?m)^census: image=[0-9a-f]{40} itcm=(placed|none) "
            r"budget=\d+ executed=\d+ fault_pc=0x[0-9A-F]{8} end=[a-z-]+$",
        )
        # One run names one class at most, so a count above 1 would be a lie.
        counts = [int(m) for m in re.findall(r"refusals=(\d+)", out)]
        self.assertTrue(counts, out)
        self.assertLessEqual(max(counts), 1, out)
        self.assertRegex(
            out,
            r"(?m)^census: summary class=[a-z-]+ refusals=[01] "
            r"measured=single-run( note=[a-z-]+)?$",
        )
        self.assertIn(
            "census: limit=stops-at-the-first-refusal nothing-allowed "
            "nothing-stepped-over",
            out,
        )
        self.assertIn("census: result=PASS", out)
        # Every refused class has exactly one census line, so a class cannot
        # silently vanish from the report.
        for name in self.refused.values():
            self.assertEqual(
                len(re.findall(rf"^census: class {re.escape(name)} ", out, re.M)),
                1,
                name,
            )

    def test_census_flags_a_missing_bank_as_an_artifact(self) -> None:
        # Without the ITCM bank the prefix runs into zeroed memory; an
        # `undefined` refusal there is the missing slice, so the tool must
        # flag it and fail instead of naming it as the next class to build.
        image = ROOT / "build" / "tmp" / "extract-usa" / "arm9" / "arm9.bin"
        if not image.exists():
            self.skipTest("the pinned image is not present")
        run = subprocess.run(
            [str(BINARY), "--arm9", str(image)], cwd=ROOT,
            capture_output=True, text=True, check=False,
        )
        out = run.stdout + run.stderr
        self.assertIn("census: warning=no-itcm-bank", out)
        self.assertIn("artifact=missing-itcm", out)
        self.assertIn("census: result=FAIL", out)
        self.assertNotEqual(run.returncode, 0, out)


if __name__ == "__main__":
    unittest.main()
