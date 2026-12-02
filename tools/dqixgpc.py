#!/usr/bin/env python3
"""Read GPC2 archives (`.gp2`) and report their shape.

GPC2 layout (see references/dqix-decomp `GPC.h`; format notes in
docs/re/ASSET_FORMATS.md):

    0x00  "GPC2"
    0x04  u16  entry count in the low 12 bits
    0x06  u16 x 5 header fields (lengths and offsets, in words)
    0x10  u32  bit 28 set: entries are stored raw (no per-entry block header)
    0x14  block: entry table, 12 bytes each (crc, offset/4, stored size)
          block: NUL-separated names
          data:  entries at base + 4 * offset

The table and name block are themselves compressed blocks. This tool reads
them, validates every entry extent, and reports counts, sizes and compression
methods. It never prints or writes entry contents.

    python3 tools/dqixgpc.py --rom dump.nds --only data/scenario --summary
    python3 tools/dqixgpc.py --rom dump.nds --only data/scenario --list
    python3 tools/dqixgpc.py file.gp2 --summary
"""
from __future__ import annotations

import argparse
import hashlib
import json
import mmap
import statistics
import struct
import sys
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path

import dqixfs
import l5compress
from dqixrom import RomError, parse as parse_rom

METHOD_NAMES = {0: "raw", 1: "lz10", 2: "huffman4", 3: "huffman8", 4: "rle"}
MAGIC = b"GPC2"
NAME_ALLOWED = set(range(0x20, 0x7F))


class GpcError(ValueError):
    pass


@dataclass
class Entry:
    name: str
    crc: int
    offset: int
    stored: int
    size: int
    method: str


@dataclass
class Archive:
    path: str
    entries: list[Entry] = field(default_factory=list)
    raw: bool = False
    data: bytes = b""
    empty: bool = False


def _u16(data, pos: int) -> int:
    if pos + 2 > len(data):
        raise GpcError("truncated u16")
    return struct.unpack_from("<H", data, pos)[0]


def _u32(data, pos: int) -> int:
    if pos + 4 > len(data):
        raise GpcError("truncated u32")
    return struct.unpack_from("<I", data, pos)[0]


def _align4(value: int) -> int:
    return (value + 3) & ~3


def parse(data: bytes | memoryview, path: str = "") -> Archive:
    if len(data) < 0x14 or bytes(data[:4]) != MAGIC:
        raise GpcError("not a GPC2 archive")
    count_bits = _u16(data, 0x04)
    count = count_bits & 0x0FFF
    if count == 0:
        # Seen in the real dump: a 0x1C-byte GPC2 whose table and name blocks are
        # empty. That is a valid empty archive, not a parse failure.
        return Archive(path=path, entries=[], raw=bool(_u32(data, 0x10) & 0x10000000),
                       data=bytes(data), empty=True)
    # Bits 12-15 are binarySearchStepCount, not flags; they are ignored here.
    if count > 2048:
        raise GpcError(f"implausible entry count {count}")

    raw = bool(_u32(data, 0x10) & 0x10000000)
    try:
        table, table_end = l5compress.decompress(data, 0x14)
        names, names_end = l5compress.decompress(data, _align4(table_end))
    except l5compress.CompressError as exc:
        raise GpcError(str(exc)) from exc
    if len(table) < count * 12:
        raise GpcError(f"entry table holds {len(table) // 12} of {count} entries")

    base = _align4(names_end)
    entries = []
    for index in range(count):
        crc, word2, word3 = struct.unpack_from("<III", table, index * 12)
        name_off = (word3 >> 24) << 8 | (word2 >> 24)
        if name_off >= len(names):
            raise GpcError(f"entry {index} name offset outside the name block")
        end = names.find(b"\x00", name_off)
        if end < 0:
            raise GpcError(f"entry {index} name is not terminated")
        raw_name = names[name_off:end]
        if not raw_name or any(byte not in NAME_ALLOWED for byte in raw_name):
            raise GpcError(f"entry {index} name is not printable ASCII")
        name = raw_name.decode("ascii")

        offset = base + 4 * (word2 & 0xFFFFFF)
        stored = word3 & 0xFFFFFF
        if offset + stored > len(data):
            raise GpcError(f"entry {name!r} extends outside the archive")

        if raw:
            method = "stored"
            size = stored
        else:
            if stored < 4:
                raise GpcError(f"entry {name!r} is too small for a block header")
            try:
                method_id, size = l5compress.block_method(data, offset)
            except l5compress.CompressError as exc:
                raise GpcError(f"entry {name!r}: {exc}") from exc
            method = METHOD_NAMES.get(method_id, f"method{method_id}")
        entries.append(Entry(name, crc, offset, stored, size, method))

    return Archive(path=path, entries=entries, raw=raw, data=bytes(data))


def verify_archive(archive: Archive) -> tuple[int, list[str]]:
    """Decode every block and check it expands to the size its entry declares."""
    if archive.raw:
        return len(archive.entries), []
    ok, problems = 0, []
    for entry in archive.entries:
        try:
            payload, _ = l5compress.decompress(archive.data, entry.offset)
        except l5compress.CompressError as exc:
            problems.append(f"{archive.path}:{entry.name}: {exc}")
            continue
        if len(payload) != entry.size:
            problems.append(
                f"{archive.path}:{entry.name}: expanded 0x{len(payload):x} "
                f"!= declared 0x{entry.size:x}"
            )
            continue
        ok += 1
    return ok, problems


