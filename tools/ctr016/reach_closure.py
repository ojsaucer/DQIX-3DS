#!/usr/bin/env python3
"""Derive the reset-entry reachable ARM9 function closure from an image.

The closure is the set of function bodies a bounded breadth-first walk reaches
from the reset entry (`0x02000800` on the USA image): every direct B/BL target
is followed, and a register-indirect transfer is followed only when its register
was loaded from a PC-relative literal inside the image. That second edge is how
the crt0's tail transfer is found: `ldr r1, [pc, #0x30]` loads `0x02000C9C`
from pool `0x0200094C`, and the closing `bx r1` jumps there.

`docs/re/ARM9_ENTRY.md` section 2 records the walk's result on the USA image:
direct + literal edges at depth 6 reach 1,022 functions and 133,528
instructions, and at depth 12 reach 1,421 functions and 193,482 instructions.
This tool reproduces the *semantics* of that table, not its numbers: run it and
compare instead of asserting them (the real image yields 1,021 / 133,503 and
1,420 / 193,457 without the table, and 1,538 / 207,647 and 1,595 / 215,070
with it). The decoding and per-body straight-line scan are imported from
`tools/dqixboot.py`, so the two tools cannot drift.

The reset path also walks a zero-terminated initializer table at `0x020EEB18`
(`delinks.txt` `.init start:0x020e5920`, `symbols.txt` `__sinit_020e5920`):
`Entry` calls the SDK walk, which loads each non-zero word and calls it, so
those targets are roots of the closure too. The walk here seeds every
non-zero table word at depth 0 and stops at the first zero, exactly as the SDK
loop does; a table without a terminator, an entry outside the image or an
unaligned entry is refused instead of guessed. `--no-constructors` restores
the direct-branch-only closure.

The walk is static and bounded. A body's extent runs to its last decoded
instruction, so an in-body literal pool is counted as instructions and a
fall-through into the next function can over-count; an extent is clamped at the
next discovered start so the emitted set never overlaps. An unreached function
is not evidence that it is dead, and reachability is not bank coverage and not
gate evidence: nothing here runs guest code or compares it against a reference.

It emits names, addresses, sizes and counts only, never image bytes or string
contents. Reachable code copies (the ITCM module) are not walked here, because
a copy's runtime address is not its source offset; `tools/ctr016/
itcm_reset_seeds.json` covers that bank separately.

    python3 tools/ctr016/reach_closure.py --arm9 arm9.bin
    python3 tools/ctr016/reach_closure.py --arm9 arm9.bin \
        --symbols references/dqix-decomp/config/usa/arm9/symbols.txt \
        --out /tmp/reach.json

`--load ADDR:PATH` (repeatable) places another image's bytes at a runtime
address and walks both images as one closure: a branch or literal edge from one
image into another is reported as a cross-image edge, and the target's body is
decoded from *its own* image bytes. A target outside every loaded image is
never guessed at: it is named in `unloaded_targets` with the address that
pointed at it. The image name is the file stem. Without `--load` the report is
byte-identical to the single-image report above (no extra keys are added).

Overlapping, unaligned or too-small load ranges are refused by name, as is a
duplicate image name, and at most `MAX_LOADED_IMAGES` extra images are
accepted.

`--roots ADDR[,ADDR...]` seeds extra depth-0 roots beside the entry and the
initializer-table targets. The ITCM program needs it: six ARM9 sites enter it
(`0x01FF85B8`, `0x01FF860C`, `0x01FF8810`, `0x01FF8F00`, `0x01FF96FC`,
`0x01FF9718`) and they reach 8 of its 38 bank functions (70 instructions
at depth 1); with the program's own first function (`func_01ff8000`) as the
entry the example below reaches 9 / 94, while a walk from its first byte
alone is one function.

    python3 tools/ctr016/reach_closure.py --arm9 itcm.bin \
        --load-address 0x01FF8000 --entry 0x01FF8000 \
        --symbols references/dqix-decomp/config/usa/arm9/itcm/symbols.txt \
        --no-constructors \
        --roots 0x01FF85B8,0x01FF860C,0x01FF8810,0x01FF8F00,0x01FF96FC,0x01FF9718
"""

