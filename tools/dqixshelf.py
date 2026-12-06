#!/usr/bin/env python3
"""Read a bookshelf (`hondana`) container and report its shape.

`data/scenario/htana<L>.gp2` (seven archives, letters C D H M R S X) holds
`htana<L>_<lang>.bin` for de/en/es/fr/it. Each file is a Script container
(`tools/dqixscript.py`): a header, one `0x64` and one `0x65` metadata
instruction, then `0x66` records that are one shelf entry each.

An entry is four ints (map id, bookcase, book type, recipe book) and three
strings (its three text slots), followed by recipe ids for recipe books.
Nothing here decodes or prints text: strings count as set or null only.

The five languages of one letter are parallel: the record count, every
signature and every int must match, so a mismatch is a failure rather than a
translation difference.

    python3 tools/dqixshelf.py --dir build/tmp/htana
    python3 tools/dqixshelf.py --dir build/tmp/htana --json
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path

import dqixscript

SHELF_TAG = 0x0066
META_TAGS = (0x0064, 0x0065)
LANGS = ("de", "en", "es", "fr", "it")
INT_FIELDS = 4


class ShelfError(ValueError):
    """The shelf container cannot be read safely."""


def _ints(record: tuple[int, str, tuple[int, ...]]) -> list[int]:
    return [value for value, letter in zip(record[2], record[1])
            if letter == "i"]


@dataclass
class Entry:
    map: int
    bookcase: int
    book_type: int
    recipe_book: int
    recipes: list[int]
    strings: int
    null_strings: int


@dataclass
class Shelf:
    path: str
    letter: str
    language: str
    instructions: int
    entries: list[Entry] = field(default_factory=list)
    metadata: list[int] = field(default_factory=list)
    data_bytes: int = 0
    sha1: str = ""


def parse_shelf(data: bytes, path: str = "") -> Shelf:
    """Read one `htana<L>_<lang>.bin` shelf file."""

    try:
        script = dqixscript.parse(data, path)
    except dqixscript.ScriptError as exc:
        raise ShelfError(str(exc)) from exc
    name = Path(path).name
    if "_" not in name:
        raise ShelfError(f"{name} is not a shelf file name")
    letter = name.split("_")[0][-1:]
    language = name[:-4].split("_")[-1]
    if language not in LANGS:
        raise ShelfError(f"{name} has an unknown language {language!r}")

    shelf = Shelf(path=path, letter=letter, language=language,
                  instructions=script.instructions,
                  data_bytes=script.data_bytes,
                  sha1=hashlib.sha1(data).hexdigest())
    records = [record for record in script.records
               if record[0] == SHELF_TAG]
    for opcode, count in script.opcodes.items():
        if opcode == SHELF_TAG:
            continue
        if opcode in META_TAGS:
            shelf.metadata.append(opcode)
            if count != 1:
                raise ShelfError(f"{name}: {count} x {opcode:#04x} metadata")
        else:
            raise ShelfError(f"{name}: unexpected tag {opcode:#04x}")
    if sorted(shelf.metadata) != sorted(META_TAGS):
        raise ShelfError(f"{name}: metadata tags {shelf.metadata}")

    for index, record in enumerate(records):
        ints = _ints(record)
        signature = record[1]
        strings = len(signature) - len(ints)
        if len(ints) < INT_FIELDS or strings != 3:
            raise ShelfError(f"{name}: entry {index} has signature "
                             f"{signature!r}")
        nulls = sum(1 for value, letter in zip(record[2], signature)
                    if letter == "s" and value == dqixscript.NULL_STRING)
        shelf.entries.append(Entry(
            map=ints[0], bookcase=ints[1], book_type=ints[2],
            recipe_book=ints[3], recipes=ints[INT_FIELDS:],
            strings=strings, null_strings=nulls,
        ))
    return shelf


def summarize(shelves: list[Shelf], failures: list[str]) -> dict:
    letters: dict[str, dict] = defaultdict(lambda: {
        "languages": {}, "records": 0, "maps": set(), "bookcases": set(),
        "book_types": Counter(), "recipe_books": set(),
        "recipes": 0, "recipe_min": None, "recipe_max": None,
        "duplicates": [],
    })
    for shelf in shelves:
        entry = letters[shelf.letter]
        first = not entry["languages"]
        entry["languages"][shelf.language] = {
            "file": Path(shelf.path).name,
            "instruction_count": shelf.instructions,
            "records": len(shelf.entries),
            "metadata": [f"0x{tag:04x}" for tag in shelf.metadata],
            "data_bytes": shelf.data_bytes,
            "sha1": shelf.sha1,
        }
        # The five languages carry the same records; aggregate from the
        # first one so a count is not multiplied by the language count.
        if first:
            for item in shelf.entries:
                entry["maps"].add(item.map)
                entry["bookcases"].add(item.bookcase)
                entry["book_types"][item.book_type] += 1
                entry["recipe_books"].add(item.recipe_book)
                for recipe in item.recipes:
                    entry["recipes"] += 1
                    low = entry["recipe_min"]
                    entry["recipe_min"] = (recipe if low is None
                                           else min(low, recipe))
                    high = entry["recipe_max"]
                    entry["recipe_max"] = (recipe if high is None
                                            else max(high, recipe))
            keys = [(item.map, item.bookcase) for item in shelf.entries]
            repeated = [key for key, count in Counter(keys).items()
                        if count > 1]
            if repeated:
                entry["duplicates"].append(repeated)

    report = {"letters": {}, "failures": failures,
              "files": len(shelves), "entries": 0}
    for letter, entry in sorted(letters.items()):
        languages = entry["languages"]
        baseline = None
        parallel = True
        for language in LANGS:
            if language not in languages:
                parallel = False
                continue
            shelf = next(s for s in shelves
                          if s.letter == letter and s.language == language)
            shape = (len(shelf.entries),
                     [entry_.book_type for entry_ in shelf.entries],
                     [(entry_.map, entry_.bookcase, entry_.recipe_book,
                       tuple(entry_.recipes)) for entry_ in shelf.entries])
            if baseline is None:
                baseline = shape
            elif shape != baseline:
                parallel = False
        records = len(next(s for s in shelves
                           if s.letter == letter).entries)
        report["entries"] += records
        report["letters"][letter] = {
            "files": len(languages),
            "missing": [language for language in LANGS
                        if language not in languages],
            "parallel": parallel,
            "records": records,
            "plain": entry["book_types"].get(0, 0),
            "recipe": sum(count for kind, count in entry["book_types"].items()
                          if kind != 0),
            "book_types": dict(sorted(entry["book_types"].items())),
            "maps": sorted(entry["maps"]),
            "bookcases": [min(entry["bookcases"]), max(entry["bookcases"])],
            "recipe_books": len(entry["recipe_books"]),
            "recipes": entry["recipes"],
            "recipe_range": [entry["recipe_min"], entry["recipe_max"]],
            "duplicates": entry["duplicates"],
            "languages": languages,
        }
    return report


def format_summary(report: dict) -> str:
    lines = []
    for letter, entry in report["letters"].items():
        kinds = " ".join(f"{name}: {count}"
                         for name, count in entry["book_types"].items())
        recipe_range = entry["recipe_range"]
        lines.append(
            f"{letter}: {entry['files']} lang, {entry['records']} entries "
            f"({entry['plain']} book_type 0, {entry['recipe']} other), "
            f"maps {len(entry['maps'])}, bookcase "
            f"{entry['bookcases'][0]}..{entry['bookcases'][1]}, "
            f"recipe books {entry['recipe_books']}, recipes "
            f"{entry['recipes']} ({recipe_range[0]}..{recipe_range[1]}), "
            f"parallel {entry['parallel']}"
        )
        lines.append(f"   types {kinds}"
                     + (f"  missing {entry['missing']}"
                        if entry["missing"] else ""))
        for repeated in entry["duplicates"]:
            lines.append(f"   duplicate (map, bookcase) keys: {len(repeated)}")
    lines.append(f"files {report['files']}  entries {report['entries']}")
    for failure in report["failures"]:
        lines.append(f"failed: {failure}")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", type=Path, default=Path("build/tmp/htana"),
                        help="extracted htana tree (from dqixgpc)")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    paths = sorted(args.dir.glob("htana*/*.bin"))
    if not paths:
        print(f"error: no htana*/*.bin under {args.dir}", file=sys.stderr)
        return 1
    shelves, failures = [], []
    for path in paths:
        try:
            shelves.append(parse_shelf(path.read_bytes(), str(path)))
        except (OSError, ShelfError) as exc:
            failures.append(f"{path}: {exc}")
    report = summarize(shelves, failures)
    if args.json:
        print(json.dumps(report, indent=1, default=str))
    else:
        print(format_summary(report))
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
