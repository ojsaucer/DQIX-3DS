#!/usr/bin/env python3
"""Structural probe for a directory of extracted files or a ROM subtree.

Reports only shape: file count, size distribution, alignment, leading/trailing
magic values, and how the first four u32 header fields relate to each file's
size. It never prints file contents beyond a 4-byte magic and never exports
data. The result is meant to be pasted into chat as a compact report.

    python3 tools/dqixprobe.py --dir extracted/data/scenario
    python3 tools/dqixprobe.py --rom dump.nds --only data/scenario
    python3 tools/dqixprobe.py --rom dump.nds --only data/scenario --json
"""
from __future__ import annotations

import argparse
import json
import mmap
import statistics
import sys
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

import dqixfs
from dqixrom import RomError, parse as parse_rom

HEAD_BYTES = 32
FIELD_OFFSETS = (0x00, 0x04, 0x08, 0x0C)
COUNT_LIKE_MAX = 10000


@dataclass
class Sample:
    name: str
    size: int
    head: bytes
    tail: bytes


def _magic_label(raw: bytes) -> str:
    """Hex plus printable ASCII, so a signature can be recognised at a glance."""
    if not raw:
        return "(empty)"
    text = "".join(chr(byte) if 0x20 <= byte <= 0x7E else "." for byte in raw)
    return f"0x{raw.hex()} '{text}'"


def _field_stats(samples: list[Sample], offset: int) -> dict:
    values = []
    for sample in samples:
        if len(sample.head) >= offset + 4:
            values.append((int.from_bytes(sample.head[offset:offset + 4], "little"), sample.size))
    if not values:
        return {"offset": offset, "present": 0}
    total = len(values)
    return {
        "offset": offset,
        "present": total,
        "zero": sum(1 for value, _ in values if value == 0),
        "within_size": sum(1 for value, size in values if 0 < value < size),
        "equal_size": sum(1 for value, size in values if value == size),
        "beyond_size": sum(1 for value, size in values if value > size),
        "aligned4": sum(1 for value, _ in values if value and value % 4 == 0),
        "count_like": sum(1 for value, _ in values if 1 <= value <= COUNT_LIKE_MAX),
        "max": max(value for value, _ in values),
    }


def summarize(samples: list[Sample]) -> dict:
    sizes = sorted(sample.size for sample in samples)
    magics = Counter(sample.head[:4] for sample in samples)
    trailers = Counter(sample.tail[-4:] for sample in samples)
    extensions = Counter(
        sample.name.rsplit("/", 1)[-1].rsplit(".", 1)[-1].lower()
        if "." in sample.name.rsplit("/", 1)[-1]
        else "(none)"
        for sample in samples
    )
    return {
        "files": len(samples),
        "bytes": sum(sizes),
        "size": {
            "min": sizes[0],
            "median": int(statistics.median(sizes)),
            "max": sizes[-1],
            "aligned4": sum(1 for size in sizes if size % 4 == 0),
            "aligned16": sum(1 for size in sizes if size % 16 == 0),
        },
        "magic": [
            {"value": _magic_label(raw), "count": count}
            for raw, count in magics.most_common(6)
        ],
        "trailer": [
            {"value": _magic_label(raw), "count": count}
            for raw, count in trailers.most_common(4)
        ],
        "fields": [_field_stats(samples, offset) for offset in FIELD_OFFSETS],
        "extensions": extensions.most_common(8),
    }


def format_report(report: dict) -> str:
    total = report["files"]
    size = report["size"]
    lines = [
        f"files        {total}",
        f"bytes        {report['bytes']} (0x{report['bytes']:x})",
        f"size         min 0x{size['min']:x}  median 0x{size['median']:x}  max 0x{size['max']:x}",
        f"alignment    4-byte {size['aligned4']}/{total}  16-byte {size['aligned16']}/{total}",
        "magic        " + "  ".join(
            f"{item['value']} x{item['count']}" for item in report["magic"]
        ),
        "trailer      " + "  ".join(
            f"{item['value']} x{item['count']}" for item in report["trailer"]
        ),
    ]
    for field in report["fields"]:
        if not field.get("present"):
            continue
        lines.append(
            f"field 0x{field['offset']:02x}    "
            f"<size {field['within_size']}/{field['present']}  "
            f"==size {field['equal_size']}  "
            f">size {field['beyond_size']}  "
            f"zero {field['zero']}  "
            f"aligned4 {field['aligned4']}  "
            f"count-like {field['count_like']}  "
            f"max 0x{field['max']:x}"
        )
    lines.append(
        "extensions   " + "  ".join(f".{ext} x{count}" for ext, count in report["extensions"])
    )
    return "\n".join(lines)


def samples_from_dir(root: Path) -> list[Sample]:
    samples = []
    for path in sorted(p for p in root.rglob("*") if p.is_file()):
        if path.name == "manifest.json":
            continue
        with path.open("rb") as handle:
            head = handle.read(HEAD_BYTES)
            handle.seek(max(0, path.stat().st_size - 4))
            tail = handle.read(4)
        samples.append(Sample(path.relative_to(root).as_posix(), path.stat().st_size, head, tail))
    return samples


def samples_from_rom(rom: mmap.mmap, info: dict, prefixes: list[str]) -> list[Sample]:
    inventory = dqixfs.inventory(rom, info)
    wanted = [p.replace("\\", "/").strip("/") for p in prefixes]

    def selected(entry: dqixfs.FileEntry) -> bool:
        if not wanted:
            return True
        return any(entry.path == p or entry.path.startswith(p + "/") for p in wanted)

    samples = []
    for entry in sorted((f for f in inventory.files if selected(f)), key=lambda f: f.path):
        end = entry.start + entry.size
        samples.append(
            Sample(
                entry.path,
                entry.size,
                rom[entry.start:min(end, entry.start + HEAD_BYTES)],
                rom[max(entry.start, end - 4):end],
            )
        )
    return samples


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--dir", type=Path, help="directory of extracted files")
    source.add_argument("--rom", help="ROM path (use with --only)")
    parser.add_argument("--only", action="append", default=[], help="ROM path prefix; repeatable")
    parser.add_argument("--ext", action="append", default=[],
                        help="only files with this extension; repeatable")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    try:
        if args.dir is not None:
            if not args.dir.is_dir():
                print(f"error: {args.dir} is not a directory", file=sys.stderr)
                return 2
            samples = samples_from_dir(args.dir)
        else:
            with Path(args.rom).open("rb") as handle, mmap.mmap(
                handle.fileno(), 0, access=mmap.ACCESS_READ
            ) as rom:
                info = parse_rom(rom)
                samples = samples_from_rom(rom, info, args.only)
    except (RomError, dqixfs.FsError, OSError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    suffixes = {ext.lower().lstrip(".") for ext in args.ext}
    if suffixes:
        samples = [sample for sample in samples
                   if sample.name.rsplit(".", 1)[-1].lower() in suffixes]

    if not samples:
        print("error: no files to probe", file=sys.stderr)
        return 2

    report = summarize(samples)
    print(json.dumps(report, indent=2) if args.json else format_report(report))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
