#!/usr/bin/env python3
"""Find candidate function-pointer tables in an image (report only).

A run of contiguous, 4-byte-aligned words is a *candidate* table when every
word is a plausible function address. With ``--symbols`` each word must be a
decomp ARM function start, which is the strong test; without it a word only
has to be in-image and aligned, so a candidate is weak evidence (most pointer
arrays and many code words pass it). A zero word, an out-of-image word or an
unaligned word ends a run.

Nothing here seeds a root or touches a closure: a table is a hypothesis about
data, not a call edge. It becomes evidence only when the code that reads it
is identified, so it is reported, never followed.

Why it exists: CTR-069b's ITCM closure reaches 9 of its 38 bank functions
from six ARM9 entry sites, and 29 ``VRAMStagingManager`` methods are called
through vtables installed at runtime. The closure cannot follow them, and the
ITCM build-info autoload table at ``0x00000BA0`` holds addresses, not
function pointers, so it is not a seed set. This scan lists the word runs
that look like tables so a runtime table can be judged, not guessed.

Sanity check on the USA ARM9 image (``c7bd3a50…``): the zero-terminated
static-initializer table at ``0x020EEB18`` appears with 42 entries, the table
CTR-069 already follows. ``--region NAME:START:SIZE`` marks a candidate
whose words fall inside that region (the ITCM is
``itcm:0x01FF8000:0x1740``), which is how an ITCM vtable in the ARM9
image's data would be spotted.

It prints addresses, counts and symbol names only: never image bytes and
never string contents, and it writes no file inside this repository.

    python3 tools/ctr016/callback_tables.py --image arm9.bin \\
        --symbols references/dqix-decomp/config/usa/arm9/symbols.txt \\
        --region itcm:0x01FF8000:0x1740
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_LOAD_ADDRESS = 0x02000000
DEFAULT_MIN_ENTRIES = 2
# The USA ARM9 image is 994,912 B, so a full scan is ~249k words; this bound
# only stops a runaway report, it is not reached by a real image.
MAX_CANDIDATES = 4096
FUNCTION_RE = re.compile(
    r"^(?P<name>\S+) kind:function\(arm,size=0x(?P<size>[0-9a-fA-F]+)\) "
    r"addr:0x(?P<addr>[0-9a-fA-F]+)"
)


class TableError(ValueError):
    """The supplied image, symbols or options cannot produce a report."""


@dataclass(frozen=True)
class Candidate:
    """One maximal run of function-pointer-like words."""

    addr: int
    entries: int
    first: int
    last: int

    @property
    def end(self) -> int:
        return self.addr + 4 * self.entries


def sha1_hex(image: bytes) -> str:
    return hashlib.sha1(image).hexdigest()


def symbol_starts(text: str) -> dict[int, str]:
    """Map each decomp ARM function start to its name.

    Only an ARM function row with a positive size is a function start; Thumb,
    data and zero-size rows name nothing, exactly as the symbol map's other
    readers require.
    """

    starts: dict[int, str] = {}
    for line in text.splitlines():
        match = FUNCTION_RE.match(line.strip())
        if match is None:
            continue
        if int(match.group("size"), 16) <= 0:
            continue
        addr = int(match.group("addr"), 16)
        starts.setdefault(addr, match.group("name"))
    return starts


def _hex_int(text: str) -> int:
    try:
        return int(text, 0)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"not an integer: {text!r}") from exc


def parse_region(text: str) -> tuple[str, int, int]:
    """Parse `NAME:START:SIZE`, a known region such as the ITCM copy."""

    parts = text.split(":")
    if len(parts) != 3:
        raise argparse.ArgumentTypeError(f"expected NAME:START:SIZE, got {text!r}")
    name, start, size = parts
    try:
        start_value = int(start, 0)
        size_value = int(size, 0)
    except ValueError:
        raise argparse.ArgumentTypeError(
            f"expected numeric START and SIZE, got {text!r}"
        ) from None
    if not name or start_value % 4 != 0 or size_value <= 0:
        raise argparse.ArgumentTypeError(
            f"expected an aligned START and a positive SIZE, got {text!r}"
        )
    return name, start_value, size_value


def _regions_of(candidate: Candidate,
                regions: tuple[tuple[str, int, int], ...]) -> list[str]:
    found: list[str] = []
    for name, start, size in regions:
        if any(start <= word < start + size
               for word in (candidate.first, candidate.last)):
            found.append(name)
    return found


def scan(image: bytes, load_address: int,
         starts: dict[int, str] | None = None,
         min_entries: int = DEFAULT_MIN_ENTRIES) -> list[Candidate]:
    """Return the maximal runs of at least `min_entries` function addresses."""

    if min_entries < 1:
        raise TableError("--min-entries must be at least 1")
    if load_address % 4 != 0:
        raise TableError("--load-address must be 4-byte aligned")
    size = len(image)

    def qualifies(word: int) -> bool:
        if word % 4 != 0 or not (load_address <= word < load_address + size):
            return False
        return starts is None or word in starts

    candidates: list[Candidate] = []
    run_start: int | None = None
    entries = 0
    first_value = 0
    last_value = 0
    for index in range(0, size - 3, 4):
        word = int.from_bytes(image[index:index + 4], "little")
        if qualifies(word):
            if run_start is None:
                run_start = load_address + index
                entries = 0
                first_value = word
            entries += 1
            last_value = word
            continue
        if run_start is not None and entries >= min_entries:
            candidates.append(Candidate(run_start, entries, first_value,
                                        last_value))
            if len(candidates) >= MAX_CANDIDATES:
                raise TableError(
                    f"more than {MAX_CANDIDATES} candidates; pass --symbols "
                    "so a candidate needs a function start")
        run_start = None
        entries = 0
    if run_start is not None and entries >= min_entries:
        candidates.append(Candidate(run_start, entries, first_value,
                                    last_value))
    return candidates


def manifest(image: bytes, load_address: int, candidates: list[Candidate],
             starts: dict[int, str] | None,
             regions: tuple[tuple[str, int, int], ...],
             min_entries: int) -> dict[str, Any]:
    def name_of(addr: int) -> str | None:
        if starts is None:
            return None
        return starts.get(addr)

    rows: list[dict[str, Any]] = []
    for candidate in sorted(candidates, key=lambda c: (-c.entries, c.addr)):
        rows.append({
            "addr": candidate.addr,
            "entries": candidate.entries,
            "first": candidate.first,
            "last": candidate.last,
            "first_name": name_of(candidate.first),
            "last_name": name_of(candidate.last),
            "regions": _regions_of(candidate, regions),
        })
    return {
        "image_sha1": sha1_hex(image),
        "load_address": load_address,
        "size": len(image),
        "symbols": starts is not None,
        "min_entries": min_entries,
        "candidates": rows,
        "counts": {
            "candidates": len(rows),
            "words": sum(candidate.entries for candidate in candidates),
        },
        "note": (
            "a candidate is a run of function-pointer-like words, not a call "
            "edge: it is reported, never followed or seeded"
        ),
    }


def _refuse_repository_path(path: Path) -> None:
    try:
        resolved = path.resolve()
    except OSError:
        resolved = path.absolute()
    if resolved.is_relative_to(ROOT):
        raise TableError(f"{path} is inside the repository; write the report elsewhere")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--image", type=Path, required=True,
                        help="image to scan (the ARM9 or ITCM dump)")
    parser.add_argument("--load-address", type=_hex_int,
                        default=DEFAULT_LOAD_ADDRESS,
                        help="runtime address of the image's first byte")
    parser.add_argument("--symbols", type=Path,
                        help="decomp symbols.txt; a word must then be an ARM "
                             "function start, which is the strong test")
    parser.add_argument("--min-entries", type=int, default=DEFAULT_MIN_ENTRIES,
                        help="shortest run to report (default 2; a single "
                             "word is indistinguishable from a literal)")
    parser.add_argument("--region", type=parse_region, action="append",
                        default=None, dest="regions",
                        metavar="NAME:START:SIZE",
                        help="mark a candidate whose first or last word is in "
                             "this region (the ITCM is itcm:0x01FF8000:0x1740)")
    parser.add_argument("--limit", type=int, default=40,
                        help="print this many largest candidates (default 40; "
                             "0 prints every candidate)")
    parser.add_argument("--expect-sha1",
                        help="require exactly this SHA-1 for the image")
    parser.add_argument("--json", action="store_true",
                        help="write the report as JSON instead of one line "
                             "per candidate")
    parser.add_argument("--out", type=Path,
                        help="write JSON here (outside the repository); "
                             "without it the report goes to stdout")
    args = parser.parse_args(argv)

    try:
        image = args.image.read_bytes()
    except OSError as exc:
        print(f"error: cannot read {args.image}: {exc}", file=sys.stderr)
        return 2

    try:
        if len(image) < 16 or len(image) % 4 != 0:
            raise TableError("the image must be at least 16 B and 4-byte aligned")
        if args.expect_sha1 is not None:
            expected = args.expect_sha1.strip().lower()
            if len(expected) != 40 or any(ch not in "0123456789abcdef"
                                          for ch in expected):
                raise TableError("--expect-sha1 is not 40 hexadecimal characters")
            actual = sha1_hex(image)
            if actual != expected:
                raise TableError(
                    f"image SHA-1 {actual} does not match {expected}")
        starts: dict[int, str] | None = None
        if args.symbols is not None:
            try:
                starts = symbol_starts(args.symbols.read_text(encoding="utf-8"))
            except (OSError, UnicodeDecodeError) as exc:
                raise TableError(f"cannot read {args.symbols}: {exc}") from exc
            if not starts:
                raise TableError(
                    f"{args.symbols} names no ARM function start")
        regions = tuple(args.regions) if args.regions else ()
        candidates = scan(image, args.load_address, starts, args.min_entries)
        payload = manifest(image, args.load_address, candidates, starts,
                           regions, args.min_entries)
    except TableError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if args.out is not None:
        try:
            _refuse_repository_path(args.out)
        except TableError as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        rendered = json.dumps(payload, indent=2) + "\n"
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_bytes(rendered.encode("utf-8"))
        print(f"wrote {args.out}", file=sys.stderr)
        return 0

    if args.json:
        sys.stdout.write(json.dumps(payload, indent=2) + "\n")
        return 0

    rows = payload["candidates"]
    shown = rows if args.limit <= 0 else rows[:args.limit]
    for row in shown:
        names = ""
        if row["first_name"] is not None:
            names = f" {row['first_name']}..{row['last_name']}"
        region = f" region={','.join(row['regions'])}" if row["regions"] else ""
        print(
            f"candidate 0x{row['addr']:08X}: {row['entries']} entries "
            f"(0x{row['first']:08X}..0x{row['last']:08X}{names}){region}"
        )
    if len(rows) > len(shown):
        print(f"... {len(rows) - len(shown)} more candidates (use --limit 0)")
    supports = (
        "each word is a decomp ARM function start"
        if starts is not None
        else "no symbol map: words are only in-image and aligned, so this is "
             "weak evidence"
    )
    print(
        f"image sha1={payload['image_sha1']} size={len(image)} "
        f"candidates={payload['counts']['candidates']} "
        f"words={payload['counts']['words']} min-entries={args.min_entries} "
        f"({supports})"
    )
    print(
        "a candidate is a word run, not a call edge: it is reported, never "
        "followed or seeded"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
