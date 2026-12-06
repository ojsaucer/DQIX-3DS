#!/usr/bin/env python3
"""Name a save's item entry from the cartridge's item tables (`.nat`).

`data/prm/itemname.gp2` (extracted to `itemname_<lang>.nat`) is a name
table: a u16 count, then one 16-byte record per item, then the text area.
A record is `(singular, plural, grammar, id)`: the last word is **the item's
id**, and the first two are the offsets of its singular and plural names,
relative to the smallest offset; every name is NUL-terminated. A plural
offset below its singular marks a plural shared with another item.

`data/prm/itemdt_<c>.gp2` (extracted to `itemdt_<c>_<lang>.nat`) is one
category's item table: a 32-byte head whose low 16 bits are the record count,
then 32-byte records. In a record the low 16 bits of word 1 are the item's
id, its high 16 bits the selling price and the low 16 bits of word 2 the
asking-price code (docs/re/ITEM_TABLE.md).

A save stores a bag slot as `0xFFFF` (empty) or **the item id itself**: no
base is involved (`0x55F0` is the tools table's first record).

Counts, offsets and digests are printed by default. `--show` and `--ids`
print names to the terminal for local checking; names are never written to a
file or repo.

Usage:
    python3 tools/dqixitem.py --dir build/tmp/prm
    python3 tools/dqixitem.py --dir build/tmp/prm --save testdata/x.sav --show 8
    python3 tools/dqixitem.py --dir build/tmp/prm --ids 0x55f0,0x4a6a
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path

NAME_RECORD_BYTES = 16
ITEM_RECORD_BYTES = 32
ITEM_HEAD_BYTES = 0x20
MAX_ITEMS = 4096
EMPTY = 0xFFFF
# The bag sits at data-block +0x1D68 and the data block starts at slot
# +0x0088 (docs/re/SAVE_FORMAT.md), so a slot holds it at +0x1DF0.
BAG_SLOTS = 152
BAG_OFFSET = 0x0088 + 0x1D68
BAG_END = BAG_OFFSET + 2 * BAG_SLOTS


class ItemError(ValueError):
    """The name table, item table or save cannot be read safely."""


def _u16(data: bytes, offset: int) -> int:
    if offset < 0 or offset + 2 > len(data):
        raise ItemError(f"cannot read a u16 at offset {offset:#x}")
    return struct.unpack_from("<H", data, offset)[0]


def _u32(data: bytes, offset: int) -> int:
    if offset < 0 or offset + 4 > len(data):
        raise ItemError(f"cannot read a u32 at offset {offset:#x}")
    return struct.unpack_from("<I", data, offset)[0]


@dataclass
class Names:
    count: int
    records: list[tuple[int, int, int, int]]
    singular: dict[int, bytes] = field(default_factory=dict)
    plural: dict[int, bytes] = field(default_factory=dict)
    text_offset: int = 0
    shared: int = 0

    def name(self, item_id: int) -> bytes | None:
        return self.singular.get(item_id) or None

    def name_plural(self, item_id: int) -> bytes | None:
        return self.plural.get(item_id) or None


def _text(data: bytes, at: int, limit: int) -> bytes:
    """Read the NUL-terminated ASCII string starting at ``at``."""

    if at < 0 or at >= limit:
        raise ItemError(f"a name offset {at:#x} is outside the text")
    end = data.find(b"\x00", at, limit)
    if end < 0:
        raise ItemError(f"a name at {at:#x} is not NUL-terminated")
    raw = data[at:end]
    if any(byte < 0x20 or byte > 0x7E for byte in raw):
        raise ItemError(f"a name at {at:#x} is not printable ASCII")
    return raw


def parse_names(data: bytes) -> Names:
    """Read one `itemname_<lang>.nat` table."""

    count = _u16(data, 0)
    if not 0 < count <= MAX_ITEMS:
        raise ItemError(f"implausible item count {count}")
    base = 4 + NAME_RECORD_BYTES * count
    if base > len(data):
        raise ItemError(f"the record table ends past the file ({base:#x})")
    records = [struct.unpack_from("<4I", data, 4 + NAME_RECORD_BYTES * i)
               for i in range(count)]
    low = min(record[0] for record in records)
    table = Names(count=count, records=records, text_offset=base)
    for singular, plural, _grammar, item_id in records:
        if item_id in table.singular:
            raise ItemError(f"item id {item_id:#x} is repeated")
        at = base + singular - low
        table.singular[item_id] = _text(data, at, len(data))
        if plural < singular:
            table.shared += 1
        table.plural[item_id] = _text(data, base + plural - low, len(data))
    return table


@dataclass
class ItemRecord:
    actions: tuple[int, int]
    item_id: int
    selling: int
    asking_code: int


@dataclass
class ItemTable:
    count: int
    records: list[ItemRecord]

    def ids(self) -> list[int]:
        return [record.item_id for record in self.records]


def parse_items(data: bytes) -> ItemTable:
    """Read one category's `itemdt_<c>_<lang>.nat` table."""

    if len(data) < ITEM_HEAD_BYTES:
        raise ItemError("the item table is shorter than its head")
    count = _u32(data, 0) & 0xFFFF
    if not 0 < count <= MAX_ITEMS:
        raise ItemError(f"implausible record count {count}")
    end = ITEM_HEAD_BYTES + ITEM_RECORD_BYTES * count
    if end > len(data):
        raise ItemError(f"the records end past the file ({end:#x})")
    records = []
    for index in range(count):
        word0, word1, word2 = struct.unpack_from(
            "<3I", data, ITEM_HEAD_BYTES + ITEM_RECORD_BYTES * index)
        item_id = word1 & 0xFFFF
        if item_id == 0:
            raise ItemError(f"record {index} holds no item id")
        records.append(ItemRecord(
            actions=(word0 & 0xFFFF, word0 >> 16),
            item_id=item_id,
            selling=word1 >> 16,
            asking_code=word2 & 0xFFFF,
        ))
    ids = [record.item_id for record in records]
    if len(set(ids)) != len(ids):
        raise ItemError("an item id is repeated")
    return ItemTable(count=count, records=records)