from __future__ import annotations

import argparse
import bisect
import hashlib
import json
import re
import struct
import sys
from collections import deque
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
TOOLS = Path(__file__).resolve().parents[1]
for path in (TOOLS, HERE):
    if str(path) not in sys.path:
        sys.path.insert(0, str(path))

import collect_arm9_symbols  # noqa: E402
import dqixboot  # noqa: E402

DEFAULT_LOAD_ADDRESS = 0x02000000
DEFAULT_ENTRY = 0x02000800
DEFAULT_DEPTH = 12
# The zero-terminated static-initializer table the crt0 walk calls.
DEFAULT_CONSTRUCTOR_TABLE = 0x020EEB18
MAX_CONSTRUCTORS = 4096
# The ITCM program is copied to a fixed address and called from the ARM9
# image (`bx ip` at `0x020DC1F4`, pool value `0x01FF8F00`). A register-
# indirect transfer into a known region is a cross-image call, not an
# unresolved local one; the region is a load address and a size, not a
# single address.
DEFAULT_REGIONS = (("itcm", 0x01FF8000, 0x1740),)
# Budgets: the documented depth-12 walk decodes 193,482 instructions, so these
# bound a runaway manifest instead of being reached by a healthy image. Hitting
# one is an error, never a silently truncated closure.
MAX_FUNCTIONS = 8192
MAX_INSNS = 400000
MAX_LOADED_IMAGES = 8
SHA1_RE = re.compile(r"^[0-9a-fA-F]{40}$")
# A manifest name must stay a C identifier, because a generated bank uses it as
# one. A symbol that does not sanitize is emitted by address instead.
NAME_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


class ClosureError(ValueError):
    """The image cannot produce a safe, non-overlapping closure."""


def sha1_hex(image: bytes) -> str:
    return hashlib.sha1(image).hexdigest()


def sanitized_name(symbol: str, addr: int) -> str:
    """Return a C-identifier name for one symbol, or its address form."""

    # An address can be reached without a decomp symbol (a jump-table arm, for
    # example); that is a normal case, not an error, so it takes the address
    # form by name instead of raising on None.
    name = (symbol or "").replace(".", "_")
    return name if NAME_RE.fullmatch(name) else f"func_{addr:08x}"


def parse_names(text: str) -> dict[int, str]:
    """Map ARM symbol addresses to names from a decomp `symbols.txt` map.

    Only ARM, positive-size function rows name a body. The first row at an
    address wins, so an alias cannot make regeneration order-dependent.
    """

    functions, _ = collect_arm9_symbols.parse_symbols(text)
    names: dict[int, str] = {}
    for function in functions:
        if function.mode != "arm" or function.size <= 0:
            continue
        if function.addr not in names:
            names[function.addr] = function.name
    return names


def parse_extents(text: str) -> dict[int, int]:
    """Map each function symbol's start to its recorded end.

    A body may not decode past its own symbol's end: the decomp's symbol is
    the function's code plus its literal pool, and a cold path can sit outside
    it (`_fadd` at `0x0200B9BC` has `bmi 0x0200CAB0` at `0x0200B9C4` and is
    0x21C B, while the branch target it would decode is 0x5E8 B away, and the
    next recorded symbol is further out). Only the clamp uses these extents;
    they never become roots.
    """

    functions, _ = collect_arm9_symbols.parse_symbols(text)
    extents: dict[int, int] = {}
    for function in functions:
        if function.size <= 0:
            continue
        end = function.addr + function.size
        # The first row at an address wins, as in `parse_names`.
        extents.setdefault(function.addr, end)
        extents[function.addr] = max(extents[function.addr], end)
    return extents


