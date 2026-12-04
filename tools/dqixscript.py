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

The instruction section is padded with 0xFF bytes up to dataOffset, which is
16-byte aligned in every file of the reference dump (0-12 padding bytes). A
string parameter may also be `0xFFFFFFFF`, meaning "no string" (75 header
scripts use it). The reader validates that the walk ends at or before
dataOffset, that the gap is shorter than 16 bytes and entirely 0xFF, that
every string offset lands inside the section on a NUL terminator, and reports
counts, opcodes, references and null references. It never prints or decodes
any string.

`--strings DIR` writes each script's referenced strings as hex JSON plus a
SHA-256 manifest. No encoding is assumed: 95 strings of the reference dump are
not valid UTF-8 (they look like Shift-JIS). The output is game text, so it is
refused inside the project tree, and its summary prints only counts and
lengths.

    python3 tools/dqixscript.py --dir extracted/data/scenario
    python3 tools/dqixscript.py --rom dump.nds --only data/scenario
    python3 tools/dqixscript.py --dir extracted/data/scenario --strings ../dqix-strings
    python3 tools/dqixscript.py --dir extracted/data/scenario --shapes

`--shapes` reports, for the two record tags `0x66` and `0x67`, each signature's
count and every parameter's numeric range or null count. It never prints a
string, so it is the reproducible form of the record shapes in
`docs/re/MESSAGE_ENTRIES.md`.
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
from dqixrom import RomError, parse as parse_rom

TYPE_NAMES = {0: "string", 1: "int", 2: "float"}
TYPE_LETTERS = {0: "s", 1: "i", 2: "f"}
NULL_STRING = 0xFFFFFFFF
MAX_INSTRUCTIONS = 200000
# The message-table record tags: a bank's `0x66` count and its `0x67` entries,
# and the shelf's `0x66` records. Only these are kept for --shapes.
RECORD_TAGS = {0x0066, 0x0067}


class ScriptError(ValueError):
    pass


