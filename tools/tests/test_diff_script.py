import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "m2"))

import diff_script  # noqa: E402


class ParseTests(unittest.TestCase):
    def test_defaults_are_applied(self) -> None:
        script = diff_script.parse(
            "entry 0x02000800\nr0 0x02100000\nstep\n")
        step = script.steps[0]
        self.assertEqual(step.entry, 0x02000800)
        self.assertEqual(step.regs["r0"], 0x02100000)
        self.assertEqual(step.regs["r1"], 0)
        self.assertEqual(step.regs["r13"], diff_script.STACK)
        self.assertEqual(step.regs["r14"], diff_script.SENTINEL)
        self.assertEqual(step.limit, diff_script.DEFAULT_LIMIT)

    def test_step_overrides_one_value(self) -> None:
        script = diff_script.parse(
            "entry 0x02000800\nstep entry=0x0208DA18 r2=9 limit=1000\n")
        step = script.steps[0]
        self.assertEqual(step.entry, 0x0208DA18)
        self.assertEqual(step.regs["r2"], 9)
        self.assertEqual(step.limit, 1000)

    def test_setup_writes_keep_their_width(self) -> None:
        script = diff_script.parse(
            "mem32 0x02100000 0x02100100\nmem16 0x02100004 0x0004\n"
            "mem8 0x02100006 0x10\nentry 0x02000800\nstep\n")
        self.assertEqual([(w.width, w.addr, w.value) for w in script.writes],
                         [(4, 0x02100000, 0x02100100),
                          (2, 0x02100004, 4), (1, 0x02100006, 0x10)])

    def test_comments_and_blank_lines_are_skipped(self) -> None:
        script = diff_script.parse(
            "# header\n\nentry 0x02000800 # inline\n   \nstep\n")
        self.assertEqual(len(script.steps), 1)

    def test_rejects_unknown_directive(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError,
                                    "unknown directive"):
            diff_script.parse("entry 0x02000800\nfont 0x10\nstep\n")

    def test_rejects_unknown_key(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError, "unknown key"):
            diff_script.parse("entry 0x02000800\nstep r4=0x10\n")

    def test_rejects_duplicate_key(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError, "duplicate key"):
            diff_script.parse("entry 0x02000800\nstep r0=1 r0=2\n")

    def test_rejects_step_without_entry(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError,
                                    "no entry"):
            diff_script.parse("step\n")

    def test_rejects_misaligned_entry(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError,
                                    "not 4-byte aligned"):
            diff_script.parse("entry 0x02000802\nstep\n")

    def test_rejects_out_of_window_address(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError,
                                    "outside the 4 MiB window"):
            diff_script.parse("entry 0x01000000\nstep\n")

    def test_rejects_misaligned_write(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError, "aligned to 2"):
            diff_script.parse(
                "mem16 0x02100001 0x10\nentry 0x02000800\nstep\n")

    def test_rejects_value_wider_than_the_write(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError, "does not fit"):
            diff_script.parse(
                "mem8 0x02100000 0x100\nentry 0x02000800\nstep\n")

    def test_rejects_empty_script(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError, "no steps"):
            diff_script.parse("# nothing here\n")

    def test_rejects_out_of_range_limit(self) -> None:
        with self.assertRaisesRegex(diff_script.ScriptError, "outside"):
            diff_script.parse("entry 0x02000800\nlimit 0\nstep\n")


class NormalizeTests(unittest.TestCase):
    def test_plan_is_canonical(self) -> None:
        script = diff_script.parse(
            "mem32 0x02100000 0x02100100\nentry 0x02000800\n"
            "step r0=0x02100000 limit=4000\n")
        plan = diff_script.normalized(script)
        self.assertEqual(
            plan,
            "m32 0x02100000 0x02100100\n"
            "s 0x02000800 0x02100000 0x00000000 0x00000000 0x00000000 "
            "0x022fff00 0xdeadbeef 4000\n",
        )

    def test_same_script_has_the_same_digest(self) -> None:
        text = "entry 0x02000800\nstep r1=3\n"
        first = diff_script.summary(diff_script.parse(text),
                                    diff_script.normalized(
                                        diff_script.parse(text)))
        second = diff_script.summary(diff_script.parse(text),
                                     diff_script.normalized(
                                         diff_script.parse(text)))
        self.assertEqual(first, second)
        self.assertEqual(len(first["plan_sha256"]), 64)

    def test_defaults_do_not_change_the_plan(self) -> None:
        a = diff_script.parse("entry 0x02000800\nlimit 400000\nstep\n")
        b = diff_script.parse("entry 0x02000800\nstep\n")
        self.assertEqual(diff_script.normalized(a), diff_script.normalized(b))


if __name__ == "__main__":
    unittest.main()
