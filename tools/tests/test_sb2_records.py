"""Synthetic tests for the SB2 record-boundary hypothesis tool.

Fixtures are built in a temporary directory; no extracted game data is used or
committed.
"""
from __future__ import annotations

import struct
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))

import dqixsb2_records as records_tool  # noqa: E402
from dqixsb2 import parse  # noqa: E402

HEADER = 0x40
TABLE_ENTRY = 8
PREFIX = 56


def build_stb(records: list[tuple[int, int]], prefix_bad_index: int | None = None,
              pointer_bad_index: int | None = None,
              extra_words: tuple[tuple[int, int, int], ...] = ()) -> bytes:
    """Build a container from (span, subheader_word0) records.

    `prefix_bad_index` breaks the reserved-zero words of one record prefix,
    `pointer_bad_index` zeroes one record's self-pointer, and `extra_words`
    writes (record index, record offset, value) after the default layout.
    """
    count = len(records)
    data_offset = HEADER + TABLE_ENTRY * count

    out = bytearray()
    out += b"SB2\x00"
    out += struct.pack("<III", data_offset, data_offset, HEADER)
    out += struct.pack("<I", count)
    out += b"\x00" * (HEADER - 0x14)
    assert len(out) == HEADER

    offsets = []
    cursor = data_offset
    for span, _ in records:
        offsets.append(cursor)
        cursor += span

    for index, offset in enumerate(offsets):
        out += struct.pack("<II", index + 1, offset)

    for index, (span, sub0) in enumerate(records):
        start = offsets[index]
        record = bytearray(span)
        # Data-region-relative pointer to the first byte after the prefix.
        struct.pack_into("<I", record, 0, (start - data_offset) + PREFIX)
        struct.pack_into("<I", record, 8, sub0)  # class word
        struct.pack_into("<I", record, PREFIX, sub0)  # subheader word 0
        if prefix_bad_index == index:
            struct.pack_into("<I", record, 20, 0xDEADBEEF)  # forbidden nonzero
        if pointer_bad_index == index:
            struct.pack_into("<I", record, 0, 0)  # breaks only the self-pointer
        for rec_index, offset, value in extra_words:
            if rec_index == index:
                struct.pack_into("<I", record, offset, value)
        out += record

    return bytes(out)


class RecordBoundaryTests(unittest.TestCase):
    def _analyze(self, payloads: list[bytes]) -> dict:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for index, payload in enumerate(payloads):
                (root / f"case{index}.stb").write_bytes(payload)
            pairs, failures = records_tool.scan_dir(root)
            self.assertEqual(failures, [])
            return records_tool.analyze(pairs, failures)

    def _models(self, payloads: list[bytes]) -> dict:
        models = {}
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for index, payload in enumerate(payloads):
                (root / f"case{index}.stb").write_bytes(payload)
            pairs, failures = records_tool.scan_dir(root)
            self.assertEqual(failures, [])
            for archive, data in pairs:
                for model in records_tool.scan_models(
                    records_tool.collect(data, archive)
                ):
                    models[(model.header_bytes, model.word_index, model.bits,
                            model.shift, model.entry_size)] = model.covered
        return models

    def test_uniform_layout_is_supported(self):
        report = self._analyze([build_stb([(128, 40), (128, 40), (128, 40)])])
        # 3 table targets + 1 entry point that duplicates the first target.
        self.assertEqual(report["records"], 4)
        self.assertEqual(report["distinct_starts"], 3)
        self.assertEqual(report["prefix_failures"], 0)
        self.assertTrue(report["accepted"])
        best = report["models"][0]
        self.assertEqual(best["header_bytes"], 88)
        self.assertEqual(best["word_index"], 0)
        self.assertEqual(best["covered"], 4)

    def test_single_mismatch_rejects_hypothesis(self):
        # Third record declares 40 but spans 144: no uniform model fits all.
        report = self._analyze([build_stb([(128, 40), (128, 40), (144, 40)])])
        self.assertFalse(report["accepted"])
        self.assertEqual(report["records"], 4)
        self.assertLess(report["models"][0]["covered"], 4)

    def test_prefix_violation_rejects_hypothesis(self):
        report = self._analyze([build_stb([(128, 40), (128, 40)],
                                          prefix_bad_index=1)])
        self.assertEqual(report["prefix_failures"], 1)
        self.assertFalse(report["accepted"])

    def test_data_relative_pointer_rule(self):
        # A record not at the data base still points at its own prefix end.
        payload = build_stb([(128, 40), (128, 40)])
        archive = parse(payload, "case")
        records = records_tool.collect(payload, archive)
        self.assertEqual(records[-1].words[0], records[-1].data_rel + PREFIX)
        self.assertNotEqual(records[-1].words[0], PREFIX)

    def test_count_times_entry_size_model(self):
        # 88 + 4 * 10 == 128 for every record.
        models = self._models([build_stb([(128, 10), (128, 10)])])
        self.assertEqual(models.get((88, 0, 32, 0, 4)), 3)

    def test_low16_length_field_model(self):
        # Same layout, but the count lives in the low half and high bits are set.
        payload = build_stb([(128, 0xABCD000A), (128, 0xABCD000A)])
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "case.stb").write_bytes(payload)
            pairs, failures = records_tool.scan_dir(root)
            self.assertEqual(failures, [])
            models = records_tool.scan_models(
                records_tool.collect(*pairs[0][::-1])
            )
            covered = {
                (m.header_bytes, m.word_index, m.bits, m.shift, m.entry_size):
                m.covered
                for m in models
            }
            self.assertEqual(covered.get((88, 0, 16, 0, 4)), 3)

    def test_format_report_has_no_payload(self):
        report = self._analyze([build_stb([(128, 40)])])
        text = records_tool.format_report(report)
        self.assertIn("records", text)
        self.assertIn("verdict", text)
        self.assertNotIn("deadbeef", text.lower())

    def test_collect_keeps_no_payload(self):
        payload = build_stb([(128, 40)])
        archive = parse(payload, "case")
        record = records_tool.collect(payload, archive)[0]
        self.assertEqual(len(record.words), records_tool.PREFIX_WORDS)
        self.assertEqual(len(record.sub), records_tool.SUB_WORDS)
        self.assertEqual(record.words[0], PREFIX)


