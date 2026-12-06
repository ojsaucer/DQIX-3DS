#!/usr/bin/env python3
"""Independently re-derive data-in-code tails and branch escapes from the image.

The hand-recorded table in ``collect_arm9_symbols.py`` is evidence, not an
answer here: this module decodes the supplied ARM9 image itself, finds each
extent's final control transfer, and records the in-extent words that are
targets of PC-relative literal loads after it -- the literal pool the finder
must not disassemble. It also records every in-body ``B`` whose target leaves
the extent.

A PC-relative address computation, `add rD, pc, #imm` (the `adr` pseudo-
instruction), addresses a pool word the same way a `ldr rX, [pc, #imm]` does,
so both forms join the tail. Words after an extent's last transfer that no
such load reaches are counted as **assumed data**: the count says how much of
the audit rests on assuming them, and they are never called proven data. The
"no branch target" clause is checked against the branch and call sites of
**every audited extent**, not only the extents that own a tail.

Output holds addresses, sizes, names and counts only; image bytes and string
contents are never printed or written. A tail is refused (and counted as a
contradiction) if a branch or call site targets the pool, because then those
words are code, not data. Targets decoded from inside a refused pool are not
treated as evidence, since those words are data.

The hand-recorded table is window-bound: `--validate-known` compares it only
where it was measured, `0x0208C000:0x0208E800` on the USA image, where it
reproduces as `recorded=20 matched=20 differences=0`. In any other window
those 20 extents are outside the audit's set, so the comparison reports
`matched=0 differences=20`; that is a window mismatch, not a disagreement.
The audit's own figures are window-dependent too (47 extents, 21 tails,
`indirect=24` in the hand window; 48, 21, 90 in the reset window
`0x02000800:0x02004000`), so the comparison line names the window it ran in
and the JSON records it.

    python3 tools/ctr016/audit_extents.py --arm9 arm9.bin \
        --symbols references/dqix-decomp/config/usa/arm9/symbols.txt \
        --window 0x0208C000:0x0208E800 --validate-known

The decomp symbol map contains overlapping extents (the USA map has
`func_020c0e9c` overlapping `Mat2x2_ApplyScale`), which made a whole-image
audit impossible. `--skip-overlaps` drops the later extent of such a pair,
records every dropped extent (name, address, size and the extent it collided
with) in the JSON, and audits every remaining extent; the default still
refuses an overlap, so a skip is always explicit and never silent.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from types import ModuleType
from typing import Any, Iterable

ROOT = Path(__file__).resolve().parents[2]
MODULE_DIR = Path(__file__).resolve().parent
DEFAULT_LOAD_ADDRESS = 0x02000000
SHA1_RE = re.compile(r"^[0-9a-fA-F]{40}$")
WINDOW_RE = re.compile(r"^0x(?P<start>[0-9A-Fa-f]+):0x(?P<end>[0-9A-Fa-f]+)$")
_MODULES: dict[str, ModuleType] = {}


class ExtentError(ValueError):
    """The supplied image, extents or output path cannot be audited safely."""


@dataclass(frozen=True)
class Extent:
    """One exact-size function extent from the symbol map."""

    name: str
    addr: int
    size: int

    @property
    def end(self) -> int:
        return self.addr + self.size


@dataclass(frozen=True)
class Tail:
    """A literal pool that follows an extent's final control transfer."""

    addr: int
    size: int
    tail_start: int
    tail_end: int
    load_targets: int
    reason: str


@dataclass(frozen=True)
class Escape:
    """An in-body branch whose target leaves the extent."""

    name: str
    pc: int
    target: int
    reason: str


@dataclass(frozen=True)
class SkippedExtent:
    """An extent dropped because it overlaps an already-audited extent.

    The decomp symbol map has at least one such pair (`func_020c0e9c` and
    `Mat2x2_ApplyScale`), so a whole-image audit cannot accept every row.
    Skipping is requested explicitly (`--skip-overlaps`) and both extents are
    named, so the coverage claim can state what it left out.
    """

    name: str
    addr: int
    size: int
    overlapped_with: str

    def manifest(self) -> dict[str, Any]:
        return {
            "name": self.name,
            "addr": self.addr,
            "size": self.size,
            "overlapped_with": self.overlapped_with,
        }


