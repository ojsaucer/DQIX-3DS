#!/usr/bin/env python3
"""Independently re-check CTR-016's post-return data-tail exclusions.

The seed collector records an explicit table of exact-size functions that are
not safe to disassemble as code. This script does not trust the reason strings:
it decodes the ARM words in each function extent and checks the claims that can
be established statically:

* each stated literal-pool range lies inside the function;
* at least one PC-relative literal load targets each stated range;
* the last instruction before the tail is a return (post-return), or a BX
  whose target register was loaded from the tail and points outside the
  function (post-branch); and
* no direct B/BL/BLX target lands in the tail.

Only little-endian ARM words are decoded. Thumb code, dynamic register
branches, and branches from outside the function are out of scope; an interior
register branch other than ``BX LR`` is reported as unresolved rather than
assumed safe. The post-branch terminator is only accepted when its target is
proven to leave the function.

    python3 tools/ctr016/check_tail_exclusions.py \
        --manifest tools/ctr016/arm9_wide_seeds.json \
        --arm9 /tmp/ctr016/arm9.bin
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

TAIL_RE = re.compile(
    r"post-(?P<kind>return|branch) literal pool "
    r"0x(?P<start>[0-9A-Fa-f]+)-0x(?P<end>[0-9A-Fa-f]+)"
    r".*?\((?P<count>\d+) PC-relative load target(?:s)?; "
    r"no branch target\)"
)


class TailAuditError(ValueError):
    """The exclusion evidence is malformed or cannot be verified."""


@dataclass(frozen=True)
class TailRange:
    start: int
    end: int


@dataclass(frozen=True)
class Extent:
    name: str
    addr: int
    size: int
    reason: str
    ranges: tuple[TailRange, ...]
    expected_loads: int
    kind: str = "return"

    @property
    def end(self) -> int:
        return self.addr + self.size


@dataclass(frozen=True)
class AuditResult:
    extents: int
    passed: int
    failures: tuple[str, ...]


def parse_reason(
    name: str, reason: str
) -> tuple[tuple[TailRange, ...], int, str]:
    """Parse one auditable reason, rejecting prose we cannot check."""
    match = TAIL_RE.search(reason)
    if match is None:
        raise TailAuditError(
            f"{name}: reason is not an auditable literal-pool claim"
        )
    start = int(match.group("start"), 16)
    end = int(match.group("end"), 16)
    if end <= start:
        raise TailAuditError(f"{name}: literal-pool range is empty or reversed")
    count = int(match.group("count"))
    if count <= 0:
        raise TailAuditError(f"{name}: literal-pool claim has no load target")
    return (TailRange(start, end),), count, match.group("kind")


def load_manifest(path: Path) -> tuple[int, bytes | None, list[Extent]]:
    try:
        manifest = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise TailAuditError(f"cannot read manifest {path}: {exc}") from exc

    load_address = manifest.get("load_address")
    if not isinstance(load_address, int):
        raise TailAuditError("manifest has no integer load_address")
    copies = manifest.get("code_copies", [])
    if not isinstance(copies, list):
        raise TailAuditError("manifest code_copies must be an array")
    _code_copies.clear()
    for index, copy in enumerate(copies):
        if not isinstance(copy, dict):
            raise TailAuditError(f"code_copies[{index}] is not an object")
        runtime_start = copy.get("runtime_start")
        source_start = copy.get("source_start")
        size = copy.get("size")
        if not all(isinstance(v, int) for v in
                   (runtime_start, source_start, size)):
            raise TailAuditError(f"code_copies[{index}] needs integers")
        if size <= 0:
            raise TailAuditError(f"code_copies[{index}] has empty size")
        _code_copies.append((runtime_start, source_start, size))
    raw_arm9_sha1 = manifest.get("arm9_sha1")
    expected_sha1 = raw_arm9_sha1 if isinstance(raw_arm9_sha1, str) else None
    unsupported = manifest.get("unsupported")
    if not isinstance(unsupported, list) or not unsupported:
        raise TailAuditError("manifest has no unsupported extents")

    extents: list[Extent] = []
    for index, entry in enumerate(unsupported):
        if not isinstance(entry, dict):
            raise TailAuditError(f"unsupported entry {index} is not an object")
        name = entry.get("name")
        addr = entry.get("addr")
        size = entry.get("size")
        reason = entry.get("reason")
        if not isinstance(name, str) or not name:
            raise TailAuditError(f"unsupported entry {index} has no name")
        if not isinstance(addr, int) or not isinstance(size, int) or size <= 0:
            raise TailAuditError(f"{name}: invalid address or size")
        if not isinstance(reason, str) or not reason:
            raise TailAuditError(f"{name}: missing reason")
        ranges, expected_loads, kind = parse_reason(name, reason)
        extents.append(
            Extent(name, addr, size, reason, ranges, expected_loads, kind)
        )
    return load_address, expected_sha1, extents


# Autoload code copies: (runtime_start, source_start, size). The ITCM
# module lives below the image base, so a function there is read from the
# copy's source bytes inside the image.
_CODE_COPIES: list[tuple[int, int, int]] = []


_code_copies = _CODE_COPIES


def _source_offset(load_address: int, address: int) -> int | None:
    offset = address - load_address
    if 0 <= offset:
        return offset
    for start, source, size in _code_copies:
        if start <= address < start + size:
            return source + (address - start) - load_address
    return None


def _word_at(image: bytes, load_address: int, address: int) -> int:
    if address % 4:
        raise TailAuditError(f"unaligned ARM word address 0x{address:08X}")
    offset = _source_offset(load_address, address)
    if offset is None or offset + 4 > len(image):
        raise TailAuditError(f"ARM word outside image: 0x{address:08X}")
    return struct.unpack_from("<I", image, offset)[0]


def _sign_extend(value: int, bits: int) -> int:
    sign = 1 << (bits - 1)
    return (value ^ sign) - sign


def _literal_target(word: int, pc: int) -> int | None:
    """Return the target of LDR Rd,[pc,#imm] or None for another word."""
    # cond 01 I=0 P=1 B=0 L=1 Rn=1111; U is included in the compare.
    if (word & 0x0F7F0000) not in (0x051F0000, 0x050F0000):
        return None
    offset = word & 0xFFF
    if not (word & (1 << 23)):
        offset = -offset
    return pc + 8 + offset


def _direct_branch_target(word: int, pc: int) -> int | None:
    """Return a direct B/BL/BLX-immediate target, if this is one."""
    if (word & 0x0E000000) == 0x0A000000:  # B or BL
        offset = _sign_extend(word & 0xFFFFFF, 24) << 2
        return pc + 8 + offset
    if (word & 0xFE000000) == 0xFA000000:  # BLX immediate
        offset = _sign_extend(word & 0xFFFFFF, 24) << 2
        half = (word >> 24) & 1
        return pc + 8 + offset + (half << 1)
    return None


def _is_return(word: int) -> bool:
    if (word & 0x0FFFFFFF) == 0x012FFF1E:  # BX LR
        return True
    if (word & 0x0FFFFFFF) == 0x01A0F00E:  # MOV PC, LR
        return True
    if (word & 0x0FFF0000) == 0x08BD0000:  # LDMIA SP!, {..., PC}
        return bool(word & 0x8000)
    return False


def _is_register_branch(word: int) -> bool:
    return (word & 0x0FFFFFF0) in (0x012FFF10, 0x012FFF30)


def _format_range(ranges: tuple[TailRange, ...]) -> str:
    return ", ".join(f"0x{r.start:08X}-0x{r.end:08X}" for r in ranges)


def audit_extent(image: bytes, load_address: int, extent: Extent) -> list[str]:
    failures: list[str] = []
    function_end = extent.end
    if extent.addr % 4 or function_end % 4:
        return [f"{extent.name}: function extent is not 4-byte aligned"]
    first = _source_offset(load_address, extent.addr)
    last = _source_offset(load_address, function_end - 4)
    if (first is None or last is None
            or first + 4 > len(image) or last + 4 > len(image)):
        return [f"{extent.name}: function is not backed by image bytes"]

    for tail in extent.ranges:
        if tail.start < extent.addr or tail.end > function_end:
            failures.append(
                f"{extent.name}: tail 0x{tail.start:08X}-0x{tail.end:08X} "
                "is outside the function"
            )
        if tail.start >= tail.end:
            failures.append(f"{extent.name}: empty tail range")
    if failures:
        return failures

    code_end = min(tail.start for tail in extent.ranges)
    if code_end <= extent.addr:
        return [f"{extent.name}: tail starts before any function code"]

    # The terminator depends on the recorded kind: a post-return tail follows a
    # return; a post-branch tail follows a BX whose target register was loaded
    # from the pool and points outside the function. Either way the pool is
    # unreachable from the function's own control flow.
    terminator = _word_at(image, load_address, code_end - 4)
    interior_end = code_end - 4 if extent.kind == "branch" else code_end

    literal_targets: set[int] = set()
    loaded_from_tail: dict[int, int] = {}
    for pc in range(extent.addr, interior_end, 4):
        word = _word_at(image, load_address, pc)
        target = _literal_target(word, pc)
        if target is not None and any(
            tail.start <= target < tail.end for tail in extent.ranges
        ):
            literal_targets.add(target)
            # LDR encodes its destination in Rd (bits 15..12), not the low
            # nibble (which is part of the immediate here).
            loaded_from_tail[(word >> 12) & 0xF] = _word_at(
                image, load_address, target
            )

        branch = _direct_branch_target(word, pc)
        if branch is not None:
            for tail in extent.ranges:
                if tail.start <= branch < tail.end:
                    failures.append(
                        f"{extent.name}: branch at 0x{pc:08X} targets tail "
                        f"0x{branch:08X}"
                    )
                    break

        if _is_register_branch(word):
            rm = word & 0xF
            if rm != 14:  # BX LR is the normal return; other targets are dynamic.
                failures.append(
                    f"{extent.name}: unresolved register branch at 0x{pc:08X} "
                    f"(r{rm}), cannot prove it avoids the tail"
                )

    if extent.kind == "branch":
        if (terminator & 0x0FFFFFF0) != 0x012FFF10:
            failures.append(
                f"{extent.name}: word before tail 0x{code_end - 4:08X} is not "
                "a BX register branch"
            )
        else:
            rm = terminator & 0xF
            if rm == 14:
                failures.append(
                    f"{extent.name}: post-branch claim ends in BX LR, which "
                    "is a return"
                )
            elif rm not in loaded_from_tail:
                failures.append(
                    f"{extent.name}: final branch uses r{rm}, which no "
                    "PC-relative load from the tail defines"
                )
            elif extent.addr <= loaded_from_tail[rm] < extent.end:
                failures.append(
                    f"{extent.name}: final branch target "
                    f"0x{loaded_from_tail[rm]:08X} lies inside the function"
                )
    elif not _is_return(terminator):
        failures.append(
            f"{extent.name}: word before tail 0x{code_end - 4:08X} is not a return"
        )

    # Scan the rest of the image for an external direct branch into the tail.
    # The function's own words were already checked above; skip them here so a
    # bad branch is reported once rather than twice.
    for pc in range(load_address, load_address + len(image) - 3, 4):
        if extent.addr <= pc < code_end:
            continue
        word = _word_at(image, load_address, pc)
        branch = _direct_branch_target(word, pc)
        if branch is None:
            continue
        for tail in extent.ranges:
            if tail.start <= branch < tail.end:
                failures.append(
                    f"{extent.name}: external branch at 0x{pc:08X} targets "
                    f"tail 0x{branch:08X}"
                )
                break

    for tail in extent.ranges:
        if not any(tail.start <= target < tail.end for target in literal_targets):
            failures.append(
                f"{extent.name}: no PC-relative literal load targets "
                f"0x{tail.start:08X}-0x{tail.end:08X}"
            )
    if len(literal_targets) != extent.expected_loads:
        failures.append(
            f"{extent.name}: {len(literal_targets)} distinct literal targets in "
            f"{_format_range(extent.ranges)}, reason says "
            f"{extent.expected_loads}"
        )
    return failures


def audit(manifest_path: Path, arm9_path: Path) -> AuditResult:
    load_address, expected_sha1, extents = load_manifest(manifest_path)
    try:
        image = arm9_path.read_bytes()
    except OSError as exc:
        raise TailAuditError(f"cannot read ARM9 {arm9_path}: {exc}") from exc
    if expected_sha1:
        actual = hashlib.sha1(image).hexdigest()
        if actual != expected_sha1:
            raise TailAuditError(
                f"ARM9 SHA-1 is {actual}, manifest expects {expected_sha1}"
            )

    failures: list[str] = []
    passed = 0
    for extent in extents:
        extent_failures = audit_extent(image, load_address, extent)
        if extent_failures:
            failures.extend(extent_failures)
        else:
            passed += 1
    return AuditResult(len(extents), passed, tuple(failures))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--manifest",
        type=Path,
        default=Path(__file__).with_name("arm9_wide_seeds.json"),
    )
    parser.add_argument("--arm9", type=Path, required=True)
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    try:
        result = audit(args.manifest, args.arm9)
    except TailAuditError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if args.json:
        print(
            json.dumps(
                {
                    "extents": result.extents,
                    "passed": result.passed,
                    "failures": list(result.failures),
                },
                indent=2,
            )
        )
    else:
        print(
            f"tail audit: extents={result.extents} passed={result.passed} "
            f"failures={len(result.failures)}"
        )
        for failure in result.failures:
            print(f"  {failure}", file=sys.stderr)
    return 0 if not result.failures else 1


if __name__ == "__main__":
    raise SystemExit(main())
