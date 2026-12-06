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

import callback_tables  # noqa: E402

LOAD = 0x02000000


def image_of(words: dict[int, int], size: int = 0x80) -> bytes:
    image = bytearray(size)
    for address, word in words.items():
        image[address - LOAD:address - LOAD + 4] = word.to_bytes(4, "little")
    return bytes(image)


def symbols_of(*rows: tuple[str, int]) -> str:
    return "".join(
        f"{name} kind:function(arm,size=0x10) addr:0x{addr:08x}\n"
        for name, addr in rows
    )


class ScanTests(unittest.TestCase):
    def test_two_function_pointers_form_a_candidate(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40, LOAD + 0x14: LOAD + 0x44})
        starts = {LOAD + 0x40: "func_a", LOAD + 0x44: "func_b"}
        result = callback_tables.scan(data, LOAD, starts)
        self.assertEqual(result, [
            callback_tables.Candidate(LOAD + 0x10, 2, LOAD + 0x40, LOAD + 0x44),
        ])

    def test_a_single_entry_is_not_a_candidate(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40})
        starts = {LOAD + 0x40: "func_a"}
        self.assertEqual(callback_tables.scan(data, LOAD, starts), [])
        self.assertEqual(len(callback_tables.scan(data, LOAD, starts, 1)), 1)

    def test_an_out_of_image_word_breaks_a_run(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40,
                         LOAD + 0x14: 0x03000000,
                         LOAD + 0x18: LOAD + 0x44})
        starts = {LOAD + 0x40: "func_a", LOAD + 0x44: "func_b"}
        self.assertEqual(callback_tables.scan(data, LOAD, starts), [])

    def test_a_zero_word_breaks_a_run(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40,
                         LOAD + 0x14: 0,
                         LOAD + 0x18: LOAD + 0x44})
        starts = {LOAD + 0x40: "func_a", LOAD + 0x44: "func_b"}
        self.assertEqual(callback_tables.scan(data, LOAD, starts), [])

    def test_a_word_that_is_not_a_function_start_breaks_a_run(self) -> None:
        # Without the symbol map the word still qualifies; with it the middle
        # word is data, so the two neighbours are separate one-word runs.
        data = image_of({LOAD + 0x10: LOAD + 0x40,
                         LOAD + 0x14: LOAD + 0x50,
                         LOAD + 0x18: LOAD + 0x44})
        starts = {LOAD + 0x40: "func_a", LOAD + 0x44: "func_b"}
        result = callback_tables.scan(data, LOAD, starts)
        self.assertEqual(result, [])
        self.assertEqual(len(callback_tables.scan(data, LOAD, None)), 1)


class ReportTests(unittest.TestCase):
    def run_main(self, argv: list[str]) -> tuple[int, str, str]:
        stdout = io.StringIO()
        stderr = io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            status = callback_tables.main(argv)
        return status, stdout.getvalue(), stderr.getvalue()

    def test_report_without_symbols_says_its_evidence_is_weak(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40, LOAD + 0x14: LOAD + 0x44})
        with tempfile.TemporaryDirectory() as temp:
            image = Path(temp) / "arm9.bin"
            image.write_bytes(data)
            status, stdout, _ = self.run_main(
                ["--image", str(image), "--load-address", hex(LOAD)])
        self.assertEqual(status, 0)
        self.assertIn("candidate 0x02000010: 2 entries", stdout)
        self.assertIn("no symbol map", stdout)
        self.assertIn("not a call edge", stdout)

    def test_json_shape_and_region_marking(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40, LOAD + 0x14: LOAD + 0x44})
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            image = root / "arm9.bin"
            symbols = root / "symbols.txt"
            image.write_bytes(data)
            symbols.write_text(symbols_of(("func_a", LOAD + 0x40),
                                          ("func_b", LOAD + 0x44)),
                               encoding="utf-8")
            status, stdout, _ = self.run_main([
                "--image", str(image), "--load-address", hex(LOAD),
                "--symbols", str(symbols), "--json",
                "--region", f"itcm:0x{LOAD + 0x40:08x}:0x10",
            ])
        self.assertEqual(status, 0)
        payload = json.loads(stdout)
        self.assertEqual(
            set(payload),
            {"image_sha1", "load_address", "size", "symbols", "min_entries",
             "candidates", "counts", "note"},
        )
        self.assertTrue(payload["symbols"])
        self.assertEqual(payload["image_sha1"], hashlib.sha1(data).hexdigest())
        self.assertEqual(payload["counts"], {"candidates": 1, "words": 2})
        candidate = payload["candidates"][0]
        self.assertEqual(candidate["addr"], LOAD + 0x10)
        self.assertEqual(candidate["entries"], 2)
        self.assertEqual((candidate["first"], candidate["last"]),
                         (LOAD + 0x40, LOAD + 0x44))
        self.assertEqual((candidate["first_name"], candidate["last_name"]),
                         ("func_a", "func_b"))
        self.assertEqual(candidate["regions"], ["itcm"])

    def test_out_inside_the_repository_is_refused(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40, LOAD + 0x14: LOAD + 0x44})
        target = ROOT / "tools" / "callback-tables-test.json"
        with tempfile.TemporaryDirectory() as temp:
            image = Path(temp) / "arm9.bin"
            image.write_bytes(data)
            status, _, stderr = self.run_main([
                "--image", str(image), "--load-address", hex(LOAD),
                "--out", str(target),
            ])
        self.assertEqual(status, 2)
        self.assertIn("inside the repository", stderr)
        self.assertFalse(target.exists())

    def test_expect_sha1_mismatch_is_refused(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40, LOAD + 0x14: LOAD + 0x44})
        with tempfile.TemporaryDirectory() as temp:
            image = Path(temp) / "arm9.bin"
            image.write_bytes(data)
            status, _, stderr = self.run_main([
                "--image", str(image), "--load-address", hex(LOAD),
                "--expect-sha1", "0" * 40,
            ])
        self.assertEqual(status, 2)
        self.assertIn("does not match", stderr)

    def test_a_symbols_file_with_no_arm_function_is_refused(self) -> None:
        data = image_of({LOAD + 0x10: LOAD + 0x40, LOAD + 0x14: LOAD + 0x44})
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            image = root / "arm9.bin"
            symbols = root / "symbols.txt"
            image.write_bytes(data)
            symbols.write_text(
                f"ThumbFn kind:function(thumb,size=0x10) addr:0x{LOAD:08x}\n",
                encoding="utf-8",
            )
            status, _, stderr = self.run_main([
                "--image", str(image), "--load-address", hex(LOAD),
                "--symbols", str(symbols),
            ])
        self.assertEqual(status, 2)
        self.assertIn("names no ARM function start", stderr)


if __name__ == "__main__":
    unittest.main()