@dataclass(frozen=True)
class KnownComparison:
    """Agreement between this audit and the hand-recorded tail table.

    `window` is the code window the comparison covers: the hand table is only
    admissible inside the window it was measured in, so the window travels
    with the result instead of being implied.
    """

    recorded: int
    matched: int
    differences: tuple[str, ...]
    window: tuple[int, int]


@dataclass(frozen=True)
class ExtentAudit:
    image_sha1: str
    load_address: int
    size: int
    extents: tuple[Extent, ...]
    tails: tuple[Tail, ...]
    escapes: tuple[Escape, ...]
    indirect: int
    assumed_data: int
    contradictions: tuple[str, ...]
    skipped: tuple[SkippedExtent, ...] = ()

    def manifest(self) -> dict[str, Any]:
        return {
            "image_sha1": self.image_sha1,
            "load_address": self.load_address,
            "size": self.size,
            "extents": [
                {
                    "addr": tail.addr,
                    "size": tail.size,
                    "tail_start": tail.tail_start,
                    "tail_end": tail.tail_end,
                    "load_targets": tail.load_targets,
                    "reason": tail.reason,
                }
                for tail in self.tails
            ],
            "escapes": [
                {
                    "name": escape.name,
                    "pc": escape.pc,
                    "target": escape.target,
                    "reason": escape.reason,
                }
                for escape in self.escapes
            ],
            "skipped": [extent.manifest() for extent in self.skipped],
            "counts": {
                "extents": len(self.extents),
                "skipped": len(self.skipped),
                "tails": len(self.tails),
                "escapes": len(self.escapes),
                "indirect": self.indirect,
                "assumed_data": self.assumed_data,
                "contradictions": len(self.contradictions),
            },
        }


def _load(name: str) -> ModuleType:
    """Load a sibling tool module read-only, by path so no package is needed."""

    if name in _MODULES:
        return _MODULES[name]
    path = MODULE_DIR / f"{name}.py"
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise ExtentError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    # A dataclass declaration resolves its module through sys.modules, so the
    # module must be registered before its body runs.
    sys.modules[name] = module
    spec.loader.exec_module(module)
    _MODULES[name] = module
    return module


def tail_pattern() -> re.Pattern[str]:
    """The generator's admissible reason shape, imported rather than copied."""

    return _load("gen_wide_bank").TAIL_RE


def word_at(image: bytes, load_address: int, address: int) -> int | None:
    """Return one aligned little-endian word inside the image, else None."""

    offset = address - load_address
    if offset < 0 or offset % 4 or offset + 4 > len(image):
        return None
    return int.from_bytes(image[offset:offset + 4], "little")


def _signed_24(value: int) -> int:
    if value & 0x00800000:
        return value - 0x01000000
    return value


def _destination(word: int, pc: int) -> int:
    return (pc + 8 + (_signed_24(word & 0x00FFFFFF) << 2)) & 0xFFFFFFFC


def branch_target(word: int, pc: int) -> int | None:
    """Return the target of a plain ARM ``B``, else None.

    BL (bit 24) and BLX immediate (condition 0xF) are calls: the bank
    dispatches them, and only a branch that leaves the function is an
    escape. Reading a call as a branch would record every call site.
    """

    if (word >> 25) & 0b111 != 0b101:
        return None
    if (word >> 24) & 1:
        return None
    if word >> 28 == 0xF:
        return None
    return _destination(word, pc)


def call_target(word: int, pc: int) -> int | None:
    """Return the target of a BL or BLX-immediate call, else None."""

    if (word >> 25) & 0b111 != 0b101:
        return None
    if word >> 28 == 0xF:
        return _destination(word, pc) + (((word >> 24) & 1) << 1)
    if (word >> 24) & 1:
        return _destination(word, pc)
    return None


