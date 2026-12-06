import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "ctr016"))

import coverage_report  # noqa: E402

IMAGE = "a" * 40
OTHER = "b" * 40


class Fixture(unittest.TestCase):
    def setUp(self) -> None:
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)

    def tearDown(self) -> None:
        self.directory.cleanup()

    def manifest(self, name: str, rows: list[tuple[int, int, str]],
                 sha1: str | None = IMAGE) -> Path:
        payload = {"functions": [
            {"name": label, "addr": addr, "size": size, "mode": "arm"}
            for addr, size, label in rows
        ]}
        if sha1 is not None:
            payload["arm9_sha1"] = sha1
        path = self.root / name
        path.write_text(json.dumps(payload), encoding="utf-8")
        return path

    def closure(self, rows: list[tuple[int, int, str]],
                sha1: str = IMAGE) -> Path:
        payload = {
            "image_sha1": sha1,
            "load_address": 0x02000000,
            "size": 0x000f2e60,
            "entry": 0x02000800,
            "depth_limit": 12,
            "functions": [
                {"name": label, "addr": addr, "size": size}
                for addr, size, label in rows
            ],
        }
        path = self.root / "closure.json"
        path.write_text(json.dumps(payload), encoding="utf-8")
        return path

    def run_tool(self, *arguments: str) -> tuple[int, str, str]:
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = coverage_report.main(list(arguments))
        return code, out.getvalue(), err.getvalue()


class BankTests(Fixture):
    def test_duplicate_addresses_across_banks_count_once(self) -> None:
        first = self.manifest("a.json", [(0x02000800, 0x154, "Entry")])
        second = self.manifest(
            "b.json",
            [(0x02000800, 0x154, "Entry"), (0x02000808, 0x10, "func_02000808")],
        )
        report = coverage_report.build_report(
            [coverage_report.load_bank(first), coverage_report.load_bank(second)],
            None, 2,
        )
        self.assertEqual(report.banked, 2)
        self.assertEqual(report.repeated, 1)
        code, out, _ = self.run_tool("--bank", str(first), "--bank",
                                     str(second), "--reachable-count", "2")
        self.assertEqual(code, 0)
        self.assertIn("banked=2 reachable=2", out)
        self.assertIn("count once", out)

    def test_duplicate_address_inside_one_manifest_is_refused(self) -> None:
        path = self.manifest(
            "a.json",
            [(0x02000800, 0x154, "Entry"), (0x02000800, 0x154, "Again")],
        )
        code, _, err = self.run_tool(
            "--bank", str(path), "--reachable-count", "2")
        self.assertEqual(code, 2)
        self.assertIn("repeats address", err)

    def test_manifest_without_functions_is_refused(self) -> None:
        path = self.root / "empty.json"
        path.write_text(json.dumps({"arm9_sha1": IMAGE, "functions": []}),
                        encoding="utf-8")
        code, _, err = self.run_tool(
            "--bank", str(path), "--reachable-count", "1")
        self.assertEqual(code, 2)
        self.assertIn("functions must be a non-empty array", err)


