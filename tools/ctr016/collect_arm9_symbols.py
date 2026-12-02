#!/usr/bin/env python3
"""Collect exact-size USA ARM9 function boundaries for CTR-016.

The source is the public dqix-decomp symbol map.  This tool deliberately keeps
the selected window small and contiguous: it is a seed set for a wider bank,
not a claim that every ARM9 function has been ingested.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from collections import Counter
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_SYMBOLS = ROOT / "references/dqix-decomp/config/usa/arm9/symbols.txt"
DEFAULT_DELINKS = ROOT / "references/dqix-decomp/config/usa/arm9/delinks.txt"
DEFAULT_OUTPUT = ROOT / "tools/ctr016/arm9_wide_seeds.json"

SOURCE = "references/dqix-decomp/config/usa/arm9/symbols.txt"
ARM9_SHA1 = "cfd424453f10115736d2a167e41e5c440a57cd98"
LOAD_ADDRESS = 0x02000000
ARM9_SIZE = 0x000F4618
WINDOW_START = 0x0208C000
WINDOW_END = 0x0208E800
KNOWN_SEEDS = {
    0x0208D994: 0x54,
    0x0208D9E8: 0x18,
}
TARGET_MIN = 32
TARGET_MAX = 64

FUNCTION_RE = re.compile(
    r"^(?P<name>\S+)\s+kind:function\((?P<mode>arm|thumb),"
    r"size=0x(?P<size>[0-9A-Fa-f]+)\)\s+addr:0x(?P<addr>[0-9A-Fa-f]+)"
    r"(?:\s+.*)?$"
)
SYMBOL_RE = re.compile(
    r"^(?P<name>\S+)\s+kind:(?P<kind>[A-Za-z0-9_.-]+)"
    r"(?:\([^)]*\))?\s+addr:0x(?P<addr>[0-9A-Fa-f]+)(?:\s+.*)?$"
)
DELINK_TEXT_RE = re.compile(
    r"^\s*\.text\s+start:0x(?P<start>[0-9A-Fa-f]+)"
    r"\s+end:0x(?P<end>[0-9A-Fa-f]+)"
)


class CollectionError(ValueError):
    """The symbol map cannot produce a safe exact-size seed set."""


@dataclass(frozen=True)
class Function:
    name: str
    addr: int
    size: int
    mode: str
    line: int

    @property
    def end(self) -> int:
        return self.addr + self.size


@dataclass(frozen=True)
class Rejection:
    name: str
    line: int
    reason: str


@dataclass(frozen=True)
class Collection:
    functions: tuple[Function, ...]
    rejections: tuple[Rejection, ...]
    reason_counts: dict[str, int]

    def manifest(self) -> dict:
        return {
            "source": SOURCE,
            "arm9_sha1": ARM9_SHA1,
            "load_address": LOAD_ADDRESS,
            "size": ARM9_SIZE,
            "functions": [
                {
                    "name": function.name,
                    "addr": function.addr,
                    "size": function.size,
                    "mode": "arm",
                }
                for function in self.functions
            ],
        }


def parse_symbols(text: str) -> tuple[list[Function], list[Rejection]]:
    """Parse function rows and record every non-selected symbol-shaped row."""
    functions: list[Function] = []
    rejections: list[Rejection] = []

    for line_number, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue

        match = FUNCTION_RE.match(line)
        if match:
            functions.append(
                Function(
                    name=match.group("name"),
                    addr=int(match.group("addr"), 16),
                    size=int(match.group("size"), 16),
                    mode=match.group("mode"),
                    line=line_number,
                )
            )
            continue

        symbol = SYMBOL_RE.match(line)
        if symbol:
            kind = symbol.group("kind")
            if kind == "function":
                reason = "malformed function"
            elif kind == "data":
                reason = "data symbol"
            else:
                reason = f"non-function kind:{kind}"
            rejections.append(
                Rejection(symbol.group("name"), line_number, reason)
            )
            continue

        # Do not silently ignore a damaged symbol row: a changed symbol-map
        # format must fail visibly rather than shrink the bank unnoticed.
        if "kind:" in line or "addr:" in line:
            rejections.append(Rejection(line.split()[0], line_number, "malformed symbol"))

    return functions, rejections


def parse_delink_text_ranges(text: str | None) -> tuple[tuple[int, int], ...]:
    if text is None:
        return ()
    ranges: list[tuple[int, int]] = []
    for line in text.splitlines():
        match = DELINK_TEXT_RE.match(line)
        if match:
            ranges.append(
                (int(match.group("start"), 16), int(match.group("end"), 16))
            )
    return tuple(ranges)


def _inside_text_ranges(
    function: Function, text_ranges: Iterable[tuple[int, int]]
) -> bool:
    ranges = tuple(text_ranges)
    if not ranges:
        return True
    return any(start <= function.addr and function.end <= end for start, end in ranges)


def collect_symbols(
    text: str,
    delinks_text: str | None = None,
    *,
    window_start: int = WINDOW_START,
    window_end: int = WINDOW_END,
    min_selected: int | None = TARGET_MIN,
    max_selected: int | None = TARGET_MAX,
) -> Collection:
    """Select a deterministic, non-overlapping exact-size ARM seed window."""
    if window_end <= window_start:
        raise CollectionError("selection window is empty")
    if min_selected is not None and max_selected is not None:
        if min_selected > max_selected:
            raise CollectionError("min_selected is greater than max_selected")

    parsed, parse_rejections = parse_symbols(text)
    rejections = list(parse_rejections)
    text_ranges = parse_delink_text_ranges(delinks_text)

    candidates: list[Function] = []
    for function in parsed:
        if function.mode != "arm":
            rejections.append(Rejection(function.name, function.line, "thumb function"))
        elif function.size == 0:
            rejections.append(Rejection(function.name, function.line, "zero-size function"))
        elif (
            function.addr < LOAD_ADDRESS
            or function.addr < 0
            or function.end > LOAD_ADDRESS + ARM9_SIZE
        ):
            rejections.append(Rejection(function.name, function.line, "outside ARM9 image"))
        elif not (window_start <= function.addr < window_end):
            rejections.append(Rejection(function.name, function.line, "outside selection window"))
        elif not _inside_text_ranges(function, text_ranges):
            rejections.append(Rejection(function.name, function.line, "outside delink .text range"))
        else:
            candidates.append(function)

    candidates.sort(key=lambda function: (function.addr, function.size, function.name))
    selected: list[Function] = []
    last_end = -1
    last_name = ""
    for function in candidates:
        if function.addr < last_end:
            rejections.append(
                Rejection(
                    function.name,
                    function.line,
                    f"overlap with {last_name} ending at 0x{last_end:08X}",
                )
            )
            continue
        selected.append(function)
        last_end = function.end
        last_name = function.name

    by_addr = {function.addr: function for function in selected}
    for addr, size in KNOWN_SEEDS.items():
        function = by_addr.get(addr)
        if function is None:
            raise CollectionError(f"known seed 0x{addr:08X} was not selected")
        if function.size != size:
            raise CollectionError(
                f"known seed 0x{addr:08X} has size 0x{function.size:X}, expected 0x{size:X}"
            )

    if min_selected is not None and len(selected) < min_selected:
        raise CollectionError(
            f"selected {len(selected)} functions, need at least {min_selected}"
        )
    if max_selected is not None and len(selected) > max_selected:
        raise CollectionError(
            f"selected {len(selected)} functions, maximum is {max_selected}"
        )

    reasons = Counter(rejection.reason.split(" at ")[0] for rejection in rejections)
    return Collection(tuple(selected), tuple(rejections), dict(sorted(reasons.items())))


def manifest_json(collection: Collection) -> str:
    return json.dumps(collection.manifest(), indent=2) + "\n"


def _read(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8")
    except OSError as exc:
        raise CollectionError(f"cannot read {path}: {exc}") from exc


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--symbols", type=Path, default=DEFAULT_SYMBOLS)
    parser.add_argument("--delinks", type=Path, default=DEFAULT_DELINKS)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--check", action="store_true", help="compare instead of writing")
    args = parser.parse_args(argv)

    try:
        delinks_text = _read(args.delinks) if args.delinks.exists() else None
        collection = collect_symbols(_read(args.symbols), delinks_text)
    except CollectionError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    manifest = manifest_json(collection)
    if args.check:
        try:
            existing = args.output.read_text(encoding="utf-8")
        except OSError as exc:
            print(f"error: cannot read {args.output}: {exc}", file=sys.stderr)
            return 1
        if existing != manifest:
            print(f"error: {args.output} is stale; regenerate it", file=sys.stderr)
            return 1
    else:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(manifest, encoding="utf-8", newline="\n")

    first = collection.functions[0]
    last = collection.functions[-1]
    total = sum(function.size for function in collection.functions)
    print(
        f"selected {len(collection.functions)} functions, "
        f"{total} bytes, 0x{first.addr:08X}-0x{last.end:08X}"
    )
    if collection.rejections:
        print("rejected: " + ", ".join(
            f"{reason}={count}" for reason, count in collection.reason_counts.items()
        ))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