def terminator_kind(word: int, pc: int) -> str | None:
    """Classify a control transfer that ends an extent: branch or return."""

    if branch_target(word, pc) is not None:
        return "branch"
    if word & 0x0FFFFFF0 == 0x012FFF10:  # bx rX
        return "return"
    if (word >> 25) & 0b111 == 0b100 and (word >> 20) & 1 and word & 0x8000:
        return "return"  # ldm/pop {..., pc}
    if (word >> 26) & 0b11 == 0b01 and (word >> 25) & 1 == 0:
        if (word >> 24) & 1 and (word >> 20) & 1:
            if not (word >> 22) & 1 and (word >> 12) & 0xF == 15:
                return "return"  # ldr pc, [Rn, #imm]
    if (word >> 26) & 0b11 == 0 and (word >> 25) & 1 == 0:
        if (word >> 21) & 0xF == 0b1101:
            if (word >> 12) & 0xF == 15 and not (word >> 20) & 1:
                return "return"  # mov pc, rX
    return None


def literal_target(word: int, pc: int) -> int | None:
    """Return the target of ``ldr rX, [pc, #imm]``, else None."""

    if (word >> 26) & 0b11 != 0b01:  # single data transfer
        return None
    if (word >> 25) & 1:  # register offset, not a literal pool
        return None
    if not (word >> 24) & 1:  # P must be set: [pc, #imm]
        return None
    if (word >> 22) & 1:  # byte access, not a word
        return None
    if not (word >> 20) & 1:  # store, not a load
        return None
    if (word >> 16) & 0xF != 15:  # base must be pc
        return None
    if (word >> 12) & 0xF == 15:  # ldr pc is a transfer, not a literal
        return None
    offset = word & 0xFFF
    if not (word >> 23) & 1:  # U clear: subtract
        offset = -offset
    return pc + 8 + offset


def pc_address_target(word: int, pc: int) -> int | None:
    """Return the address an ``add rD, pc, #imm`` (``adr``) computes.

    The assembler encodes ``adr rD, label`` as that data-processing immediate
    instruction, so a pool word reached only by one is the same data tail as
    one reached by ``ldr rX, [pc, #imm]``. Only a forward result can be a
    post-terminator pool word, which the caller decides; a ``sub`` form is
    still decoded so the rule reads the same for both.
    """

    if word >> 28 == 0xF:  # unconditional space, not data processing
        return None
    if (word >> 26) & 0b11:  # not an immediate data-processing op
        return None
    if not (word >> 25) & 1:  # register form, not an immediate
        return None
    if (word >> 20) & 1:  # S set: flags are computed, not an address
        return None
    if (word >> 16) & 0xF != 15:  # base must be pc
        return None
    if (word >> 12) & 0xF == 15:  # writes pc: a transfer, not an address
        return None
    opcode = (word >> 21) & 0xF
    if opcode not in (0b0010, 0b0100):  # SUB, ADD
        return None
    rotate = ((word >> 8) & 0xF) * 2
    immediate = word & 0xFF
    value = ((immediate >> rotate)
             | (immediate << (32 - rotate))) & 0xFFFFFFFF
    if opcode == 0b0100:
        return pc + 8 + value
    return pc + 8 - value


def is_indirect_transfer(word: int) -> bool:
    """True when a word transfers control through a register (counted only)."""

    if word & 0x0FFFFFF0 in (0x012FFF10, 0x012FFF30):
        return True
    if (word >> 26) & 0b11 == 0 and (word >> 25) & 1 == 0:
        if (word >> 21) & 0xF == 0b1101:
            if (word >> 12) & 0xF == 15 and not (word >> 20) & 1:
                return True
    if (word >> 26) & 0b11 == 0b01 and (word >> 25) & 1 == 0 and (word >> 20) & 1:
        if (word >> 12) & 0xF == 15 and (word >> 16) & 0xF != 15:
            return True
    if (word >> 25) & 0b111 == 0b100 and (word >> 20) & 1 and word & 0x8000:
        if (word >> 16) & 0xF != 13:
            return True
    return False


