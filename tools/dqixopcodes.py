#!/usr/bin/env python3
"""Name the script tags observed in the game's tagged tables (never text).

The `.bin` files in `data/scenario` are `Script` command files: a `u16` tag, a
`u8` parameter count, 2 bits of type per parameter, then the parameters. The
same container is used for several unrelated tables, and a tag means different
things in different tables -- the public disassembler says so, and the data
shows it (tag 2 carries one string in talk files and two in `dbg_quest`).

Names below are therefore scoped to a family and carry their evidence:

- `wiki`: read from the game's own handlers in the DQIX wiki
  (Character-Dialogue, Accolades) or from the MIT disassembler contexts.
- `inferred`: the payload shape matches a documented tag, but this family was
  not read in the code.
- `unknown`: no reading; only the observed signature is reported.

Nothing here prints or decodes a string value; only type letters and counts.

    python3 tools/dqixopcodes.py --dir extracted/data/scenario
    python3 tools/dqixopcodes.py --rom dump.nds --only data/scenario --json
"""
from __future__ import annotations

import argparse
import json
import sys
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path

import dqixfs
import dqixscript
from dqixrom import RomError

TALK = {0x0001, 0x0002, 0x0004, 0x0005}
MESSAGE = {0x0064, 0x0065, 0x0066, 0x0067}


@dataclass(frozen=True)
class Tag:
    name: str
    family: str
    evidence: str
    # arity -> (expected type letters, parameter names)
    params: dict[int, tuple[str, tuple[str, ...]]] = field(default_factory=dict)


TAGS = {
    0x0001: Tag(
        "talk.substage_line", "talk",
        "wiki: Character-Dialogue tag 1 handler (USA code)",
        {
            4: ("iiis", ("stage_lo", "stage_hi", "label", "text")),
            5: ("iiiis", ("stage_lo", "stage_hi", "time", "label", "text")),
        },
    ),
    0x0002: Tag(
        "talk.quest_line", "talk",
        "wiki: Character-Dialogue tag 2 handler (USA code)",
        {
            4: ("iiis", ("quest", "state_test", "label", "text")),
            5: ("iiiis", ("quest", "state_test", "time", "label", "text")),
        },
    ),
    0x0004: Tag(
        "talk.multiplayer_line", "talk",
        "wiki: Character-Dialogue tag 4 (multiplayer variant)",
        {
            4: ("iiis", ("stage_lo", "stage_hi", "label", "text")),
            5: ("iiiis", ("stage_lo", "stage_hi", "time", "label", "text")),
        },
    ),
    0x0005: Tag(
        "talk.hp_line", "talk",
        "wiki: Character-Dialogue tag 5 (HP-gated variant of tag 1)",
        {
            4: ("iiis", ("stage_lo", "stage_hi", "label", "text")),
            5: ("iiiis", ("stage_lo", "stage_hi", "time", "label", "text")),
        },
    ),
    0x0064: Tag(
        "metadata.version", "message_table",
        "inferred: Accolades tag 0x64 = a version; samples are 6-digit dates",
        {1: ("s", ("version",))},
    ),
    0x0065: Tag(
        "metadata.date", "message_table",
        "inferred: Accolades tag 0x65 = a date; samples are timestamps",
        {1: ("s", ("date",))},
    ),
    0x0066: Tag(
        "message.record", "message_table",
        "inferred: four integers then text; not read from code",
    ),
    0x0067: Tag(
        "unknown", "message_table",
        "no reading; only the observed signatures",
    ),
}


def describe(opcode: int, types: str) -> tuple[str, tuple[str, ...]]:
    """Return the family-scoped name and parameter names for one signature."""
    tag = TAGS.get(opcode)
    if tag is None:
        return "unknown", tuple(f"value{i}" for i in range(len(types)))
    known = tag.params.get(len(types))
    if known is not None and known[0] == types:
        return tag.name, known[1]
    return tag.name, tuple(f"value{i}" for i in range(len(types)))


def _family(tags: set[int], two_strings: bool) -> str:
    if tags and tags <= TALK:
        # dbg_quest tables reuse the talk tags but append a map-name string;
        # the extra string is the only shape that gives them away.
        return "talk_debug_quest" if two_strings else "talk"
    if tags and tags <= MESSAGE:
        return "message_table"
    if tags and tags <= TALK | MESSAGE:
        return "mixed"
    return "unknown"


