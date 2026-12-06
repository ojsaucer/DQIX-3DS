#!/usr/bin/env python
"""Which functions of a closure name a DS device, and which name none.

The post-IPC sub-boundary (CTR-160) executes 189 instructions and then stops on
a 2-byte read of IPCSYNC, so the rest of the 491-function closure rooted at
0x020CAD7C cannot run. This tool answers the static half of that question: for
every function in the closure, does its code *name* a device address?

    python tools/ctr016/device_census.py --arm9 build/tmp/extract-usa/arm9/arm9.bin
    python tools/ctr016/device_census.py --arm9 IMAGE --closure CLOSURE.json
    python tools/ctr016/device_census.py --fixture

**This is a lower bound, and the output says so.** Only the two forms that can
actually reach the device page are seen:

  * `ldr rX, [pc, #±imm]` whose **loaded word** lands in
    0x04000000..0x04FFFFFF;
  * `mov rX, #imm8 ror 2*rot` with such a value (the encoded form can build
    0x04000000; a plain 8-bit immediate cannot).

`movw`/`ADR` are excluded on purpose, not merely unseen: `movw` builds 16 bits
and `ADR` spans ±4 KB from a code address near 0x02xxxxxx, so neither can reach
0x04000000. Excluding them removes dead branches rather than coverage.

A function that receives a device pointer in a register, or builds the address
across several instructions (`movw`+`movt`, an add of two registers), is **not**
seen. So `clean` means "this function names no device in those forms", never
"this runs without a device".

The device names and their modeled/named-refused split mirror
`src/core/ds_mmio.c` (`DS_REGISTERS` and `DS_REFUSED_REGISTERS`); they are
written out here rather than parsed, so the tool has no build dependency, and a
test asserts the two stay in step by reading that source.

No string and no instruction word from the image is printed: only addresses the
walk already reports and names this tool owns.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent
ROOT = TOOLS.parent

# Mirrors src/core/ds_mmio.c DS_REGISTERS: (address, size, name). The size is
# the region width the bus was given, so 0x04000008 must not answer VCOUNT.
MODELED = (
    (0x04000000, 4, "DISPCNT"),
    (0x04000006, 2, "VCOUNT"),
    (0x04000100, 4, "TIMER0"),
    (0x04000208, 4, "IME"),
    (0x04000210, 4, "IE"),
    (0x04000214, 4, "IF"),
    (0x04001000, 4, "DISPCNTSUB"),
)

# Mirrors src/core/ds_mmio.c DS_REFUSED_REGISTERS: named by the map, refused by
# the model. They stay unattached on purpose (M2-166).
REFUSED = (
    (0x04000180, 2, "IPCSYNC"),
    (0x04000184, 2, "IPCFIFOCNT"),
    (0x04000188, 4, "IPCFIFOSEND"),
)

DEVICE_LOW = 0x04000000
DEVICE_HIGH = 0x05000000

DEFAULT_LOAD_ADDRESS = 0x02000000
DEFAULT_ENTRY = 0x02000800
DEFAULT_ROOT = 0x020CAD7C
DEFAULT_DEPTH = 12
DEFAULT_CONSTRUCTOR_TABLE = 0x020EEB18
ITCM_LOAD_ADDRESS = 0x01FF8000


def classify(addr: int) -> tuple[str, str | None]:
    """`modeled` / `named-refused` / `unmodeled` for one address."""
    for table, kind in ((MODELED, "modeled"), (REFUSED, "named-refused")):
        for base, size, name in table:
            if base <= addr < base + size:
                return kind, name
    return "unmodeled", None


def _ror(value: int, rotate: int) -> int:
    rotate %= 32
    if rotate == 0:
        return value
    return ((value >> rotate) | (value << (32 - rotate))) & 0xFFFFFFFF


def named_targets(word: int, pc: int, read_word) -> list[tuple[int, int]]:
    """Device-range addresses this one instruction *names*.

    A PC-relative load names a device only when the word it loads is one: the
    load's own target is the literal pool, not the device. `read_word` returns
    the word at an address, or None when it is outside the image (a pool entry
    this run cannot see is not guessed at).

    Deliberately narrow: four encodings only. See the module docstring for what
    is not seen.
    """
    pc_read = (pc + 8) & 0xFFFFFFFF
    # ldr rX, [pc, #+/-imm]: cond 010, I=0, P=1, L=1, Rn=15. The mask leaves
    # bit 23 (U) OUT - folding it into the mask would make an upward load look
    # like a downward one and read a code word as the literal.
    if (word & 0x0F1F0000) == 0x051F0000:
        offset = word & 0xFFF
        if word & 0x00800000:
            pool = (pc_read + offset) & 0xFFFFFFFF
        else:
            pool = (pc_read - offset) & 0xFFFFFFFF
    else:
        pool = None
    if pool is not None:
        value = read_word(pool)
        return [(pc, value)] if value is not None else []
    # mov rX, #imm8 ror 2*rot  (cond 00, I=1, opcode 1101). The rotation is
    # what lets it build 0x04000000; movw cannot (16 bits) and ADR cannot
    # (±4 KB), so those two are not forms that name a device here.
    if (word & 0x0FE00000) == 0x03A00000:
        return [(pc, _ror(word & 0xFF, ((word >> 8) & 0xF) * 2))]
    return []


def load_image(path: Path) -> bytes:
    data = path.read_bytes()
    if not data:
        raise SystemExit(f"error: {path} is empty")
    return data


def sha1_hex(image: bytes) -> str:
    return hashlib.sha1(image).hexdigest()


def build_closure(image: bytes, root: int, depth: int, itcm: bytes | None,
                  constructors: bool) -> dict:
    sys.path.insert(0, str(HERE))
    import reach_closure  # noqa: E402  (local sibling module)

    extra = ()
    if itcm is not None:
        extra = ({"name": "itcm", "load_address": ITCM_LOAD_ADDRESS,
                  "image": itcm},)
    # The entry stays the reset entry: `--roots` adds the post-IPC root *beside*
    # it, which is what makes this the same 491-function closure CTR-160 mapped.
    # Rooting the walk at the boundary instead gives a smaller, different set.
    return reach_closure.build_manifest(
        image,
        load_address=DEFAULT_LOAD_ADDRESS,
        entry=DEFAULT_ENTRY,
        depth_limit=depth,
        constructor_table=DEFAULT_CONSTRUCTOR_TABLE if constructors else None,
        roots=(root,),
        extra_images=extra,
    )


def fixture_case() -> tuple[bytes, dict]:
    """A three-function synthetic image, no game bytes."""
    image = bytearray(0x1000)
    words = {
        0x000: 0xE59F0000,  # ldr r0,[pc,#0]  -> the literal below
        0x004: 0xE12FFF1E,  # bx lr
        0x008: 0x04000180,  # IPCSYNC (named, refused)
        0x010: 0xE3A00001,  # mov r0,#1        (clean)
        0x014: 0xE12FFF1E,  # bx lr
        0x020: 0xE3A00301,  # mov r0,#0x04000000 (DISPCNT, modeled)
        0x024: 0xE12FFF1E,  # bx lr
    }
    for offset, word in words.items():
        image[offset:offset + 4] = word.to_bytes(4, "little")
    closure = {
        "load_address": DEFAULT_LOAD_ADDRESS,
        "image_sha1": sha1_hex(bytes(image)),
        "functions": [
            {"addr": 0x02000000, "size": 12, "name": "fixture_ipc_literal"},
            {"addr": 0x02000010, "size": 8, "name": "fixture_clean"},
            {"addr": 0x02000020, "size": 8, "name": "fixture_dispcnt_mov"},
        ],
    }
    return bytes(image), closure


def census(image: bytes, closure: dict, label: str) -> int:
    load_address = int(closure.get("load_address", DEFAULT_LOAD_ADDRESS))
    image_lo = load_address
    image_hi = load_address + len(image)
    functions = closure.get("functions") or []
    if not functions:
        print("device-census: result=FAIL reason=no-functions", file=sys.stderr)
        return 1

    # `touching` is per *address* (a device used by several functions is one
    # device); `touching_functions` is per function, so touching + clean is the
    # number of functions decoded. Conflating the two was wrong once.
    touching: dict[int, list[tuple[str, str, str | None]]] = {}
    touching_functions: set[int] = set()
    clean = 0
    skipped = 0
    lines: list[str] = []
    for entry in sorted(functions, key=lambda item: int(item["addr"])):
        start = int(entry["addr"])
        size = int(entry.get("size", 0))
        name = str(entry.get("name", f"func_{start:08x}"))
        if start < image_lo or start + size > image_hi or size <= 0:
            # Outside the one image this run can decode: counted, never guessed.
            skipped += 1
            print(f"device-census: skipped=outside-image function=0x{start:08X}")
            continue
        offset = start - load_address

        def read_word(address: int) -> int | None:
            at = address - load_address
            if at < 0 or at + 4 > len(image):
                return None
            return int.from_bytes(image[at:at + 4], "little")

        hits: list[tuple[int, int]] = []
        for i in range(0, size - (size % 4), 4):
            pc = start + i
            word = int.from_bytes(image[offset + i:offset + i + 4], "little")
            for at, addr in named_targets(word, pc, read_word):
                if DEVICE_LOW <= addr < DEVICE_HIGH:
                    hits.append((at, addr))
        if not hits:
            clean += 1
            continue
        touching_functions.add(start)
        seen: set[int] = set()
        for pc, addr in hits:
            if addr in seen:
                continue
            seen.add(addr)
            kind, device = classify(addr)
            touching.setdefault(addr, []).append((name, kind, device))
            lines.append(
                f"device-census: function=0x{start:08X} name={name} "
                f"at=0x{pc:08X} device=0x{addr:08X} "
                f"{kind}={device if device else 'unnamed'}"
            )

    print(f"device-census: image={label} functions={len(functions)} "
          f"touching={len(touching_functions)} clean={clean} "
          f"distinct-devices={len(touching)}")
    if skipped:
        print(f"device-census: skipped={skipped} functions-outside-the-image")
    for line in lines:
        print(line)
    for addr in sorted(touching, key=lambda a: (-len(touching[a]), a)):
        kind, device = classify(addr)
        functions_here = len(touching[addr])
        print(f"device-census: device=0x{addr:08X} "
              f"{kind}={device if device else 'unnamed'} "
              f"functions={functions_here}")
    print("device-census: limit=pc-relative-literals-only "
          "runtime-computed-addresses-not-seen")
    print("device-census: result=PASS")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--arm9", type=Path,
                        help="the ARM9 image to decode (never printed)")
    parser.add_argument("--itcm", type=Path,
                        help="the ITCM slice, placed at 0x01FF8000 in the closure")
    parser.add_argument("--closure", type=Path,
                        help="use this closure manifest instead of walking")
    parser.add_argument("--root", type=lambda t: int(t, 0), default=DEFAULT_ROOT,
                        help="closure root (default 0x020CAD7C)")
    parser.add_argument("--depth", type=int, default=DEFAULT_DEPTH)
    parser.add_argument("--no-constructors", dest="constructors",
                        action="store_false", default=True)
    parser.add_argument("--fixture", action="store_true",
                        help="a synthetic three-function image, no game bytes")
    args = parser.parse_args(argv)

    if args.fixture:
        if args.arm9 or args.closure:
            print("error: --fixture takes no image or closure", file=sys.stderr)
            return 2
        image, closure = fixture_case()
        return census(image, closure, "synthetic")

    if args.arm9 is None:
        print("error: --arm9 PATH or --fixture is required", file=sys.stderr)
        return 2
    try:
        image = load_image(args.arm9)
    except OSError as exc:
        print(f"error: cannot read {args.arm9}: {exc}", file=sys.stderr)
        return 2
    try:
        itcm = load_image(args.itcm) if args.itcm else None
    except OSError as exc:
        print(f"error: cannot read {args.itcm}: {exc}", file=sys.stderr)
        return 2

    if args.closure is not None:
        try:
            closure = json.loads(args.closure.read_text(encoding="utf-8"))
        except (OSError, ValueError) as exc:
            print(f"error: cannot read {args.closure}: {exc}", file=sys.stderr)
            return 2
        recorded = closure.get("image_sha1")
        if recorded and recorded != sha1_hex(image):
            print(f"error: closure is for image {recorded}, not this file",
                  file=sys.stderr)
            return 2
    else:
        try:
            closure = build_closure(image, args.root, args.depth, itcm,
                                    args.constructors)
        except Exception as exc:  # reach_closure raises ClosureError
            print(f"error: the closure was refused: {exc}", file=sys.stderr)
            return 2
    return census(image, closure, sha1_hex(image))


if __name__ == "__main__":
    raise SystemExit(main())