def render_reason(kind: str, tail_start: int, tail_end: int, load_targets: int,
                  pattern: re.Pattern[str]) -> str:
    """Render the generator's reason shape and prove it round-trips."""

    plural = "" if load_targets == 1 else "s"
    reason = (
        f"post-{kind} literal pool 0x{tail_start:08X}-0x{tail_end:08X} "
        f"({load_targets} PC-relative load target{plural}; no branch target)"
    )
    match = pattern.fullmatch(reason)
    if match is None:
        raise ExtentError(f"rendered reason is not admissible: {reason}")
    if (int(match.group("start"), 16) != tail_start
            or int(match.group("end"), 16) != tail_end
            or int(match.group("count")) != load_targets):
        raise ExtentError("rendered reason does not round-trip")
    return reason


def extents_from_symbols(text: str, load_address: int,
                         size: int) -> tuple[Extent, ...]:
    """Select exact-size ARM functions that fit inside the image."""

    pattern = _load("collect_arm9_symbols").FUNCTION_RE
    image_end = load_address + size
    extents: list[Extent] = []
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
        match = pattern.match(stripped)
        if match is None or match.group("mode") != "arm":
            continue
        addr = int(match.group("addr"), 16)
        extent_size = int(match.group("size"), 16)
        if extent_size <= 0 or addr < load_address or addr + extent_size > image_end:
            continue
        extents.append(Extent(match.group("name"), addr, extent_size))
    return tuple(extents)


def referenced_final(extent: Extent,
                     decoded: list[tuple[int, int]]) -> tuple[int, str, int] | None:
    """Return the transfer after which every word is load-reached.

    A literal pool can itself decode as branches (overlay 31's SHA-1
    constants are `bpl`/`bgt`), so ``the last control transfer`` in the
    extent may be a pool word, and the real return then owns no tail. In this
    mode the candidate is the **earliest** terminator whose following words
    are every one a target of a PC-relative load taken before it; words that
    no load reaches (assumed data) still yield no candidate, exactly as
    before. The default mode keeps the recorded ARM9 figures unchanged.
    """

    terminators: list[tuple[int, str, int]] = []
    for index, (pc, word) in enumerate(decoded):
        kind = terminator_kind(word, pc)
        if kind is not None:
            terminators.append((index, kind, pc))
    for index, kind, pc in terminators:
        targets: set[int] = set()
        for load_pc, word in decoded:
            if load_pc >= pc:
                continue
            target = literal_target(word, load_pc)
            if target is None:
                target = pc_address_target(word, load_pc)
            if target is not None:
                targets.add(target)
        words = range(pc + 4, extent.end, 4)
        if not targets or not all(address in targets for address in words):
            continue
        return (index, kind, pc)
    return None


