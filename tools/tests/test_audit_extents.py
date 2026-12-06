import contextlib
import hashlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ctr016"))

import audit_extents  # noqa: E402
import gen_wide_bank  # noqa: E402

LOAD = 0x02000000
BX_LR = 0xE12FFF1E


def put32(image: bytearray, address: int, word: int) -> None:
    image[address - LOAD:address - LOAD + 4] = word.to_bytes(4, "little")


def image_of(words: dict[int, int], size: int) -> bytes:
    image = bytearray(size)
    for address, word in words.items():
        put32(image, address, word)
    return bytes(image)


def branch(offset_words: int) -> int:
    return 0xEA000000 | (offset_words & 0xFFFFFF)


def call(offset_words: int) -> int:
    return 0xEB000000 | (offset_words & 0xFFFFFF)


def extent(name: str = "func_test", addr: int = LOAD, size: int = 0x20) -> audit_extents.Extent:
    return audit_extents.Extent(name, addr, size)


class ExtentAuditTests(unittest.TestCase):
    def test_post_return_pool_matches_the_recorded_shape(self) -> None:
        # 0x02000000 ldr r0,[pc,#0x14] -> 0x0200001C; 0x02000004 bx lr.
        image = image_of({0x02000000: 0xE59F0014, 0x02000004: BX_LR}, 0x20)
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(len(result.extents), 1)
        self.assertEqual(len(result.tails), 1)
        tail = result.tails[0]
        self.assertEqual((tail.tail_start, tail.tail_end), (0x0200001C, 0x0200001F))
        self.assertEqual(tail.load_targets, 1)
        self.assertEqual(
            tail.reason,
            "post-return literal pool 0x0200001C-0x0200001F "
            "(1 PC-relative load target; no branch target)",
        )
        self.assertIsNotNone(gen_wide_bank.TAIL_RE.fullmatch(tail.reason))

    def test_post_branch_pool_uses_post_branch_wording(self) -> None:
        # The extent's final transfer is a B to 0x02000030, so the pool it
        # loads from is unreachable and is named post-branch, not post-return.
        image = image_of(
            {0x02000000: 0xE59F0014, 0x02000004: branch(0x0A)}, 0x40)
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(len(result.tails), 1)
        tail = result.tails[0]
        self.assertEqual((tail.tail_start, tail.tail_end), (0x0200001C, 0x0200001F))
        self.assertEqual(
            tail.reason,
            "post-branch literal pool 0x0200001C-0x0200001F "
            "(1 PC-relative load target; no branch target)",
        )
        # The final B is the extent's tail transfer, not an in-body escape.
        self.assertEqual(result.escapes, ())

    def test_branch_into_the_pool_is_a_contradiction(self) -> None:
        # 0x02000008 B 0x0200001C lands in the candidate pool, so the
        # pool is code and the tail is refused.
        image = image_of(
            {0x02000000: 0xE59F0014, 0x02000004: BX_LR, 0x02000008: branch(3)},
            0x20,
        )
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(result.tails, ())
        self.assertEqual(len(result.contradictions), 1)
        self.assertIn("refusing the tail", result.contradictions[0])
        self.assertIn("0x02000008", result.contradictions[0])

    def test_call_into_the_pool_is_a_contradiction(self) -> None:
        image = image_of(
            {0x02000000: 0xE59F0014, 0x02000004: BX_LR, 0x02000008: call(3)},
            0x20,
        )
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(result.tails, ())
        self.assertEqual(len(result.contradictions), 1)

    def test_in_body_branch_leaving_the_extent_is_an_escape(self) -> None:
        # 0x02000000 B 0x02000040, then a return at 0x02000004.
        image = image_of(
            {0x02000000: branch(0x0E), 0x02000004: BX_LR}, 0x60)
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(len(result.escapes), 1)
        escape = result.escapes[0]
        self.assertEqual((escape.name, escape.pc, escape.target),
                         ("func_test", 0x02000000, 0x02000040))

    def test_branch_into_another_extent_is_not_an_escape(self) -> None:
        image = image_of(
            {0x02000000: branch(6), 0x02000004: BX_LR, 0x02000020: BX_LR}, 0x40)
        result = audit_extents.audit(
            image, LOAD, [extent(size=0x20), extent("func_two", 0x02000020, 0x20)])
        self.assertEqual(result.escapes, ())

    def test_bl_is_a_call_not_an_escape(self) -> None:
        image = image_of({0x02000000: call(0x0E), 0x02000004: BX_LR}, 0x60)
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(result.escapes, ())
        self.assertEqual(result.indirect, 1)
        self.assertEqual(result.tails, ())

    def test_tail_end_is_the_inclusive_last_byte(self) -> None:
        # Two literal loads target 0x0200001C and 0x02000020, so the pool
        # runs to the inclusive last byte 0x02000023.
        image = image_of(
            {0x02000000: 0xE59F0014, 0x02000004: 0xE59F1014, 0x02000008: BX_LR},
            0x30,
        )
        result = audit_extents.audit(image, LOAD, [extent(size=0x30)])
        self.assertEqual(len(result.tails), 1)
        tail = result.tails[0]
        self.assertEqual((tail.tail_start, tail.tail_end), (0x0200001C, 0x02000023))
        self.assertEqual(
            tail.reason,
            "post-return literal pool 0x0200001C-0x02000023 "
            "(2 PC-relative load targets; no branch target)",
        )

    def test_adr_pool_is_a_tail_too(self) -> None:
        # `add r0, pc, #0x14` at 0x02000000 computes 0x0200001C, so that
        # word is a pool target even though no `ldr` names it.
        image = image_of({0x02000000: 0xE28F0014, 0x02000004: BX_LR}, 0x20)
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(len(result.tails), 1)
        tail = result.tails[0]
        self.assertEqual((tail.tail_start, tail.tail_end),
                         (0x0200001C, 0x0200001F))
        self.assertEqual(tail.load_targets, 1)
        self.assertEqual(
            tail.reason,
            "post-return literal pool 0x0200001C-0x0200001F "
            "(1 PC-relative load target; no branch target)",
        )

    def test_words_after_the_last_transfer_are_assumed_data(self) -> None:
        # One `ldr` reaches 0x0200001C; the other five words after the
        # return are reached by no PC-relative load, so they are assumed.
        image = image_of({0x02000000: 0xE59F0014, 0x02000004: BX_LR}, 0x20)
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(result.assumed_data, 5)
        self.assertEqual(result.manifest()["counts"]["assumed_data"], 5)

    def test_an_extent_without_a_transfer_has_no_assumed_data(self) -> None:
        image = image_of({}, 0x20)
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(result.assumed_data, 0)

    def test_plural_count_must_match_the_pool(self) -> None:
        reason = audit_extents.render_reason(
            "return", 0x0200001C, 0x02000023, 2, gen_wide_bank.TAIL_RE)
        self.assertEqual(
            reason,
            "post-return literal pool 0x0200001C-0x02000023 "
            "(2 PC-relative load targets; no branch target)",
        )
        # The count and the "no branch target" clause are both required.
        self.assertIsNone(gen_wide_bank.TAIL_RE.fullmatch(
            "post-return literal pool 0x0200001C-0x02000023 (no branch target)"))
        self.assertIsNone(gen_wide_bank.TAIL_RE.fullmatch(
            "post-return literal pool 0x0200001C-0x02000023 "
            "(2 PC-relative load targets; branch target)"))

    def test_rendered_reason_must_fit_the_generator_shape(self) -> None:
        with self.assertRaisesRegex(audit_extents.ExtentError, "not admissible"):
            audit_extents.render_reason(
                "return", 0x0200001C, 0x0200001F, 1,
                __import__("re").compile(r"^nope$"))

    def test_extent_without_control_transfer_has_no_tail(self) -> None:
        image = image_of({}, 0x20)
        result = audit_extents.audit(image, LOAD, [extent()])
        self.assertEqual(result.tails, ())
        self.assertEqual(result.escapes, ())
        self.assertEqual(result.indirect, 0)

    def test_overlapping_extents_are_refused(self) -> None:
        image = image_of({0x02000000: BX_LR}, 0x40)
        with self.assertRaisesRegex(audit_extents.ExtentError, "overlap"):
            audit_extents.audit(
                image, LOAD, [extent(size=0x20), extent("func_two", 0x02000010, 0x20)])

    def test_symbols_select_arm_functions_inside_the_image(self) -> None:
        text = (
            "func_arm kind:function(arm,size=0x20) addr:0x02000000\n"
            "func_thumb kind:function(thumb,size=0x10) addr:0x02000020\n"
            "func_out kind:function(arm,size=0x20) addr:0x0200FFF0\n"
            "data_word kind:data(word) addr:0x02000040\n"
        )
        extents = audit_extents.extents_from_symbols(text, LOAD, 0x40)
        self.assertEqual(extents, (audit_extents.Extent("func_arm", LOAD, 0x20),))

    def test_out_inside_the_repository_is_refused(self) -> None:
        image = image_of({0x02000000: BX_LR}, 0x40)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            arm9 = root / "arm9.bin"
            symbols = root / "symbols.txt"
            arm9.write_bytes(image)
            symbols.write_text(
                "func_test kind:function(arm,size=0x20) addr:0x02000000\n",
                encoding="utf-8")
            target = ROOT / "tools" / "audit-extents-test.json"
            status = audit_extents.main([
                "--arm9", str(arm9), "--symbols", str(symbols),
                "--window", "0x02000000:0x02000040", "--out", str(target),
            ])
            self.assertEqual(status, 2)
            self.assertFalse(target.exists())

    def test_expect_sha1_mismatch_is_refused(self) -> None:
        image = image_of({0x02000000: BX_LR}, 0x40)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            arm9 = root / "arm9.bin"
            symbols = root / "symbols.txt"
            out = root / "audit.json"
            arm9.write_bytes(image)
            symbols.write_text(
                "func_test kind:function(arm,size=0x20) addr:0x02000000\n",
                encoding="utf-8")
            status = audit_extents.main([
                "--arm9", str(arm9), "--symbols", str(symbols),
                "--expect-sha1", "0" * 40, "--out", str(out),
            ])
            self.assertEqual(status, 2)
            self.assertFalse(out.exists())

    def test_window_and_stdout_json(self) -> None:
        image = image_of({0x02000000: BX_LR, 0x02000020: BX_LR}, 0x40)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            arm9 = root / "arm9.bin"
            symbols = root / "symbols.txt"
            arm9.write_bytes(image)
            symbols.write_text(
                "func_one kind:function(arm,size=0x20) addr:0x02000000\n"
                "func_two kind:function(arm,size=0x20) addr:0x02000020\n",
                encoding="utf-8")
            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                status = audit_extents.main([
                    "--arm9", str(arm9), "--symbols", str(symbols),
                    "--window", "0x02000020:0x02000040",
                ])
            self.assertEqual(status, 0)
            payload = json.loads(stdout.getvalue())
            self.assertEqual(payload["counts"]["extents"], 1)
            self.assertEqual(payload["image_sha1"],
                             hashlib.sha1(image).hexdigest())
            self.assertEqual(payload["load_address"], LOAD)


    def test_validate_known_names_the_window(self) -> None:
        # The hand table is only admissible inside the window it was
        # measured in, so a comparison line cannot be quoted without it.
        image = image_of({0x02000000: BX_LR}, 0x40)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            arm9 = root / "arm9.bin"
            symbols = root / "symbols.txt"
            arm9.write_bytes(image)
            symbols.write_text(
                "func_test kind:function(arm,size=0x20) addr:0x02000000",
                encoding="utf-8")
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                status = audit_extents.main([
                    "--arm9", str(arm9), "--symbols", str(symbols),
                    "--window", "0x02000000:0x02000040", "--validate-known",
                ])
            self.assertIn(status, (0, 1))
            self.assertIn(
                "known: window=0x02000000-0x02000040 recorded=",
                stderr.getvalue(),
            )


    def test_skip_overlaps_records_the_dropped_extent(self) -> None:
        # func_test covers 0x02000000-0x0200001F; func_two starts inside it.
        image = image_of({0x02000000: BX_LR, 0x02000010: BX_LR}, 0x40)
        result = audit_extents.audit(
            image, LOAD,
            [extent(size=0x20), extent("func_two", 0x02000010, 0x20)],
            skip_overlaps=True)
        self.assertEqual([item.name for item in result.extents], ["func_test"])
        self.assertEqual(len(result.skipped), 1)
        dropped = result.skipped[0]
        self.assertEqual(
            (dropped.name, dropped.addr, dropped.size, dropped.overlapped_with),
            ("func_two", 0x02000010, 0x20, "func_test"))
        counts = result.manifest()["counts"]
        self.assertEqual((counts["extents"], counts["skipped"]), (1, 1))
        self.assertEqual(result.manifest()["skipped"][0]["overlapped_with"],
                         "func_test")

    def test_skip_overlaps_keeps_the_first_and_audits_the_rest(self) -> None:
        # func_three starts where func_test ends, so only func_two is dropped.
        image = image_of({0x02000000: BX_LR, 0x02000020: BX_LR}, 0x60)
        result = audit_extents.audit(
            image, LOAD,
            [extent(size=0x20), extent("func_two", 0x02000010, 0x20),
             extent("func_three", 0x02000020, 0x20)],
            skip_overlaps=True)
        self.assertEqual([item.name for item in result.extents],
                         ["func_test", "func_three"])
        self.assertEqual([item.name for item in result.skipped], ["func_two"])

    def test_skip_overlaps_cli_accounts_for_every_row(self) -> None:
        image = image_of({0x02000000: BX_LR, 0x02000010: BX_LR}, 0x40)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            arm9 = root / "arm9.bin"
            symbols = root / "symbols.txt"
            arm9.write_bytes(image)
            symbols.write_text(
                "func_one kind:function(arm,size=0x20) addr:0x02000000\n"
                "func_two kind:function(arm,size=0x20) addr:0x02000010\n",
                encoding="utf-8")
            stdout = io.StringIO()
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), \
                    contextlib.redirect_stderr(stderr):
                status = audit_extents.main([
                    "--arm9", str(arm9), "--symbols", str(symbols),
                    "--skip-overlaps",
                ])
            self.assertEqual(status, 0)
            payload = json.loads(stdout.getvalue())
            counts = payload["counts"]
            self.assertEqual((counts["extents"], counts["skipped"]), (1, 1))
            self.assertEqual(payload["skipped"][0]["name"], "func_two")
            self.assertIn("skipped: func_two at 0x02000010",
                          stderr.getvalue())


    def test_a_pool_that_decodes_as_branches_needs_the_referenced_mode(self) -> None:
        # 0x00 ldr r0,[pc,#0x18] -> 0x20; 0x1C bx lr; 0x20..0x2C are SHA-1
        # constants that decode as branches. The default "last" mode takes a
        # pool word as the final transfer and claims no tail; the referenced
        # mode takes the return because every word after it is load-reached.
        words = {
            0x02000000: 0xE59F0018,
            0x02000004: 0xE59F0018,
            0x02000008: 0xE59F0018,
            0x0200000C: 0xE59F0018,
            0x0200001C: BX_LR,
            0x02000020: 0x5A827999,
            0x02000024: 0x6ED9EBA1,
            0x02000028: 0x8F1BBCDC,
            0x0200002C: 0xCA62C1D6,
        }
        image = image_of(words, 0x30)
        default = audit_extents.audit(image, LOAD, [extent(size=0x30)])
        self.assertEqual(default.tails, ())
        referenced = audit_extents.audit(image, LOAD, [extent(size=0x30)],
                                        tail_mode="referenced")
        self.assertEqual(len(referenced.tails), 1)
        tail = referenced.tails[0]
        self.assertEqual((tail.tail_start, tail.tail_end),
                         (0x02000020, 0x0200002F))
        self.assertEqual(tail.load_targets, 4)
        self.assertEqual(
            tail.reason,
            "post-return literal pool 0x02000020-0x0200002F "
            "(4 PC-relative load targets; no branch target)")

    def test_an_unknown_tail_mode_is_refused(self) -> None:
        image = image_of({0x02000000: BX_LR}, 0x20)
        with self.assertRaisesRegex(audit_extents.ExtentError,
                                    "unknown tail mode"):
            audit_extents.audit(image, LOAD, [extent()], tail_mode="guess")


if __name__ == "__main__":
    unittest.main()
