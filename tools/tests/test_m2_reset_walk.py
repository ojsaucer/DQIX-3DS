import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "m2" / "reset_walk.c"
BINARY = ROOT / "build" / "host" / "reset_walk"
PINNED_SHA1 = "c7bd3a50bb95fcd0f4b8469d509718c549ffabc1"


# stderr carries the host's elapsed time, which is host timing and may differ
# between two runs of the same input. Comparing stderr verbatim made this test
# flaky (observed 0.00 ms vs 1.00 ms); the value is normalised out and the
# line's shape is asserted instead, so anything else on stderr still has to
# match exactly.
_TIMING_LINE = re.compile(
    r"^reset_walk: timing elapsed_ms=\d+\.\d{2} host-only$", re.MULTILINE
)


def strip_timing(text: str) -> str:
    return _TIMING_LINE.sub(
        "reset_walk: timing elapsed_ms=<host> host-only", text
    )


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
        self.assertRegex(first.stderr, _TIMING_LINE)
        self.assertRegex(second.stderr, _TIMING_LINE)
        self.assertEqual(
            strip_timing(first.stderr), strip_timing(second.stderr)
        )
        self.assertIn("reset_walk: fixture result=PASS", first.stdout)
        self.assertIn("executed=3 next=bus", first.stdout)
        # The fixture writes no configuration and touches no RAM byte.
        self.assertIn("recorded=0 last_write=0x00000000 bus=equal", first.stdout)
        self.assertRegex(
            first.stdout,
            r"resolver=test-configured image=fixture host-only",
        )
        # The elapsed time is host timing, not guest state: it is reported on
        # stderr so the summary the runs are compared on stays deterministic.
        self.assertNotIn("elapsed_ms=", first.stdout)
        self.assertIn("reset_walk: timing elapsed_ms=", first.stderr)
        # The fixture makes no CP15 access, so it lists none.
        self.assertNotIn("cp15 ", first.stdout)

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
        self.assertIn("recorded=0 last_write=0x00000000 bus=equal", first.stdout)
        self.assertRegex(
            first.stdout,
            r"resolver=none image=fixture host-only",
        )
        self.assertNotIn("elapsed_ms=", first.stdout)
        self.assertIn("reset_walk: timing elapsed_ms=", first.stderr)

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
        # No writer is registered on the app's path: nothing is recorded and
        # the bus is unchanged.
        self.assertIn("recorded=0 last_write=0x00000000 bus=equal", first.stdout)
        self.assertRegex(
            first.stdout,
            rf"resolver=none image={PINNED_SHA1} host-only",
        )
        self.assertNotIn("elapsed_ms=", first.stdout)
        self.assertIn("reset_walk: timing elapsed_ms=", first.stderr)
        self.assertIn("reset_walk: console-stop=equal", first.stdout)
        self.assertRegex(
            first.stdout,
            r"(?m)^reset_walk: snapshot r8=.* r15=0x02000AB0 "
            r"cpsr=0x[0-9A-F]{8} host-only$",
        )
        # The app's own path writes nothing, so the report is zero.
        self.assertIn(
            "reset_walk: snapshot bus-write changed=0 first=0x00000000 "
            "last=0x00000000 host-only",
            first.stdout,
        )
        self.assertIn("reset_walk: result=PASS", first.stdout)

    def test_real_image_progress_when_it_is_available(self) -> None:
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        run = self.run_tool("--arm9", image)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("reset_walk: result=PASS", run.stdout)
        self.assertIn(f"image={PINNED_SHA1} host-only", run.stdout)
        # The walk passed the DTCM configuration write CTR-126 stopped on
        # (15 executed) with the test-configured recorder, which recorded at
        # least one write and left every bus byte unchanged.
        summary = [
            line
            for line in run.stdout.splitlines()
            if line.startswith("reset_walk: entry=")
        ]
        self.assertEqual(len(summary), 1, run.stdout)
        executed = int(summary[0].split("executed=")[1].split()[0])
        self.assertGreater(executed, 15)
        self.assertIn("recorded=", summary[0])
        self.assertNotIn("recorded=0 ", summary[0])
        # Past the memory-init loops the guest writes memory itself, so the
        # digest is reported (and must be deterministic), not required to be
        # unchanged; "records only" is proven by the CP15 test.
        self.assertRegex(summary[0], r" bus=(equal|changed) ")
        # The memory-init loop is finite (CTR-133): the raised bound reaches
        # a named refusal, so a budget end is the caller's limit and fails.
        self.assertNotIn("next=budget", summary[0])
        self.assertIn("fault=unimplemented", summary[0])
        self.assertRegex(summary[0], r" next=[a-z0-9-]+ ")
        # Timing is reported on stderr and must not decide the summary text.
        self.assertNotIn("elapsed_ms=", summary[0])
        self.assertIn("reset_walk: timing elapsed_ms=", run.stderr)
        # Every CP15 access that executed is listed (M2-146), the list totals
        # the summary's reads and writes, and each line is labelled host-only.
        listed = [
            line
            for line in run.stdout.splitlines()
            if line.startswith(("reset_walk: cp15 read", "reset_walk: cp15 write"))
        ]
        self.assertGreater(len(listed), 0, run.stdout)
        self.assertNotIn("reset_walk: cp15 list=truncated", run.stdout)
        reads = int(summary[0].split("cp15_reads=")[1].split()[0])
        writes = int(summary[0].split("cp15_writes=")[1].split()[0])
        # Distinct accesses are listed once with a count, so the counts
        # total the summary's reads and writes.
        listed_sum = sum(
            int(line.split(" count=")[1].split()[0]) for line in listed
        )
        self.assertEqual(listed_sum, reads + writes, run.stdout)
        for line in listed:
            self.assertRegex(
                line,
                r"^reset_walk: cp15 (read|write) crn=\d+ crm=\d+ op2=\d+ "
                r"count=[1-9]\d* value=0x[0-9A-F]{8} last=0x[0-9A-F]{8} "
                r"varied=(yes|no) host-only$",
            )
        # The state where the walk stopped is one deterministic block
        # labelled host-only: the interpreter's own registers, CPSR and bus.
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_walk: snapshot r0=0x[0-9A-F]{8}"
            r"(?: r[1-7]=0x[0-9A-F]{8}){7} host-only$",
        )
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_walk: snapshot r8=0x[0-9A-F]{8}"
            r"(?: r(?:9|1[0-5])=0x[0-9A-F]{8}){7} "
            r"cpsr=0x[0-9A-F]{8} host-only$",
        )
        self.assertRegex(
            run.stdout, r"(?m)^reset_walk: snapshot bus=[0-9a-f]{64} host-only$"
        )
        # `bus=changed` is the guest's own writes (M2-152): the changed byte
        # count and its first/last address are printed, so it cannot be read
        # as a regression.
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_walk: snapshot bus-write changed=[1-9]\d* "
            r"first=0x[0-9A-F]{8} last=0x[0-9A-F]{8} host-only$",
        )
        # The control-register read is the test-configured value, grouped
        # per register with its count and its first/last value.
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_walk: cp15 read crn=1 crm=0 op2=0 count=\d+ "
            r"value=0x00054078 last=0x00054078 varied=no host-only$",
        )

    def test_max_steps_bounds_a_run_and_its_end_is_named(self) -> None:
        # A bound is the caller's limit (M2-154): a lowered value fails by
        # name instead of reporting a refusal that did not happen, and the
        # default stays the compiled constant.
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        default = self.run_tool("--arm9", image)
        self.assertEqual(default.returncode, 0, default.stdout + default.stderr)
        lowered = self.run_tool("--arm9", image, "--max-steps", "1000")
        self.assertEqual(lowered.returncode, 1, lowered.stdout + lowered.stderr)
        self.assertIn("next=budget", lowered.stdout)
        self.assertIn("reason=budget-before-a-refusal", lowered.stdout)
        self.assertNotIn("reset_walk: snapshot", lowered.stdout)
        # The default still passes, so a typo cannot shorten a plain run.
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
        # A bound below the fixture's three instructions is a named budget
        # failure, never a pass.
        run = self.run_tool("--fixture", "--max-steps", "1")
        self.assertEqual(run.returncode, 1, run.stdout + run.stderr)
        self.assertIn("reason=budget-before-a-refusal", run.stdout)

    def test_dump_writes_is_opt_in_and_named(self) -> None:
        # The write dump is off by default (M2-160), so a plain run's text is
        # unchanged; the fixture writes no RAM byte, so it names an empty dump.
        default = self.run_tool("--fixture")
        self.assertEqual(default.returncode, 0, default.stdout + default.stderr)
        self.assertNotIn(": dump ", default.stdout)
        dumped = self.run_tool("--fixture", "--dump-writes")
        second = self.run_tool("--fixture", "--dump-writes")
        self.assertEqual(dumped.returncode, 0, dumped.stdout + dumped.stderr)
        self.assertEqual(dumped.stdout, second.stdout)
        self.assertIn(
            "reset_walk: dump=none changed=0 host-only", dumped.stdout
        )
        self.assertNotIn("dump=truncated", dumped.stdout)
        self.assertEqual(
            dumped.stdout.replace(
                "reset_walk: dump=none changed=0 host-only\n", ""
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
        self.assertIn("reset_walk: result=PASS", run.stdout)
        words = [
            line for line in run.stdout.splitlines() if ": dump word=" in line
        ]
        self.assertGreater(len(words), 0, run.stdout)
        for line in words:
            self.assertRegex(
                line,
                r"^reset_walk: dump word=0x[0-9A-F]{8} after=[0-9A-F]{8} "
                r"mask=0x[1-9A-F] host-only$",
            )
        self.assertRegex(
            run.stdout,
            r"(?m)^reset_walk: dump digest=[0-9a-f]{64} bytes=[1-9]\d* "
            r"host-only$",
        )
        # The dump is capped: either every changed byte is shown or the
        # truncation is named, never a silent cut.
        summary = [
            line
            for line in run.stdout.splitlines()
            if line.startswith("reset_walk: snapshot bus-write")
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
                f"reset_walk: dump=truncated changed={changed} "
                f"shown={shown} cap=256 host-only",
                run.stdout,
            )

    # --- M2-166: the IPC device is the run's named end -------------------

    def itcm_slice(self) -> Path:
        return ROOT / "build" / "tmp" / "extract-usa" / "arm9" / "itcm.bin"

    def test_the_ipc_end_is_a_named_stop_not_a_lucky_pass(self) -> None:
        # With the ITCM bank placed the prefix enables the IPC FIFO and then
        # waits for a peer nibble this model deliberately does not answer.
        # That is the run's documented end, so it is reported as `stop=ipc`
        # and passes - but only because the refused address is one the map
        # names in the refused IPC block, after 598,325 real instructions.
        image = os.environ.get("DQIX_ARM9_BIN")
        itcm = self.itcm_slice()
        if not image or not itcm.exists():
            self.skipTest("DQIX_ARM9_BIN or the ITCM slice is unavailable")
        first = self.run_tool("--arm9", image, "--itcm", str(itcm))
        second = self.run_tool("--arm9", image, "--itcm", str(itcm))
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertEqual(first.stdout, second.stdout)
        self.assertIn(
            "reset_walk: stop=ipc device=IPCFIFOCNT addr=0x04000184 "
            "peer=unmodeled host-only",
            first.stdout,
        )
        self.assertIn("reset_walk: result=PASS", first.stdout)
        self.assertNotIn("result=UNEXPECTED", first.stdout)
        # The stop is announced before the verdict, never after it.
        self.assertLess(
            first.stdout.index("reset_walk: stop=ipc"),
            first.stdout.index("reset_walk: result=PASS"),
        )
        # The device stays unmodeled: the same address is still refused, and
        # the I/O line still separates the map's name from the modeled list.
        self.assertIn(
            "reset_walk: io refused addr=0x04000184 register=IPCFIFOCNT "
            "modeled=DISPCNT,VCOUNT,TIMER0,IME,IE,IF,DISPCNTSUB host-only",
            first.stdout,
        )
        summary = [
            line
            for line in first.stdout.splitlines()
            if line.startswith("reset_walk: entry=")
        ]
        self.assertEqual(len(summary), 1, first.stdout)
        executed = int(summary[0].split("executed=")[1].split()[0])
        # The pass needs the prefix to have run, not an early failure.
        self.assertGreaterEqual(executed, 500000, summary[0])
        self.assertIn("next=bus", summary[0])
        self.assertIn("recorded=15 ", summary[0])

    def test_the_post_ipc_boundary_is_labelled_and_executes(self) -> None:
        # CTR-160: continue from the instruction after the refused store with
        # the state the run itself reached. It is a *sub-boundary*: the FIFO
        # store never happened, so no line may claim the handshake was crossed.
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
        self.assertIn(
            "reset_walk: boundary=post-ipc premise=0x020CAD78 "
            "resume=0x020CAD7C reached=598325 handshake=not-crossed "
            "ipc-store=not-performed",
            first.stdout,
        )
        # The premise is the run's own end, and the register state printed is
        # the state at the store (pc still 0x020CAD78), not a hand-written set.
        self.assertIn(
            "r12=0x020CAD24 r13=0x027E3B18 r14=0x020CAD2C r15=0x020CAD78 "
            "cpsr=0x6000009F host-only",
            first.stdout,
        )
        summary = [
            line
            for line in first.stdout.splitlines()
            if line.startswith("reset_walk: boundary executed=")
        ]
        self.assertEqual(len(summary), 1, first.stdout)
        self.assertIn("next=bus", summary[0])
        self.assertIn("fault_pc=0x020CADA4", summary[0])
        self.assertIn("addr=0x04000180", summary[0])
        self.assertIn("width=2 write=0", summary[0])
        self.assertIn("device=IPCSYNC", summary[0])
        self.assertIn("handshake=not-crossed", summary[0])
        executed = int(summary[0].split("executed=")[1].split()[0])
        self.assertGreater(executed, 0, summary[0])
        self.assertIn("reset_walk: boundary result=PASS end=ipc device=IPCSYNC",
                      first.stdout)
        # Nothing may describe the boundary as the handshake having happened.
        self.assertNotIn("handshake=crossed", first.stdout)
        self.assertNotIn("ipc-store=performed", first.stdout)

    def test_the_post_ipc_boundary_refuses_a_wrong_premise(self) -> None:
        # Without the bank the prefix ends in zeroed ITCM memory, so the
        # premise (the refused FIFO store) is not met: refuse, never resume.
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        run = self.run_tool("--arm9", image, "--resume-ipc")
        self.assertEqual(run.returncode, 1, run.stdout + run.stderr)
        self.assertIn("reset_walk: boundary=post-ipc refused=premise", run.stdout)
        self.assertIn("expected_pc=0x020CAD78 expected_addr=0x04000184",
                      run.stdout)
        self.assertNotIn("resume=0x020CAD7C", run.stdout)
        self.assertNotIn("boundary result=PASS", run.stdout)

    def test_the_post_ipc_boundary_needs_a_named_image(self) -> None:
        run = self.run_tool("--resume-ipc")
        self.assertEqual(run.returncode, 2, run.stdout + run.stderr)
        self.assertIn("usage: reset_walk", run.stderr)
        image = os.environ.get("DQIX_ARM9_BIN")
        if not image:
            self.skipTest("DQIX_ARM9_BIN unset")
        conflict = self.run_tool(
            "--arm9", image, "--resume-ipc", "--no-resolver"
        )
        self.assertEqual(conflict.returncode, 2, conflict.stdout + conflict.stderr)
        self.assertIn("--resume-ipc needs the test resolver", conflict.stderr)

    def test_a_non_ipc_io_end_is_still_unexpected(self) -> None:
        # The negative control: a store to TIMER1, which the map does not
        # name, ends the run just as surely but must NOT become a named stop.
        run = self.run_tool("--fixture-io")
        self.assertEqual(run.returncode, 1, run.stdout + run.stderr)
        self.assertIn(
            "reset_walk: io refused addr=0x04000104 register=unmodeled",
            run.stdout,
        )
        self.assertNotIn("stop=ipc", run.stdout)
        self.assertIn("reset_walk: result=UNEXPECTED", run.stdout)
        self.assertIn("reason=no-named-refusal", run.stdout)

    def test_the_fixture_io_control_is_deterministic(self) -> None:
        first = self.run_tool("--fixture-io")
        second = self.run_tool("--fixture-io")
        self.assertEqual(first.stdout, second.stdout)

    def test_the_ipc_named_end_leaves_the_other_runs_alone(self) -> None:
        # The named end is additive: the plain fixture and the window fixture
        # keep their exact text and verdicts, and neither prints `stop=ipc`.
        fixture = self.run_tool("--fixture")
        self.assertEqual(fixture.returncode, 0, fixture.stdout + fixture.stderr)
        self.assertIn("reset_walk: fixture result=PASS", fixture.stdout)
        self.assertNotIn("stop=ipc", fixture.stdout)
        window = self.run_tool("--fixture-window")
        self.assertEqual(window.returncode, 0, window.stdout + window.stderr)
        self.assertIn(
            "reset_walk: fixture-window result=PASS executed=5 changed=1 "
            "first=0x01FF8000 main=equal",
            window.stdout,
        )
        self.assertNotIn("stop=ipc", window.stdout)


if __name__ == "__main__":
    unittest.main()