@dataclass
class Bag:
    values: list[int]
    ids: list[int | None]

    @property
    def live(self) -> int:
        return sum(1 for item in self.ids if item is not None)


def parse_bag(save: bytes) -> Bag:
    """Read the bag slots of one save image; each is an item id itself."""

    if len(save) < BAG_END:
        raise ItemError(f"the save is shorter than the bag ({BAG_END:#x})")
    values = [_u16(save, BAG_OFFSET + 2 * slot) for slot in range(BAG_SLOTS)]
    ids = [None if value == EMPTY else value for value in values]
    return Bag(values=values, ids=ids)


def summarize_names(paths: list[Path], failures: list[str]) -> dict:
    report = {"tables": [], "count": 0, "named": 0, "failures": failures}
    for path in paths:
        try:
            data = path.read_bytes()
            table = parse_names(data)
        except (OSError, ItemError) as exc:
            failures.append(f"{path}: {exc}")
            continue
        named = sum(1 for name in table.singular.values() if name)
        ids = sorted(table.singular)
        report["tables"].append({
            "file": path.name,
            "count": table.count,
            "named": named,
            "shared": table.shared,
            "text_offset": table.text_offset,
            "id_min": ids[0],
            "id_max": ids[-1],
            "sha1": hashlib.sha1(data).hexdigest(),
        })
        report["count"] += table.count
        report["named"] += named
    return report


def summarize_items(paths: list[Path], failures: list[str]) -> dict:
    report = {"tables": [], "records": 0, "failures": failures}
    for path in paths:
        try:
            data = path.read_bytes()
            table = parse_items(data)
        except (OSError, ItemError) as exc:
            failures.append(f"{path}: {exc}")
            continue
        ids = sorted(table.ids())
        report["tables"].append({
            "file": path.name,
            "count": table.count,
            "id_min": ids[0],
            "id_max": ids[-1],
            "sha1": hashlib.sha1(data).hexdigest(),
        })
        report["records"] += table.count
    return report


def format_summary(report: dict) -> str:
    lines = []
    for table in report["tables"]:
        shared = (f", {table['shared']} shared plurals"
                  if "shared" in table else "")
        lines.append(f"{table['file']}: {table['count']} entries, "
                     f"ids {table['id_min']:#x}..{table['id_max']:#x}"
                     f"{shared}, sha1 {table['sha1']}")
    lines.append(f"tables {len(report['tables'])}  entries "
                 f"{report.get('count', report.get('records', 0))}")
    for failure in report["failures"]:
        lines.append(f"failed: {failure}")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", type=Path,
                        default=Path("build/tmp/prm"),
                        help="extracted `data/prm` tree (from dqixgpc)")
    parser.add_argument("--lang", default="en")
    parser.add_argument("--save", type=Path,
                        help="a save image to resolve its bag slots")
    parser.add_argument("--show", type=int, default=0,
                        help="print the names of the first N live slots")
    parser.add_argument("--ids",
                        help="comma-separated item ids to name")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    name_paths = sorted(
        args.dir.glob(f"itemname/itemname_{args.lang}.nat"))
    item_paths = sorted(
        args.dir.glob(f"itemdt*/itemdt*_{args.lang}.nat"))
    if not name_paths:
        print(f"error: no itemname_{args.lang}.nat under {args.dir}",
              file=sys.stderr)
        return 1
    failures: list[str] = []
    names = summarize_names(name_paths, failures)
    items = summarize_items(item_paths, failures)
    if args.json:
        print(json.dumps({"names": names, "items": items}, indent=1))
    else:
        print(format_summary(names))
        print(format_summary(items))
    if failures:
        return 1

    try:
        table = parse_names(name_paths[0].read_bytes())
    except (OSError, ItemError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    def show_name(item_id: int) -> str:
        name = table.name(item_id)
        return name.decode("ascii") if name else "(unknown id)"

    if args.ids:
        try:
            ids = [int(text, 0) for text in args.ids.split(",")]
        except ValueError:
            print("error: --ids takes comma-separated integers",
                  file=sys.stderr)
            return 1
        for item_id in ids:
            print(f"item {item_id:#x}: {show_name(item_id)}")
    if args.save:
        try:
            bag = parse_bag(args.save.read_bytes())
        except (OSError, ItemError) as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 1
        named = sum(1 for item in bag.ids
                    if item is not None and table.name(item))
        print(f"bag: {bag.live} live slots of {BAG_SLOTS}, {named} named")
        shown = 0
        for item in bag.ids:
            if item is None or shown >= args.show:
                continue
            print(f"  id {item:#x}: {show_name(item)}")
            shown += 1
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