class PrefixRescanTests(unittest.TestCase):
    """The prefix-rescan model must accept a clean chain and reject each break."""

    def _rescan(self, payloads: list[bytes]) -> dict:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for index, payload in enumerate(payloads):
                (root / f"case{index}.stb").write_bytes(payload)
            pairs, failures = records_tool.scan_dir(root)
            self.assertEqual(failures, [])
            return records_tool.rescan(pairs, failures)

    def test_rescan_accepts_consecutive_chain(self):
        report = self._rescan([build_stb([(128, 40), (128, 40), (128, 40)])])
        self.assertEqual(report["model"], "rescan")
        # Three table targets plus the entry point, which duplicates the first.
        self.assertEqual(report["records"], 4)
        self.assertEqual(report["chain_starts"], 3)
        self.assertEqual(report["matched_starts"], 3)
        self.assertEqual(report["missing_starts"], 0)
        self.assertEqual(report["false_positives"], 0)
        self.assertEqual(report["successor_exact"], 2)
        self.assertEqual(report["successor_predictions"], 2)
        self.assertEqual(report["last_exact"], 1)
        self.assertEqual(report["last_predictions"], 1)
        self.assertEqual(report["span_min"], 128)
        self.assertEqual(report["span_max"], 128)
        self.assertEqual(report["span_aligned"], 3)
        self.assertEqual(report["tail16_zero"], 3)
        self.assertTrue(report["accepted"])

    def test_rescan_rejects_fingerprint_inside_a_body(self):
        # A valid prefix 64 bytes into the first record splits it in two.
        payload = build_stb(
            [(128, 40), (128, 40)],
            extra_words=((0, 64, 64 + PREFIX),),
        )
        report = self._rescan([payload])
        self.assertFalse(report["accepted"])
        self.assertGreaterEqual(report["false_positives"], 1)
        self.assertLess(report["successor_exact"], report["successor_predictions"])

    def test_rescan_rejects_missing_prefix(self):
        report = self._rescan([build_stb([(128, 40), (128, 40)],
                                         prefix_bad_index=1)])
        self.assertFalse(report["accepted"])
        self.assertGreaterEqual(report["missing_starts"], 1)

    def test_rescan_rejects_broken_self_pointer(self):
        # Reserved words stay zero; only word 0 is wrong. The start must be lost.
        report = self._rescan([build_stb([(128, 40), (128, 40)],
                                         pointer_bad_index=1)])
        self.assertFalse(report["accepted"])
        self.assertEqual(report["missing_starts"], 1)
        self.assertEqual(report["false_positives"], 0)

    def test_rescan_ignores_zero_words_only_window(self):
        # Thirteen zero words without the self-pointer are not a record start.
        payload = build_stb(
            [(128, 40), (128, 40)],
            extra_words=((0, 64, 0xDEADBEEF),),
        )
        report = self._rescan([payload])
        self.assertEqual(report["false_positives"], 0)
        self.assertTrue(report["accepted"])

    def test_rescan_report_has_no_payload(self):
        report = self._rescan([build_stb([(128, 40)])])
        text = records_tool.format_rescan_report(report)
        self.assertIn("rescan", text)
        self.assertIn("verdict", text)
        self.assertNotIn("deadbeef", text.lower())


if __name__ == "__main__":
    unittest.main()
