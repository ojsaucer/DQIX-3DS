#!/usr/bin/env python3
"""Read NARC archives and report their shape.

NARC (Nitro Archive) is the standard DS container: a 0x10 header followed by
BTAF (file allocation), BTNF (file names) and GMIF (file data) chunks. Offsets
in BTAF are relative to the GMIF data start; the BTNF tree uses the Nitro FNT
encoding with directory ids as indices (not 0xF000-based).

Layout: GBATEK "DS Cartridge NitroROM and NitroARC File Systems"; behaviour
cross-checked with DQ9Recompiled's MIT `l5_archive`. This is an independent
Python implementation.

    python3 tools/dqixnarc.py --rom dump.nds --only data/scenario --summary
    python3 tools/dqixnarc.py --rom dump.nds --only data/scenario --list
    python3 tools/dqixnarc.py file.narc --summary

Reports counts, sizes and name coverage only; never contents.
"""
from __future__ import annotations

import argparse
import json
import mmap
import statistics
import struct
import sys
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

import dqixfs
from dqixrom import RomError, parse as parse_rom

MAGIC = b"NARC"
NAME_ALLOWED = set(range(0x20, 0x7F)) - {ord("/")}
MAX_ENTRIES = 65535
MAX_DIRS = 4096


class NarcError(ValueError):
    pass


@dataclass
class Entry:
    path: str
    offset: int
    size: int


@dataclass
class Archive:
    path: str
    entries: list[Entry] = field(default_factory=list)
    named: bool = False


def _u16(data, pos: int) -> int:
    if pos + 2 > len(data):
        raise NarcError("truncated u16")
    return struct.unpack_from("<H", data, pos)[0]


def _u32(data, pos: int) -> int:
    if pos + 4 > len(data):
        raise NarcError("truncated u32")
    return struct.unpack_from("<I", data, pos)[0]


def parse(data: bytes | memoryview, path: str = "") -> Archive:
    if len(data) < 0x10 or bytes(data[:4]) != MAGIC:
        raise NarcError("not a NARC archive")
    if _u16(data, 0x04) != 0xFFFE:
        raise NarcError("unexpected byte-order mark")
    declared = _u32(data, 0x08)
    if declared > len(data):
        raise NarcError(f"declared size 0x{declared:x} exceeds the file")

    chunks: dict[bytes, int] = {}
    pos = 0x10
    for _ in range(_u16(data, 0x0E)):
        if pos + 8 > len(data):
            raise NarcError("chunk header runs past the end")
        name = bytes(data[pos:pos + 4])
        size = _u32(data, pos + 4)
        if size < 8 or pos + size > len(data):
            raise NarcError(f"chunk {name!r} has an invalid size 0x{size:x}")
        chunks[name] = pos
        pos += size

    for required in (b"BTAF", b"BTNF", b"GMIF"):
        if required not in chunks:
            raise NarcError(f"missing {required.decode()} chunk")

    fat = chunks[b"BTAF"]
    count = _u16(data, fat + 8)
    if count == 0 or count > MAX_ENTRIES:
        raise NarcError(f"implausible file count {count}")
    fat_start = fat + 12
    if fat_start + count * 8 > len(data):
        raise NarcError("FAT runs past the end")

    fnt = chunks[b"BTNF"] + 8
    img = chunks[b"GMIF"] + 8
    entries: list[Entry] = []
    seen_dirs: set[int] = set()
    named = False

    def file_entry(file_id: int) -> Entry:
        if file_id >= count:
            raise NarcError(f"file id {file_id} has no FAT entry")
        start = _u32(data, fat_start + file_id * 8)
        end = _u32(data, fat_start + file_id * 8 + 4)
        if end < start or img + end > len(data):
            raise NarcError(f"file id {file_id} extends outside the archive")
        return Entry("", img + start, end - start)

    def walk(dir_id: int, prefix: str, depth: int = 0) -> None:
        nonlocal named
        if depth > 64:
            raise NarcError("directory tree is too deep")
        if dir_id in seen_dirs:
            raise NarcError(f"directory {dir_id} reached twice")
        seen_dirs.add(dir_id)
        if dir_id >= MAX_DIRS:
            raise NarcError(f"directory id {dir_id} is out of range")
        entry_at = fnt + dir_id * 8
        if entry_at + 8 > len(data):
            raise NarcError("directory entry runs past the end")
        subtable = _u32(data, entry_at)
        file_id = _u16(data, entry_at + 4)
        pos = fnt + subtable
        while True:
            if pos >= len(data):
                raise NarcError("unterminated directory table")
            length_byte = data[pos]
            pos += 1
            if length_byte == 0:
                break
            name_len = length_byte & 0x7F
            if name_len == 0 or pos + name_len > len(data):
                raise NarcError("invalid name length")
            raw = data[pos:pos + name_len]
            pos += name_len
            if any(byte not in NAME_ALLOWED for byte in raw):
                raise NarcError("invalid name byte")
            name = raw.decode("ascii")
            named = True
            if length_byte & 0x80:
                if pos + 2 > len(data):
                    raise NarcError("sub-directory id is truncated")
                child = _u16(data, pos)
                pos += 2
                walk(child, prefix + name + "/", depth + 1)
            else:
                entry = file_entry(file_id)
                entry.path = prefix + name
                entries.append(entry)
                file_id += 1

    walk(0, "")

    if not named:
        entries = []
        for file_id in range(count):
            entry = file_entry(file_id)
            entry.path = f"{file_id:04d}"
            entries.append(entry)
    return Archive(path=path, entries=entries, named=named)