class ClosureTests(Fixture):
    def test_banked_but_absent_is_reported_not_counted(self) -> None:
        bank = self.manifest(
            "a.json",
            [(0x02000800, 0x154, "Entry"), (0x01FF8000, 0x68, "func_01ff8000")],
        )
        closure = self.closure([(0x02000800, 0x154, "Entry")])
        code, out, _ = self.run_tool(
            "--bank", str(bank), "--reachable", str(closure))
        self.assertEqual(code, 0)
        self.assertIn(
            "banked=2 reachable=1 ratio=100.0% unbanked=0 "
            "banked-not-reachable=1", out)
        self.assertIn("banked-not-reachable: 0x01ff8000 func_01ff8000", out)

        report = coverage_report.build_report(
            [coverage_report.load_bank(bank)],
            coverage_report.load_closure(closure), None)
        self.assertEqual(report.banked_in_reachable, 1)
        self.assertEqual(report.unbanked, 0)

    def test_ratio_and_unbanked_counts(self) -> None:
        bank = self.manifest(
            "a.json",
            [(0x02000800, 0x154, "Entry"), (0x02000808, 0x10, "F")],
        )
        closure = self.closure([
            (0x02000800, 0x154, "Entry"),
            (0x02000808, 0x10, "F"),
            (0x02000818, 0x10, "G"),
        ])
        code, out, _ = self.run_tool(
            "--bank", str(bank), "--reachable", str(closure))
        self.assertEqual(code, 0)
        self.assertIn(
            "banked=2 reachable=3 ratio=66.7% unbanked=1 "
            "banked-not-reachable=0 coverage=100.0%", out)

    def test_a_closure_smaller_than_the_bank_reports_bank_coverage(self) -> None:
        # The ITCM shape: `ratio` is banked/reachable (1/1 = 100.0%), which is
        # not bank coverage; `coverage` is reachable/banked (1/2 = 50.0%).
        bank = self.manifest(
            "a.json",
            [(0x01FF8000, 0x68, "func_01ff8000"),
             (0x01FF860C, 0x34, "func_01ff860c")],
        )
        closure = self.closure([(0x01FF8000, 0x68, "func_01ff8000")])
        code, out, _ = self.run_tool(
            "--bank", str(bank), "--reachable", str(closure))
        self.assertEqual(code, 0)
        self.assertIn("ratio=100.0%", out)
        self.assertIn("coverage=50.0%", out)
        report = coverage_report.build_report(
            [coverage_report.load_bank(bank)],
            coverage_report.load_closure(closure), None)
        self.assertAlmostEqual(report.ratio, 100.0)
        self.assertAlmostEqual(report.coverage, 50.0)

    def test_zero_bank_coverage_does_not_divide_by_zero(self) -> None:
        report = coverage_report.Report(
            banked=0, reachable=3, banked_in_reachable=0, unbanked=8,
            ratio=0.0, banked_not_reachable=(), repeated=0,
            count_only=True, images=(IMAGE,),
        )
        self.assertEqual(report.coverage, 0.0)
        self.assertIn("coverage=0.0%", report.line())
        self.assertEqual(coverage_report.payload(report)["coverage"], 0.0)

    def test_empty_closure_is_refused(self) -> None:
        bank = self.manifest("a.json", [(0x02000800, 0x154, "Entry")])
        code, _, err = self.run_tool(
            "--bank", str(bank), "--reachable",
            str(self.closure([])))
        self.assertEqual(code, 2)
        self.assertIn("functions must be a non-empty array", err)

    def test_malformed_closure_is_refused(self) -> None:
        bank = self.manifest("a.json", [(0x02000800, 0x154, "Entry")])
        path = self.root / "bad.json"
        path.write_text(json.dumps({"functions": [
            {"name": "Entry", "addr": 0x02000800, "size": 0x154}]}),
            encoding="utf-8")
        code, _, err = self.run_tool(
            "--bank", str(bank), "--reachable", str(path))
        self.assertEqual(code, 2)
        self.assertIn("image_sha1", err)

    def test_duplicate_address_in_one_closure_is_refused(self) -> None:
        bank = self.manifest("a.json", [(0x02000800, 0x154, "Entry")])
        closure = self.closure([
            (0x02000800, 0x154, "Entry"),
            (0x02000800, 0x154, "Entry again"),
        ])
        code, _, err = self.run_tool(
            "--bank", str(bank), "--reachable", str(closure))
        self.assertEqual(code, 2)
        self.assertIn("a closure names each function once", err)


