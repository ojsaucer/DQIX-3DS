#!/usr/bin/env python3
"""Read Script bytecode and report its shape (never its text).

Layout from the public-domain decompilation (`Script::FileHeader`):

    0x00  u32 numInstructions
    0x04  u32 dataOffset      (start of the data section)
    0x08  u32 dataLength
    0x0C  u32 maybeNumStrings
    0x10  instructions, then the data section

Each instruction: u16 opcode, u8 numParams, then 2 bits of parameter type per
parameter (padded to 4 bytes), then 4 bytes per parameter. Type 0 is a string
whose value is an offset into the data section; 1 is int, 2 is float.

The reader validates that the instruction walk ends exactly at dataOffset, that
every string offset lands inside the section on a NUL terminator, and reports
counts, opcodes and reference totals. It never prints or decodes any string.

    python3 tools/dqixscript.py --dir extracted/data/scenario
    python3 tools/dqixscript.py --rom dump.nds --only data/scenario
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

TYPE_NAMES = {0: "string", 1: "int", 2: "float"}
MAX_INSTRUCTIONS = 200000


class ScriptError(ValueError):
    pass


@dataclass
class Script:
    path: str
    instructions: int = 0
    opcodes: Counter = field(default_factory=Counter)
    params: Counter = field(default_factory=Counter)
    string_refs: int = 0
    data_bytes: int = 0


def _u32(data, pos: int) -> int:
    if pos + 4 > len(data):
        raise ScriptError("truncated u32")
    return struct.unpack_from("<I", data, pos)[0]


def _u16(data, pos: int) -> int:
    if pos + 2 > len(data):
        raise ScriptError("truncated u16")
    return struct.unpack_from("<H", data, pos)[0]


def _align4(value: int) -> int:
    return (value + 3) & ~3


def _instruction_size(data, pos: int) -> int:
    opcode = _u16(data, pos)
    count = data[pos + 2]
    type_bytes = (2 * count + 7) // 8
    return _align4(3 + type_bytes) + 4 * count, opcode, count


def parse(data: bytes, path: str = "") -> Script:
    if len(data) < 0x10:
        raise ScriptError("file is too small for a script header")
    count = _u32(data, 0)
    data_offset = _u32(data, 4)
    data_length = _u32(data, 8)
    if count > MAX_INSTRUCTIONS:
        raise ScriptError(f"implausible instruction count {count}")
    if data_offset + data_length > len(data):
        raise ScriptError("data section extends past the end of the file")

    script = Script(path=path, data_bytes=data_length)
    data_section = data[data_offset:data_offset + data_length]
    pos = 0x10
    for index in range(count):
        try:
            size, opcode, param_count = _instruction_size(data, pos)
        except IndexError:
            raise ScriptError(f"instruction {index} runs past the end") from None
        if pos + size > data_offset:
            raise ScriptError(f"instruction {index} overlaps the data section")
        script.opcodes[opcode] += 1
        types_at = pos + 3
        for slot in range(param_count):
            byte = data[types_at + slot // 4]
            kind = (byte >> (2 * (slot % 4))) & 3
            name = TYPE_NAMES.get(kind)
            if name is None:
                raise ScriptError(f"instruction {index} has parameter type {kind}")
            script.params[name] += 1
            if kind == 0:
                value = _u32(data, pos + _align4(3 + (2 * param_count + 7) // 8) + 4 * slot)
                if value >= data_length:
                    raise ScriptError(
                        f"instruction {index} string offset 0x{value:x} "
                        f"is outside the data section"
                    )
                if data_section.find(b"\x00", value) < 0:
                    raise ScriptError(
                        f"instruction {index} string at 0x{value:x} is not terminated"
                    )
                script.string_refs += 1
        pos += size

    if pos != data_offset:
        raise ScriptError(
            f"instructions end at 0x{pos:x}, data section starts at 0x{data_offset:x}"
        )
    script.instructions = count
    return script


def summarize(scripts: list[Script], failures: list[str]) -> dict:
    opcodes = Counter()
    params = Counter()
    string_offsets: set[tuple[str, int]] = set()
    per_script = sorted(script.instructions for script in scripts)
    for script in scripts:
        opcodes.update(script.opcodes)
        params.update(script.params)
    return {
        "scripts": len(scripts),
        "failed": len(failures),
        "instructions": sum(per_script),
        "per_script": {
            "min": per_script[0] if per_script else 0,
            "median": int(statistics.median(per_script)) if per_script else 0,
            "max": per_script[-1] if per_script else 0,
        },
        "opcodes": {"distinct": len(opcodes), "top": opcodes.most_common(8)},
        "params": {
            "total": sum(params.values()),
            **{name: params.get(name, 0) for name in TYPE_NAMES.values()},
        },
        "string_refs": params.get("string", 0),
        "data_bytes": sum(script.data_bytes for script in scripts),
        "failures": failures,
    }


def format_summary(report: dict) -> str:
    per = report["per_script"]
    opcodes = "  ".join(f"0x{opcode:04x} x{count}" for opcode, count in report["opcodes"]["top"]) or "none"
    params = report["params"]
    lines = [
        f"scripts      {report['scripts']} ({report['failed']} failed)",
        f"instructions {report['instructions']}",
        f"per script   min {per['min']}  median {per['median']}  max {per['max']}",
        f"opcodes      distinct {report['opcodes']['distinct']}  {opcodes}",
        f"params       {params['total']}  "
        f"string {params['string']}  int {params['int']}  float {params['float']}",
        f"string refs  {report['string_refs']}",
        f"data bytes   {report['data_bytes']} (0x{report['data_bytes']:x})",
    ]
    if report["failures"]:
        lines.append("failures     " + "; ".join(report["failures"][:3]))
    return "\n".join(lines)


def _from_rom(path: Path, prefixes: list[str]) -> tuple[list[Script], list[str]]:
    wanted = [prefix.replace("\\", "/").strip("/") for prefix in prefixes]
    scripts, failures = [], []
    with path.open("rb") as handle, mmap.mmap(handle.fileno(), 0, access=mmap.ACCESS_READ) as rom:
        info = parse_rom(rom)
        inventory = dqixfs.inventory(rom, info)

        def selected(entry: dqixfs.FileEntry) -> bool:
            if not wanted:
                return True
            return any(entry.path == p or entry.path.startswith(p + "/") for p in wanted)

        for entry in sorted((f for f in inventory.files if selected(f)), key=lambda f: f.path):
            if entry.path.endswith(".nat"):
                continue
            try:
                scripts.append(
                    parse(rom[entry.start:entry.start + entry.size], entry.path)
                )
            except ScriptError as exc:
                failures.append(f"{entry.path}: {exc}")
    return scripts, failures


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", help="Script files")
    parser.add_argument("--dir", type=Path, help="directory to scan")
    parser.add_argument("--rom", help="ROM path; use with --only")
    parser.add_argument("--only", action="append", default=[], help="ROM path prefix")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    scripts: list[Script] = []
    failures: list[str] = []
    try:
        if args.rom:
            scripts, failures = _from_rom(Path(args.rom), args.only)
        paths = [Path(name) for name in args.files]
        if args.dir is not None:
            if not args.dir.is_dir():
                print(f"error: {args.dir} is not a directory", file=sys.stderr)
                return 2
            paths.extend(sorted(p for p in args.dir.rglob("*") if p.is_file() and p.suffix != ".nat"))
        for file_path in paths:
            try:
                scripts.append(parse(file_path.read_bytes(), str(file_path)))
            except (ScriptError, OSError) as exc:
                failures.append(f"{file_path.name}: {exc}")
    except (RomError, dqixfs.FsError, OSError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if not scripts and not failures:
        print("error: no script files found", file=sys.stderr)
        return 2

    report = summarize(scripts, failures)
    if args.json:
        report["files"] = [vars(script) for script in scripts]
        print(json.dumps(report, indent=2, default=str))
    else:
        print(format_summary(report))
    return 0 if not failures else 1


if __name__ == "__main__":
    raise SystemExit(main())
