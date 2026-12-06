#!/usr/bin/env bash
# First-town differential gate scaffolding (AGENT_QUEUE M2-109).
#
#   bash scripts/check_m2_gate.sh --trace trace.json --report report.json
#
# This is host-only scaffolding for the whole-game differential gate. It reads a
# captured first-town *trace* document and the app's own report JSON, validates
# both schemas, and refuses a document that does not identify the device, the
# build or the clock mode. It never needs the game or a ROM: a synthetic trace
# and report exercise exactly the same code path.
#
# Verdicts (printed on stdout; the exit code matches):
#
#   consistent    0  every compared field agrees AND at least one CPU/memory/
#                    render digest was compared. There is no other way to reach 0.
#   inconsistent  1  a compared field differs (the first mismatch is named).
#   incomplete    3  the documents are valid but no digest could be compared, so
#                    no state comparison happened. This is the honest verdict for
#                    a real app report today: it carries frame/device metadata
#                    but no state digests yet.
#   refused       2  a required field is missing or malformed; the refusal is
#                    named and nothing else is evaluated.
#
# The harness never prints PASS: a metadata agreement is not a gameplay result,
# and no verdict here is hardware evidence.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

# Same interpreter preference as scripts/check_m2_smoke.sh and Makefile.host.
if [ -n "${PYTHON:-}" ]; then
    :
elif [ -x /c/msys64/ucrt64/bin/python.exe ]; then
    PYTHON=/c/msys64/ucrt64/bin/python.exe
elif command -v python3 >/dev/null 2>&1; then
    PYTHON=python3
else
    PYTHON=python
fi

exec "$PYTHON" - "$@" <<'PY'
"""Validate a captured trace and an app report; print a differential verdict.

Both documents are JSON objects. The trace is the captured expectation
(`kind: dqix3ds-tracedump`); the report is the app's `dqix3ds-report.json`.
Only fields the two documents actually share are compared; `memory_mode` is
recorded but not compared, because the report carries `app_mem_kb`, not a mode
name.
"""

import argparse
import json
import re
import sys

TRACE_KIND = "dqix3ds-tracedump"
TRACE_LAUNCHES = ("3dsx", "cia")
TRACE_CLOCKS = ("268MHz", "804MHz")
HEX64 = re.compile(r"^[0-9a-f]{64}$")
DIGEST_NAMES = ("cpu", "memory", "render")

EVIDENCE = "host-only scaffolding: this is not a hardware or gameplay result"


def refuse(name, detail):
    print("gate: refused (%s): %s" % (name, detail))
    print("evidence: " + EVIDENCE)
    return 2


def text_field(obj, key):
    value = obj.get(key)
    return value if isinstance(value, str) and value else None


def load(path, side, refusal):
    try:
        with open(path, "r", encoding="utf-8") as handle:
            document = json.load(handle)
    except FileNotFoundError:
        raise SystemExit(refuse(refusal + "-missing", path))
    except (OSError, ValueError) as exc:
        raise SystemExit(refuse(refusal + "-unreadable", "%s: %s" % (path, exc)))
    if not isinstance(document, dict):
        raise SystemExit(refuse(refusal + "-unreadable", path + " is not an object"))
    return document