class OptionTests(Fixture):
    def test_floor_failure_exits_one(self) -> None:
        bank = self.manifest("a.json", [(0x02000800, 0x154, "Entry")])
        code, out, err = self.run_tool(
            "--bank", str(bank), "--reachable-count", "3", "--floor", "50")
        self.assertEqual(code, 1)
        self.assertIn("ratio=33.3%", out)
        self.assertIn("below floor", err)

    def test_floor_pass_exits_zero(self) -> None:
        bank = self.manifest(
            "a.json",
            [(0x02000800, 0x154, "Entry"), (0x02000808, 0x10, "F")],
        )
        code, out, err = self.run_tool(
            "--bank", str(bank), "--reachable-count", "3", "--floor", "60")
        self.assertEqual(code, 0)
        self.assertIn("banked=2 reachable=3 ratio=66.7%", out)
        self.assertNotIn("below floor", err)

    def test_json_shape(self) -> None:
        bank = self.manifest(
            "a.json",
            [(0x02000800, 0x154, "Entry"), (0x01FF8000, 0x68, "Thing")],
        )
        closure = self.closure([(0x02000800, 0x154, "Entry")])
        code, out, _ = self.run_tool(
            "--bank", str(bank), "--reachable", str(closure), "--json")
        self.assertEqual(code, 0)
        payload = json.loads(out)
        self.assertEqual(payload["banked"], 2)
        self.assertEqual(payload["reachable"], 1)
        self.assertEqual(payload["banked_in_reachable"], 1)
        self.assertEqual(payload["unbanked"], 0)
        self.assertEqual(payload["ratio"], 100.0)
        self.assertEqual(payload["coverage"], 50.0)
        self.assertFalse(payload["gate_evidence"])
        self.assertEqual(payload["banked_not_reachable"],
                         [{"addr": 0x01FF8000, "name": "Thing", "size": 0x68}])

    def test_count_only_path_marks_the_assumption(self) -> None:
        bank = self.manifest("a.json", [(0x02000800, 0x154, "Entry")])
        code, out, _ = self.run_tool(
            "--bank", str(bank), "--reachable-count", "1421")
        self.assertEqual(code, 0)
        self.assertIn(
            "banked=1 reachable=1421 ratio=0.1% unbanked=1420 "
            "banked-not-reachable=0 coverage=100.0%", out)
        self.assertIn("assumed entry-reachable", out)

    def test_count_smaller_than_banked_is_refused(self) -> None:
        bank = self.manifest(
            "a.json",
            [(0x02000800, 0x154, "Entry"), (0x02000808, 0x10, "F")],
        )
        code, _, err = self.run_tool(
            "--bank", str(bank), "--reachable-count", "1")
        self.assertEqual(code, 2)
        self.assertIn("exceed", err)

    def test_both_reachable_inputs_are_refused(self) -> None:
        bank = self.manifest("a.json", [(0x02000800, 0x154, "Entry")])
        closure = self.closure([(0x02000800, 0x154, "Entry")])
        code, _, err = self.run_tool(
            "--bank", str(bank), "--reachable", str(closure),
            "--reachable-count", "3")
        self.assertEqual(code, 2)
        self.assertIn("exactly one", err)

    def test_expect_image_sha1_mismatch_is_refused(self) -> None:
        bank = self.manifest("a.json", [(0x02000800, 0x154, "Entry")],
                             sha1=OTHER)
        code, _, err = self.run_tool(
            "--bank", str(bank), "--reachable-count", "3",
            "--expect-image-sha1", IMAGE)
        self.assertEqual(code, 2)
        self.assertIn("not the expected", err)

    def test_expect_image_sha1_match_is_accepted(self) -> None:
        bank = self.manifest("a.json", [(0x02000800, 0x154, "Entry")])
        closure = self.closure([(0x02000800, 0x154, "Entry")])
        code, _, err = self.run_tool(
            "--bank", str(bank), "--reachable", str(closure),
            "--expect-image-sha1", IMAGE.upper())
        self.assertEqual(code, 0)
        self.assertEqual(err, "")

    def test_missing_manifest_is_refused(self) -> None:
        path = self.root / "missing.json"
        code, _, err = self.run_tool(
            "--bank", str(path), "--reachable-count", "3")
        self.assertEqual(code, 2)
        self.assertIn("cannot read seed manifest", err)


if __name__ == "__main__":
    unittest.main()