def summarize(scripts: list[dqixscript.Script], failures: list[str]) -> dict:
    opcodes = Counter()
    signatures: dict[int, Counter] = defaultdict(Counter)
    families = Counter()
    for script in scripts:
        tags = set()
        two_strings = False
        for key, count in script.signatures.items():
            opcode_text, types = key.split(" ", 1)
            opcode = int(opcode_text, 16)
            tags.add(opcode)
            opcodes[opcode] += count
            signatures[opcode][types] += count
            if opcode in TALK and types.count("s") > 1:
                two_strings = True
        families[_family(tags, two_strings)] += 1
    rows = []
    for opcode in sorted(opcodes):
        tag = TAGS.get(opcode)
        rows.append({
            "opcode": f"0x{opcode:04x}",
            "count": opcodes[opcode],
            "name": tag.name if tag else "unknown",
            "family": tag.family if tag else "unknown",
            "evidence": tag.evidence if tag else "no reading",
            "signatures": [
                {
                    "types": types,
                    "count": count,
                    "params": list(describe(opcode, types)[1]),
                }
                for types, count in signatures[opcode].most_common()
            ],
        })
    return {
        "scripts": len(scripts),
        "failed": len(failures),
        "families": dict(families),
        "opcodes": rows,
        "failures": failures,
    }


def format_summary(report: dict) -> str:
    lines = [
        f"scripts      {report['scripts']} ({report['failed']} failed)",
        "families     " + "  ".join(
            f"{name} {count}" for name, count in sorted(report["families"].items())
        ),
        "",
        f"{'opcode':7} {'count':>7}  {'name':22} {'signatures':32} evidence",
    ]
    for row in report["opcodes"]:
        sigs = "  ".join(
            f"{sig['types']} x{sig['count']}" for sig in row["signatures"][:4]
        )
        lines.append(
            f"{row['opcode']:7} {row['count']:7}  {row['name']:22} {sigs:32} "
            f"{row['evidence']}"
        )
    lines.append("")
    lines.append("parameters by arity")
    unnamed: dict[str, list[str]] = {}
    for row in report["opcodes"]:
        for sig in row["signatures"]:
            names = sig["params"]
            if names and names[0].startswith("value"):
                arities = unnamed.setdefault(row["opcode"], [])
                if str(len(names)) not in arities:
                    arities.append(str(len(names)))
                continue
            lines.append(
                f"  {row['opcode']} {len(names)} {sig['types']}: "
                f"{', '.join(names)}"
            )
    for opcode, arities in unnamed.items():
        lines.append(f"  {opcode} unnamed arities: {', '.join(arities)}")
    if report["failures"]:
        lines.append("failures     " + "; ".join(report["failures"][:3]))
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", help="Script files")
    parser.add_argument("--dir", type=Path, help="directory to scan")
    parser.add_argument("--rom", help="ROM path; use with --only")
    parser.add_argument("--only", action="append", default=[], help="ROM path prefix")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    scripts: list[dqixscript.Script] = []
    failures: list[str] = []
    try:
        if args.rom:
            scripts, failures = dqixscript._from_rom(Path(args.rom), args.only)
        paths = [Path(name) for name in args.files]
        if args.dir is not None:
            if not args.dir.is_dir():
                print(f"error: {args.dir} is not a directory", file=sys.stderr)
                return 2
            paths.extend(
                sorted(
                    p for p in args.dir.rglob("*")
                    if p.is_file() and p.suffix not in (".nat", ".json")
                )
            )
        for file_path in paths:
            try:
                scripts.append(dqixscript.parse(file_path.read_bytes(), str(file_path)))
            except (dqixscript.ScriptError, OSError) as exc:
                failures.append(f"{file_path.name}: {exc}")
    except (RomError, dqixfs.FsError, dqixscript.ScriptError, OSError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if not scripts and not failures:
        print("error: no script files found", file=sys.stderr)
        return 2

    report = summarize(scripts, failures)
    if args.json:
        print(json.dumps(report, indent=2))
    else:
        print(format_summary(report))
    return 0 if not failures else 1


if __name__ == "__main__":
    raise SystemExit(main())
