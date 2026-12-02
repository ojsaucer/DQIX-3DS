#!/usr/bin/env python3
"""Test SB2 record-boundary models (CTR-035).

Records are the 33 entry points plus the 140 table targets (173 records, 173
per-file distinct starts; the entry point coincides with a table target in 32
of 33 files). Two models are implemented and selected with --model:

`inline` - REJECTED, kept as the record. Each record's span runs to the next
distinct record start (or EOF), and the hypothesis is that one uniform inline
header H plus a length or count-times-entry-size field predicts every span.
The best candidate covers 2/173.

`rescan` - the model tested next. It does not read any length field. Instead it
predicts that the next record start is the first 4-byte-aligned offset after
the current one whose fourteen-word prefix satisfies the record fingerprint:
word 0 == (offset - data_offset) + 56, word 1 == 0, words 3..13 == 0. Word 2 is
a small class value and is left free. A record therefore ends where the next
fingerprint begins (or at EOF), and the model is falsified by a fingerprint
inside a record body (false positive) or by a record start that fails it
(false negative).

Prefix word 0 is a data-region-relative pointer to the first byte after the
14-word prefix, so its expected value is (record_start - data_offset) + 56.
That reduces to 56 only for records at the data base.

The inline search covers full-word and halfword length/count fields, because a
rejection based on full words alone would not falsify a 16-bit field.

Output is aggregate only (counts, coverage, verdict). It never prints payload
bytes, table ids or per-record offsets.

    python3 tools/dqixsb2_records.py --dir extracted/data/scenario
    python3 tools/dqixsb2_records.py --dir extracted/data/scenario --model rescan
    python3 tools/dqixsb2_records.py --dir extracted/data/scenario --json

Exit codes: 0 selected model supported, 1 selected model rejected,
2 structural error.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from dqixsb2 import Sb2Archive, Sb2Error, parse  # noqa: E402

PREFIX_WORDS = 14
PREFIX_BYTES = PREFIX_WORDS * 4
SUB_WORDS = 8
MIN_SPAN = 92

MODELS = ("inline", "rescan")

ENTRY_SIZES = (1, 2, 4, 8, 12, 16)
# (bits, shift) of the length/count field inside a subheader word.
FIELD_KINDS = ((32, 0), (16, 0), (16, 16))


@dataclass(frozen=True)
class Record:
    """One record: its span and only the header words, never the payload."""

    span: int
    data_rel: int
    words: tuple[int, ...]
    sub: tuple[int | None, ...]


@dataclass(frozen=True)
class Model:
    header_bytes: int
    word_index: int  # -1 means "no length field; the span is the header"
    bits: int
    shift: int
    entry_size: int | None
    covered: int


def _u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def collect(data: bytes, archive: Sb2Archive) -> list[Record]:
    """Build the record list without retaining any payload byte."""
    starts = [archive.entry_offset] + [entry.offset for entry in archive.entries]
    distinct = sorted(set(starts))
    following = {
        start: (distinct[i + 1] if i + 1 < len(distinct) else len(data))
        for i, start in enumerate(distinct)
    }

    records: list[Record] = []
    for start in starts:
        end = following[start]
        span = end - start
        if start + PREFIX_BYTES > end:
            raise Sb2Error(f"record at end of data truncated below prefix: {span}")
        words = tuple(_u32(data, start + 4 * i) for i in range(PREFIX_WORDS))
        sub: list[int | None] = []
        for k in range(SUB_WORDS):
            offset = start + PREFIX_BYTES + 4 * k
            sub.append(_u32(data, offset) if offset + 4 <= end else None)
        records.append(
            Record(
                span=span,
                data_rel=start - archive.data_offset,
                words=words,
                sub=tuple(sub),
            )
        )
    return records


def prefix_failures(records: list[Record]) -> int:
    """Count records violating the 14-word prefix invariants.

    word 0 = data-relative pointer to the prefix end; word 1 = 0; words 3..13
    = 0. Word 2 is the small class value and is not constrained here.
    """
    failures = 0
    for record in records:
        words = record.words
        if words[0] != record.data_rel + PREFIX_BYTES:
            failures += 1
        elif words[1] != 0:
            failures += 1
        elif any(words[3:]):
            failures += 1
    return failures


def fingerprint(data: bytes, offset: int, data_offset: int) -> bool:
    """True when a valid fourteen-word record prefix starts at `offset`.

    The fingerprint is entirely local to the candidate: word 0 must equal
    `(offset - data_offset) + 56`, word 1 must be zero and words 3..13 must be
    zero. Word 2 is the small class value and is deliberately unconstrained.
    Both components are load-bearing on real data; see SB2_PROBE.md.
    """
    if offset < data_offset or offset + PREFIX_BYTES > len(data):
        return False
    if _u32(data, offset) != (offset - data_offset) + PREFIX_BYTES:
        return False
    if _u32(data, offset + 4) != 0:
        return False
    return not any(_u32(data, offset + 4 * i) for i in range(3, PREFIX_WORDS))


def scan_starts(data: bytes, archive: Sb2Archive) -> list[int]:
    """Every 4-byte-aligned offset in the data region with a record prefix."""
    return [
        offset
        for offset in range(archive.data_offset,
                            len(data) - PREFIX_BYTES + 1, 4)
        if fingerprint(data, offset, archive.data_offset)
    ]


def _median(values: list[int]) -> int:
    ordered = sorted(values)
    return ordered[len(ordered) // 2] if ordered else 0


def rescan(pairs: list[tuple[Sb2Archive, bytes]],
           failures: list[str]) -> dict:
    """Test the prefix-rescan boundary model on already parsed archives.

    Records are the declared starts (entry point plus table targets). The model
    predicts each record's end as the next fingerprint in the same data region,
    or EOF when there is none, and is accepted only when every declared start
    is a fingerprint, no fingerprint lies outside the declared set, every
    successor prediction lands on the declared next start, and the last record
    has no fingerprint after it.
    """
    records = 0
    table_records = 0
    entry_records = 0
    chain_starts = 0
    matches = 0
    data_bytes = 0
    matched = 0
    missing = 0
    false_positives = 0
    successor_predictions = 0
    successor_exact = 0
    last_predictions = 0
    last_exact = 0
    spans: list[int] = []
    aligned = 0
    tail16 = 0
    counterexamples: list[str] = []

    for archive, data in pairs:
        data_bytes += len(data) - archive.data_offset
        table_records += archive.table_count
        entry_records += 1
        declared = sorted({archive.entry_offset}
                          | {entry.offset for entry in archive.entries})
        found = scan_starts(data, archive)
        declared_set = set(declared)
        found_set = set(found)

        records += archive.table_count + 1
        chain_starts += len(declared)
        matches += len(found)
        matched += len(declared_set & found_set)
        missing += len(declared_set - found_set)
        outside = found_set - declared_set
        false_positives += len(outside)
        if missing and len(counterexamples) < 5:
            counterexamples.append("missing start in a declared record")
        if outside and len(counterexamples) < 5:
            counterexamples.append("fingerprint outside the declared record set")

        for index, start in enumerate(declared):
            following = next((o for o in found if o > start), None)
            end = following if following is not None else len(data)
            span = end - start
            spans.append(span)
            if span % 4 == 0:
                aligned += 1
            if span >= 16 and data[end - 16:end] == b"\x00" * 16:
                tail16 += 1
            if index + 1 < len(declared):
                successor_predictions += 1
                if following == declared[index + 1]:
                    successor_exact += 1
                elif len(counterexamples) < 5:
                    counterexamples.append("successor boundary mismatch")
            else:
                last_predictions += 1
                if following is None:
                    last_exact += 1
                elif len(counterexamples) < 5:
                    counterexamples.append("fingerprint after the last record")

    if not pairs:
        raise Sb2Error("no records found")

    accepted = (
        records > 0
        and missing == 0
        and false_positives == 0
        and successor_exact == successor_predictions
        and last_exact == last_predictions
    )

    return {
        "model": "rescan",
        "files": len(pairs) + len(failures),
        "parsed": len(pairs),
        "failed": len(failures),
        "records": records,
        "table_records": table_records,
        "entry_records": entry_records,
        "chain_starts": chain_starts,
        "data_bytes": data_bytes,
        "fingerprint_matches": matches,
        "matched_starts": matched,
        "missing_starts": missing,
        "false_positives": false_positives,
        "successor_predictions": successor_predictions,
        "successor_exact": successor_exact,
        "last_predictions": last_predictions,
        "last_exact": last_exact,
        "span_min": min(spans),
        "span_median": _median(spans),
        "span_max": max(spans),
        "span_aligned": aligned,
        "tail16_zero": tail16,
        "counterexamples": counterexamples,
        "accepted": accepted,
        "failures": failures,
    }


def format_rescan_report(report: dict) -> str:
    starts = report["chain_starts"]
    lines = [
        "model        rescan (fourteen-word prefix)",
        f"files        {report['files']} ({report['failed']} failed)",
        f"records      {report['records']} "
        f"({report['table_records']} table, {report['entry_records']} entry; "
        f"{starts} per-file distinct starts)",
        f"prefix       {report['matched_starts']}/{starts} declared starts "
        f"satisfy the fingerprint; {report['missing_starts']} missing",
        f"scan         {report['fingerprint_matches']} matches in "
        f"{report['data_bytes']} data bytes; {report['false_positives']} outside "
        f"the declared set",
        f"boundary     {report['successor_exact']}/"
        f"{report['successor_predictions']} successor predictions exact; "
        f"{report['last_exact']}/{report['last_predictions']} last-record exact",
        f"span         min {report['span_min']}  median {report['span_median']}"
        f"  max {report['span_max']} "
        f"({report['span_aligned']}/{starts} 4-aligned)",
        f"tail         {report['tail16_zero']}/{starts} records end with 16 "
        "zero bytes",
        "verdict      "
        + (
            "SUPPORTED - prefix rescan predicts every record boundary"
            if report["accepted"]
            else "REJECTED - prefix rescan does not predict every boundary"
        ),
    ]
    if report["counterexamples"]:
        lines.append("counterexamples:")
        lines.extend(f"  {message}" for message in report["counterexamples"])
    if report["failures"]:
        lines.append("failures:")
        lines.extend(f"  {message}" for message in report["failures"])
    return "\n".join(lines)


def _field(model: Model, record: Record) -> int | None:
    if model.word_index < 0:
        return None
    value = record.sub[model.word_index]
    if value is None:
        return None
    if model.bits == 32:
        return value
    return (value >> model.shift) & 0xFFFF


def scan_models(records: list[Record]) -> list[Model]:
    """Search the inline-subheader window only: prefix plus up to 8 words."""
    models: list[Model] = []
    max_header = PREFIX_BYTES + 4 * SUB_WORDS
    for header_bytes in range(PREFIX_BYTES, max_header + 1, 4):
        fixed = sum(1 for r in records if r.span == header_bytes)
        if fixed:
            models.append(Model(header_bytes, -1, 0, 0, None, fixed))
        for index in range(SUB_WORDS):
            if header_bytes < PREFIX_BYTES + 4 * (index + 1):
                continue
            for bits, shift in FIELD_KINDS:
                for entry_size in (None,) + ENTRY_SIZES:
                    model = Model(header_bytes, index, bits, shift, entry_size, 0)
                    covered = 0
                    for record in records:
                        value = _field(model, record)
                        if value is None:
                            continue
                        length = value if entry_size is None else value * entry_size
                        if record.span == header_bytes + length:
                            covered += 1
                    if covered:
                        models.append(
                            Model(header_bytes, index, bits, shift, entry_size,
                                  covered)
                        )
    models.sort(key=lambda m: (-m.covered, m.header_bytes, m.word_index,
                               m.entry_size or 0))
    return models


def _describe(model: Model) -> str:
    if model.word_index < 0:
        return "fixed size"
    field = "word" if model.bits == 32 else ("low16" if model.shift == 0 else "high16")
    suffix = "" if model.entry_size is None else f" x {model.entry_size}"
    return f"word[{model.word_index}].{field}{suffix}"


def analyze(pairs: list[tuple[Sb2Archive, bytes]], failures: list[str]) -> dict:
    records: list[Record] = []
    table_records = 0
    entry_records = 0
    starts: list[int] = []
    for archive, data in pairs:
        records.extend(collect(data, archive))
        table_records += archive.table_count
        entry_records += 1
        starts.append(archive.entry_offset)
        starts.extend(entry.offset for entry in archive.entries)

    if not records:
        raise Sb2Error("no records found")

    prefix_bad = prefix_failures(records)
    models = scan_models(records)
    total = len(records)
    full = [m for m in models if m.covered == total]

    return {
        "files": len(pairs) + len(failures),
        "parsed": len(pairs),
        "failed": len(failures),
        "records": total,
        "table_records": table_records,
        "entry_records": entry_records,
        "distinct_starts": len(set(starts)),
        "min_span": min(record.span for record in records),
        "max_span": max(record.span for record in records),
        "prefix_failures": prefix_bad,
        "sub_available": sum(
            1 for record in records if all(v is not None for v in record.sub)
        ),
        "sub_zero_counts": [
            sum(1 for r in records if r.sub[k] == 0) for k in range(SUB_WORDS)
        ],
        "sub_distinct_values": [
            len({r.sub[k] for r in records if r.sub[k] is not None})
            for k in range(SUB_WORDS)
        ],
        "models": [
            {
                "header_bytes": m.header_bytes,
                "word_index": m.word_index,
                "bits": m.bits,
                "shift": m.shift,
                "entry_size": m.entry_size,
                "covered": m.covered,
            }
            for m in models[:5]
        ],
        "full_models": len(full),
        "accepted": prefix_bad == 0 and bool(full),
        "failures": failures,
    }


def format_report(report: dict) -> str:
    total = report["records"]
    lines = [
        f"files        {report['files']} ({report['failed']} failed)",
        f"records      {total} "
        f"({report['table_records']} table, {report['entry_records']} entry; "
        f"{report['distinct_starts']} distinct starts)",
        f"span         min {report['min_span']}  max {report['max_span']} bytes",
        f"prefix       {total - report['prefix_failures']}/{total} satisfy "
        f"14-word invariants",
        f"subheader    {report['sub_available']}/{total} have all 8 words inline",
        f"sub zeros    {report['sub_zero_counts']}",
        f"sub distinct {report['sub_distinct_values']}",
    ]
    if report["models"]:
        best = report["models"][0]
        index = best["word_index"]
        if index < 0:
            field = "fixed size"
        else:
            part = "word" if best["bits"] == 32 else (
                "low16" if best["shift"] == 0 else "high16"
            )
            suffix = "" if best["entry_size"] is None else f" x {best['entry_size']}"
            field = f"word[{index}].{part}{suffix}"
        lines.append(
            f"best model   H={best['header_bytes']} {field} covers "
            f"{best['covered']}/{total}"
        )
    else:
        lines.append("best model   none predicts any span")
    lines.append(
        "verdict      "
        + (
            "SUPPORTED - one uniform inline-subheader model covers every record"
            if report["accepted"]
            else "REJECTED - no uniform inline-subheader model covers every record"
        )
    )
    if report["failures"]:
        lines.append("failures:")
        lines.extend(f"  {message}" for message in report["failures"])
    return "\n".join(lines)


def scan_dir(root: Path) -> tuple[list[tuple[Sb2Archive, bytes]], list[str]]:
    if not root.is_dir():
        raise Sb2Error(f"{root} is not a directory")
    pairs: list[tuple[Sb2Archive, bytes]] = []
    failures: list[str] = []
    paths = sorted(root.rglob("*.stb"))
    if not paths:
        raise Sb2Error(f"no .stb files under {root}")
    for path in paths:
        try:
            data = path.read_bytes()
            pairs.append((parse(data, str(path)), data))
        except (OSError, Sb2Error) as exc:
            failures.append(f"{path}: {exc}")
    return pairs, failures


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", type=Path, required=True,
                        help="directory to scan recursively for .stb files")
    parser.add_argument("--model", choices=MODELS, default="inline",
                        help="record-boundary model to test (default: inline)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    try:
        pairs, failures = scan_dir(args.dir)
        if args.model == "rescan":
            report = rescan(pairs, failures)
            text = format_rescan_report(report)
        else:
            report = analyze(pairs, failures)
            text = format_report(report)
        print(json.dumps(report, indent=2) if args.json else text)
        return 0 if report["accepted"] else 1
    except Sb2Error as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
