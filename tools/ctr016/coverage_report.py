#!/usr/bin/env python3
"""Report recompiled-versus-entry-reachable coverage for the M2 baseline.

A function is *banked* when a committed CTR-016 seed manifest lists it, because
that means the emitter produced a generated body for it. It is *entry-reachable*
when the depth-bounded direct-branch plus PC-relative-literal closure from the
reset path names it (`docs/re/ARM9_ENTRY.md` section 2). This tool unions the
banked addresses of every supplied manifest, compares them with a closure file
produced outside this repository (or with a bare count), and prints counts, the
addresses and symbol names that fall outside the closure, and two percentages.

`ratio` is `banked/reachable`: what fraction of the closure is banked. It is
the figure `--floor` gates on. `coverage` is `reachable/banked`: how much of
the bank the closure actually reaches, which is what "bank coverage" means.
They are different questions and only coincide when the closure is at least as
large as the bank: the ITCM closure (9 of its 38-function bank) has
`ratio=100.0%` and `coverage=23.7%`, so `coverage` is the one to quote for a
bank that is larger than its closure. In count-only mode every banked
function is assumed entry-reachable, so `coverage` reads 100.0%.

It prints addresses, symbol names, sizes and counts only: never game bytes,
never a disassembly, never string contents. It writes no files at all.

A banked function is **not** gate evidence. This tool never runs a generated
body; a differential PASS still needs the pinned ARM9 image (CTR-062/OA-016)
and CTR-050's constructor closure.

    python3 tools/ctr016/coverage_report.py \
        --bank tools/ctr016/arm9_reset_seeds.json \
        --bank tools/ctr016/itcm_reset_seeds.json \
        --bank tools/ctr016/arm9_wide_seeds.json \
        --reachable-count 1421
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any

SHA1_RE = re.compile(r"^[0-9a-fA-F]{40}$")
GATE_NOTE = (
    "a banked function is not gate evidence: the M2 gate still needs the "
    "pinned ARM9 image (CTR-062/OA-016) and CTR-050's closure"
)
COUNT_ONLY_NOTE = (
    "count-only input: every banked function is assumed entry-reachable; pass "
    "--reachable so membership is reported exactly"
)


class CoverageError(ValueError):
    """The supplied manifests, closure or options cannot produce a report."""


@dataclass(frozen=True)
class Function:
    addr: int
    size: int
    name: str


@dataclass(frozen=True)
class Bank:
    source: str
    image_sha1: str | None
    functions: tuple[Function, ...]


@dataclass(frozen=True)
class Closure:
    source: str
    image_sha1: str
    functions: tuple[Function, ...]


@dataclass(frozen=True)
class Report:
    banked: int
    reachable: int
    banked_in_reachable: int
    unbanked: int
    ratio: float
    banked_not_reachable: tuple[Function, ...]
    repeated: int
    count_only: bool
    images: tuple[str, ...]

    @property
    def coverage(self) -> float:
        """Percentage of the bank the closure reaches (0 with no bank)."""

        if self.banked == 0:
            return 0.0
        return 100.0 * self.banked_in_reachable / self.banked

    def line(self) -> str:
        return (
            f"banked={self.banked} reachable={self.reachable} "
            f"ratio={self.ratio:.1f}% unbanked={self.unbanked} "
            f"banked-not-reachable={len(self.banked_not_reachable)} "
            f"coverage={self.coverage:.1f}%"
        )


def _object(path: Path, what: str) -> dict[str, Any]:
    try:
        text = path.read_text(encoding="utf-8")
    except OSError as exc:
        raise CoverageError(f"cannot read {what} {path}: {exc}") from exc
    try:
        payload = json.loads(text)
    except json.JSONDecodeError as exc:
        raise CoverageError(f"invalid JSON in {what} {path}: {exc}") from exc
    if not isinstance(payload, dict):
        raise CoverageError(f"{what} {path} root must be an object")
    return payload


def _integer(value: Any, field: str, where: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise CoverageError(f"{where}: {field} is not an integer")
    return value


def _text(value: Any, field: str, where: str) -> str:
    if not isinstance(value, str) or not value:
        raise CoverageError(f"{where}: {field} must be a non-empty string")
    return value


def _sha1(value: Any, field: str) -> str:
    text = _text(value, field, field)
    if not SHA1_RE.fullmatch(text):
        raise CoverageError(f"{field} must be exactly 40 hexadecimal characters")
    return text.lower()


def _rows(payload: dict[str, Any], where: str) -> list[dict[str, Any]]:
    rows = payload.get("functions")
    if not isinstance(rows, list) or not rows:
        raise CoverageError(f"{where}: functions must be a non-empty array")
    return rows


def _function(row: Any, where: str) -> Function:
    if not isinstance(row, dict):
        raise CoverageError(f"{where} must be an object")
    name = _text(row.get("name"), "name", where)
    addr = _integer(row.get("addr"), "addr", where)
    size = _integer(row.get("size"), "size", where)
    if addr <= 0 or addr % 4 != 0:
        raise CoverageError(f"{where} ({name}) address is not positive and 4-byte aligned")
    if size <= 0 or size % 4 != 0:
        raise CoverageError(f"{where} ({name}) size is not positive and 4-byte aligned")
    return Function(addr=addr, size=size, name=name)


def load_bank(path: Path) -> Bank:
    """Read one seed manifest; only its address/name/size rows are used."""

    payload = _object(path, "seed manifest")
    sha1 = payload.get("arm9_sha1")
    if sha1 is not None:
        sha1 = _sha1(sha1, f"{path}: arm9_sha1")
    seen: set[int] = set()
    functions: list[Function] = []
    for index, row in enumerate(_rows(payload, str(path))):
        function = _function(row, f"{path}: functions[{index}]")
        if function.addr in seen:
            raise CoverageError(
                f"{path}: functions[{index}] ({function.name}) repeats address "
                f"0x{function.addr:08x} inside one manifest"
            )
        seen.add(function.addr)
        functions.append(function)
    return Bank(str(path), sha1, tuple(functions))


def load_closure(path: Path) -> Closure:
    """Read a closure file produced outside this repository."""

    payload = _object(path, "closure")
    sha1 = _sha1(payload.get("image_sha1"), f"{path}: image_sha1")
    seen: set[int] = set()
    functions: list[Function] = []
    for index, row in enumerate(_rows(payload, str(path))):
        function = _function(row, f"{path}: functions[{index}]")
        if function.addr in seen:
            raise CoverageError(
                f"{path}: functions[{index}] ({function.name}) repeats address "
                f"0x{function.addr:08x}; a closure names each function once"
            )
        seen.add(function.addr)
        functions.append(function)
    return Closure(str(path), sha1, tuple(functions))


def _check_image(expect: str | None, banks: list[Bank],
                 closure: Closure | None) -> tuple[str, ...]:
    images = [bank.image_sha1 for bank in banks if bank.image_sha1 is not None]
    if closure is not None:
        images.append(closure.image_sha1)
    if expect is None:
        return tuple(sorted(set(images)))
    wanted = expect.lower()
    for bank in banks:
        if bank.image_sha1 is None:
            raise CoverageError(
                f"{bank.source} has no arm9_sha1 to compare with "
                "--expect-image-sha1"
            )
        if bank.image_sha1 != wanted:
            raise CoverageError(
                f"{bank.source} names image {bank.image_sha1}, not the "
                f"expected {wanted}"
            )
    if closure is not None and closure.image_sha1 != wanted:
        raise CoverageError(
            f"{closure.source} names image {closure.image_sha1}, not the "
            f"expected {wanted}"
        )
    return (wanted,)


def build_report(banks: list[Bank], closure: Closure | None,
                 reachable_count: int | None,
                 expect_sha1: str | None = None) -> Report:
    """Union the banked addresses and compare them with the reachable set."""

    if not banks:
        raise CoverageError("at least one --bank manifest is required")
    if (closure is None) == (reachable_count is None):
        raise CoverageError(
            "pass exactly one of --reachable or --reachable-count"
        )
    if reachable_count is not None and reachable_count <= 0:
        raise CoverageError("--reachable-count must be positive")

    images = _check_image(expect_sha1, banks, closure)

    banked: dict[int, Function] = {}
    repeated = 0
    for bank in banks:
        for function in bank.functions:
            if function.addr in banked:
                repeated += 1
                continue
            banked[function.addr] = function

    if closure is not None:
        reachable = {function.addr: function for function in closure.functions}
        total = len(reachable)
        inside = [row for addr, row in banked.items() if addr in reachable]
        outside = tuple(
            sorted(
                (row for addr, row in banked.items() if addr not in reachable),
                key=lambda row: (row.addr, row.name),
            )
        )
        banked_in_reachable = len(inside)
        unbanked = total - banked_in_reachable
        count_only = False
    else:
        assert reachable_count is not None
        total = reachable_count
        if len(banked) > total:
            raise CoverageError(
                f"{len(banked)} banked functions exceed {total} reachable "
                "ones; at least one input is the wrong set"
            )
        outside = ()
        banked_in_reachable = len(banked)
        unbanked = total - banked_in_reachable
        count_only = True

    return Report(
        banked=len(banked),
        reachable=total,
        banked_in_reachable=banked_in_reachable,
        unbanked=unbanked,
        ratio=100.0 * banked_in_reachable / total,
        banked_not_reachable=outside,
        repeated=repeated,
        count_only=count_only,
        images=images,
    )


def render(report: Report) -> str:
    lines = [report.line()]
    if report.count_only:
        lines.append(COUNT_ONLY_NOTE)
    if report.repeated:
        lines.append(
            f"{report.repeated} address(es) appear in more than one manifest "
            "and count once"
        )
    if report.banked_not_reachable:
        lines.append(
            "banked but absent from the closure (a contradiction to "
            "investigate, not coverage):"
        )
        for function in report.banked_not_reachable:
            lines.append(
                f"  banked-not-reachable: 0x{function.addr:08x} "
                f"{function.name} ({function.size} B)"
            )
    lines.append(GATE_NOTE)
    return "\n".join(lines)


def payload(report: Report) -> dict[str, Any]:
    return {
        "banked": report.banked,
        "reachable": report.reachable,
        "banked_in_reachable": report.banked_in_reachable,
        "unbanked": report.unbanked,
        "ratio": round(report.ratio, 1),
        "coverage": round(report.coverage, 1),
        "count_only": report.count_only,
        "repeated": report.repeated,
        "images": list(report.images),
        "banked_not_reachable": [
            {"addr": function.addr, "name": function.name, "size": function.size}
            for function in report.banked_not_reachable
        ],
        "gate_evidence": False,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--bank",
        type=Path,
        action="append",
        default=[],
        required=True,
        help="committed seed manifest; repeat for every bank",
    )
    parser.add_argument("--reachable", type=Path, help="closure file")
    parser.add_argument(
        "--reachable-count",
        type=int,
        help="number of entry-reachable functions, when no closure file exists",
    )
    parser.add_argument(
        "--floor",
        type=float,
        help="fail (exit 1) when the ratio is below this percentage",
    )
    parser.add_argument("--json", action="store_true", help="one JSON object")
    parser.add_argument(
        "--expect-image-sha1",
        help="require every manifest and closure to name this ARM9 image",
    )
    args = parser.parse_args(argv)

    try:
        if args.floor is not None and not 0.0 <= args.floor <= 100.0:
            raise CoverageError("--floor must be between 0 and 100")
        expect = None
        if args.expect_image_sha1 is not None:
            expect = _sha1(args.expect_image_sha1, "--expect-image-sha1")
        banks = [load_bank(path) for path in args.bank]
        closure = load_closure(args.reachable) if args.reachable else None
        report = build_report(banks, closure, args.reachable_count, expect)
    except CoverageError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if args.json:
        print(json.dumps(payload(report), indent=2, sort_keys=True))
    else:
        print(render(report))
    if args.floor is not None and report.ratio < args.floor:
        print(
            f"below floor: ratio={report.ratio:.1f}% floor={args.floor:.1f}%",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