def parse_constructor_table(image: bytes, load_address: int,
                            table: int) -> list[int]:
    """Return the non-zero targets of the zero-terminated constructor table.

    The reset path walks this table after the crt0 init and calls each word
    until the zero terminator, so the table's targets are closure roots. A
    table that runs past the image without a zero word is refused rather
    than read into the next thing.
    """

    size = len(image)
    if table % 4 != 0:
        raise ClosureError("constructor table must be 4-byte aligned")
    if not dqixboot.in_image(table, load_address, size):
        raise ClosureError(
            f"constructor table {table:#010x} is outside the image "
            f"[{load_address:#010x}, {load_address + size:#010x})"
        )
    targets: list[int] = []
    offset = table - load_address
    for index in range(offset, size - 3, 4):
        word = struct.unpack_from("<I", image, index)[0]
        if word == 0:
            return targets
        if word % 4 != 0:
            raise ClosureError(
                f"constructor table entry at {load_address + index:#010x} "
                f"is {word:#010x}, not 4-byte aligned"
            )
        if not dqixboot.in_image(word, load_address, size):
            raise ClosureError(
                f"constructor table entry at {load_address + index:#010x} "
                f"is {word:#010x}, outside the image"
            )
        if len(targets) >= MAX_CONSTRUCTORS:
            raise ClosureError(
                f"constructor table carries {MAX_CONSTRUCTORS} entries "
                "without a terminator; refusing a runaway table"
            )
        targets.append(word)
    raise ClosureError(
        "constructor table has no zero terminator inside the image"
    )


def validate(image: bytes, load_address: int, entry: int,
             expect_sha1: str | None) -> None:
    if len(image) < 16:
        raise ClosureError("image is shorter than 16 bytes")
    if len(image) % 4 != 0:
        raise ClosureError("image length is not 4-byte aligned")
    if load_address % 4 != 0 or entry % 4 != 0:
        raise ClosureError("load address and entry must be 4-byte aligned")
    if load_address < 0 or load_address + len(image) > 0x100000000:
        raise ClosureError("image runs outside the 32-bit address space")
    if not dqixboot.in_image(entry, load_address, len(image)):
        raise ClosureError(
            f"entry {entry:#010x} is outside the image "
            f"[{load_address:#010x}, {load_address + len(image):#010x})"
        )
    if expect_sha1 is not None:
        expected = expect_sha1.strip().lower()
        if not SHA1_RE.fullmatch(expected):
            raise ClosureError("--expect-sha1 must be exactly 40 hex characters")
        actual = sha1_hex(image)
        if actual != expected:
            raise ClosureError(
                f"image SHA-1 {actual} does not match --expect-sha1 {expected}"
            )


def validate_loaded_images(extra_images: tuple[dict, ...], load_address: int,
                           size: int) -> None:
    """Refuse a loaded image set that cannot be walked honestly.

    Each image must be a named, 4-aligned, 4-byte-multiple range inside the
    32-bit address space, and no two images may overlap: two images at one
    address would make `locate` order-dependent and could decode one image's
    bytes as another's.
    """

    if len(extra_images) > MAX_LOADED_IMAGES:
        raise ClosureError(
            f"at most {MAX_LOADED_IMAGES} --load images are accepted"
        )
    spans = [(load_address, load_address + size, "arm9")]
    names = {"arm9"}
    for extra in extra_images:
        name = extra.get("name") or ""
        data = extra["image"]
        base = extra["load_address"]
        if not name:
            raise ClosureError("a --load image needs a name")
        if name in names:
            raise ClosureError(f"loaded image name {name!r} is used twice")
        if base % 4 != 0:
            raise ClosureError(
                f"loaded image {name} load address {base:#010x} is not "
                "4-byte aligned"
            )
        if len(data) < 16:
            raise ClosureError(
                f"loaded image {name} is shorter than 16 bytes"
            )
        if len(data) % 4 != 0:
            raise ClosureError(
                f"loaded image {name} length is not 4-byte aligned"
            )
        end = base + len(data)
        if base < 0 or end > 0x100000000:
            raise ClosureError(
                f"loaded image {name} runs outside the 32-bit address space"
            )
        for start, stop, owner in spans:
            if base < stop and start < end:
                raise ClosureError(
                    f"loaded image {name} [{base:#010x}, {end:#010x}) "
                    f"overlaps {owner} [{start:#010x}, {stop:#010x})"
                )
        spans.append((base, end, name))
        names.add(name)