def audit(image: bytes, load_address: int, extents: Iterable[Extent],
          *, reason_pattern: re.Pattern[str] | None = None,
          skip_overlaps: bool = False,
          tail_mode: str = "last") -> ExtentAudit:
    """Derive tails and escapes for every supplied extent from the image.

    An overlapping pair is refused by default. With `skip_overlaps` the later
    extent of each pair is dropped and recorded in ``skipped``, while every
    other extent is audited, so the result can account for every input row.
    """

    pattern = tail_pattern() if reason_pattern is None else reason_pattern
    if tail_mode not in ("last", "referenced"):
        raise ExtentError(f"unknown tail mode {tail_mode!r}")
    if not image or load_address % 4 or len(image) % 4:
        raise ExtentError("the image must be non-empty and 4-byte aligned")
    ordered = sorted(extents, key=lambda extent: (extent.addr, extent.size, extent.name))
    if not ordered:
        raise ExtentError("no extents to audit")
    image_end = load_address + len(image)
    for extent in ordered:
        if extent.size <= 0 or extent.size % 4 or extent.addr % 4:
            raise ExtentError(f"{extent.name} is not a positive 4-aligned extent")
        if extent.addr < load_address or extent.end > image_end:
            raise ExtentError(f"{extent.name} lies outside the image")
    kept: list[Extent] = []
    skipped: list[SkippedExtent] = []
    for extent in ordered:
        if kept and extent.addr < kept[-1].end:
            if not skip_overlaps:
                raise ExtentError(f"{kept[-1].name} and {extent.name} overlap")
            skipped.append(
                SkippedExtent(extent.name, extent.addr, extent.size,
                               kept[-1].name))
            continue
        kept.append(extent)
    ordered = tuple(kept)

    bodies: list[tuple[Extent, list[tuple[int, int]], tuple[int, str, int] | None]] = []
    for extent in ordered:
        decoded: list[tuple[int, int]] = []
        for address in range(extent.addr, extent.end, 4):
            word = word_at(image, load_address, address)
            if word is None:
                raise ExtentError(f"{extent.name} at {address:#010x} is outside the image")
            decoded.append((address, word))
        final: tuple[int, str, int] | None = None
        if tail_mode == "referenced":
            final = referenced_final(extent, decoded)
        else:
            for index, (pc, word) in enumerate(decoded):
                kind = terminator_kind(word, pc)
                if kind is not None:
                    final = (index, kind, pc)
        bodies.append((extent, decoded, final))

    branch_rows: list[tuple[Extent, int, int, int]] = []
    call_rows: list[tuple[Extent, int, int, int]] = []
    indirect = 0
    for extent, decoded, _ in bodies:
        for index, (pc, word) in enumerate(decoded):
            if is_indirect_transfer(word):
                indirect += 1
            target = branch_target(word, pc)
            if target is not None:
                branch_rows.append((extent, index, pc, target))
            call = call_target(word, pc)
            if call is not None:
                call_rows.append((extent, index, pc, call))

    candidates: list[tuple[Extent, int, str, int, int, int]] = []
    assumed_data = 0
    for extent, decoded, final in bodies:
        if final is None:
            continue
        _, kind, terminator_pc = final
        pool = set()
        for pc, word in decoded:
            target = literal_target(word, pc)
            if target is None:
                # `adr rD, label` is `add rD, pc, #imm`: the same pool edge.
                target = pc_address_target(word, pc)
            if target is None or target % 4:
                continue
            if terminator_pc < target < extent.end:
                pool.add(target)
        # Words after the last transfer that no PC-relative load reaches are
        # assumed data: counted, never called proven data.
        for address in range(terminator_pc + 4, extent.end, 4):
            if address not in pool:
                assumed_data += 1
        if not pool:
            continue
        candidates.append(
            (extent, len(pool), kind, min(pool), max(pool) + 3, terminator_pc))

    data_words: set[int] = set()
    for _, _, _, tail_start, tail_end, _ in candidates:
        data_words.update(range(tail_start, tail_end, 4))

    contradictions: list[str] = []
    tails: list[Tail] = []
    for extent, count, kind, tail_start, tail_end, _ in candidates:
        # Every audited extent's branch and call rows are checked, not only
        # the rows of the extent that owns this tail: a branch from any
        # audited body into the range makes the words code, not data.
        intruders = [
            (pc, target)
            for _, _, pc, target in branch_rows + call_rows
            if tail_start <= target <= tail_end and pc not in data_words
        ]
        if intruders:
            contradictions.append(
                f"{extent.name} pool 0x{tail_start:08X}-0x{tail_end:08X} is the "
                f"target of {len(intruders)} branch/call site(s) inside the image, "
                f"e.g. 0x{intruders[0][0]:08X}; refusing the tail"
            )
            continue
        tails.append(
            Tail(
                addr=extent.addr,
                size=extent.size,
                tail_start=tail_start,
                tail_end=tail_end,
                load_targets=count,
                reason=render_reason(kind, tail_start, tail_end, count, pattern),
            )
        )

    escapes: list[Escape] = []
    for extent, index, pc, target in sorted(
            branch_rows, key=lambda row: (row[0].addr, row[2], row[3])):
        final = next(body[2] for body in bodies if body[0] is extent)
        if final is not None and index >= final[0]:
            continue  # the final branch is the extent's tail transfer
        if extent.addr <= target < extent.end:
            continue
        if target % 4 or not load_address <= target < image_end:
            continue
        if any(other is not extent and other.addr <= target < other.end
               for other in ordered):
            continue
        if pc in data_words:
            continue
        escapes.append(
            Escape(
                name=extent.name,
                pc=pc,
                target=target,
                reason="in-body branch leaves the function to unlisted code",
            )
        )

    return ExtentAudit(
        image_sha1=hashlib.sha1(image).hexdigest(),
        load_address=load_address,
        size=len(image),
        extents=tuple(ordered),
        tails=tuple(sorted(tails, key=lambda tail: tail.addr)),
        escapes=tuple(escapes),
        indirect=indirect,
        assumed_data=assumed_data,
        contradictions=tuple(contradictions),
        skipped=tuple(skipped),
    )


