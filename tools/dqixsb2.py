#!/usr/bin/env python3
"""Read the structural SB2 (`.stb`) container without decoding its payload.

The USA extraction has 33 `data/scenario/*.stb` files with this observed shape:

    0x00  u32  magic "SB2\\0"
    0x04  u32  entry_offset (absolute, may differ from data_offset)
    0x08  u32  data_offset = 0x40 + 8 * table_count
    0x0c  u32  header_size = 0x40
    0x10  u32  table_count
    0x14  ...  zero reserved bytes through 0x3f
    0x40  table_count * { u32 id; u32 absolute data offset }

The data region begins at data_offset and its length is a multiple of 16. This
reader validates the container and table only. It never interprets, prints or
returns payload bytes; the bytecode encoding remains unknown (CTR-035).

    python3 tools/dqixsb2.py file.stb
    python3 tools/dqixsb2.py --dir extracted/data/scenario
    python3 tools/dqixsb2.py --dir extracted/data/scenario --json
"""
from __future__ import annotations

import argparse
import json
import statistics
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

MAGIC = b"SB2\x00"
HEADER_SIZE = 0x40
TABLE_ENTRY_SIZE = 8
DATA_ALIGNMENT = 16


class Sb2Error(ValueError):
    """The container shape is invalid."""


@dataclass(frozen=True)
class Sb2Entry:
    id: int
    offset: int


@dataclass(frozen=True)
class Sb2Archive:
    path: str
    entry_offset: int
    data_offset: int
    entries: tuple[Sb2Entry, ...]
    size: int

    @property
    def data_bytes(self) -> int:
        return self.size - self.data_offset

    @property
    def table_count(self) -> int:
        return len(self.entries)


def _u32(data: bytes, offset: int, what: str) -> int:
    if offset < 0 or offset + 4 > len(data):
        raise Sb2Error(f"truncated {what} at 0x{offset:x}")
    return struct.unpack_from("<I", data, offset)[0]


def _aligned(value: int, alignment: int) -> bool:
    return value % alignment == 0


def parse(data: bytes, path: str = "") -> Sb2Archive:
    """Validate one SB2 container and return structural metadata only."""
    if len(data) < HEADER_SIZE:
        raise Sb2Error("file is smaller than the fixed 0x40 header")
    if data[0:4] != MAGIC:
        raise Sb2Error("wrong magic (expected 'SB2\\0')")

    entry_offset = _u32(data, 0x04, "entry_offset")
    data_offset = _u32(data, 0x08, "data_offset")
    header_size = _u32(data, 0x0C, "header_size")
    table_count = _u32(data, 0x10, "table_count")

    if header_size != HEADER_SIZE:
        raise Sb2Error(f"header_size is 0x{header_size:x}, expected 0x40")
    if table_count == 0:
        raise Sb2Error("table_count is zero")
    if any(data[0x14:HEADER_SIZE]):
        raise Sb2Error("reserved header bytes 0x14-0x3f are not zero")
    expected_data_offset = HEADER_SIZE + TABLE_ENTRY_SIZE * table_count
    if data_offset != expected_data_offset:
        raise Sb2Error(
            f"data_offset is 0x{data_offset:x}, expected "
            f"0x{expected_data_offset:x} for {table_count} entries"
        )
    if data_offset > len(data):
        raise Sb2Error("table/data offset extends past end of file")
    if not _aligned(len(data), 4):
        raise Sb2Error("file size is not 4-byte aligned")
    if not _aligned(entry_offset, 4):
        raise Sb2Error("entry_offset is not 4-byte aligned")
    if entry_offset < data_offset or entry_offset >= len(data):
        raise Sb2Error("entry_offset is outside the data region")
    if not _aligned(len(data) - data_offset, DATA_ALIGNMENT):
        raise Sb2Error("data region length is not a multiple of 16")

    entries: list[Sb2Entry] = []
    seen_ids: set[int] = set()
    for index in range(table_count):
        pos = HEADER_SIZE + index * TABLE_ENTRY_SIZE
        entry_id = _u32(data, pos, f"table id {index}")
        offset = _u32(data, pos + 4, f"table offset {index}")
        if entry_id in seen_ids:
            raise Sb2Error(f"duplicate table id {entry_id}")
        seen_ids.add(entry_id)
        if not _aligned(offset, 4):
            raise Sb2Error(f"table entry {index} offset is not 4-byte aligned")
        if offset < data_offset or offset >= len(data):
            raise Sb2Error(f"table entry {index} offset is outside the data region")
        entries.append(Sb2Entry(entry_id, offset))

    return Sb2Archive(
        path=path,
        entry_offset=entry_offset,
        data_offset=data_offset,
        entries=tuple(entries),
        size=len(data),
    )


