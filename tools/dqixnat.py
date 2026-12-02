#!/usr/bin/env python3
"""Read NAT string lists and report their shape (never their text).

Layout (from the public-domain decompilation's `StringList::NATData`):

    0x00  u32 control: entry count (bits 0-11), string-section size
          (bits 12-30), initialized flag (bit 31)
    0x04  n * 8 bytes: int16 index, 2 bytes padding, u32 string offset
          (relative to the string section)
    ...   string section: NUL-terminated strings
    length must be 4 + n*8 + string_section_size (trailing bytes reported)

This tool validates every offset and terminator, then reports counts, length
statistics and byte classes. It never prints or writes string contents.

    python3 tools/dqixnat.py --dir extracted/data/scenario
    python3 tools/dqixnat.py extracted/foo.nat --summary
"""
from __future__ import annotations

import argparse
import json
import statistics
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path

MAX_ENTRIES = 0x0FFF
MAX_STRING_SECTION = 0x7FFFF


class NatError(ValueError):
    pass


@dataclass
class Entry:
    index: int
    offset: int
    length: int


@dataclass
class Nat:
    path: str
    entries: list[Entry] = field(default_factory=list)
    string_bytes: int = 0
    initialized: bool = False
    trailing: int = 0


def _u32(data, pos: int) -> int:
    if pos + 4 > len(data):
        raise NatError("truncated u32")
    return struct.unpack_from("<I", data, pos)[0]


def parse(data: bytes, path: str = "") -> Nat:
    if len(data) < 4:
        raise NatError("file is too small for a NAT header")
    control = _u32(data, 0)
    count = control & MAX_ENTRIES
    string_size = (control >> 12) & MAX_STRING_SECTION
    initialized = bool(control >> 31)
    if count == 0:
        raise NatError("string list has no entries")

    table_end = 4 + count * 8
    expected = table_end + string_size
    if expected > len(data):
        raise NatError(
            f"declared {count} entries and 0x{string_size:x} string bytes need "
            f"0x{expected:x}, file is 0x{len(data):x}"
        )

    strings_at = table_end
    strings = data[strings_at:strings_at + string_size]
    entries = []
    for index in range(count):
        base = 4 + index * 8
        entry_index = struct.unpack_from("<h", data, base)[0]
        offset = _u32(data, base + 4)
        if offset >= string_size:
            raise NatError(f"entry {index} string offset 0x{offset:x} is outside the section")
        end = strings.find(b"\x00", offset)
        if end < 0:
            raise NatError(f"entry {index} string at 0x{offset:x} is not terminated")
        entries.append(Entry(entry_index, offset, end - offset))

    return Nat(
        path=path,
        entries=entries,
        string_bytes=string_size,
        initialized=initialized,
        trailing=len(data) - expected,
    )


def summarize(nats: list[Nat], failures: list[str]) -> dict:
    entries = [entry for nat in nats for entry in nat.entries]
    lengths = sorted(entry.length for entry in entries)
    indices = [entry.index for entry in entries]
    empty = sum(1 for entry in entries if entry.length == 0)
    return {
        "files": len(nats),
        "failed": len(failures),
        "entries": len(entries),
        "length": {
            "min": lengths[0] if lengths else 0,
            "median": int(statistics.median(lengths)) if lengths else 0,
            "max": lengths[-1] if lengths else 0,
        },
        "string_bytes": sum(nat.string_bytes for nat in nats),
        "empty_strings": empty,
        "index": {
            "min": min(indices) if indices else 0,
            "max": max(indices) if indices else 0,
            "duplicates": len(indices) - len(set(indices)),
        },
        "initialized": sum(1 for nat in nats if nat.initialized),
        "trailing_files": sum(1 for nat in nats if nat.trailing),
        "failures": failures,
    }


def format_summary(report: dict) -> str:
    length = report["length"]
    index = report["index"]
    lines = [
        f"files        {report['files']} ({report['failed']} failed)",
        f"entries      {report['entries']}",
        f"length       min {length['min']}  median {length['median']}  max {length['max']}",
        f"string bytes {report['string_bytes']} (0x{report['string_bytes']:x})",
        f"empty        {report['empty_strings']}",
        f"index        {index['min']}..{index['max']}  duplicates {index['duplicates']}",
        f"initialized  {report['initialized']}/{report['files']} files",
        f"trailing     {report['trailing_files']} files",
    ]
    if report["failures"]:
        lines.append("failures     " + "; ".join(report["failures"][:3]))
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", help="NAT files")
    parser.add_argument("--dir", type=Path, help="directory to scan for *.nat")
    parser.add_argument("--summary", action="store_true", help="aggregate report (default)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    paths = list(args.files)
    if args.dir is not None:
        if not args.dir.is_dir():
            print(f"error: {args.dir} is not a directory", file=sys.stderr)
            return 2
        paths.extend(str(path) for path in sorted(args.dir.rglob("*.nat")))
    if not paths:
        print("error: no NAT files found", file=sys.stderr)
        return 2

    nats, failures = [], []
    for name in paths:
        file_path = Path(name)
        try:
            nats.append(parse(file_path.read_bytes(), str(file_path)))
        except (NatError, OSError) as exc:
            failures.append(f"{file_path.name}: {exc}")

    if not nats and not failures:
        print("error: no NAT files found", file=sys.stderr)
        return 2

    report = summarize(nats, failures)
    if args.json:
        report["files_detail"] = [vars(nat) for nat in nats]
        print(json.dumps(report, indent=2))
    else:
        print(format_summary(report))
    return 0 if not failures else 1


if __name__ == "__main__":
    raise SystemExit(main())