def walk(image: bytes, load_address: int, entry: int, depth_limit: int,
         constructors: tuple[int, ...] = (),
         clamp_extents: dict[int, int] | None = None,
         pointers: bool = True,
         regions: tuple[tuple[str, int, int], ...] = DEFAULT_REGIONS,
         roots: tuple[int, ...] = (),
         extra_images: tuple[dict, ...] = (),
         max_functions: int = MAX_FUNCTIONS,
         max_insns: int = MAX_INSNS) -> dict:
    """Breadth-first walk from `entry` and return the discovered bodies.

    `bodies` maps a body start to its clamped size and depth, `order` is the
    discovery order, `indirect` counts register-indirect transfers that no
    in-image literal resolved, and `insns` counts decoded instructions.
    `constructors` are the initializer-table targets, seeded as roots at
    depth 0 beside the entry; the reset path calls each of them.
    `clamp_extents` maps function starts to their recorded ends from the
    decomp's symbol map; a body is clamped at its own symbol end (or at the
    next start when its address is not one), so a cold out-of-line path that
    sits outside the function does not extend its extent.
    `roots` are extra depth-0 seeds beside the entry and the table targets:
    the ITCM program is entered from six ARM9 sites and none is its base, so
    one entry is not a closure (from `0x01FF8000` it is one function).
    """

    size = len(image)

    def image_name(index: int) -> str:
        return "arm9" if index == 0 else extra_images[index - 1]["name"]

    def locate(addr: int):
        """Return (bytes, load address, image index) or None.

        The main image is searched first, then each extra image in the order
        it was given, so a body is always decoded from its own bytes and an
        address in no image is never treated as one.
        """

        if dqixboot.in_image(addr, load_address, size):
            return image, load_address, 0
        for index, extra in enumerate(extra_images, start=1):
            if dqixboot.in_image(addr, extra["load_address"],
                                 len(extra["image"])):
                return extra["image"], extra["load_address"], index
        return None

    bodies: dict[int, dict] = {}
    order: list[int] = []
    cross_edges: list[dict] = []
    cross_seen: set[tuple[int, int]] = set()
    transfer_seen: set[tuple[int, int]] = set()
    unloaded: dict[int, dict] = {}
    for root in roots:
        if locate(root) is None:
            if extra_images:
                raise ClosureError(
                    f"root {root:#010x} is outside every loaded image"
                )
            raise ClosureError(
                f"root {root:#010x} is outside the image "
                f"[{load_address:#010x}, {load_address + size:#010x})"
            )
        if root % 4 != 0:
            raise ClosureError(f"root {root:#010x} is not 4-byte aligned")
    queue: deque[tuple[int, int]] = deque([(entry, 0)])
    # The initializer table's targets are roots too: the reset path calls
    # each of them after the crt0 init, so their own calls are depth 1.
    for target in constructors:
        queue.append((target, 0))
    # Extra roots are seeds too (`--roots`): the ITCM is entered from six
    # ARM9 sites, so a walk from its base alone is one function, not its
    # 8-of-38 bank.
    for root in roots:
        queue.append((root, 0))
    covered: set[int] = set()
    indirect = 0
    insn_total = 0
    misaligned = 0
    pointer_edges: list[dict] = []
    transfers: list[dict] = []

    while queue:
        if len(bodies) >= max_functions:
            raise ClosureError(
                f"the walk reached the {max_functions}-function budget; "
                "refusing a truncated closure"
            )
        addr, depth = queue.popleft()
        if addr in bodies or addr in covered:
            continue
        located = locate(addr)
        if located is None:
            continue
        body_image, body_base, body_index = located
        if addr % 4 != 0:
            # A literal value that is not word-aligned cannot be an ARM body
            # start. Following it would clamp a real function to a
            # mid-instruction fragment and produce an unaligned extent.
            misaligned += 1
            continue
        budget = max(1, min(8192, max_insns - insn_total))
        # A table target is a function start, so a body that decodes into
        # one is a fall-through, not a single function: without this the
        # first `__sinit_*` body swallowed the other 41 table targets and
        # they were skipped as already covered. Only the table clamps, so
        # `--no-constructors` still reproduces the direct-branch closure.
        next_root = min((target for target in constructors if target > addr),
                        default=None)
        if next_root is not None:
            budget = min(budget, max(1, (next_root - addr) // 4))
        # The decomp's symbol map gives each function's real extent, so a body
        # ends at the next recorded start even when a conditional branch to a
        # cold path would decode past it.
        if clamp_extents and body_index == 0:
            end = clamp_extents.get(addr)
            if end is None:
                starts = sorted(clamp_extents)
                index = bisect.bisect_right(starts, addr)
                end = starts[index] if index < len(starts) else None
            if end is not None and end > addr:
                budget = min(budget, max(1, (end - addr) // 4))
        body = dqixboot.scan_body(body_image, body_base, addr, budget)
        if insn_total + body["insns"] > max_insns:
            raise ClosureError(
                f"the walk reached the {max_insns}-instruction budget; "
                "refusing a truncated closure"
            )
        insn_total += body["insns"]
        if not body["addrs"]:
            raise ClosureError(f"body at {addr:#010x} decoded no instruction")
        # The body is the contiguous decode from its start. A `b`/`bcc` to a
        # shared epilogue stays inside it, but a branch to an out-of-line cold
        # path (`_fadd`'s `bmi 0x0200CAB0` at `0x0200B9C4`) leaves a gap; the
        # region past the gap belongs to another function, which the walk has
        # already queued as a target. Using the maximum address instead made a
        # `_fadd` extent 0x111C B instead of its real 0x21C B.
        # The body's extent is the furthest instruction its decode reached, but
        # a decode never claims an address past its own symbol end: `_fadd`'s
        # `bmi 0x0200CAB0` at `0x0200B9C4` is a cold path outside its 0x21C B
        # symbol, so that region stays uncovered and becomes its own body.
        # A multi-block function still needs the max address: its blocks are
        # laid out around returns (`_fadd` has returns at `0x0200BA48` and
        # `0x0200BBB8`), so a contiguous-prefix extent would report 0x90.
        end = max(body["addrs"]) + 4
        owner_end = addr + (end - addr)
        if clamp_extents and body_index == 0:
            owner_end = clamp_extents.get(addr)
            if owner_end is None:
                starts = sorted(clamp_extents)
                index = bisect.bisect_right(starts, addr)
                if index < len(starts):
                    owner_end = starts[index]
        if owner_end is not None and owner_end < end:
            end = owner_end
        bodies[addr] = {"size": end - addr, "depth": depth,
                        "limit": body_base + len(body_image)}
        order.append(addr)
        covered.update(a for a in body["addrs"] if a < end)
        # A function pointer passed as a call argument is a call target that no
        # branch names: `__cxa_vec_ctor(array, count, size, ctor, dtor)` takes
        # the constructor in r3, and a runtime callback table is filled the
        # same way. Only a *named* function is followed, because without the
        # symbol map any in-image word in r0-r3 can be data.
        if pointers:
            for install in body["assigns"]:
                value = install["value"]
                if value is None or not dqixboot.in_image(value,
                                                          load_address,
                                                          size):
                    continue
                if value % 4 != 0 or value in covered or value in bodies:
                    continue
                if not clamp_extents or value not in clamp_extents:
                    continue
                pointer_edges.append({"from": addr, "at": install["addr"],
                                      "to": value})
                queue.append((value, depth + 1))

        for terminal in body["terminals"]:
            if terminal["reason"] != "indirect":
                continue
            value = terminal.get("value")
            if value is None or not dqixboot.in_image(value, load_address, size):
                indirect += 1
                if value is not None:
                    for region_name, start, region_size in regions:
                        if start <= value < start + region_size:
                            transfers.append({"from": addr,
                                              "at": terminal["addr"],
                                              "to": value,
                                              "region": region_name})
                            break

        edges = list(body["targets"])
        if body["literal_edge"] is not None:
            edges.append(body["literal_edge"])
        for target in edges:
            if target in bodies or target in covered:
                continue
            if depth + 1 > depth_limit:
                continue
            destination = locate(target)
            if destination is not None and destination[2] != body_index:
                # A branch into another image is an edge, not a local call;
                # it is queued so the target's own bytes are decoded.
                if (addr, target) not in cross_seen:
                    cross_seen.add((addr, target))
                    cross_edges.append({
                        "from": addr,
                        "from_image": image_name(body_index),
                        "to": target,
                        "to_image": image_name(destination[2]),
                    })
            elif destination is None and extra_images:
                # Multi-image only: the single-image report must keep its
                # exact bytes, and its regions are already counted as
                # `indirect` rather than listed.
                # A target inside a known region is a transfer, not an
                # unloaded image: it is named as a region, never guessed as
                # a body either.
                inside = None
                for region_name, start, region_size in regions:
                    if start <= target < start + region_size:
                        inside = region_name
                        break
                if inside is not None:
                    if (addr, target) not in transfer_seen:
                        transfer_seen.add((addr, target))
                        transfers.append({"from": addr, "at": addr,
                                          "to": target, "region": inside})
                elif target not in unloaded:
                    # Nothing is loaded at this address, so its body is
                    # unknown: name the target and the edge rather than
                    # guess a body.
                    unloaded[target] = {"addr": target, "from": addr,
                                        "depth": depth + 1}
            queue.append((target, depth + 1))

    return {
        "cross_image_edges": sorted(
            cross_edges, key=lambda edge: (edge["from"], edge["to"])
        ),
        "unloaded_targets": [unloaded[addr] for addr in sorted(unloaded)],
        "bodies": bodies,
        "order": order,
        "indirect": indirect,
        "misaligned": misaligned,
        "pointers": len(pointer_edges),
        "pointer_edges": pointer_edges,
        "transfers": transfers,
        "insns": insn_total,
        "constructors": len(constructors),
    }


def parse_region(text: str) -> tuple[str, int, int]:
    """Parse `NAME:START:SIZE`, a known cross-image region."""

    parts = text.split(":")
    if len(parts) != 3:
        raise argparse.ArgumentTypeError(
            f"expected NAME:START:SIZE, got {text!r}"
        )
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


def parse_load(text: str) -> tuple[int, Path]:
    """Parse `ADDR:PATH`, one image placed at a runtime address."""

    address, separator, name = text.partition(":")
    if not separator or not name:
        raise argparse.ArgumentTypeError(
            f"expected ADDR:PATH, got {text!r}"
        )
    try:
        base = int(address, 0)
    except ValueError:
        raise argparse.ArgumentTypeError(
            f"expected a numeric ADDR, got {text!r}"
        ) from None
    if base % 4 != 0:
        raise argparse.ArgumentTypeError(
            f"load address {base:#010x} is not 4-byte aligned"
        )
    return base, Path(name)


def parse_roots(text: str) -> tuple[int, ...]:
    """Parse `ADDR[,ADDR...]`, extra depth-0 roots beside the entry."""

    roots: list[int] = []
    for piece in text.split(","):
        piece = piece.strip()
        try:
            value = int(piece, 0)
        except ValueError:
            raise argparse.ArgumentTypeError(
                f"expected comma-separated addresses, got {text!r}"
            ) from None
        if value % 4 != 0:
            raise argparse.ArgumentTypeError(
                f"root {piece} is not 4-byte aligned"
            )
        roots.append(value)
    return tuple(roots)


def build_manifest(image: bytes, load_address: int = DEFAULT_LOAD_ADDRESS,
                   entry: int = DEFAULT_ENTRY, depth_limit: int = DEFAULT_DEPTH,
                   names: dict[int, str] | None = None,
                   expect_sha1: str | None = None,
                   constructor_table: int | None = DEFAULT_CONSTRUCTOR_TABLE,
                   clamp_extents: dict[int, int] | None = None,
                   pointers: bool = True,
                   regions: tuple[tuple[str, int, int], ...]
                   = DEFAULT_REGIONS,
                   roots: tuple[int, ...] = (),
                   extra_images: tuple[dict, ...] = ()) -> dict:
    """Return the closure manifest for one image and entry point.

    `extra_images` are further images already placed at their load addresses
    (`{"name", "load_address", "image"}`); they are walked as one closure
    with the main image, and only then are the cross-image keys added.
    """

    if depth_limit < 0:
        raise ClosureError("--depth must not be negative")
    validate(image, load_address, entry, expect_sha1)
    validate_loaded_images(extra_images, load_address, len(image))
    constructors: list[int] = []
    if constructor_table is not None:
        constructors = parse_constructor_table(image, load_address,
                                              constructor_table)
    result = walk(image, load_address, entry, depth_limit,
                  tuple(constructors), clamp_extents, pointers, regions,
                  roots, extra_images)
    bodies = result["bodies"]
    starts = sorted(bodies)
    image_end = load_address + len(image)
    functions: list[dict] = []
    used_symbols = 0
    for index, start in enumerate(starts):
        body = bodies[start]
        end = start + body["size"]
        if index + 1 < len(starts):
            # A body whose decode ran past the next discovered start is a
            # fall-through or an in-body pool, not two functions; clamp the
            # reported extent so the set is non-overlapping and admissible.
            end = min(end, starts[index + 1])
        # Clamp to the body's own image, not the main one: a body in a loaded
        # overlay ends at that overlay's end.
        end = min(end, body.get("limit", image_end))
        if end <= start:
            raise ClosureError(f"body at {start:#010x} has no positive extent")
        symbol = (names or {}).get(start)
        if symbol is not None:
            used_symbols += 1
        functions.append(
            {
                "addr": start,
                "size": end - start,
                "name": (
                    sanitized_name(symbol, start)
                    if symbol is not None else f"func_{start:08x}"
                ),
            }
        )

    manifest = {
        "image_sha1": sha1_hex(image),
        "load_address": load_address,
        "size": len(image),
        "entry": entry,
        "depth_limit": depth_limit,
        "roots": sorted(set(roots)),
        "names": "symbol map" if used_symbols else "addresses",
        "functions": functions,
        "counts": {
            "functions": len(functions),
            "instructions": result["insns"],
            "max_depth": max(
                (body["depth"] for body in bodies.values()), default=0
            ),
        },
        "indirect": result["indirect"],
        "misaligned": result["misaligned"],
        "constructor_table": (
            {
                "address": constructor_table,
                "entries": len(constructors),
            }
            if constructor_table is not None else None
        ),
        "symbol_clamp": len(clamp_extents or ()),
        "pointers": result["pointers"],
        "transfers": result["transfers"],
    }
    if extra_images:
        # Only a multi-image closure gets these keys, so the single-image
        # report (and every byte of it) is unchanged.
        manifest["loaded_images"] = [
            {
                "name": "arm9",
                "load_address": load_address,
                "size": len(image),
                "sha1": sha1_hex(image),
            }
        ] + [
            {
                "name": extra["name"],
                "load_address": extra["load_address"],
                "size": len(extra["image"]),
                "sha1": sha1_hex(extra["image"]),
            }
            for extra in extra_images
        ]
        manifest["cross_image_edges"] = result["cross_image_edges"]
        manifest["unloaded_targets"] = {
            "count": len(result["unloaded_targets"]),
            "targets": result["unloaded_targets"],
        }
    return manifest


def render(manifest: dict) -> str:
    return json.dumps(manifest, indent=2) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arm9", type=Path, required=True,
                        help="decompressed ARM9 image")
    parser.add_argument("--load-address", type=lambda text: int(text, 0),
                        default=DEFAULT_LOAD_ADDRESS,
                        help="runtime load address of image offset 0")
    parser.add_argument("--entry", type=lambda text: int(text, 0),
                        default=DEFAULT_ENTRY, help="reset entry point")
    parser.add_argument("--depth", type=int, default=DEFAULT_DEPTH,
                        help="maximum breadth-first depth from the entry")
    parser.add_argument("--symbols", type=Path,
                        help="decomp symbols.txt; names each matching body "
                             "and clamps each body at the next symbol start")
    parser.add_argument("--no-clamp-symbols", dest="clamp_symbols",
                        action="store_false",
                        help="do not clamp a body at the next symbol start")
    parser.add_argument("--expect-sha1",
                        help="refuse unless the image has this SHA-1")
    parser.add_argument("--no-pointers", dest="pointers",
                        action="store_false",
                        help="do not follow a named function pointer "
                             "passed as a call argument")
    parser.add_argument("--region", type=parse_region, action="append",
                        default=None, dest="regions",
                        metavar="NAME:START:SIZE",
                        help="cross-image region to name in a transfer "
                             "(default itcm:0x01FF8000:0x1740)")
    parser.add_argument("--constructor-table", type=lambda text: int(text, 0),
                        default=DEFAULT_CONSTRUCTOR_TABLE,
                        help="zero-terminated static-initializer table "
                             "(default 0x020EEB18, the USA reset path)")
    parser.add_argument("--no-constructors", dest="constructor_table",
                        action="store_const", const=None,
                        help="do not follow the initializer table")
    parser.add_argument("--roots", type=parse_roots, default=(),
                        metavar="ADDR[,ADDR...]",
                        help="extra depth-0 roots beside the entry (the "
                             "ITCM's six ARM9 entry sites need this; one "
                             "entry from its base is 1 function)")
    parser.add_argument("--load", type=parse_load, action="append",
                        default=[], dest="loads", metavar="ADDR:PATH",
                        help="another image placed at ADDR (repeatable): it "
                             "is walked with the ARM9 image, cross-image "
                             "edges and unloaded targets are reported, and "
                             "the image name is the file stem")
    parser.add_argument("--out", type=Path,
                        help="write JSON here (outside the repository); "
                        "without it the JSON goes to stdout")
    args = parser.parse_args(argv)

    try:
        image = args.arm9.read_bytes()
    except OSError as exc:
        print(f"error: cannot read image {args.arm9}: {exc}", file=sys.stderr)
        return 2

    names: dict[int, str] | None = None
    clamp_extents: dict[int, int] | None = None
    if args.symbols is not None:
        try:
            text = args.symbols.read_text(encoding="utf-8")
        except (OSError, UnicodeDecodeError) as exc:
            print(f"error: cannot read symbols {args.symbols}: {exc}",
                  file=sys.stderr)
            return 2
        names = parse_names(text)
        if args.clamp_symbols:
            clamp_extents = parse_extents(text)

    extra_images: list[dict] = []
    for base, path in args.loads:
        try:
            data = path.read_bytes()
        except OSError as exc:
            print(f"error: cannot read loaded image {path}: {exc}",
                  file=sys.stderr)
            return 2
        extra_images.append({"name": path.stem, "load_address": base,
                             "image": data})

    try:
        manifest = build_manifest(
            image, args.load_address, args.entry, args.depth, names,
            args.expect_sha1, args.constructor_table, clamp_extents,
            args.pointers,
            tuple(args.regions) if args.regions else DEFAULT_REGIONS,
            args.roots, tuple(extra_images),
        )
        text = render(manifest)
        if args.out is None:
            sys.stdout.write(text)
            return 0
        out = args.out.resolve()
        if out.is_relative_to(ROOT):
            raise ClosureError(
                f"refusing to write {out}: pass an output path outside {ROOT}"
            )
    except ClosureError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    out.parent.mkdir(parents=True, exist_ok=True)
    # Write bytes so the manifest has LF endings on Windows too.
    out.write_bytes(text.encode("utf-8"))
    counts = manifest["counts"]
    table = manifest["constructor_table"]
    summary = (
        f"wrote {out}: {counts['functions']} functions, "
        f"{counts['instructions']} instructions, "
        f"max depth {counts['max_depth']}, indirect {manifest['indirect']}, "
        f"constructors {table['entries'] if table else 0}, "
        f"symbol clamp {manifest['symbol_clamp']}, "
        f"function pointers {manifest['pointers']}, "
        f"transfers {len(manifest['transfers'])}, "
        f"roots {len(manifest['roots'])}"
    )
    if manifest.get("loaded_images"):
        summary += (
            f", images {len(manifest['loaded_images'])}, "
            f"cross-image edges {len(manifest['cross_image_edges'])}, "
            f"unloaded targets {manifest['unloaded_targets']['count']}"
        )
    print(summary)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
