"""Tests for scripts/check_m2_gate.sh (AGENT_QUEUE M2-109).

The harness is host-only scaffolding, so every case here is a synthetic trace and
report: no game, no ROM, no hardware, and no claim that a verdict is evidence.
"""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "check_m2_gate.sh"

CPU = "aa" * 32
MEMORY = "bb" * 32
RENDER = "cc" * 32


def trace(**overrides):
    payload = {
        "schema": 1,
        "kind": "dqix3ds-tracedump",
        "tool": "dqix3ds",
        "build_id": "m2-2026-12-05.1",
        "workload": "first-town",
        "device": {
            "model": "new3ds",
            "launch": "cia",
            "memory_mode": "124MB",
            "clock_mode": "804MHz",
            "display_mode": "dual-native",
        },
        "frames": 600,
        "digests": {"cpu": CPU, "memory": MEMORY, "render": RENDER},
    }
    payload.update(overrides)
    return payload


def report(**overrides):
    payload = {
        "schema": 1,
        "tool": "dqix3ds",
        "version": "0.1.0-m2",
        "build_id": "m2-2026-12-05.1",
        "test_id": "synthetic",
        "workload": "first-town",
        "result": "pass",
        "frame": {"frames": 600},
        "device": {
            "model": "new3ds",
            "launch": "cia",
            "new3ds": True,
            "speedup_enabled": True,
            "display_mode": "dual-native",
        },
        "digests": {"cpu": CPU, "memory": MEMORY, "render": RENDER},
    }
    payload.update(overrides)
    return payload


class GateTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, payload):
        path = self.root / name
        path.write_text(json.dumps(payload), encoding="utf-8")
        return str(path)

    def run_gate(self, trace_payload, report_payload):
        trace_path = (self.write("trace.json", trace_payload)
                      if isinstance(trace_payload, dict)
                      else str(self.root / "missing-trace.json"))
        report_path = (self.write("report.json", report_payload)
                       if isinstance(report_payload, dict)
                       else str(self.root / "missing-report.json"))
        result = subprocess.run(
            ["bash", str(SCRIPT), "--trace", trace_path,
             "--report", report_path],
            cwd=str(ROOT), capture_output=True, text=True, timeout=120)
        return result.returncode, result.stdout, result.stderr

    def assert_refused(self, code, out, name):
        self.assertEqual(code, 2, out)
        self.assertIn("gate: refused (%s)" % name, out)
        self.assertNotIn("verdict: consistent", out)

    def test_consistent_requires_a_compared_digest(self):
        code, out, err = self.run_gate(trace(), report())
        self.assertEqual(code, 0, out + err)
        self.assertIn("verdict: consistent", out)
        self.assertIn("digests:  3 compared, all equal", out)
        self.assertIn("host-only scaffolding", out)
        self.assertNotIn("PASS", out)

    def test_inconsistent_names_the_digest(self):
        payload = report()
        payload["digests"] = dict(payload["digests"], memory="dd" * 32)
        code, out, err = self.run_gate(trace(), payload)
        self.assertEqual(code, 1, out + err)
        self.assertIn("digest-memory", out)
        self.assertIn("verdict: inconsistent", out)
        self.assertNotIn("verdict: consistent", out)

    def test_incomplete_without_report_digests(self):
        payload = report()
        del payload["digests"]
        code, out, err = self.run_gate(trace(), payload)
        self.assertEqual(code, 3, out + err)
        self.assertIn("verdict: incomplete", out)
        self.assertIn("digests:  not compared", out)
        self.assertNotIn("verdict: consistent", out)

    def test_refuses_missing_device(self):
        payload = trace()
        del payload["device"]
        code, out, err = self.run_gate(payload, report())
        self.assert_refused(code, out, "trace-device")

    def test_refuses_missing_clock_mode(self):
        payload = trace()
        payload["device"] = dict(payload["device"])
        del payload["device"]["clock_mode"]
        code, out, err = self.run_gate(payload, report())
        self.assert_refused(code, out, "trace-clock-mode")
        self.assertNotIn("verdict:", out)

    def test_refuses_missing_report_build_id(self):
        payload = report()
        del payload["build_id"]
        code, out, err = self.run_gate(trace(), payload)
        self.assert_refused(code, out, "report-build-id")

    def test_refuses_unfinished_report(self):
        payload = report()
        payload["result"] = "incomplete"
        code, out, err = self.run_gate(trace(), payload)
        self.assert_refused(code, out, "report-result")

    def test_refuses_missing_trace_file(self):
        code, out, err = self.run_gate(None, report())
        self.assert_refused(code, out, "trace-missing")

    def test_mismatched_device_field_is_inconsistent(self):
        payload = report()
        payload["device"] = dict(payload["device"], model="old3ds")
        code, out, err = self.run_gate(trace(), payload)
        self.assertEqual(code, 1, out + err)
        self.assertIn("device-model", out)

    def test_clock_mode_must_match_speedup_state(self):
        payload = report()
        payload["device"] = dict(payload["device"], speedup_enabled=False)
        code, out, err = self.run_gate(trace(), payload)
        self.assertEqual(code, 1, out + err)
        self.assertIn("clock-mode: trace '804MHz' report '268MHz'", out)

    def test_entry_is_printed_and_not_compared(self):
        payload = report()
        payload["entry"] = {"pc": 0x02000AB0, "fault": "unimplemented",
                            "detail": "coprocessor", "executed": 6,
                            "ime": 0}
        code, out, err = self.run_gate(trace(), payload)
        self.assertEqual(code, 0, out + err)
        self.assertIn("entry:    pc=0x02000AB0 fault=unimplemented "
                      "detail=coprocessor executed=6 ime=0", out)
        self.assertIn("not compared", out)
        self.assertIn("verdict: consistent", out)

    def test_absent_entry_keeps_the_verdict(self):
        code, out, err = self.run_gate(trace(), report())
        self.assertEqual(code, 0, out + err)
        self.assertIn("entry:    not in the report", out)
        self.assertIn("verdict: consistent", out)

    def test_refuses_malformed_entry(self):
        cases = (
            ({"pc": "0x02000AB0", "fault": "unimplemented",
              "detail": "coprocessor", "executed": 6, "ime": 0}, "pc"),
            ({"pc": 0x02000AB0, "fault": "unimplemented",
              "detail": "coprocessor", "executed": -1, "ime": 0},
             "executed"),
            ({"pc": 0x02000AB0, "fault": "unimplemented",
              "detail": "coprocessor", "executed": 6, "ime": 2}, "ime"),
            ({"pc": 0x02000AB0, "fault": "", "detail": "coprocessor",
              "executed": 6, "ime": 0}, "fault"),
            ({"pc": 0x02000AB0, "fault": "unimplemented", "detail": 3,
              "executed": 6, "ime": 0}, "detail"),
            ("not-an-object", "not an object"),
        )
        for entry, expected in cases:
            payload = report()
            payload["entry"] = entry
            code, out, err = self.run_gate(trace(), payload)
            with self.subTest(entry=entry):
                self.assert_refused(code, out, "report-entry")
                self.assertIn(expected, out)

    def test_verdict_is_deterministic(self):
        first = self.run_gate(trace(), report())
        second = self.run_gate(trace(), report())
        self.assertEqual(first[0], second[0])
        self.assertEqual(first[1], second[1])

    def test_never_prints_pass(self):
        for trace_payload, report_payload in (
                (trace(), report()),
                (trace(), {key: value for key, value in report().items()
                           if key != "digests"}),
        ):
            code, out, err = self.run_gate(trace_payload, report_payload)
            self.assertNotIn("PASS", out)


if __name__ == "__main__":
    unittest.main()
