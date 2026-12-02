#!/usr/bin/env python3
"""Inventory the NitroFS tree and overlay table of a Dragon Quest IX dump.

Reads structural metadata only: the FNT directory tree, FAT extents and the
ARM9 overlay table. It never writes file contents out of the ROM and never
prints them; the output is names, sizes and offsets.

    python3 tools/dqixfs.py dump.nds --summary
    python3 tools/dqixfs.py dump.nds --list
    python3 tools/dqixfs.py dump.nds --json

Format source: GBATEK "DS Cartridge NitroROM and NitroARC File Systems"
(FNT main table at FNT+0, 8 bytes per directory, sub-tables terminated by 00h;
FAT entries are 8-byte absolute start/end pairs; overlay entries are 32 bytes,
bit 24 of the last word marks a compressed overlay).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

from dqixrom import RomError, parse as parse_rom

MAX_DIRS = 4096
MAX_FILES = 200000
MAX_DEPTH = 64
ROOT_ID = 0xF000
NAME_ALLOWED = set(range(0x20, 0x7F)) - {ord("/")}


class FsError(ValueError):
    pass


@dataclass
class FileEntry:
    path: str
    file_id: int
    start: int
    size: int


@dataclass
class DirSummary:
    path: str
    dir_id: int
    depth: int
    files: int = 0
    size: int = 0


@dataclass
class Inventory:
    files: list[FileEntry]
    dirs: list[DirSummary]
    overlays: list[dict]
    fingerprint: str
    fat_entries: int = 0


def u16(data: bytes, offset: int) -> int:
    return struct.unpack_from("<H", data, offset)[0]


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def _region(rom: bytes, offset: int, size: int, what: str) -> None:
    if offset < 0 or size < 0 or offset + size > len(rom):
        raise FsError(f"{what} outside the ROM (offset 0x{offset:x}, size 0x{size:x})")


def inventory(rom: bytes, info: dict | None = None) -> Inventory:
    info = info or parse_rom(rom)

    fnt_off = info["fnt"]["offset"]
    fnt_size = info["fnt"]["size"]
    fat_off = info["fat"]["offset"]
    fat_size = info["fat"]["size"]
    ov_off = info["overlay9"]["offset"]
    ov_size = info["overlay9"]["size"]

    if fnt_size < 8:
        raise FsError("FNT is too small to hold a directory table")
    _region(rom, fnt_off, fnt_size, "FNT")
    _region(rom, fat_off, fat_size, "FAT")
    _region(rom, ov_off, ov_size, "overlay table")
    if fat_size % 8:
        raise FsError("FAT size is not a multiple of 8")
    if ov_size % 32:
        raise FsError("overlay table size is not a multiple of 32")

    dir_count = u16(rom, fnt_off + 6)
    if not 1 <= dir_count <= MAX_DIRS:
        raise FsError(f"implausible directory count {dir_count}")
    if 8 * dir_count > fnt_size:
        raise FsError("directory table does not fit in the FNT")

    table = [
        (u32(rom, fnt_off + i * 8), u16(rom, fnt_off + i * 8 + 4))
        for i in range(dir_count)
    ]
    fat_count = fat_size // 8

    files: list[FileEntry] = []
    dirs: list[DirSummary] = []
    seen_dirs: set[int] = set()
    seen_files: set[int] = set()
    fnt_end = fnt_off + fnt_size

    def walk(dir_id: int, path: str, depth: int) -> None:
        index = dir_id - ROOT_ID
        if not 0 <= index < dir_count:
            raise FsError(f"directory id 0x{dir_id:04x} outside the directory table")
        if dir_id in seen_dirs:
            raise FsError(f"directory 0x{dir_id:04x} reached twice")
        if depth > MAX_DEPTH:
            raise FsError("directory tree is deeper than the limit")
        seen_dirs.add(dir_id)
        sub_off, first_file = table[index]
        if sub_off >= fnt_size:
            raise FsError(f"directory 0x{dir_id:04x} sub-table outside the FNT")

        pos = fnt_off + sub_off
        file_id = first_file
        summary = DirSummary(path=path, dir_id=dir_id, depth=depth)
        dirs.append(summary)
        prefix = f"{path}/" if path else ""

        while True:
            if pos >= fnt_end:
                raise FsError(f"directory {path or '/'} is not terminated inside the FNT")
            length_byte = rom[pos]
            pos += 1
            if length_byte == 0:
                break
            name_len = length_byte & 0x7F
            if name_len == 0:
                raise FsError(f"zero-length name in {path or '/'}")
            if pos + name_len > fnt_end:
                raise FsError(f"name in {path or '/'} runs past the FNT")
            raw = rom[pos:pos + name_len]
            pos += name_len
            if any(byte not in NAME_ALLOWED for byte in raw):
                raise FsError(f"invalid name byte in {path or '/'}")
            name = raw.decode("ascii")

            if length_byte & 0x80:
                if pos + 2 > fnt_end:
                    raise FsError(f"sub-directory id in {path or '/'} is truncated")
                child = u16(rom, pos)
                pos += 2
                walk(child, prefix + name, depth + 1)
            else:
                if file_id >= fat_count:
                    raise FsError(f"file id {file_id} has no FAT entry")
                if file_id in seen_files:
                    raise FsError(f"file id {file_id} is used twice")
                seen_files.add(file_id)
                base = fat_off + file_id * 8
                start = u32(rom, base)
                end = u32(rom, base + 4)
                if not 0 <= start <= end <= len(rom):
                    raise FsError(f"file id {file_id} extends outside the ROM")
                files.append(FileEntry(prefix + name, file_id, start, end - start))
                summary.files += 1
                summary.size += end - start
                file_id += 1
                if len(files) > MAX_FILES:
                    raise FsError("file count exceeds the limit")

    walk(ROOT_ID, "", 0)

    overlays = []
    for index in range(ov_size // 32):
        base = ov_off + index * 32
        overlay_id, ram, ram_size, bss, init_start, init_end, file_id, flags = (
            struct.unpack_from("<8I", rom, base)
        )
        if file_id >= fat_count:
            raise FsError(f"overlay {index} references file id {file_id} without a FAT entry")
        stored = flags & 0x00FFFFFF
        overlays.append(
            {
                "overlay_id": overlay_id,
                "ram": ram,
                "ram_size": ram_size,
                "bss_size": bss,
                "file_id": file_id,
                "stored_size": stored,
                "compressed": bool(flags & 0x01000000),
                "static_init": [init_start, init_end],
            }
        )

    digest = hashlib.sha256()
    for entry in sorted(files, key=lambda f: f.path):
        digest.update(f"{entry.path}\t{entry.size}\t{entry.start}\n".encode())
    return Inventory(
        files=files,
        dirs=dirs,
        overlays=overlays,
        fingerprint=digest.hexdigest(),
        fat_entries=fat_count,
    )


def _coverage(files: list[FileEntry]) -> tuple[int, int]:
    """Unique bytes covered by the file extents, and bytes double-counted."""
    spans = sorted((f.start, f.start + f.size) for f in files if f.size)
    if not spans:
        return 0, 0
    union = 0
    cur_start, cur_end = spans[0]
    for start, end in spans[1:]:
        if start > cur_end:
            union += cur_end - cur_start
            cur_start, cur_end = start, end
        elif end > cur_end:
            cur_end = end
    union += cur_end - cur_start
    return union, sum(f.size for f in files) - union


def _totals(inv: Inventory) -> dict[str, tuple[int, int]]:
    totals = {d.path: [0, 0] for d in inv.dirs}
    for entry in inv.files:
        parts = entry.path.split("/")[:-1]
        for depth in range(len(parts) + 1):
            key = "/".join(parts[:depth])
            if key in totals:
                totals[key][0] += 1
                totals[key][1] += entry.size
    return {key: (value[0], value[1]) for key, value in totals.items()}


def _extensions(inv: Inventory) -> list[tuple[str, int, int]]:
    stats: dict[str, list[int]] = {}
    for entry in inv.files:
        name = entry.path.rsplit("/", 1)[-1]
        ext = name.rsplit(".", 1)[-1].lower() if "." in name else "(none)"
        bucket = stats.setdefault(ext, [0, 0])
        bucket[0] += 1
        bucket[1] += entry.size
    return sorted(((k, v[0], v[1]) for k, v in stats.items()), key=lambda item: -item[2])


def format_summary(path: Path, info: dict, inv: Inventory, max_depth: int) -> str:
    totals = _totals(inv)
    lines = [
        f"{path.name}: {info['title']!r} {info['game_code']} ({info['region']})",
        f"  sha1         {info.get('sha1', '?')}",
        f"  files        {len(inv.files)}",
        f"  directories  {len(inv.dirs)}",
        f"  named bytes  0x{sum(f.size for f in inv.files):x}",
        f"  header used  0x{info['total_used']:x} (field only, not a limit)",
    ]
    ram = sum(o["ram_size"] + o["bss_size"] for o in inv.overlays)
    compressed = sum(1 for o in inv.overlays if o["compressed"])
    lines.append(
        f"  overlays     {len(inv.overlays)} ({compressed} compressed), "
        f"ram+bss 0x{ram:x}"
    )
    unique, overlapped = _coverage(inv.files)
    max_end = max((f.start + f.size for f in inv.files), default=0)
    past_used = sum(1 for f in inv.files if f.start + f.size > info["total_used"])
    lines.append(f"  coverage     0x{unique:x} unique, 0x{overlapped:x} overlapped")
    lines.append(
        f"  fat          {inv.fat_entries} entries, "
        f"{inv.fat_entries - len(inv.files)} without a name"
    )
    lines.append(
        f"  past hdr     {past_used} files beyond 0x{info['total_used']:x}; "
        f"max end 0x{max_end:x}"
    )
    lines.append(f"  fingerprint  {inv.fingerprint}")
    lines.append("  directories:")
    for summary in sorted(inv.dirs, key=lambda d: d.path):
        if summary.depth > max_depth:
            continue
        count, size = totals.get(summary.path, (0, 0))
        label = summary.path or "/"
        lines.append(f"    {label:<38} {count:5d} files  0x{size:x}")
    deeper = [d for d in inv.dirs if d.depth > max_depth]
    if deeper:
        lines.append(f"    ... {len(deeper)} deeper directories omitted")
    lines.append("  extensions by size:")
    for ext, count, size in _extensions(inv)[:10]:
        lines.append(f"    {ext:<12} {count:5d} files  0x{size:x}")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--summary", action="store_true", help="structural summary (default)")
    mode.add_argument("--list", action="store_true", help="every path with its size")
    mode.add_argument("--json", action="store_true", help="full inventory as JSON")
    parser.add_argument("--dirs-depth", type=int, default=2,
                        help="directory depth printed by --summary (default 2)")
    args = parser.parse_args(argv)

    path = Path(args.rom)
    rom = path.read_bytes()
    try:
        info = parse_rom(rom)
        info["sha1"] = hashlib.sha1(rom).hexdigest()
        inv = inventory(rom, info)
    except (RomError, FsError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if args.list:
        for entry in sorted(inv.files, key=lambda f: f.path):
            print(f"0x{entry.size:08x}  file {entry.file_id:5d}  {entry.path}")
        return 0
    if args.json:
        print(json.dumps(
            {
                "rom": {"sha1": info["sha1"], "game_code": info["game_code"],
                        "total_used": info["total_used"]},
                "fingerprint": inv.fingerprint,
                "directories": [vars(d) for d in inv.dirs],
                "files": [vars(f) for f in inv.files],
                "overlays": inv.overlays,
            },
            indent=2,
        ))
        return 0

    print(format_summary(path, info, inv, args.dirs_depth))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