def check_trace(trace):
    """Return (device, frames, digests) or exit with a named refusal."""
    if trace.get("schema") != 1:
        raise SystemExit(refuse("trace-schema", "expected schema 1"))
    if trace.get("kind") != TRACE_KIND:
        raise SystemExit(refuse("trace-kind", "expected kind " + TRACE_KIND))
    if trace.get("tool") != "dqix3ds":
        raise SystemExit(refuse("trace-tool", 'expected tool "dqix3ds"'))
    if text_field(trace, "build_id") is None:
        raise SystemExit(refuse("trace-build-id", "no build id"))
    if text_field(trace, "workload") is None:
        raise SystemExit(refuse("trace-workload", "no workload name"))
    device = trace.get("device")
    if not isinstance(device, dict):
        raise SystemExit(refuse("trace-device", "no device object"))
    for key, name in (("model", "trace-device-model"),
                      ("launch", "trace-device-launch")):
        if text_field(device, key) is None:
            raise SystemExit(refuse(name, "device." + key + " is missing"))
    if text_field(device, "memory_mode") is None:
        raise SystemExit(refuse("trace-memory-mode", "device.memory_mode is missing"))
    if device.get("clock_mode") not in TRACE_CLOCKS:
        raise SystemExit(refuse("trace-clock-mode",
                                "device.clock_mode is missing or not one of "
                                + "/".join(TRACE_CLOCKS)))
    frames = trace.get("frames")
    if not isinstance(frames, int) or isinstance(frames, bool) or frames <= 0:
        raise SystemExit(refuse("trace-frames", "frames is not a positive integer"))

    digests = trace.get("digests")
    compared = {}
    if digests is not None:
        if not isinstance(digests, dict):
            raise SystemExit(refuse("trace-digests", "digests is not an object"))
        for key in DIGEST_NAMES:
            value = digests.get(key)
            if value is None:
                continue
            if not isinstance(value, str) or not HEX64.match(value):
                raise SystemExit(refuse("trace-digests",
                                        "digests." + key + " is not 64 hex"))
            compared[key] = value
    return device, frames, compared


def report_clock(device):
    """The clock mode the report implies: speedup only exists on a New 3DS."""
    if not isinstance(device.get("new3ds"), bool) or not isinstance(
            device.get("speedup_enabled"), bool):
        raise SystemExit(refuse("report-clock-mode",
                                "device.new3ds/device.speedup_enabled are missing"))
    if device["new3ds"] and device["speedup_enabled"]:
        return "804MHz"
    return "268MHz"


def check_report(report):
    if report.get("schema") != 1:
        raise SystemExit(refuse("report-schema", "expected schema 1"))
    if report.get("tool") != "dqix3ds":
        raise SystemExit(refuse("report-tool", 'expected tool "dqix3ds"'))
    if text_field(report, "build_id") is None:
        raise SystemExit(refuse("report-build-id", "no build id"))
    if text_field(report, "workload") is None:
        raise SystemExit(refuse("report-workload", "no workload name"))
    if report.get("result") != "pass":
        raise SystemExit(refuse("report-result",
                                "result is %r, not a completed pass"
                                % (report.get("result"),)))
    frame = report.get("frame")
    frames = frame.get("frames") if isinstance(frame, dict) else None
    if not isinstance(frames, int) or isinstance(frames, bool) or frames <= 0:
        raise SystemExit(refuse("report-frames", "frame.frames is not a positive integer"))
    device = report.get("device")
    if not isinstance(device, dict):
        raise SystemExit(refuse("report-device", "no device object"))
    for key, name in (("model", "report-device-model"),
                      ("launch", "report-device-launch"),
                      ("display_mode", "report-display-mode")):
        if text_field(device, key) is None:
            raise SystemExit(refuse(name, "device." + key + " is missing"))
    return device, frames


def check_entry(report):
    """Validate the optional reset-entry object; malformed is a refusal.

    The app writes `entry` only when the interpreted reset entry ran
    (`pc`, `fault`, `detail`, `executed`, `ime`). The trace has no
    `entry` field, so it is printed and checked structurally but never
    compared, and a report without it keeps the current verdict.
    """
    entry = report.get("entry")
    if entry is None:
        return None
    if not isinstance(entry, dict):
        raise SystemExit(refuse("report-entry", "entry is not an object"))
    pc = entry.get("pc")
    if not isinstance(pc, int) or isinstance(pc, bool) or pc < 0:
        raise SystemExit(refuse("report-entry",
                                "entry.pc is not an unsigned integer"))
    if text_field(entry, "fault") is None:
        raise SystemExit(refuse("report-entry", "entry.fault is missing"))
    if not isinstance(entry.get("detail"), str):
        raise SystemExit(refuse("report-entry",
                                "entry.detail is not a string"))
    executed = entry.get("executed")
    if not isinstance(executed, int) or isinstance(executed, bool) or executed < 0:
        raise SystemExit(refuse("report-entry",
                                "entry.executed is not a non-negative integer"))
    ime = entry.get("ime")
    if not isinstance(ime, int) or isinstance(ime, bool) or ime not in (0, 1):
        raise SystemExit(refuse("report-entry", "entry.ime is not 0 or 1"))
    return entry