def summarize(archives: list[Archive], failures: list[str]) -> dict:
    entries = [entry for archive in archives for entry in archive.entries]
    per_archive = sorted(len(archive.entries) for archive in archives)
    sizes = sorted(entry.size for entry in entries)
    return {
        "archives": len(archives),
        "failed": len(failures),
        "entries": len(entries),
        "per_archive": {
            "min": per_archive[0] if per_archive else 0,
            "median": int(statistics.median(per_archive)) if per_archive else 0,
            "max": per_archive[-1] if per_archive else 0,
        },
        "size": {
            "min": sizes[0] if sizes else 0,
            "median": int(statistics.median(sizes)) if sizes else 0,
            "max": sizes[-1] if sizes else 0,
        },
        "total_bytes": sum(sizes),
        "named_archives": sum(1 for archive in archives if archive.named),
        "extensions": Counter(
            entry.path.rsplit(".", 1)[-1].lower() if "." in entry.path else "(none)"
            for entry in entries
        ).most_common(8),
        "failures": failures,
    }


def format_summary(report: dict) -> str:
    per = report["per_archive"]
    size = report["size"]
    extensions = "  ".join(f".{ext} {count}" for ext, count in report["extensions"]) or "none"
    lines = [
        f"archives     {report['archives']} ({report['failed']} failed)",
        f"entries      {report['entries']}",
        f"per archive  min {per['min']}  median {per['median']}  max {per['max']}",
        f"entry size   min 0x{size['min']:x}  median 0x{size['median']:x}  max 0x{size['max']:x}",
        f"total        {report['total_bytes']} (0x{report['total_bytes']:x})",
        f"named        {report['named_archives']}/{report['archives']} archives",
        f"extensions   {extensions}",
    ]
    if report["failures"]:
        lines.append("failures     " + "; ".join(report["failures"][:3]))
    return "\n".join(lines)


def _from_rom(path: Path, prefixes: list[str]) -> tuple[list[Archive], list[str]]:
    wanted = [prefix.replace("\\", "/").strip("/") for prefix in prefixes]
    archives, failures = [], []
    with path.open("rb") as handle, mmap.mmap(handle.fileno(), 0, access=mmap.ACCESS_READ) as rom:
        info = parse_rom(rom)
        inventory = dqixfs.inventory(rom, info)

        def selected(entry: dqixfs.FileEntry) -> bool:
            if not wanted:
                return True
            return any(entry.path == p or entry.path.startswith(p + "/") for p in wanted)

        for entry in sorted((f for f in inventory.files if selected(f)), key=lambda f: f.path):
            if entry.size < 4 or bytes(rom[entry.start:entry.start + 4]) != MAGIC:
                continue
            try:
                archives.append(parse(rom[entry.start:entry.start + entry.size], entry.path))
            except NarcError as exc:
                failures.append(f"{entry.path}: {exc}")
    return archives, failures


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", help="NARC files")
    parser.add_argument("--rom", help="ROM path; use with --only")
    parser.add_argument("--only", action="append", default=[], help="ROM path prefix")
    parser.add_argument("--summary", action="store_true", help="aggregate report (default)")
    parser.add_argument("--list", action="store_true", help="print entry names (local)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    archives: list[Archive] = []
    failures: list[str] = []
    try:
        if args.rom:
            archives, failures = _from_rom(Path(args.rom), args.only)
        for name in args.files:
            file_path = Path(name)
            try:
                archives.append(parse(file_path.read_bytes(), str(file_path)))
            except (NarcError, OSError) as exc:
                failures.append(f"{file_path.name}: {exc}")
    except (RomError, dqixfs.FsError, OSError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if not archives and not failures:
        print("error: no NARC archives found", file=sys.stderr)
        return 2

    if args.list:
        for archive in archives:
            print(f"{archive.path}  ({len(archive.entries)} entries)")
            for entry in archive.entries:
                print(f"  0x{entry.size:08x}  {entry.path}")
        if failures:
            print("failed:", *failures, sep="\n  ")
        return 0 if not failures else 1

    report = summarize(archives, failures)
    print(json.dumps(report, indent=2) if args.json else format_summary(report))
    return 0 if not failures else 1


if __name__ == "__main__":
    raise SystemExit(main())
