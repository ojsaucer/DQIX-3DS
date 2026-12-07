import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "m2" / "reset_trace.c"
BINARY = ROOT / "build" / "host" / "reset_trace"
PINNED_SHA1 = "c7bd3a50bb95fcd0f4b8469d509718c549ffabc1"


def host_path() -> str:
    parts = os.environ.get("PATH", "").split(os.pathsep)
    for directory in ("/c/msys64/ucrt64/bin", "/c/msys64/usr/bin"):
        if Path(directory + "/make.exe").exists():
            parts.insert(0, directory)
    return os.pathsep.join(parts)


class ResetTraceTests(unittest.TestCase):
    """The host executed-address trace (M2-138).

    The real image is the owner's local file and is never committed, so the
    real-image case runs only when DQIX_ARM9_BIN names it; the fixture trace
    and the identity refusal always run and are the gate for CI.
    """

    @classmethod
    def setUpClass(cls) -> None:
        env = dict(os.environ)
        env["PATH"] = host_path()
        # GCC on Windows inherits TMP/TEMP=C:\WINDOWS; give it the OS temp
        # folder without exporting TMP to the test itself.
        cls.build = subprocess.run(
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
        self.assertIn("reset_trace: fixture result=PASS", first.stdout)
        # The fixture writes no configuration and touches no RAM byte.
        self.assertIn("recorded=0 last_write=0x00000000 bus=equal", first.stdout)
        self.assertIn(
            "resolver=test-configured image=fixture host-only", first.stdout
        )
        # The fixture makes no CP15 access, so it lists none.
        self.assertNotIn("cp15 ", first.stdout)

    def test_fixture_traces_exactly_its_three_instructions(self) -> None:
        run = self.run_tool("--fixture")
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        executed = [
            line
            for line in run.stdout.splitlines()
            if line.startswith("reset_trace: pc=")
            and line.endswith(
                ("data-processing", "branch", "load-store")
            )
        ]
        self.assertEqual(len(executed), 3, run.stdout)
        for pc, line in zip(
            ("0x02000800", "0x02000804", "0x02000808"), executed
        ):
            self.assertIn(f"reset_trace: pc={pc} word=0x", line)
        # The last line of the trace is the bus refusal at 0, not a fourth
        # executed instruction.
        self.assertIn(
            "reset_trace: pc=0x00000000 word=(unreadable) "
            "class=fetch-bus count=3",
            run.stdout,
        )

    def test_a_non_image_is_refused_by_identity(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "not-an-image.bin"
            path.write_bytes(b"not a ds image")
            run = self.run_tool("--arm9", str(path))
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("refused=image-identity image=", run.stdout)
        self.assertIn(f"expected={PINNED_SHA1}", run.stdout)
        # No instruction ran: the refusal names no trace line.
        self.assertNotIn("reset_trace: pc=", run.stdout)
        self.assertNotIn("host-only", run.stdout)

    def test_a_missing_file_is_refused(self) -> None:
        run = self.run_tool("--arm9", str(ROOT / "no-such-arm9.bin"))
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("refused=image-open", run.stdout)

    def test_usage_without_an_input(self) -> None:
        run = self.run_tool()
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("usage: reset_trace", run.stderr)

    def test_real_image_progress_when_it_is_available(self) -> None:
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        run = self.run_tool("--arm9", image)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("reset_trace: result=PASS", run.stdout)
        self.assertIn(f"image={PINNED_SHA1} host-only", run.stdout)
        summary = [
            line
            for line in run.stdout.splitlines()
            if line.startswith("reset_trace: count=")
        ]
        self.assertEqual(len(summary), 1, run.stdout)
        # The last PC is the stop the summary names, never invented. The reset
        # prefix runs in two guest RAM windows, so the stop is accepted in
        # either one: the ARM9 image window (0x02000000..0x023FFFFF) or the
        # ITCM (base 0x01FF8000, 32 KiB, a separate window since CTR-155).
        # Without the ITCM bank placed the prefix ends on a fetch in the
        # ITCM's zeroed BSS at 0x01FFD364 - a real stop inside that window,
        # not a stray address - so the old image-only bound was the stale
        # premise, not the run.
        last_pc = int(summary[0].split("last_pc=0x")[1].split()[0], 16)
        in_image = 0x02000000 <= last_pc < 0x02400000
        in_itcm = 0x01FF8000 <= last_pc < 0x02000000
        self.assertTrue(
            in_image or in_itcm,
            f"last_pc=0x{last_pc:08X} is in neither accepted window: "
            f"image 0x02000000..0x023FFFFF or ITCM 0x01FF8000..0x01FFFFFF",
        )
        # The trace passed the DTCM write CTR-126 stopped on (15 executed)
        # with the test-configured recorder, which recorded at least one write
        # and left every bus byte unchanged.
        count = int(summary[0].split("count=")[1].split()[0])
        self.assertGreater(count, 15)
        self.assertNotIn("recorded=0 ", summary[0])
        self.assertRegex(summary[0], r" bus=(equal|changed) ")
        # The memory-init loop is finite (CTR-133): the trace ends in a named
        # refusal, so `refusal=none` means the raised budget was too small.
        self.assertNotIn("refusal=none", summary[0])
        self.assertRegex(summary[0], r"refusal=[a-z0-9-]+")
        # Every CP15 access that executed is listed (M2-146), the list totals
        # the summary's reads and writes, and each line is labelled host-only.
        listed = [
            line
            for line in run.stdout.splitlines()
            if line.startswith(("reset_trace: cp15 read", "reset_trace: cp15 write"))
        ]
        self.assertGreater(len(listed), 0, run.stdout)
        self.assertNotIn("reset_trace: cp15 list=truncated", run.stdout)
        reads = int(summary[0].split("cp15_reads=")[1].split()[0])
        writes = int(summary[0].split("cp15_writes=")[1].split()[0])
        listed_sum = sum(
            int(line.split(" count=")[1].split()[0]) for line in listed
        )
        self.assertEqual(listed_sum, reads + writes, run.stdout)
        for line in listed:
            self.assertRegex(
                line,
                r"^reset_trace: cp15 (read|write) crn=\d+ crm=\d+ op2=\d+ "
                r"count=[1-9]\d* value=0x[0-9A-F]{8} last=0x[0-9A-F]{8} "
                r"varied=(yes|no) host-only$",
            )
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_trace: cp15 read crn=1 crm=0 op2=0 count=\d+ "
            r"value=0x00054078 last=0x00054078 varied=no host-only$",
        )
        # The state where the trace stopped is one deterministic block
        # labelled host-only: the interpreter's own registers, CPSR and bus.
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_trace: snapshot r0=0x[0-9A-F]{8}"
            r"(?: r[1-7]=0x[0-9A-F]{8}){7} host-only$",
        )
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_trace: snapshot r8=0x[0-9A-F]{8}"
            r"(?: r(?:9|1[0-5])=0x[0-9A-F]{8}){7} "
            r"cpsr=0x[0-9A-F]{8} host-only$",
        )
        self.assertRegex(
            run.stdout, r"(?m)^reset_trace: snapshot bus=[0-9a-f]{64} host-only$"
        )
        # `bus=changed` is the guest's own writes (M2-152).
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_trace: snapshot bus-write changed=[1-9]\d* "
            r"first=0x[0-9A-F]{8} last=0x[0-9A-F]{8} host-only$",
        )

    def test_max_steps_bounds_a_run_and_its_end_is_named(self) -> None:
        # A bound is the caller's limit (M2-154): a lowered value fails by
        # name instead of printing a refusal that did not happen.
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        default = self.run_tool("--arm9", image)
        self.assertEqual(default.returncode, 0, default.stdout + default.stderr)
        lowered = self.run_tool("--arm9", image, "--max-steps", "1000")
        self.assertEqual(lowered.returncode, 1, lowered.stdout + lowered.stderr)
        self.assertIn("refusal=none", lowered.stdout)
        self.assertIn("reason=budget-before-a-refusal", lowered.stdout)
        self.assertNotIn("reset_trace: snapshot", lowered.stdout)
        self.assertEqual(default.stdout, self.run_tool("--arm9", image).stdout)

    def test_max_steps_rejects_a_non_positive_value(self) -> None:
        for value in ("0", "-1", "12x", ""):
            args = ["--fixture", "--max-steps"]
            if value:
                args.append(value)
            run = self.run_tool(*args)
            self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
            self.assertIn("usage:", run.stderr)
            self.assertNotIn("host-only", run.stdout)
        run = self.run_tool("--fixture", "--max-steps", "1")
        self.assertEqual(run.returncode, 1, run.stdout + run.stderr)
        self.assertIn("reason=budget-before-a-refusal", run.stdout)

    def test_dump_writes_is_opt_in_and_named(self) -> None:
        # The write dump is off by default (M2-160), so a plain trace's text
        # is unchanged; the fixture writes no RAM byte, so it names an empty
        # dump.
        default = self.run_tool("--fixture")
        self.assertEqual(default.returncode, 0, default.stdout + default.stderr)
        self.assertNotIn(": dump ", default.stdout)
        dumped = self.run_tool("--fixture", "--dump-writes")
        second = self.run_tool("--fixture", "--dump-writes")
        self.assertEqual(dumped.returncode, 0, dumped.stdout + dumped.stderr)
        self.assertEqual(dumped.stdout, second.stdout)
        self.assertIn(
            "reset_trace: dump=none changed=0 host-only", dumped.stdout
        )
        self.assertNotIn("dump=truncated", dumped.stdout)
        self.assertEqual(
            dumped.stdout.replace(
                "reset_trace: dump=none changed=0 host-only\n", ""
            ),
            default.stdout,
        )

    def test_a_cap_rejects_an_invalid_value(self) -> None:
        for value in ("0", "-1", "12x", "4097", ""):
            args = ["--fixture", "--dump-writes", "--dump-cap"]
            if value:
                args.append(value)
            run = self.run_tool(*args)
            self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
            self.assertIn("usage:", run.stderr)
            self.assertNotIn("host-only", run.stdout)

    def test_dump_writes_shows_the_guest_writes_when_available(self) -> None:
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        run = self.run_tool("--arm9", image, "--dump-writes")
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("reset_trace: result=PASS", run.stdout)
        words = [
            line for line in run.stdout.splitlines() if ": dump word=" in line
        ]
        self.assertGreater(len(words), 0, run.stdout)
        for line in words:
            self.assertRegex(
                line,
                r"^reset_trace: dump word=0x[0-9A-F]{8} after=[0-9A-F]{8} "
                r"mask=0x[1-9A-F] host-only$",
            )
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_trace: dump digest=[0-9a-f]{64} bytes=[1-9]\d* "
            r"host-only$",
        )
        # The dump is capped: either every changed byte is shown or the
        # truncation is named, never a silent cut.
        summary = [
            line
            for line in run.stdout.splitlines()
            if line.startswith("reset_trace: snapshot bus-write")
        ]
        self.assertEqual(len(summary), 1, run.stdout)
        changed = int(summary[0].split("changed=")[1].split()[0])
        digest = [
            line for line in run.stdout.splitlines() if ": dump digest=" in line
        ][0]
        shown = int(digest.split("bytes=")[1].split()[0])
        self.assertLessEqual(shown, 256)
        self.assertLessEqual(shown, changed)
        if shown < changed:
            self.assertIn(
                f"reset_trace: dump=truncated changed={changed} "
                f"shown={shown} cap=256 host-only",
                run.stdout,
            )

    # --- the post-IPC sub-boundary (CTR-160) -----------------------------

    def itcm_slice(self) -> Path:
        return ROOT / "build" / "tmp" / "extract-usa" / "arm9" / "itcm.bin"

    def test_the_post_ipc_boundary_traces_the_continuation(self) -> None:
        # The entry is run silently to the refused FIFO store, then the
        # continuation from 0x020CAD7C is traced address by address. It is a
        # sub-boundary: the store never happened, so nothing may claim the
        # handshake was crossed.
        image = os.environ.get("DQIX_ARM9_BIN")
        itcm = self.itcm_slice()
        if not image or not itcm.exists():
            self.skipTest("DQIX_ARM9_BIN or the ITCM slice is unavailable")
        run = self.run_tool(
            "--arm9", image, "--itcm", str(itcm), "--resume-ipc"
        )
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn(
            "reset_trace: boundary=post-ipc premise=0x020CAD78 "
            "resume=0x020CAD7C reached=598325 handshake=not-crossed "
            "ipc-store=not-performed host-only",
            run.stdout,
        )
        # One line per executed instruction plus the refused one, in the
        # tool's existing format.
        lines = [
            line
            for line in run.stdout.splitlines()
            if line.startswith("reset_trace: pc=")
        ]
        self.assertEqual(len(lines), 190, run.stdout[:2000])
        self.assertEqual(lines[0], "reset_trace: pc=0x020CAD7C word=0xEBFFEFE6 "
                                  "class=branch")
        self.assertIn(
            "reset_trace: pc=0x020CADA4 word=0xE1D300B0 class=bus refused",
            run.stdout,
        )
        summary = [
            line
            for line in run.stdout.splitlines()
            if line.startswith("reset_trace: boundary executed=")
        ]
        self.assertEqual(len(summary), 1, run.stdout)
        self.assertIn("executed=189", summary[0])
        self.assertIn("next=bus", summary[0])
        self.assertIn("fault_pc=0x020CADA4", summary[0])
        self.assertIn("addr=0x04000180", summary[0])
        self.assertIn("width=2 write=0", summary[0])
        self.assertIn("device=IPCSYNC", summary[0])
        # Distinct PCs are reported, and the call targets are labelled as
        # targets: the tool has no symbol table and must not invent functions.
        self.assertRegex(summary[0], r"distinct_pcs=[1-9]\d*")
        self.assertIn("note=call-targets-not-named-functions", summary[0])
        self.assertNotIn("functions=", summary[0])
        self.assertRegex(summary[0], r"calls=[1-9]\d* targets=0x[0-9A-F]{8}")
        self.assertIn(
            "reset_trace: boundary result=PASS end=ipc device=IPCSYNC "
            "addr=0x04000180 handshake=not-crossed host-only",
            run.stdout,
        )
        # Nothing may describe the boundary as the handshake happening.
        self.assertNotIn("handshake=crossed", run.stdout)
        self.assertNotIn("ipc-store=performed", run.stdout)
        # Timing is host-only and stays on stderr, so stdout is deterministic.
        self.assertNotIn("boundary_ms=", run.stdout)
        self.assertIn("reset_trace: timing boundary_premise_ms=", run.stderr)

    def test_the_post_ipc_boundary_refuses_a_wrong_premise(self) -> None:
        # Without the ITCM bank the prefix ends in the bank's zeroed BSS, so
        # the premise (the refused FIFO store) is not met: refuse, never resume.
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        run = self.run_tool("--arm9", image, "--resume-ipc")
        self.assertEqual(run.returncode, 1, run.stdout + run.stderr)
        self.assertIn("reset_trace: boundary=post-ipc refused=premise", run.stdout)
        self.assertIn("fault_pc=0x01FFD364", run.stdout)
        self.assertIn(
            "expected_pc=0x020CAD78 expected_addr=0x04000184", run.stdout
        )
        self.assertNotIn("resume=0x020CAD7C", run.stdout)
        self.assertNotIn("boundary result=PASS", run.stdout)
        # It never traces instructions it did not resume into.
        self.assertNotIn("reset_trace: pc=", run.stdout)

    def test_the_post_ipc_boundary_is_deterministic(self) -> None:
        image = os.environ.get("DQIX_ARM9_BIN")
        itcm = self.itcm_slice()
        if not image or not itcm.exists():
            self.skipTest("DQIX_ARM9_BIN or the ITCM slice is unavailable")
        first = self.run_tool(
            "--arm9", image, "--itcm", str(itcm), "--resume-ipc"
        )
        second = self.run_tool(
            "--arm9", image, "--itcm", str(itcm), "--resume-ipc"
        )
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertEqual(first.stdout, second.stdout)

    def test_the_post_ipc_boundary_needs_an_image(self) -> None:
        run = self.run_tool("--resume-ipc")
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("usage: reset_trace", run.stderr)
        fixture = self.run_tool("--fixture", "--resume-ipc")
        self.assertEqual(fixture.returncode, 2, fixture.stdout + fixture.stderr)
        self.assertIn("--resume-ipc needs --arm9 PATH", fixture.stderr)
        self.assertNotIn("host-only", fixture.stdout)


if __name__ == "__main__":
    unittest.main()