@dataclass
class Script:
    path: str
    instructions: int = 0
    opcodes: Counter = field(default_factory=Counter)
    signatures: Counter = field(default_factory=Counter)
    params: Counter = field(default_factory=Counter)
    string_refs: int = 0
    null_string_refs: int = 0
    strings: list[bytes] = field(default_factory=list)
    # (opcode, signature, parameter values) for RECORD_TAGS only. String
    # parameters hold their data-section offset, null strings the sentinel.
    records: list[tuple[int, str, tuple[int, ...]]] = field(default_factory=list)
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
    seen_offsets: set[int] = set()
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
        types = []
        values = []
        for slot in range(param_count):
            byte = data[types_at + slot // 4]
            kind = (byte >> (2 * (slot % 4))) & 3
            name = TYPE_NAMES.get(kind)
            if name is None:
                raise ScriptError(f"instruction {index} has parameter type {kind}")
            types.append(TYPE_LETTERS[kind])
            script.params[name] += 1
            value = _u32(data, pos + _align4(3 + (2 * param_count + 7) // 8) + 4 * slot)
            values.append(value)
            if kind == 0:
                if value == NULL_STRING:
                    script.null_string_refs += 1
                    continue
                if value >= data_length:
                    raise ScriptError(
                        f"instruction {index} string offset 0x{value:x} "
                        f"is outside the data section"
                    )
                end = data_section.find(b"\x00", value)
                if end < 0:
                    raise ScriptError(
                        f"instruction {index} string at 0x{value:x} is not terminated"
                    )
                if value not in seen_offsets:
                    seen_offsets.add(value)
                    script.strings.append(data_section[value:end])
                script.string_refs += 1
        # Signature keys stay strings so --json can serialise them.
        signature = f"0x{opcode:04x} {''.join(types)}"
        script.signatures[signature] += 1
        if opcode in RECORD_TAGS:
            script.records.append((opcode, "".join(types), tuple(values)))
        pos += size

    if pos > data_offset:
        raise ScriptError(
            f"instructions run past the data section (0x{pos:x} > 0x{data_offset:x})"
        )
    padding = data[pos:data_offset]
    if len(padding) >= 16 or padding.count(0xFF) != len(padding):
        raise ScriptError(
            f"instructions end at 0x{pos:x}, data section starts at 0x{data_offset:x}: "
            f"{len(padding)} bytes of non-0xFF gap"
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
        "null_string_refs": sum(script.null_string_refs for script in scripts),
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
        f"string refs  {report['string_refs']}  "
        f"null {report['null_string_refs']}",
        f"data bytes   {report['data_bytes']} (0x{report['data_bytes']:x})",
    ]
    if report["failures"]:
        lines.append("failures     " + "; ".join(report["failures"][:3]))
    return "\n".join(lines)


def shapes(scripts: list[Script]) -> dict:
    """Report record shapes for RECORD_TAGS: counts and numbers only.

    String parameters are counted as set or null; their offset is never
    printed, so no payload can leak through this view.
    """
    # Keyed by tag, then by signature: a family (and its roles) is one
    # signature, so the index ranges below never mix two families.
    tags: dict[int, dict] = {}
    for script in scripts:
        for opcode, signature, values in script.records:
            tag = tags.setdefault(opcode, {"records": 0, "signatures": {}})
            tag["records"] += 1
            entry = tag["signatures"].setdefault(
                signature, {"count": 0, "ints": {}, "strings": {}}
            )
            entry["count"] += 1
            for index, (letter, value) in enumerate(zip(signature, values)):
                if letter == "i":
                    entry["ints"].setdefault(index, set()).add(value)
                elif letter == "s":
                    seen = entry["strings"].setdefault(index, [0, 0])
                    seen[0 if value == NULL_STRING else 1] += 1
    report = {"scripts": len(scripts), "tags": {}}
    for opcode, tag in sorted(tags.items()):
        signatures = {}
        for signature, entry in tag["signatures"].items():
            signatures[signature] = {
                "count": entry["count"],
                "ints": {
                    index: {"min": min(values), "max": max(values),
                            "distinct": len(values)}
                    for index, values in sorted(entry["ints"].items())
                },
                "strings": {
                    index: {"null": nulls, "set": set_}
                    for index, (nulls, set_) in sorted(
                        entry["strings"].items())
                },
            }
        report["tags"][f"0x{opcode:04x}"] = {
            "records": tag["records"],
            "signatures": signatures,
        }
    return report


def format_shapes(report: dict) -> str:
    lines = [f"scripts      {report['scripts']}", ""]
    for name, tag in sorted(report["tags"].items()):
        lines.append(f"{name} records {tag['records']}")
        for signature, entry in tag["signatures"].items():
            lines.append(f"  {signature} x{entry['count']}")
            for index, values in entry["ints"].items():
                lines.append(
                    f"    int {index}: {values['min']}..{values['max']}  "
                    f"distinct {values['distinct']}"
                )
            for index, values in entry["strings"].items():
                lines.append(
                    f"    string {index}: null {values['null']}  "
                    f"set {values['set']}"
                )
        lines.append("")
    return "\n".join(lines).rstrip()


def _relative(script_path: str, base: Path | None) -> Path:
    path = Path(script_path)
    if base is not None:
        try:
            return path.resolve().relative_to(base.resolve())
        except ValueError:
            pass
    if path.is_absolute():
        return Path(path.name)
    return path


def extract(scripts: list[Script], out_root: Path, base: Path | None = None,
            failures: list[str] | None = None,
            manifest_name: str = "manifest.json") -> dict:
    """Write each script's referenced strings as hex JSON under out_root.

    The output is game text, so it is refused inside the project tree. Bytes are
    hex because no text encoding is assumed (95 strings of the reference dump
    are not UTF-8).
    """
    out_root = out_root.resolve()
    project_root = Path(__file__).resolve().parents[1]
    if out_root == project_root or project_root in out_root.parents:
        raise ScriptError(
            "refusing to write script strings inside the project tree; "
            "choose a folder outside it"
        )
    out_root.mkdir(parents=True, exist_ok=True)
    records = []
    distinct: set[bytes] = set()
    lengths: list[int] = []
    total_refs = null_refs = string_bytes = 0
    for script in scripts:
        rel = _relative(script.path, base)
        payload = {
            "path": script.path.replace("\\", "/"),
            "strings": [raw.hex() for raw in script.strings],
            "null_refs": script.null_string_refs,
        }
        # Encode once and write bytes: Windows newline translation would make
        # the manifest hash disagree with the file on disk.
        text = (json.dumps(payload, indent=1) + "\n").encode("utf-8")
        target = (out_root / rel.parent / (rel.stem + ".json")).resolve()
        if out_root not in target.parents:
            raise ScriptError(f"refusing to write outside the output directory: {rel}")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(text)
        for raw in script.strings:
            distinct.add(raw)
            lengths.append(len(raw))
            string_bytes += len(raw)
        total_refs += script.string_refs
        null_refs += script.null_string_refs
        records.append({
            "source": script.path.replace("\\", "/"),
            "path": (rel.parent / (rel.stem + ".json")).as_posix(),
            "strings": len(script.strings),
            "refs": script.string_refs,
            "null_refs": script.null_string_refs,
            "bytes": sum(len(raw) for raw in script.strings),
            "sha256": hashlib.sha256(text).hexdigest(),
        })
    manifest = {
        "version": 1,
        "encoding": "hex",
        "scripts": len(records),
        "failed": len(failures or []),
        "refs": total_refs,
        "strings": sum(record["strings"] for record in records),
        "distinct": len(distinct),
        "null_refs": null_refs,
        "string_bytes": string_bytes,
        "length": {
            "min": min(lengths) if lengths else 0,
            "median": int(statistics.median(lengths)) if lengths else 0,
            "max": max(lengths) if lengths else 0,
        },
        "files": records,
    }
    (out_root / manifest_name).write_bytes(
        (json.dumps(manifest, indent=1) + "\n").encode("utf-8"))
    return manifest


def format_extract_summary(report: dict) -> str:
    length = report["length"]
    lines = [
        f"scripts      {report['scripts']}",

        f"strings      {report['strings']} unique per script, "
        f"{report['distinct']} distinct",
        f"refs         {report['refs']}  null {report['null_refs']}",
        f"length       min {length['min']}  median {length['median']}  "
        f"max {length['max']}",
        f"bytes        {report['string_bytes']}",
    ]
    if report["failed"]:
        lines.append(f"failed       {report['failed']} scripts skipped")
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


class LoadError(RuntimeError):
    """A directory, ROM or file list could not be read at all."""


def load_scripts(files=(), directory: Path | None = None, rom: str | None = None,
                 only=()) -> tuple[list[Script], list[str]]:
    """Parse individual files, a directory tree or a ROM subtree.

    Per-file problems are returned in the failure list; a missing directory or
    an unreadable ROM raises LoadError. `.nat` files and the extraction
    `manifest.json` are not scripts and are skipped in a directory scan.
    """
    if directory is not None and not directory.is_dir():
        raise LoadError(f"{directory} is not a directory")
    scripts: list[Script] = []
    failures: list[str] = []
    try:
        if rom:
            scripts, failures = _from_rom(Path(rom), list(only))
        paths = [Path(name) for name in files]
        if directory is not None:
            paths.extend(
                sorted(
                    p for p in directory.rglob("*")
                    if p.is_file() and p.suffix not in (".nat", ".json")
                )
            )
        for path in paths:
            try:
                scripts.append(parse(path.read_bytes(), str(path)))
            except (ScriptError, OSError) as exc:
                failures.append(f"{path.name}: {exc}")
    except (RomError, dqixfs.FsError, OSError) as exc:
        raise LoadError(str(exc)) from exc
    return scripts, failures


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", help="Script files")
    parser.add_argument("--dir", type=Path, help="directory to scan")
    parser.add_argument("--rom", help="ROM path; use with --only")
    parser.add_argument("--only", action="append", default=[], help="ROM path prefix")
    parser.add_argument("--strings", type=Path, metavar="DIR",
                        help="extract referenced strings as hex JSON (local only)")
    parser.add_argument("--shapes", action="store_true",
                        help="0x66/0x67 record shapes: counts and numbers only")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    try:
        scripts, failures = load_scripts(args.files, args.dir, args.rom, args.only)
    except LoadError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if not scripts and not failures:
        print("error: no script files found", file=sys.stderr)
        return 2

    if args.strings is not None:
        if args.json:
            print("error: --strings and --json are different outputs", file=sys.stderr)
            return 2
        try:
            manifest = extract(scripts, args.strings, args.dir, failures)
        except (ScriptError, OSError) as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        print(format_extract_summary(manifest))
        print(f"manifest     {(args.strings / 'manifest.json').resolve()}")
        return 0 if not failures else 1

    if args.shapes:
        report = shapes(scripts)
        print(json.dumps(report, indent=2) if args.json
              else format_shapes(report))
        return 0 if not failures else 1

    report = summarize(scripts, failures)
    if args.json:
        # Never expose string payloads: --json is a statistics view.
        report["files"] = [
            {key: value for key, value in vars(script).items() if key != "strings"}
            for script in scripts
        ]
        print(json.dumps(report, indent=2, default=str))
    else:
        print(format_summary(report))
    return 0 if not failures else 1


if __name__ == "__main__":
    raise SystemExit(main())
