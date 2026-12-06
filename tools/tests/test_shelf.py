import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))

import dqixshelf  # noqa: E402


def script(records: list[tuple[str, tuple[int, ...]]],
           metadata: bool = True) -> bytes:
    """Build one synthetic shelf container from (signature, values) records.

    Every string parameter points at a NUL-terminated byte in the data
    section, so the reader's offset validation has something real to check.
    """

    data = b""
    instructions = []
    if metadata:
        instructions.append((0x64, [("i", 0)]))
        instructions.append((0x65, [("i", 0)]))
    for signature, values in records:
        params = []
        for letter, value in zip(signature, values):
            if letter == "i":
                params.append(("i", value))
            else:
                params.append(("s", len(data)))
                data += b"x\x00"
        instructions.append((0x66, params))

    body = b""
    for opcode, params in instructions:
        type_bytes = (2 * len(params) + 7) // 8
        types = bytearray(type_bytes)
        for slot, (letter, _) in enumerate(params):
            types[slot // 4] |= (1 if letter == "i" else 0) << (2 * (slot % 4))
        head = (opcode.to_bytes(2, "little") + bytes([len(params)])
                + bytes(types))
        head += b"\xFF" * ((-len(head)) % 4)
        body += head + b"".join(value.to_bytes(4, "little")
                                for _, value in params)

    count = len(instructions)
    data_offset = 0x10 + len(body)
    pad = (-data_offset) % 16
    header = (count.to_bytes(4, "little")
              + (data_offset + pad).to_bytes(4, "little")
              + len(data).to_bytes(4, "little")
              + bytes(4))
    return header + body + b"\xFF" * pad + data


def shelf_file(letter: str, language: str, records) -> tuple[str, bytes]:
    return f"htana{letter}/htana{letter}_{language}.bin", script(records)


PLAIN = ("iiiisss", (1, 0, 0, 0, 0, 0, 0))
RECIPE = ("iiiisssii", (1, 0, 1, 5, 0, 0, 0, 1, 2))


class ParseTests(unittest.TestCase):
    def test_reads_entries(self) -> None:
        name, data = shelf_file("C", "en", [PLAIN, RECIPE])
        shelf = dqixshelf.parse_shelf(data, name)
        self.assertEqual(shelf.letter, "C")
        self.assertEqual(shelf.language, "en")
        self.assertEqual(len(shelf.entries), 2)
        plain, recipe = shelf.entries
        self.assertEqual((plain.map, plain.bookcase, plain.book_type),
                         (1, 0, 0))
        self.assertEqual(plain.recipes, [])
        self.assertEqual(recipe.recipes, [1, 2])
        self.assertEqual(recipe.recipe_book, 5)
        self.assertEqual(shelf.metadata, [0x64, 0x65])

    def test_rejects_unknown_tag(self) -> None:
        name, data = shelf_file("C", "en", [PLAIN])
        data = bytearray(data)
        data[0x10:0x12] = (0x6E).to_bytes(2, "little")
        with self.assertRaisesRegex(dqixshelf.ShelfError, "unexpected tag"):
            dqixshelf.parse_shelf(bytes(data), name)

    def test_rejects_missing_metadata(self) -> None:
        name = "htanaC/htanaC_en.bin"
        with self.assertRaisesRegex(dqixshelf.ShelfError, "metadata"):
            dqixshelf.parse_shelf(script([PLAIN], metadata=False), name)

    def test_rejects_short_record(self) -> None:
        name, data = shelf_file("C", "en", [("iiiisss", (1, 0, 0, 0, 0, 0))])
        with self.assertRaisesRegex(dqixshelf.ShelfError, "signature"):
            dqixshelf.parse_shelf(data, name)

    def test_rejects_unknown_language(self) -> None:
        with self.assertRaisesRegex(dqixshelf.ShelfError, "unknown language"):
            dqixshelf.parse_shelf(script([PLAIN]),
                                  "htanaC/htanaC_jp.bin")


class SummaryTests(unittest.TestCase):
    def shelves(self, languages=("de", "en", "es", "fr", "it")):
        shelves = []
        for language in languages:
            name, data = shelf_file("C", language, [PLAIN, RECIPE])
            shelves.append(dqixshelf.parse_shelf(data, name))
        return shelves

    def test_summarizes_a_letter(self) -> None:
        report = dqixshelf.summarize(self.shelves(), [])
        entry = report["letters"]["C"]
        self.assertEqual(entry["records"], 2)
        self.assertEqual(entry["plain"], 1)
        self.assertEqual(entry["recipe"], 1)
        self.assertEqual(entry["recipes"], 2)
        self.assertEqual(entry["recipe_range"], [1, 2])
        self.assertTrue(entry["parallel"])
        self.assertEqual(report["entries"], 2)
        self.assertIn("C: 5 lang, 2 entries", dqixshelf.format_summary(report))

    def test_reports_missing_language(self) -> None:
        report = dqixshelf.summarize(
            self.shelves(("de", "en", "es", "fr")), [])
        self.assertFalse(report["letters"]["C"]["parallel"])
        self.assertEqual(report["letters"]["C"]["missing"], ["it"])

    def test_reports_non_parallel_ints(self) -> None:
        shelves = self.shelves()
        shelves[-1].entries[0].map = 9
        report = dqixshelf.summarize(shelves, [])
        self.assertFalse(report["letters"]["C"]["parallel"])

    def test_failures_are_reported(self) -> None:
        report = dqixshelf.summarize([], ["bad: no header"])
        self.assertIn("failed: bad: no header",
                      dqixshelf.format_summary(report))


if __name__ == "__main__":
    unittest.main()