def load(path: Path) -> Sb2Archive:
    try:
        data = path.read_bytes()
    except OSError as exc:
        raise Sb2Error(f"cannot read {path}: {exc}") from exc
    return parse(data, str(path))


def scan_dir(root: Path) -> tuple[list[Sb2Archive], list[str]]:
    if not root.is_dir():
        raise Sb2Error(f"{root} is not a directory")
    archives: list[Sb2Archive] = []
    failures: list[str] = []
    paths = sorted(root.rglob("*.stb"))
    if not paths:
        raise Sb2Error(f"no .stb files under {root}")
    for path in paths:
        try:
            archives.append(load(path))
        except Sb2Error as exc:
            failures.append(f"{path}: {exc}")
    return archives, failures


def summarize(archives: list[Sb2Archive], failures: list[str]) -> dict:
    table_counts = sorted(archive.table_count for archive in archives)
    return {
        "files": len(archives) + len(failures),
        "parsed": len(archives),
        "failed": len(failures),
        "entries": sum(archive.table_count for archive in archives),
        "data_bytes": sum(archive.data_bytes for archive in archives),
        "table_count": {
            "min": table_counts[0] if table_counts else 0,
            "median": int(statistics.median(table_counts)) if table_counts else 0,
            "max": table_counts[-1] if table_counts else 0,
        },
        "entry_offset_differs": sum(
            archive.entry_offset != archive.data_offset for archive in archives
        ),
        "failures": failures,
    }


def format_summary(report: dict) -> str:
    table = report["table_count"]
    lines = [
        f"files        {report['files']} ({report['failed']} failed)",
        f"entries      {report['entries']}",
        f"table_count  min {table['min']}  median {table['median']}  max {table['max']}",
        f"data bytes   {report['data_bytes']}",
        f"entry offset differs {report['entry_offset_differs']}/{report['parsed']}",
    ]
    if report["failures"]:
        lines.append("failures:")
        lines.extend(f"  {message}" for message in report["failures"])
    return "\n".join(lines)


def format_archive(archive: Sb2Archive) -> str:
    return "\n".join(
        [
            f"file         {archive.path}",
            f"header      0x{HEADER_SIZE:x}",
            f"table_count {archive.table_count}",
            f"entries     {archive.table_count}",
            f"entry_offset 0x{archive.entry_offset:x}",
            f"data_offset 0x{archive.data_offset:x}",
            f"data bytes  0x{archive.data_bytes:x}",
        ]
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("file", nargs="?", type=Path, help="one .stb file")
    source.add_argument("--dir", type=Path, help="directory to scan recursively")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    try:
        if args.dir is not None:
            archives, failures = scan_dir(args.dir)
            report = summarize(archives, failures)
            print(json.dumps(report, indent=2) if args.json else format_summary(report))
            return 1 if failures else 0
        if args.file is None:
            parser.error("provide a file or --dir")
        archive = load(args.file)
        report = summarize([archive], [])
        print(json.dumps(report, indent=2) if args.json else format_archive(archive))
        return 0
    except Sb2Error as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