def main(argv):
    parser = argparse.ArgumentParser(
        description="First-town differential gate scaffolding (never a hardware "
                    "result, and never PASS).")
    parser.add_argument("--trace", required=True,
                        help="captured trace JSON (kind dqix3ds-tracedump)")
    parser.add_argument("--report", required=True,
                        help="app report JSON (dqix3ds-report.json)")
    args = parser.parse_args(argv)

    trace = load(args.trace, "trace", "trace")
    report = load(args.report, "report", "report")
    trace_device, trace_frames, trace_digests = check_trace(trace)
    report_device, report_frames = check_report(report)
    report_clock_mode = report_clock(report_device)
    report_entry = check_entry(report)

    print("trace:    %s (%d frames, %s)" % (args.trace, trace_frames,
                                           trace_device["clock_mode"]))
    print("report:   %s (%d frames)" % (args.report, report_frames))
    if report_entry is not None:
        print("entry:    pc=0x%08X fault=%s detail=%s executed=%d ime=%d "
              "(not compared: the trace has no entry field)"
              % (report_entry["pc"], report_entry["fault"],
                 report_entry["detail"] or "-", report_entry["executed"],
                 report_entry["ime"]))
    else:
        print("entry:    not in the report (no interpreted reset entry ran)")

    mismatches = []
    for label, want, got in (
            ("build-id", trace["build_id"], report["build_id"]),
            ("workload", trace["workload"], report["workload"]),
            ("frames", trace_frames, report_frames),
            ("device-model", trace_device["model"], report_device["model"]),
            ("device-launch", trace_device["launch"], report_device["launch"]),
            ("display-mode", trace_device.get("display_mode"),
             report_device["display_mode"]),
            ("clock-mode", trace_device["clock_mode"], report_clock_mode),
    ):
        if want != got:
            mismatches.append("%s: trace %r report %r" % (label, want, got))

    print("memory:   %s recorded by the trace; the report has app_mem_kb, not a "
          "mode name, so it is not compared" % trace_device["memory_mode"])

    if mismatches:
        for line in mismatches:
            print("check:    " + line)
        print("verdict: inconsistent (%d field%s)"
              % (len(mismatches), "" if len(mismatches) == 1 else "s"))
        print("evidence: " + EVIDENCE)
        return 1

    report_digests = report.get("digests")
    report_digests = report_digests if isinstance(report_digests, dict) else {}
    compared = 0
    for key in DIGEST_NAMES:
        want = trace_digests.get(key)
        got = report_digests.get(key)
        if want is None or got is None:
            continue
        compared += 1
        if want != got:
            print("check:    digest-%s: trace %s report %s" % (key, want, got))
            print("verdict: inconsistent (1 field)")
            print("evidence: " + EVIDENCE)
            return 1

    if compared == 0:
        missing = [key for key in DIGEST_NAMES
                   if trace_digests.get(key) is None
                   or report_digests.get(key) is None]
        print("digests:  not compared (missing in trace or report: %s)"
              % ", ".join(missing))
        print("verdict: incomplete (no state digest was compared)")
        print("evidence: " + EVIDENCE)
        return 3

    print("digests:  %d compared, all equal" % compared)
    print("verdict: consistent")
    print("evidence: " + EVIDENCE)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
PY
