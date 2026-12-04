import struct
import sys
import unittest
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import dqixopcodes  # noqa: E402
import dqixscript  # noqa: E402


class FamilyScopeTests(unittest.TestCase):
    def test_family_requires_the_exact_tag_set(self):
        cases = [
            ({0x0001}, False, "talk"),
            ({0x0001, 0x0002}, True, "talk_debug_quest"),
            ({0x0064, 0x0065, 0x0066, 0x0067}, False, "message_bank"),
            ({0x0064, 0x0065, 0x0066}, False, "message_entries"),
            ({0x0001, 0x0064}, False, "mixed"),
            ({0x0123}, False, "unknown"),
            (set(), False, "unknown"),
        ]
        for tags, two_strings, expected in cases:
            with self.subTest(tags=tags, two_strings=two_strings):
                self.assertEqual(
                    dqixopcodes._family(tags, two_strings), expected
                )

    def test_talk_debug_two_string_shape_is_not_widened(self):
        # The dbg_quest tables append a second string to tag 2. There is no
        # proven name for that slot, so the family must remain distinct while
        # the unmatched signature falls back to positional names rather than
        # borrowing the one-string talk parameters.
        name, evidence, params = dqixopcodes.describe(
            "talk_debug_quest", 0x0002, "iiiss"
        )
        self.assertEqual(name, "talk.quest_line")
        self.assertIn("Character-Dialogue", evidence)
        self.assertEqual(
            params, ("value0", "value1", "value2", "value3", "value4")
        )
        self.assertEqual(
            dqixopcodes._family({0x0001, 0x0002}, True),
            "talk_debug_quest",
        )
        self.assertEqual(
            dqixopcodes._family({0x0001, 0x0002}, False),
            "talk",
        )

    def test_066_does_not_leak_between_message_families(self):
        bank_name, _, bank_params = dqixopcodes.describe(
            "message_bank", 0x0066, "i"
        )
        self.assertEqual(bank_name, "message.count")
        self.assertEqual(bank_params, ("count",))

        entries_name, _, entries_params = dqixopcodes.describe(
            "message_entries", 0x0066, "iiiisss"
        )
        self.assertEqual(entries_name, "bookshelf.entry")
        self.assertEqual(
            entries_params,
            ("map", "bookcase", "book_type", "recipe_book",
             "text0", "text1", "text2"),
        )

    def test_067_does_not_leak_into_message_entries(self):
        name, _, params = dqixopcodes.describe(
            "message_bank", 0x0067, "iss"
        )
        self.assertEqual(name, "message.entry")
        self.assertEqual(params, ("id", "male_text", "female_text"))

        unknown_name, unknown_evidence, unknown_params = (
            dqixopcodes.describe("message_entries", 0x0067, "iss")
        )
        self.assertEqual(unknown_name, "unknown")
        self.assertEqual(unknown_evidence, "no reading")
        self.assertEqual(
            unknown_params, ("value0", "value1", "value2")
        )

    def test_metadata_evidence_is_neutral_and_scoped(self):
        name, evidence, params = dqixopcodes.describe(
            "message_bank", 0x0064, "s"
        )
        self.assertEqual(name, "metadata.field_64")
        self.assertIn("0x020f121c", evidence)
        self.assertIn("no-op", evidence)
        self.assertIn("questmsg", evidence)
        self.assertEqual(params, ("value",))

        name, evidence, params = dqixopcodes.describe(
            "message_bank", 0x0065, "s"
        )
        self.assertEqual(name, "metadata.field_65")
        self.assertIn("0x020f2308", evidence)
        self.assertIn("no-op", evidence)
        self.assertEqual(params, ("value",))

        _, entries_evidence, _ = dqixopcodes.describe(
            "message_entries", 0x0064, "s"
        )
        self.assertIn("htana", entries_evidence)
        self.assertNotIn("0x020f121c", entries_evidence)

    def test_metadata_names_do_not_claim_version_or_date(self):
        for family in ("message_bank", "message_entries"):
            for opcode in (0x0064, 0x0065):
                name, _, params = dqixopcodes.describe(family, opcode, "s")
                self.assertTrue(name.startswith("metadata.field_"))
                self.assertEqual(params, ("value",))


