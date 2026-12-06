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
            ["make", "-s", "-f", "Makefile.host", str(BINARY)],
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
        self.assertEqual(len(self.refused), 17)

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

    def test_tool_reads_no_image(self) -> None:
        text = TOOL.read_text(encoding="utf-8")
        self.assertNotIn("fopen", text)
        self.assertNotIn("argv", text)
        self.assertIn("int main(void)", text)
        self.assertIn("image=none", self.out)


if __name__ == "__main__":
    unittest.main()
