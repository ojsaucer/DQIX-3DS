#!/usr/bin/env python3
"""Name the script tags observed in the game's tagged tables (never text).

The `.bin` files in `data/scenario` are `Script` command files: a `u16` tag, a
`u8` parameter count, 2 bits of type per parameter, then the parameters. The
same container is used for unrelated tables, and a tag means different things
in different tables. Names are therefore scoped to a family and carry their
evidence:

- `wiki`: read from the game's own handlers (Character-Dialogue, Accolades).
- `inferred`: the payload behaviour matches a documented or observed role, but
  this family was not read in the code.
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

import dqixscript

TALK = {0x0001, 0x0002, 0x0004, 0x0005}
MESSAGE = {0x0064, 0x0065, 0x0066, 0x0067}


@dataclass(frozen=True)
class TagName:
    name: str
    evidence: str
    # type signature -> parameter names
    params: dict[str, tuple[str, ...]] = field(default_factory=dict)


def _value_names(types: str) -> tuple[str, ...]:
    """Positional fallback names for a signature."""
    return tuple(f"value{i}" for i in range(len(types)))


# func_0208d9e8 returns slot 0, func_0208da00 slot 1, func_0208da18
# cases 1-8 return slots 2-9, func_0208dac4 slot 10 and func_0208dadc
# slot 11. The quest log field is 0-7, so case 8 is not reached in this path;
# slot 9 stays positional as value10.
_QUESTMSG_PARAMS = (
    "quest", "name", "offer",
    "progress1", "progress2", "progress3", "progress4",
    "progress5", "progress6", "progress7", "value10",
    "clear", "hint",
)


def _book_params(recipes: int) -> tuple[str, ...]:
    """A bookshelf record: four header words, three texts, then recipes."""
    return (
        ("map", "bookcase", "book_type", "recipe_book",
         "text0", "text1", "text2")
        + tuple(f"recipe{i}" for i in range(recipes))
    )


# 0x66 in htana: value 0 map, 1 bookcase, 2 recipe-book flag, 3 book number,
# 4-6 the three texts, 7 on the recipes taught.
_BOOK_PARAMS = {
    "iiiisss" + "i" * recipes: _book_params(recipes)
    for recipes in (0, 3, 4, 5, 6, 7, 8, 9, 12)
}

TAG_NAMES = {
    ("talk", 0x0001): TagName(
        "talk.substage_line",
        "wiki: Character-Dialogue tag 1 handler (USA code)",
        {
            "iiis": ("stage_lo", "stage_hi", "label", "text"),
            "iiiis": ("stage_lo", "stage_hi", "time", "label", "text"),
        },
    ),
    ("talk", 0x0002): TagName(
        "talk.quest_line",
        "wiki: Character-Dialogue tag 2 handler (USA code)",
        {
            "iiis": ("quest", "state_test", "label", "text"),
            "iiiis": ("quest", "state_test", "time", "label", "text"),
        },
    ),
    ("talk", 0x0004): TagName(
        "talk.multiplayer_line",
        "wiki: Character-Dialogue tag 4 (multiplayer variant)",
        {
            "iiis": ("stage_lo", "stage_hi", "label", "text"),
            "iiiis": ("stage_lo", "stage_hi", "time", "label", "text"),
        },
    ),
    ("talk", 0x0005): TagName(
        "talk.hp_line",
        "wiki: Character-Dialogue tag 5 (HP-gated variant of tag 1)",
        {
            "iiis": ("stage_lo", "stage_hi", "label", "text"),
            "iiiis": ("stage_lo", "stage_hi", "time", "label", "text"),
        },
    ),
}

# Two no-op tables cover every message-bank loader found so far:
#   data_020f121c -> {0x64: d540, 0x65: d548, 0x66: d550, 0x67: d594}
#   data_020f2308 -> {0x64: d773c, 0x65: d7744, 0x66: d774c, 0x67: d7754}
# All four 0x64/0x65 handlers are `mov r0,#1; bx lr`. The strings are never
# read. A shape audit of the 170 message files finds one 6-digit YYMMDD value
# and one YYYY/MM/DD HH:MM:SS timestamp per file; questmsg swaps which tag
# carries which. That refutes the old version/date labels and does not prove
# a fixed meaning, so the names stay neutral.
TAG_NAMES[("message_bank", 0x0064)] = TagName(
    "metadata.field_64",
    "inferred shape: 6-digit date in 165 files, timestamp in 5 questmsg "
    "files; 0x020f121c and 0x020f2308 map it to no-op handlers",
    {"s": ("value",)},
)
TAG_NAMES[("message_bank", 0x0065)] = TagName(
    "metadata.field_65",
    "inferred shape: 19-char timestamp in 165 files, 6-digit date in 5 "
    "questmsg files; 0x020f121c and 0x020f2308 map it to no-op handlers",
    {"s": ("value",)},
)
TAG_NAMES[("message_entries", 0x0064)] = TagName(
    "metadata.field_64",
    "inferred shape: 6-digit date in htana files; no htana loader identified "
    "in the USA decomp, so no code reader is proven",
    {"s": ("value",)},
)
TAG_NAMES[("message_entries", 0x0065)] = TagName(
    "metadata.field_65",
    "inferred shape: 19-char timestamp in htana files; no htana loader "
    "identified in the USA decomp, so no code reader is proven",
    {"s": ("value",)},
)

TAG_NAMES[("message_bank", 0x0066)] = TagName(
    "message.count",
    "observed: equals the number of 0x67 entries in 135/135 files",
    {"i": ("count",)},
)
TAG_NAMES[("message_bank", 0x0067)] = TagName(
    "message.entry",
    "code: btl_qmes loader names data/scenario/btl_qmes.gp2; quest/message "
    "lookup; cmt* text chosen by sex; questmsg accessors; str_ol story page",
    {
        "iis": ("quest", "message_id", "text"),
        "is": ("page", "text"),
        "iss": ("id", "male_text", "female_text"),
        "issssssssssss": _QUESTMSG_PARAMS,
    },
)
TAG_NAMES[("message_entries", 0x0066)] = TagName(
    "bookshelf.entry",
    "wiki: Bookshelves loader (map, bookcase, recipe-book flag/number, "
    "three texts, recipes taught)",
    _BOOK_PARAMS,
)


def _tag(family: str, opcode: int) -> TagName | None:
    lookup = "talk" if family in ("talk", "talk_debug_quest") else family
    return TAG_NAMES.get((lookup, opcode))


def describe(family: str, opcode: int, types: str) -> tuple[str, str, tuple[str, ...]]:
    """Return name, evidence and parameter names for one signature."""
    tag = _tag(family, opcode)
    if tag is None:
        return "unknown", "no reading", _value_names(types)
    return tag.name, tag.evidence, tag.params.get(types, _value_names(types))


def _family(tags: set[int], two_strings: bool) -> str:
    if tags and tags <= TALK:
        # dbg_quest tables reuse the talk tags but append a map-name string;
        # the extra string is the only shape that gives them away.
        return "talk_debug_quest" if two_strings else "talk"
    if tags and tags <= MESSAGE:
        # A count (0x66 as one integer) plus entries (0x67) is a message bank;
        # the htana tables instead carry entry records directly in 0x66.
        return "message_bank" if 0x0067 in tags else "message_entries"
    if tags and tags <= TALK | MESSAGE:
        return "mixed"
    return "unknown"


def summarize(scripts: list[dqixscript.Script], failures: list[str]) -> dict:
    counts: Counter = Counter()
    signatures: dict[tuple[str, int], Counter] = defaultdict(Counter)
    families = Counter()
    for script in scripts:
        tags = set()
        two_strings = False
        for key in script.signatures:
            opcode_text, types = key.split(" ", 1)
            opcode = int(opcode_text, 16)
            tags.add(opcode)
            if opcode in TALK and types.count("s") > 1:
                two_strings = True
        family = _family(tags, two_strings)
        families[family] += 1
        for key, count in script.signatures.items():
            opcode_text, types = key.split(" ", 1)
            opcode = int(opcode_text, 16)
            counts[(family, opcode)] += count
            signatures[(family, opcode)][types] += count
    rows = []
    for family, opcode in sorted(counts):
        tag = _tag(family, opcode)
        rows.append({
            "opcode": f"0x{opcode:04x}",
            "family": family,
            "count": counts[(family, opcode)],
            "name": tag.name if tag else "unknown",
            "evidence": tag.evidence if tag else "no reading",
            "signatures": [
                {
                    "types": types,
                    "count": count,
                    "params": list(describe(family, opcode, types)[2]),
                }
                for types, count in signatures[(family, opcode)].most_common()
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
        f"{'opcode':7} {'family':16} {'count':>7}  {'name':22} "
        f"{'signatures':32} evidence",
    ]
    for row in report["opcodes"]:
        sigs = "  ".join(
            f"{sig['types']} x{sig['count']}" for sig in row["signatures"][:4]
        )
        lines.append(
            f"{row['opcode']:7} {row['family']:16} {row['count']:7}  "
            f"{row['name']:22} {sigs:32} {row['evidence']}"
        )
    lines.append("")
    lines.append("parameters by signature")
    unnamed: dict[str, list[str]] = {}
    for row in report["opcodes"]:
        key = f"{row['opcode']} {row['family']}"
        for sig in row["signatures"]:
            names = sig["params"]
            if tuple(names) == _value_names(sig["types"]):
                arities = unnamed.setdefault(key, [])
                if sig["types"] not in arities:
                    arities.append(sig["types"])
                continue
            lines.append(f"  {key} {sig['types']}: {', '.join(names)}")
    for key, types in unnamed.items():
        lines.append(f"  {key} unnamed: {', '.join(types)}")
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

    try:
        scripts, failures = dqixscript.load_scripts(
            args.files, args.dir, args.rom, args.only
        )
    except dqixscript.LoadError as exc:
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