class SummaryScopeTests(unittest.TestCase):
    def _script(self, path, signatures):
        return dqixscript.Script(path=path, signatures=Counter(signatures))

    def test_summary_keeps_066_meaning_per_family(self):
        bank = self._script("btl_qmes_en.bin", {
            "0x0064 s": 1,
            "0x0065 s": 1,
            "0x0066 i": 1,
            "0x0067 iis": 1,
        })
        entries = self._script("htana_en.bin", {
            "0x0064 s": 1,
            "0x0065 s": 1,
            "0x0066 iiiisss": 1,
        })

        report = dqixopcodes.summarize([bank, entries], [])
        self.assertEqual(
            report["families"], {"message_bank": 1, "message_entries": 1}
        )
        rows = {
            (row["opcode"], row["family"]): row
            for row in report["opcodes"]
        }

        bank_count = rows[("0x0066", "message_bank")]
        self.assertEqual(bank_count["name"], "message.count")
        self.assertEqual(bank_count["signatures"][0]["params"], ["count"])

        entries_book = rows[("0x0066", "message_entries")]
        self.assertEqual(entries_book["name"], "bookshelf.entry")
        self.assertEqual(
            entries_book["signatures"][0]["params"][:7],
            ["map", "bookcase", "book_type", "recipe_book",
             "text0", "text1", "text2"],
        )

    def test_summary_keeps_talk_and_dbg_quest_separate(self):
        talk = self._script("talk.bin", {"0x0002 iiis": 1})
        debug = self._script("dbg.bin", {"0x0002 iiiss": 1})

        report = dqixopcodes.summarize([talk, debug], [])
        self.assertEqual(
            report["families"], {"talk": 1, "talk_debug_quest": 1}
        )
        rows = {
            (row["opcode"], row["family"]): row
            for row in report["opcodes"]
        }
        self.assertEqual(rows[("0x0002", "talk")]["name"], "talk.quest_line")
        self.assertEqual(
            rows[("0x0002", "talk_debug_quest")]["name"],
            "talk.quest_line",
        )
        self.assertNotEqual(
            rows[("0x0002", "talk")]["signatures"],
            rows[("0x0002", "talk_debug_quest")]["signatures"],
        )


class RecordShapeTests(unittest.TestCase):
    """`--shapes`: record tags keep counts and numbers, never a string."""

    @staticmethod
    def _bytes(instructions):
        """Build a synthetic script from (opcode, types, values) tuples."""
        body = bytearray()
        for opcode, types, values in instructions:
            type_bytes = (2 * len(types) + 7) // 8
            head = bytearray(struct.pack("<H", opcode))
            head.append(len(types))
            packed = 0
            for slot, kind in enumerate(types):
                packed |= kind << (2 * slot)
            head += packed.to_bytes(max(type_bytes, 1), "little")
            head += bytes((-len(head)) % 4)
            for value in values:
                head += struct.pack("<I", value & 0xFFFFFFFF)
            body += head
        data = b"payload\x00"
        data_offset = ((0x10 + len(body) + 15) // 16) * 16
        gap = data_offset - 0x10 - len(body)
        return (struct.pack("<IIII", len(instructions), data_offset,
                            len(data), 0)
                + bytes(body) + b"\xff" * gap + data)

    def _shapes(self, instructions):
        script = dqixscript.parse(self._bytes(instructions), "synthetic.bin")
        return script, dqixscript.shapes([script])

    def test_records_keep_only_the_record_tags(self):
        script = dqixscript.parse(self._bytes([
            (0x0066, [1], [5]),
            (0x0067, [1, 1, 0], [2, 7, 0]),
            (0x0001, [1], [9]),
        ]), "synthetic.bin")
        self.assertEqual(
            script.records,
            [(0x0066, "i", (5,)), (0x0067, "iis", (2, 7, 0))],
        )

    def test_shapes_report_numbers_and_null_counts(self):
        _, report = self._shapes([
            (0x0066, [1], [5]),
            (0x0067, [1, 1, 0], [2, 7, 0]),
            (0x0067, [1, 1, 0], [3, 9, 0xFFFFFFFF]),
        ])
        count = report["tags"]["0x0066"]
        self.assertEqual(count["records"], 1)
        self.assertEqual(count["signatures"]["i"]["count"], 1)
        self.assertEqual(count["signatures"]["i"]["ints"][0],
                         {"min": 5, "max": 5, "distinct": 1})
        self.assertEqual(count["signatures"]["i"]["strings"], {})

        entries = report["tags"]["0x0067"]
        self.assertEqual(entries["records"], 2)
        self.assertEqual(entries["signatures"]["iis"]["count"], 2)
        self.assertEqual(entries["signatures"]["iis"]["ints"][0],
                         {"min": 2, "max": 3, "distinct": 2})
        self.assertEqual(entries["signatures"]["iis"]["ints"][1],
                         {"min": 7, "max": 9, "distinct": 2})
        self.assertEqual(entries["signatures"]["iis"]["strings"][2],
                         {"null": 1, "set": 1})

    def test_formatted_view_never_prints_a_string(self):
        _, report = self._shapes([(0x0067, [1, 0], [2, 0])])
        text = dqixscript.format_shapes(report)
        self.assertIn("0x0067", text)
        self.assertNotIn("payload", text)


if __name__ == "__main__":
    unittest.main()