def extract(archives: list[Archive], out_root: Path,
            manifest_name: str = "manifest.json") -> dict:
    """Write decoded entries under out_root/<archive stem>/<entry name>."""
    out_root = out_root.resolve()
    out_root.mkdir(parents=True, exist_ok=True)
    records = []
    for archive in archives:
        stem = Path(archive.path).stem or "archive"
        for entry in archive.entries:
            if archive.raw:
                payload = archive.data[entry.offset:entry.offset + entry.stored]
            else:
                payload, _ = l5compress.decompress(archive.data, entry.offset)
            target = (out_root / stem / entry.name).resolve()
            if out_root not in target.parents:
                raise GpcError(f"refusing to write outside the output directory: {entry.name}")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(payload)
            records.append({
                "archive": archive.path,
                "entry": entry.name,
                "method": entry.method,
                "size": len(payload),
                "sha256": hashlib.sha256(payload).hexdigest(),
            })
    manifest = {
        "archives": len(archives),
        "entries": len(records),
        "total_bytes": sum(record["size"] for record in records),
        "files": records,
    }
    (out_root / manifest_name).write_text(json.dumps(manifest, indent=1))
    return manifest


def summarize(archives: list[Archive], failures: list[str],
              verified: tuple[int, list[str]] | None = None) -> dict:
    entries = [entry for archive in archives for entry in archive.entries]
    per_archive = sorted(len(archive.entries) for archive in archives)
    methods = Counter(entry.method for entry in entries)
    sizes = sorted(entry.size for entry in entries)
    stored = sum(entry.stored for entry in entries)
    total = sum(sizes)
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
        "stored_bytes": stored,
        "decompressed_bytes": total,
        "ratio": (stored / total) if total else 0.0,
        "methods": dict(methods),
        "raw_archives": sum(1 for archive in archives if archive.raw),
        "empty_archives": sum(1 for archive in archives if archive.empty),
        "names": {
            "max_length": max((len(entry.name) for entry in entries), default=0),
            "longest": max((entry.name for entry in entries), key=len, default=""),
        },
        "failures": failures,
        "verified": None if verified is None else {
            "ok": verified[0],
            "failed": len(verified[1]),
            "problems": verified[1][:5],
        },
    }


def format_summary(report: dict) -> str:
    per = report["per_archive"]
    size = report["size"]
    methods = "  ".join(
        f"{name} {count}" for name, count in sorted(report["methods"].items())
    ) or "none"
    lines = [
        f"archives     {report['archives']} ({report['failed']} failed, "
        f"{report['empty_archives']} empty)",
        f"entries      {report['entries']}",
        f"per archive  min {per['min']}  median {per['median']}  max {per['max']}",
        f"entry size   min 0x{size['min']:x}  median 0x{size['median']:x}  max 0x{size['max']:x}",
        f"stored       {report['stored_bytes']} (0x{report['stored_bytes']:x})",
        f"expanded     {report['decompressed_bytes']} (0x{report['decompressed_bytes']:x})",
        f"stored/expanded {report['ratio']:.2f}",
        f"methods      {methods}",
        f"raw archives {report['raw_archives']}",
        f"names        max {report['names']['max_length']} chars",
    ]
    if report["verified"] is not None:
        lines.append(
            f"verified     {report['verified']['ok']} entries decoded, "
            f"{report['verified']['failed']} failed"
        )
        for problem in report["verified"]["problems"][:3]:
            lines.append(f"  {problem}")
    if report["failures"]:
        lines.append("failures     " + "; ".join(report["failures"][:3]))
    return "\n".join(lines)


def _archives_from_rom(path: Path, prefixes: list[str]) -> tuple[list[Archive], list[str]]:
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
            except GpcError as exc:
                failures.append(f"{entry.path}: {exc}")
    return archives, failures


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", help="GPC2 files")
    parser.add_argument("--rom", help="ROM path; use with --only")
    parser.add_argument("--only", action="append", default=[], help="ROM path prefix")
    parser.add_argument("--summary", action="store_true",
                        help="aggregate shape report (default)")
    parser.add_argument("--extract", type=Path,
                        help="write decoded entries under this local directory")
    parser.add_argument("--verify", action="store_true",
                        help="decode every entry and check its declared size")
    parser.add_argument("--list", action="store_true", help="print entry names (local)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    archives: list[Archive] = []
    failures: list[str] = []
    try:
        if args.rom:
            archives, failures = _archives_from_rom(Path(args.rom), args.only)
        for name in args.files:
            path = Path(name)
            try:
                archives.append(parse(path.read_bytes(), str(path)))
            except (GpcError, OSError) as exc:
                failures.append(f"{path.name}: {exc}")
    except (RomError, dqixfs.FsError, OSError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if not archives and not failures:
        print("error: no GPC2 archives found", file=sys.stderr)
        return 2

    if args.list:
        for archive in archives:
            print(f"{archive.path}  ({len(archive.entries)} entries, "
                  f"{'raw' if archive.raw else 'compressed'})")
            for entry in archive.entries:
                print(f"  0x{entry.size:08x}  {entry.method:<8} {entry.name}")
        if failures:
            print("failed:", *failures, sep="\n  ")
        return 0 if not failures else 1

    verified = None
    if args.verify:
        ok, problems = 0, []
        for archive in archives:
            archive_ok, archive_problems = verify_archive(archive)
            ok += archive_ok
            problems.extend(archive_problems)
        verified = (ok, problems)

    report = summarize(archives, failures, verified)
    print(json.dumps(report, indent=2) if args.json else format_summary(report))
    if args.extract is not None:
        try:
            manifest = extract(archives, args.extract)
        except (GpcError, l5compress.CompressError, OSError) as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        print(f"wrote {manifest['entries']} entries "
              f"({manifest['total_bytes']} bytes) to {args.extract}")
    return 0 if not failures else 1


if __name__ == "__main__":
    raise SystemExit(main())