def compare_known(result: ExtentAudit, load_address: int,
                  size: int,
                  window: tuple[int, int] | None = None) -> KnownComparison:
    """Compare the audit with the hand-recorded table without trusting it.

    The hand table is admissible only inside the window it was measured in
    (`0x0208C000:0x0208E800` on the USA image); another window reports
    every row as a difference, which is a window mismatch. The window is
    part of the result so no comparison can be quoted without it.
    """

    recorded = _load("collect_arm9_symbols").UNSUPPORTED_EXTENTS
    pattern = tail_pattern()
    ours = {tail.addr: tail for tail in result.tails}
    image_end = load_address + size
    counted = 0
    matched = 0
    differences: list[str] = []
    for addr, reason in sorted(recorded.items()):
        if addr < load_address or addr + 4 > image_end:
            continue
        counted += 1
        match = pattern.fullmatch(reason)
        if match is None:
            differences.append(f"0x{addr:08X}: recorded reason is not admissible")
            continue
        start = int(match.group("start"), 16)
        end = int(match.group("end"), 16)
        count = int(match.group("count"))
        tail = ours.get(addr)
        if tail is None:
            differences.append(
                f"0x{addr:08X}: recorded 0x{start:08X}-0x{end:08X} x{count}, "
                "audited none"
            )
            continue
        if (tail.tail_start, tail.tail_end, tail.load_targets) != (start, end, count):
            differences.append(
                f"0x{addr:08X}: recorded 0x{start:08X}-0x{end:08X} x{count}, "
                f"audited 0x{tail.tail_start:08X}-0x{tail.tail_end:08X} "
                f"x{tail.load_targets}"
            )
            continue
        matched += 1
    covered = (window if window is not None
               else (load_address, load_address + size))
    return KnownComparison(counted, matched, tuple(differences), covered)


def _hex_int(text: str) -> int:
    try:
        return int(text, 0)
    except ValueError as exc:
        raise argparse.ArgumentTypeError(f"not an integer: {text!r}") from exc


def _window(text: str) -> tuple[int, int]:
    match = WINDOW_RE.fullmatch(text.strip())
    if match is None:
        raise argparse.ArgumentTypeError("expected a LO:HI hexadecimal range")
    start = int(match.group("start"), 16)
    end = int(match.group("end"), 16)
    if end <= start:
        raise argparse.ArgumentTypeError("the window is empty")
    return start, end


