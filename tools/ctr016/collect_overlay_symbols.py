#!/usr/bin/env python3
"""Describe one decompressed ARM9 overlay as a CTR-016 seed manifest.

``collect_arm9_symbols.py`` is ARM9-specific: its window, known seeds and
unsupported data tails all describe that one image. An overlay is a separate
program with its own load address, so this collector reads one overlay's decomp
``symbols.txt``, the decompressed overlay binary and its load address, and
writes the same manifest shape ``gen_wide_bank.py`` consumes.

Only exact-size extents wholly inside the image are selected, in either
mode: an ARM row must be 4-byte aligned, a thumb row 2-byte aligned, and
each keeps its real ``mode`` in the manifest. (Overlay 31 mixes thumb code;
ndsrecomp's config accepts ``mode = "thumb"`` and emits the dispatch row's
thumb bit from it, so the mode is carried, never relabelled as ARM.) A row
wholly past the image end is data or ``.bss`` (the overlay table's
``ram_size`` excludes ``bss_size``, so ov000's symbols run 0x120 B past the
file): it is skipped and counted, never banked. A row that starts inside the
image and ends past it is ambiguous and refused, as is a zero or misaligned
size, an empty selection and any overlapping pair. The output path may not be
inside ``references/``. The manifest holds names, addresses, sizes, modes and
digests only: no game bytes and no generated code.

The ``arm9_sha1`` key is inherited from the generator's manifest format (it
requires that key); here it holds the SHA-1 of this overlay image, which is
what the generated config's ``[identity]`` then names, and ``image_sha256``
records the same image under its own name.

Data in code is derived, not hand-recorded: for every ARM extent the same
rule ``audit_extents.py`` applies to the ARM9 runs here over the overlay
image, and a post-terminator literal pool is written as an ``unsupported``
row with its rendered reason, which ``gen_wide_bank.py`` validates against
``TAIL_RE`` and excludes from the emitted body. A pool that a branch or
call targets is a contradiction and refuses the overlay instead of being
skipped, and a tail that leaves no aligned code omits just that function
(counted, never silently banked). Thumb extents have no such rule.

    python3 tools/ctr016/collect_overlay_symbols.py \\
        --symbols references/dqix-decomp/config/usa/arm9/overlays/ov000/symbols.txt \\
        --image build/tmp/extract-usa/arm9_overlays/ov000.bin \\
        --load-address 0x02151860 --output "$TEMP/ov000_seeds.json"
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import sys
from dataclasses import dataclass
from pathlib import Path
from types import ModuleType
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
REFERENCES = ROOT / "references"
MODULE_DIR = Path(__file__).resolve().parent
_MODULES: dict[str, ModuleType] = {}


class CollectError(ValueError):
    """The symbols, image or output path cannot describe an overlay bank."""


@dataclass(frozen=True)
class Selection:
    """The bankable functions and the rows that were not code.

    ``skipped`` counts rows wholly past the image end (data and ``.bss``), so a
    coverage claim can state what it left out instead of implying every row
    was banked. ``tails`` are the derived data-in-code literal pools.
    """

    functions: tuple["OverlayFunction", ...]
    skipped: int
    tails: tuple["DataTail", ...] = ()


@dataclass(frozen=True)
class DataTail:
    """A literal pool that follows an ARM extent's final control transfer.

    ``name`` is the C identifier the generator will compare against (it maps
    the function's name the same way, so an unsupported row must repeat the
    mapped name); ``original`` keeps the decomp symbol for printing.
    """

    name: str
    addr: int
    size: int
    reason: str
    original: str = ""

    def manifest(self) -> dict[str, Any]:
        return {
            "name": self.name,
            "addr": self.addr,
            "size": self.size,
            "reason": self.reason,
        }


@dataclass(frozen=True)
class OverlayFunction:
    """One exact-size ARM function extent inside the overlay image."""

    name: str
    addr: int
    size: int
    mode: str = "arm"

    @property
    def end(self) -> int:
        return self.addr + self.size

    def manifest(self) -> dict[str, Any]:
        return {
            "name": self.name,
            "addr": self.addr,
            "size": self.size,
            "mode": self.mode,
        }


def _load(name: str) -> ModuleType:
    """Load a sibling tool module read-only, by path so no package is needed."""

    if name in _MODULES:
        return _MODULES[name]
    path = MODULE_DIR / f"{name}.py"
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise CollectError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    _MODULES[name] = module
    return module


def parse_symbols(text: str, load_address: int, size: int) -> Selection:
    """Select ARM and thumb rows wholly inside ``[load, load + size)``.

    A row that is misaligned for its mode, or that straddles the image end,
    is refused. A row wholly past the end is data or ``.bss``: it is counted
    as skipped, because the file holds no bytes for it. The mode is kept as
    the symbols declare it.
    """

    pattern = _load("collect_arm9_symbols").FUNCTION_RE
    image_end = load_address + size
    selected: list[OverlayFunction] = []
    skipped = 0
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
        match = pattern.match(stripped)
        if match is None:
            continue
        name = match.group("name")
        addr = int(match.group("addr"), 16)
        extent_size = int(match.group("size"), 16)
        mode = match.group("mode")
        if mode not in ("arm", "thumb"):
            raise CollectError(f"{name} has an unknown mode {mode!r}")
        width = 4 if mode == "arm" else 2
        if extent_size <= 0 or extent_size % width or addr % width:
            raise CollectError(
                f"{name} is not a positive {width}-byte-aligned {mode} extent")
        if addr >= image_end:
            skipped += 1
            continue
        if addr + extent_size > image_end:
            raise CollectError(
                f"{name} straddles the end of the overlay image: "
                f"0x{addr:08X}+0x{extent_size:X} ends past 0x{image_end:08X}")
        if addr < load_address:
            raise CollectError(f"{name} lies before the overlay image")
        selected.append(OverlayFunction(name, addr, extent_size, mode))
    return Selection(tuple(selected), skipped)


def collect(text: str, load_address: int, size: int) -> Selection:
    """Validate the image bounds and return the ordered, non-overlapping set."""

    if load_address < 0 or load_address > 0xFFFFFFFF or load_address % 4:
        raise CollectError("load address must be 4-byte aligned and 32-bit")
    if size <= 0 or size % 4 or load_address + size > 0x100000000:
        raise CollectError(
            "size must be positive, 4-byte aligned and fit 32 bits")
    selection = parse_symbols(text, load_address, size)
    if not selection.functions:
        raise CollectError(
            "no functions selected; check --symbols and --load-address")
    ordered = sorted(selection.functions,
                     key=lambda item: (item.addr, item.size, item.name))
    for previous, current in zip(ordered, ordered[1:]):
        if current.addr < previous.end:
            raise CollectError(
                f"{previous.name} and {current.name} overlap")
    names = [item.name for item in ordered]
    if len(names) != len(set(names)):
        raise CollectError("duplicate function name in the symbols")
    return Selection(tuple(ordered), selection.skipped)


def derive_tails(functions: tuple[OverlayFunction, ...], image: bytes,
                 load_address: int) -> tuple[DataTail, ...]:
    """Derive ARM data-in-code tails from the overlay image.

    The rule is the ARM9's own, reused read-only: `audit_extents.audit`
    finds each extent's final transfer, collects the words reached by a
    PC-relative load after it, and refuses a pool that a branch or call
    targets. A thumb extent is not decoded as ARM and has no tail. Every
    reason must round-trip through the generator's `TAIL_RE`, so a bank can
    never carry a claim the generator would not re-check.
    """

    audit_extents = _load("audit_extents")
    tail_pattern = _load("gen_wide_bank").TAIL_RE
    arm = [item for item in functions if item.mode == "arm"]
    if not arm:
        return ()
    if len(image) % 4:
        raise CollectError("the overlay image is not 4-byte aligned")
    try:
        result = audit_extents.audit(
            image, load_address,
            [audit_extents.Extent(item.name, item.addr, item.size)
             for item in arm],
            tail_mode="referenced")
    except audit_extents.ExtentError as exc:
        raise CollectError(str(exc)) from exc
    if result.contradictions:
        raise CollectError(
            "refusing the overlay; a data-in-code pool is code here: "
            + "; ".join(result.contradictions))
    by_addr = {item.addr: item for item in arm}
    map_identifier = _load("gen_wide_bank").c_identifier
    tails: list[DataTail] = []
    for tail in sorted(result.tails, key=lambda item: item.addr):
        function = by_addr[tail.addr]
        if tail_pattern.fullmatch(tail.reason) is None:
            raise CollectError(
                f"{function.name} tail reason does not round-trip: "
                f"{tail.reason}")
        mapped, _ = map_identifier(function.name)
        tails.append(
            DataTail(mapped, function.addr, function.size, tail.reason,
                     original=function.name))
    return tuple(tails)


def bankable(selection: Selection) -> tuple[
        tuple[OverlayFunction, ...], tuple[DataTail, ...], int]:
    """Split a selection into banked code, tails, and omitted functions.

    A tail is recorded for the generator, which excludes those words from
    the body. A function whose tail leaves no aligned code cannot be banked
    at all: it is omitted (counted) rather than emitted as an empty body.
    """

    tails_by_addr = {tail.addr: tail for tail in selection.tails}
    functions: list[OverlayFunction] = []
    kept_tails: list[DataTail] = []
    omitted = 0
    for function in selection.functions:
        tail = tails_by_addr.get(function.addr)
        if tail is None:
            functions.append(function)
            continue
        match = _load("gen_wide_bank").TAIL_RE.fullmatch(tail.reason)
        if match is None:
            raise CollectError(
                f"{function.name} tail reason does not round-trip")
        tail_bytes = (int(match.group("end"), 16)
                      - int(match.group("start"), 16) + 4) & ~3
        if function.size - tail_bytes <= 0:
            # No aligned code: the extent is omitted entirely, and its tail
            # row still records why (an absent function is a declared
            # exclusion the generator accepts).
            omitted += 1
            kept_tails.append(tail)
            continue
        functions.append(function)
        kept_tails.append(tail)
    return tuple(functions), tuple(kept_tails), omitted


def manifest_json(functions: tuple[OverlayFunction, ...], *, source: str,
                  load_address: int, size: int, image_sha1: str,
                  image_sha256: str, skipped: int = 0,
                  tails: tuple[DataTail, ...] = ()) -> str:
    if len(image_sha1) != 40:
        raise CollectError("the image SHA-1 must be 40 hexadecimal characters")
    if len(image_sha256) != 64:
        raise CollectError("the image SHA-256 must be 64 hexadecimal characters")
    payload = {
        "source": source,
        # Required by gen_wide_bank.py's manifest format; holds this image's
        # SHA-1, not the ARM9's.
        "arm9_sha1": image_sha1,
        "image_sha256": image_sha256,
        "load_address": load_address,
        "size": size,
        "skipped_functions": skipped,
        "functions": [function.manifest() for function in functions],
    }
    if tails:
        payload["unsupported"] = [tail.manifest() for tail in tails]
    return json.dumps(payload, indent=2) + "\n"


def _refuse_references_path(path: Path) -> None:
    try:
        resolved = path.resolve()
    except OSError:
        resolved = path.absolute()
    if resolved.is_relative_to(REFERENCES.resolve()):
        raise CollectError(
            f"{path} is inside references/; write the manifest elsewhere")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--symbols", type=Path, required=True,
                        help="overlay decomp symbols.txt")
    parser.add_argument("--image", type=Path, required=True,
                        help="decompressed overlay binary")
    parser.add_argument("--load-address", type=lambda text: int(text, 0),
                        required=True,
                        help="runtime address of the overlay's first byte")
    parser.add_argument("--output", type=Path, required=True,
                        help="manifest path, outside references/")
    parser.add_argument("--source",
                        help="provenance line written into the manifest")
    args = parser.parse_args(argv)

    try:
        image = args.image.read_bytes()
        text = args.symbols.read_text(encoding="utf-8")
        if not image:
            raise CollectError("the overlay image is empty")
        selection = collect(text, args.load_address, len(image))
        tails = derive_tails(selection.functions, image, args.load_address)
        selection = Selection(selection.functions, selection.skipped, tails)
        functions, tails, omitted = bankable(selection)
        rendered = manifest_json(
            functions,
            source=args.source or f"{args.symbols} (overlay)",
            load_address=args.load_address,
            size=len(image),
            image_sha1=hashlib.sha1(image).hexdigest(),
            image_sha256=hashlib.sha256(image).hexdigest(),
            skipped=selection.skipped,
            tails=tails,
        )
        _refuse_references_path(args.output)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(rendered, encoding="utf-8", newline="\n")
    except (CollectError, OSError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    total = sum(function.size for function in functions)
    thumbs = sum(1 for function in functions if function.mode == "thumb")
    arms = len(functions) - thumbs
    print(
        f"selected {len(functions)} functions "
        f"(arm={arms} thumb={thumbs}), {total} bytes, "
        f"0x{functions[0].addr:08X}-0x{functions[-1].end:08X}, "
        f"skipped {selection.skipped} outside the image, "
        f"image {len(image)} bytes sha1={hashlib.sha1(image).hexdigest()}"
    )
    if tails:
        print(
            f"tails {len(tails)} data-in-code literal pool(s) excluded: "
            + ", ".join(
                f"{tail.original or tail.name} {tail.reason}" for tail in tails)
        )
    if omitted:
        print(f"omitted {omitted} function(s): a tail leaves no aligned code")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