def _refuse_repository_path(path: Path) -> None:
    try:
        resolved = path.resolve()
    except OSError:
        resolved = path.absolute()
    if resolved.is_relative_to(ROOT):
        raise ExtentError(f"{path} is inside the repository; write the audit elsewhere")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--arm9", type=Path, required=True,
                        help="decompressed ARM9 image")
    parser.add_argument("--load-address", type=_hex_int, default=DEFAULT_LOAD_ADDRESS,
                        help="runtime address of the image's first byte")
    parser.add_argument("--symbols", type=Path,
                        help="decomp symbols.txt with arm function rows")
    parser.add_argument("--window", type=_window,
                        help="LO:HI selects extents whose start is in "
                             "[LO, HI); the audit is window-dependent and "
                             "the hand table reproduces only in the window "
                             "it was measured in (0x0208C000:0x0208E800); "
                             "without it every symbol extent is audited")
    parser.add_argument("--expect-sha1",
                        help="require exactly this SHA-1 for the image")
    parser.add_argument("--out", type=Path,
                        help="JSON output path outside the repository")
    parser.add_argument("--referenced-tails", dest="tail_mode",
                        action="store_const", const="referenced",
                        default="last",
                        help="pick each extent's final transfer as the "
                             "earliest one after which every word is "
                             "load-reached, so a literal pool that also "
                             "decodes as branches is still data; the "
                             "default keeps the recorded figures")
    parser.add_argument("--skip-overlaps", action="store_true",
                        help="drop the later extent of an overlapping decomp "
                             "symbol pair, record it in the JSON and audit "
                             "every remaining extent; without it an overlap "
                             "is refused")
    parser.add_argument("--validate-known", action="store_true",
                        help="also compare against the hand-recorded tail "
                             "table, naming the window compared in")
    args = parser.parse_args(argv)

    try:
        image = args.arm9.read_bytes()
    except OSError as exc:
        print(f"error: cannot read {args.arm9}: {exc}", file=sys.stderr)
        return 2

    try:
        digest = hashlib.sha1(image).hexdigest()
        if args.expect_sha1 is not None:
            if not SHA1_RE.fullmatch(args.expect_sha1):
                raise ExtentError("--expect-sha1 is not 40 hexadecimal characters")
            if args.expect_sha1.lower() != digest:
                raise ExtentError(
                    f"image SHA-1 {digest} does not match {args.expect_sha1.lower()}")
        if args.symbols is None:
            raise ExtentError("pass --symbols: extents come from the decomp symbol map")
        try:
            text = args.symbols.read_text(encoding="utf-8")
        except OSError as exc:
            raise ExtentError(f"cannot read {args.symbols}: {exc}") from exc
        extents = extents_from_symbols(text, args.load_address, len(image))
        if args.window is not None:
            start, end = args.window
            extents = tuple(extent for extent in extents
                            if start <= extent.addr < end)
        if not extents:
            raise ExtentError("no extents selected; check --symbols and --window")
        result = audit(image, args.load_address, extents,
                       skip_overlaps=args.skip_overlaps,
                       tail_mode=args.tail_mode)

        window = (args.window if args.window is not None
                  else (args.load_address, args.load_address + len(image)))
        payload = result.manifest()
        payload["window"] = {"start": window[0], "end": window[1]}
        rendered = json.dumps(payload, indent=2) + "\n"
        if args.out is None:
            sys.stdout.write(rendered)
        else:
            _refuse_repository_path(args.out)
            args.out.parent.mkdir(parents=True, exist_ok=True)
            args.out.write_bytes(rendered.encode("utf-8"))

        counts = payload["counts"]
        print(f"image: sha1={result.image_sha1} size={result.size}", file=sys.stderr)
        print(
            f"extents={counts['extents']} tails={counts['tails']} "
            f"escapes={counts['escapes']} indirect={counts['indirect']} "
            f"contradictions={counts['contradictions']} "
            f"assumed_data={counts['assumed_data']}",
            file=sys.stderr,
        )
        for note in result.contradictions:
            print(f"contradiction: {note}", file=sys.stderr)
        for dropped in result.skipped:
            print(
                f"skipped: {dropped.name} at 0x{dropped.addr:08X} "
                f"(0x{dropped.size:X} B) overlaps {dropped.overlapped_with}",
                file=sys.stderr,
            )

        status = 0
        if args.validate_known:
            known = compare_known(result, args.load_address, len(image),
                                  window)
            print(
                f"known: window=0x{known.window[0]:08X}-"
                f"0x{known.window[1]:08X} recorded={known.recorded} "
                f"matched={known.matched} "
                f"differences={len(known.differences)}",
                file=sys.stderr,
            )
            for note in known.differences:
                print(f"known: differ {note}", file=sys.stderr)
            if known.differences:
                status = 1
        return status
    except ExtentError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
