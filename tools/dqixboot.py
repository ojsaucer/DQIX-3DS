#!/usr/bin/env python3
"""Decode the ARM9 entry point and follow its direct control flow.

The DS header stores the ARM9 entry point at offset 0x24 and the load address at
0x28. This tool decodes a bounded instruction window at that entry, follows
direct B/BL targets with a depth limit, and reports whether any watched address
range (for example the CTR-016 generated-bank window) is reachable, either by a
direct branch or through a PC-relative literal load.

It prints structural facts only: addresses, mnemonics, targets, pool addresses
and sizes. It never dumps payload bytes or string contents.

    python3 tools/dqixboot.py --arm9 arm9.bin --entry 0x02000800
    python3 tools/dqixboot.py --rom dump.nds --arm9 arm9.bin --json
    python3 tools/dqixboot.py --arm9 arm9.bin --entry 0x02000800 \
        --watch 0x0208CF98:0x0208E824 --trace-depth 6

The image is the *decompressed* ARM9 binary, loaded at the header's load
address. A ROM's ARM9 is usually compressed, so --rom only supplies the entry
and load address; pass the decompressed image with --arm9 to decode.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from collections import deque
from pathlib import Path

import dqixrom

COND_SUFFIX = (
    "eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc",
    "hi", "ls", "ge", "lt", "gt", "le", "", "nv",
)

DP_OPS = (
    "and", "eor", "sub", "rsb", "add", "adc", "sbc", "rsc",
    "tst", "teq", "cmp", "cmn", "orr", "mov", "bic", "mvn",
)

DP_NO_RD = {8, 9, 10, 11}  # tst, teq, cmp, cmn

SHIFT_NAMES = ("lsl", "lsr", "asr", "ror")

REG_NAMES = (
    "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7",
    "r8", "r9", "sl", "fp", "ip", "sp", "lr", "pc",
)


class BootError(ValueError):
    pass


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def sign_extend(value: int, bits: int) -> int:
    sign = 1 << (bits - 1)
    return (value & (sign - 1)) - (value & sign)


def ror32(value: int, amount: int) -> int:
    amount &= 31
    if amount == 0:
        return value & 0xFFFFFFFF
    value &= 0xFFFFFFFF
    return ((value >> amount) | (value << (32 - amount))) & 0xFFFFFFFF


def reg_list(mask: int) -> str:
    names = [REG_NAMES[i] for i in range(16) if mask & (1 << i)]
    return "{" + ", ".join(names) + "}"


def parse_range(text: str) -> tuple[int, int]:
    try:
        low, high = text.split(":", 1)
        lo = int(low, 0)
        hi = int(high, 0)
    except ValueError as exc:
        raise BootError(f"bad range {text!r}; expected LO:HI") from exc
    if lo > hi:
        raise BootError(f"range {text!r} has LO > HI")
    return lo, hi


def parse_roots(text: str) -> tuple[int, ...]:
    """Parse `ADDR[,ADDR...]`, extra depth-0 roots beside the entry.

    Same seeds as `tools/ctr016/reach_closure.py --roots`: the ITCM is
    entered from six ARM9 sites, so a walk from its own base is not a
    closure. Only the 4-byte alignment is checked here; whether a root is
    inside the image depends on `--base` and the loaded file, so
    `explore` refuses an out-of-image root with a named error instead of
    silently dropping it.
    """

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


def _shift_text(word: int) -> str:
    """Render the shift half of a register operand (bits 11-4)."""
    shift = (word >> 4) & 0xFF
    if not shift:
        return ""
    kind = SHIFT_NAMES[(shift >> 5) & 0x3]
    amount = (shift >> 7) & 0x1F
    if amount:
        return f", {kind} #{amount}"
    return f", {kind} {REG_NAMES[shift & 0xF]}"


def decode(word: int, addr: int, image: bytes, base: int) -> dict:
    """Decode one ARM instruction into a small structural record.

    `kind` is one of: "b", "bcc", "bl", "blx", "return", "indirect", "other",
    "undecoded". `target` is a direct branch target; `literal` is
    (pool_address, value) for a PC-relative load; `writes_sp` is set when the
    instruction's destination register is r13.
    """
    cond = (word >> 28) & 0xF
    suffix = "" if cond == 0xE else COND_SUFFIX[cond]
    out = {
        "addr": addr,
        "word": word,
        "text": "",
        "kind": "other",
        "target": None,
        "literal": None,
        "reg": None,
        "rd": None,
        "writes_sp": False,
        "undecoded": False,
    }

    def emit(mnemonic: str, operands: str = "") -> dict:
        out["text"] = f"{mnemonic}{suffix}" + (f"\t{operands}" if operands else "")
        return out

    # Branch and branch-with-link.
    if (word >> 25) & 0x7 == 0b101:
        offset = sign_extend(word & 0xFFFFFF, 24) << 2
        target = (addr + 8 + offset) & 0xFFFFFFFF
        link = (word >> 24) & 1
        out["target"] = target
        out["kind"] = "bl" if link else ("b" if cond == 0xE else "bcc")
        return emit("bl" if link else "b", f"0x{target:08x}")

    # BX / BLX (register). BLX has its own encoding (`0x012FFF30`), and it is
    # how compiled C calls a function pointer (`blx ip`), so treating it as an
    # unrelated instruction would lose every indirect call in the image. Unlike
    # BX, BLX returns, so the calling body continues after it.
    if word & 0x0FFFFFF0 in (0x012FFF10, 0x012FFF30):
        rm = word & 0xF
        if word & 0x0FFFFFF0 == 0x012FFF30:
            out["reg"] = rm
            out["kind"] = "blx"
            return emit("blx", REG_NAMES[rm])
        out["reg"] = rm
        out["kind"] = "indirect" if rm != 14 else "return"
        return emit("bx", REG_NAMES[rm])

    # MRS / MSR.
    if word & 0x0FBF0FFF == 0x010F0000:
        rd = (word >> 12) & 0xF
        src = "spsr" if (word >> 22) & 1 else "cpsr"
        return emit("mrs", f"{REG_NAMES[rd]}, {src}")
    if word & 0x0FB0FFF0 == 0x0120F000:
        rm = word & 0xF
        mask = (word >> 16) & 0xF
        fields = "".join(
            name for bit, name in ((1, "c"), (2, "x"), (4, "s"), (8, "f")) if mask & bit
        )
        target = "spsr" if (word >> 22) & 1 else "cpsr"
        return emit("msr", f"{target}_{fields or '?'}, {REG_NAMES[rm]}")

    # Multiply / multiply-accumulate.
    if word & 0x0FC000F0 == 0x00000090:
        rd = (word >> 16) & 0xF
        rn = (word >> 12) & 0xF
        rs = (word >> 8) & 0xF
        rm = word & 0xF
        out["writes_sp"] = rd == 13
        if (word >> 21) & 1:
            return emit("mla", f"{REG_NAMES[rd]}, {REG_NAMES[rm]}, {REG_NAMES[rs]}, {REG_NAMES[rn]}")
        return emit("mul", f"{REG_NAMES[rd]}, {REG_NAMES[rm]}, {REG_NAMES[rs]}")

    # Halfword and signed transfers (bits 6-5 select H / SB / SH).
    if word & 0x0E000090 == 0x00000090:
        load = (word >> 20) & 1
        imm = (word >> 22) & 1
        pre = (word >> 24) & 1
        up = (word >> 23) & 1
        writeback = (word >> 21) & 1
        rn = (word >> 16) & 0xF
        rd = (word >> 12) & 0xF
        op = (word >> 5) & 0x3
        if load:
            name = ("swp", "ldrh", "ldrsb", "ldrsh")[op]
        else:
            name = ("swp", "strh", "strd", "strd")[op]
        if imm:
            offset = ((word >> 4) & 0xF0) | (word & 0xF)
            off_text = f"#0x{offset:x}"
        else:
            off_text = REG_NAMES[word & 0xF]
        sign = "" if up else "-"
        if pre:
            mem = f"[{REG_NAMES[rn]}, {sign}{off_text}]"
            if writeback:
                mem = mem[:-1] + "]!"
        else:
            mem = f"[{REG_NAMES[rn]}], {sign}{off_text}"
        out["writes_sp"] = rd == 13
        return emit(name, f"{REG_NAMES[rd]}, {mem}")

    # Single data transfer (word/byte).
    if (word >> 26) & 0x3 == 0b01:
        load = (word >> 20) & 1
        byte = (word >> 22) & 1
        pre = (word >> 24) & 1
        up = (word >> 23) & 1
        writeback = (word >> 21) & 1
        rn = (word >> 16) & 0xF
        rd = (word >> 12) & 0xF
        name = ("str", "ldr")[load] + ("b" if byte else "")
        if word & (1 << 25):
            off_text = REG_NAMES[word & 0xF] + _shift_text(word)
        else:
            off_text = f"#0x{word & 0xFFF:x}"
        sign = "" if up else "-"
        if pre:
            mem = f"[{REG_NAMES[rn]}, {sign}{off_text}]"
            if writeback:
                mem = mem[:-1] + "]!"
        else:
            mem = f"[{REG_NAMES[rn]}], {sign}{off_text}"
        out["writes_sp"] = rd == 13
        if load and rn == 15 and pre:
            delta = int(word & 0xFFF) if up else -int(word & 0xFFF)
            pool = (addr + 8 + delta) & 0xFFFFFFFF
            value = u32(image, pool - base) if base <= pool <= base + len(image) - 4 else None
            out["literal"] = (pool, value)
            out["rd"] = rd
            return emit("ldr", f"{REG_NAMES[rd]}, [pc, {sign}{off_text}]  ; 0x{pool:08x}")
        return emit(name, f"{REG_NAMES[rd]}, {mem}")

    # Block transfer.
    if (word >> 25) & 0x7 == 0b100:
        load = (word >> 20) & 1
        rn = (word >> 16) & 0xF
        mask = word & 0xFFFF
        writeback = (word >> 21) & 1
        pre = (word >> 24) & 1
        up = (word >> 23) & 1
        out["writes_sp"] = rn == 13 and bool(writeback)
        # A load that writes pc leaves the straight-line path, whether or not
        # the disassembly name is `pop`: `pop {r4, pc}` ends a function
        # exactly like `ldm sp!, {r4, pc}`. The `pop` alias returned before
        # the kind was set, so `pop {...,pc}` stayed an `other` instruction
        # and a body decoded through the next function.
        if load and mask & (1 << 15):
            out["kind"] = "return"
        if rn == 13 and writeback and pre and not up and not load:
            return emit("push", reg_list(mask))
        if rn == 13 and writeback and not pre and up and load:
            return emit("pop", reg_list(mask))
        name = ("ldm" if load else "stm") + {(0, 0): "da", (0, 1): "ia", (1, 0): "db", (1, 1): "ib"}[(pre, up)]
        return emit(name, f"{REG_NAMES[rn]}{'!' if writeback else ''}, {reg_list(mask)}")

    # Data processing.
    if (word >> 26) & 0x3 == 0:
        opcode = (word >> 21) & 0xF
        immediate = (word >> 25) & 1
        set_flags = (word >> 20) & 1
        rn = (word >> 16) & 0xF
        rd = (word >> 12) & 0xF
        name = DP_OPS[opcode]
        if immediate:
            value = ror32(word & 0xFF, ((word >> 8) & 0xF) * 2)
            operand = f"#0x{value:x}"
        else:
            operand = REG_NAMES[word & 0xF] + _shift_text(word)
        s_text = "s" if set_flags and opcode not in DP_NO_RD else ""
        out["writes_sp"] = opcode not in DP_NO_RD and rd == 13
        if opcode in DP_NO_RD:
            return emit(name + s_text, f"{REG_NAMES[rn]}, {operand}")
        if opcode in (13, 15):  # mov, mvn
            return emit(name + s_text, f"{REG_NAMES[rd]}, {operand}")
        return emit(name + s_text, f"{REG_NAMES[rd]}, {REG_NAMES[rn]}, {operand}")

    # Coprocessor transfers and operations.
    if word & 0x0F000010 == 0x0E000010:
        load = (word >> 20) & 1
        cp = (word >> 8) & 0xF
        opc1 = (word >> 21) & 0x7
        crn = (word >> 16) & 0xF
        rd = (word >> 12) & 0xF
        crm = word & 0xF
        opc2 = (word >> 5) & 0x7
        return emit(
            "mrc" if load else "mcr",
            f"{cp}, {opc1}, {REG_NAMES[rd]}, cr{crn}, cr{crm}, {{{opc2}}}",
        )

    # Supervisor call.
    if (word >> 24) & 0xF == 0xF:
        return emit("svc", f"#0x{word & 0xFFFFFF:x}")

    out["undecoded"] = True
    out["text"] = f".word\t0x{word:08x}"
    return out


def in_image(addr: int, base: int, size: int) -> bool:
    return base <= addr <= base + size - 4


def scan_body(image: bytes, base: int, entry: int, budget: int) -> dict:
    """Decode every straight-line path from `entry` until returns/indirects.

    Direct branches are followed inside the same body (a tail merge or a
    conditional target), so a body is decoded completely instead of stopping at
    its first unconditional branch. Each terminal path is recorded.
    """
    seen: set[int] = set()
    pending: list[int] = [entry]
    targets: list[int] = []
    terminals: list[dict] = []
    literals: list[dict] = []
    sp_writes: list[dict] = []
    last_literal: dict[int, tuple[int, int | None]] = {}
    # Every `bl` whose r0-r3 hold a PC-relative literal value is a function
    # pointer passed as an argument: `__cxa_vec_ctor(array, count, size, ctor,
    # dtor)` takes the constructor in r3 and a runtime callback table is
    # filled the same way, so those values are call targets that no branch
    # names.
    assigns: list[dict] = []
    count = 0

    while pending and count < budget:
        pc = pending.pop()
        while count < budget:
            if not in_image(pc, base, len(image)):
                terminals.append({"addr": pc, "reason": "out-of-image"})
                break
            if pc in seen:
                terminals.append({"addr": pc, "reason": "loop"})
                break
            seen.add(pc)
            insn = decode(u32(image, pc - base), pc, image, base)
            count += 1

            if insn["literal"] is not None:
                last_literal[insn["rd"]] = insn["literal"]
                literals.append({
                    "addr": pc,
                    "pool": insn["literal"][0],
                    "value": insn["literal"][1],
                    "text": insn["text"],
                })
            if insn["writes_sp"]:
                sp_writes.append({"addr": pc, "text": insn["text"]})

            kind = insn["kind"]
            if kind in ("bl", "blx"):
                for reg in range(4):
                    pool = last_literal.get(reg)
                    if pool is not None and pool[1] is not None:
                        assigns.append({"addr": pc, "reg": reg,
                                        "pool": pool[0], "value": pool[1]})
            if kind == "b":
                targets.append(insn["target"])
                pending.append(insn["target"])
                break
            if kind == "bcc":
                targets.append(insn["target"])
                pending.append(insn["target"])
                pc += 4
                continue
            if kind == "bl":
                targets.append(insn["target"])
                pc += 4
                continue
            if kind == "blx":
                # A call through a register returns: follow the target when a
                # literal in this body supplied it, then keep decoding.
                pool = last_literal.get(insn["reg"])
                if pool and in_image(pool[1], base, len(image)):
                    targets.append(pool[1])
                pc += 4
                continue
            if kind == "return":
                terminals.append({"addr": pc, "reason": "return"})
                break
            if kind == "indirect":
                reg = insn["reg"]
                pool = last_literal.get(reg)
                terminals.append({
                    "addr": pc,
                    "reason": "indirect",
                    "text": insn["text"],
                    "reg": REG_NAMES[reg],
                    "pool": pool[0] if pool else None,
                    "value": pool[1] if pool else None,
                })
                break
            if insn["undecoded"]:
                terminals.append({"addr": pc, "reason": "undecoded"})
                break
            pc += 4
        else:
            terminals.append({"addr": pc, "reason": "limit"})

    if count >= budget and pending:
        terminals.append({"addr": pending[-1], "reason": "limit"})

    indirect = next((item for item in terminals if item["reason"] == "indirect"), None)
    literal_edge = None
    if indirect and indirect["value"] is not None and in_image(indirect["value"], base, len(image)):
        literal_edge = indirect["value"]
    real = [item for item in terminals if item["reason"] != "loop"]
    last = real[-1] if real else (terminals[-1] if terminals else None)
    return {
        "stop": last["reason"] if last else "limit",
        "terminals": terminals,
        "terminal_count": len(terminals),
        "targets": targets,
        "indirect": indirect,
        "literal_edge": literal_edge,
        "literals": literals,
        "assigns": assigns,
        "sp_writes": sp_writes,
        "insns": count,
        "addrs": sorted(seen),
    }


def explore(image: bytes, base: int, entry: int, max_depth: int,
            watches: list[tuple[int, int]], follow_literals: bool = False,
            max_functions: int = 4096, max_insns: int = 400000,
            roots: tuple[int, ...] = ()) -> dict:
    """Breadth-first follow of branch targets, bounded by depth.

    Direct B/BL targets are always followed. With `follow_literals`, an
    indirect transfer whose target was loaded from a PC-relative literal inside
    the image is followed too and marked as a literal edge. `roots` are extra
    depth-0 seeds beside the entry, the same seeds `reach_closure.walk` takes
    (`--roots`): the ITCM is entered from six ARM9 sites, so a walk from its
    own base is not a closure. Each root must be in-image and 4-byte aligned
    and adds no clamp of its own; the default seeds nothing extra.
    """
    for root in roots:
        if not in_image(root, base, len(image)):
            raise BootError(
                f"root {root:#010x} is outside the image "
                f"[{base:#010x}, {base + len(image):#010x})"
            )
        if root % 4 != 0:
            raise BootError(f"root {root:#010x} is not 4-byte aligned")
    bodies: dict[int, dict] = {}
    order: list[int] = []
    queue: deque[tuple[int, int, tuple[int, ...]]] = deque([(entry, 0, (entry,))])
    for root in roots:
        queue.append((root, 0, (root,)))
    sp_writes: list[dict] = []
    literal_hits: list[dict] = []
    depth_limited: list[int] = []
    outside: list[int] = []
    covered: set[int] = set()
    literal_edges: list[dict] = []
    insn_total = 0

    while queue and len(bodies) < max_functions and insn_total < max_insns:
        addr, depth, path = queue.popleft()
        if addr in bodies or addr in covered:
            continue
        if not in_image(addr, base, len(image)):
            outside.append(addr)
            continue
        budget = max(1, min(8192, max_insns - insn_total))
        body = scan_body(image, base, addr, budget)
        insn_total += body["insns"]
        body["depth"] = depth
        body["path"] = list(path)
        bodies[addr] = body
        order.append(addr)
        covered.update(body["addrs"])
        for item in body["sp_writes"]:
            if item["addr"] not in {entry["addr"] for entry in sp_writes}:
                sp_writes.append(item)
        for literal in body["literals"]:
            for lo, hi in watches:
                if literal["value"] is not None and lo <= literal["value"] <= hi:
                    literal_hits.append({
                        "addr": literal["addr"],
                        "pool": literal["pool"],
                        "value": literal["value"],
                        "range": f"0x{lo:08x}:0x{hi:08x}",
                        "path": list(path),
                    })
        edges = list(body["targets"])
        if follow_literals and body["literal_edge"] is not None:
            edges.append(body["literal_edge"])
            literal_edges.append({
                "from": addr,
                "addr": body["indirect"]["addr"],
                "target": body["literal_edge"],
                "pool": body["indirect"]["pool"],
            })
        for target in edges:
            if target in bodies or target in covered:
                continue
            if depth + 1 > max_depth:
                if target not in depth_limited:
                    depth_limited.append(target)
                continue
            queue.append((target, depth + 1, path + (target,)))

    direct_hits = []
    for addr in order:
        for lo, hi in watches:
            if lo <= addr <= hi:
                direct_hits.append({
                    "addr": addr,
                    "range": f"0x{lo:08x}:0x{hi:08x}",
                    "path": bodies[addr]["path"],
                })

    return {
        "order": order,
        "bodies": bodies,
        "insns": insn_total,
        "sp_writes": sp_writes,
        "direct_hits": direct_hits,
        "literal_hits": literal_hits,
        "literal_edges": literal_edges,
        "depth_limited": depth_limited,
        "outside": outside,
    }


def load_image(path: str) -> bytes:
    try:
        return Path(path).read_bytes()
    except OSError as exc:
        raise BootError(f"cannot read image: {exc}") from exc


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--arm9", help="decompressed ARM9 image")
    parser.add_argument("--rom", help="ROM dump; supplies entry (0x24) and load (0x28)")
    parser.add_argument("--entry", help="entry address, e.g. 0x02000800")
    parser.add_argument("--base", default=None,
                        help="load address (default: from --rom, else 0x02000000)")
    parser.add_argument("--size", type=int, default=64,
                        help="instructions decoded at the entry (default 64)")
    parser.add_argument("--trace-depth", type=int, default=4,
                        help="direct-branch follow depth (default 4)")
    parser.add_argument("--watch", action="append", default=[], metavar="LO:HI",
                        help="address range to test for reachability (repeatable)")
    parser.add_argument("--follow-literals", action="store_true",
                        help="also follow an indirect target loaded from an in-image literal")
    parser.add_argument("--roots", type=parse_roots, default=(),
                        metavar="ADDR[,ADDR...]",
                        help="extra depth-0 roots beside the entry, the same "
                             "seeds as tools/ctr016/reach_closure.py --roots "
                             "(e.g. the ITCM's six ARM9 entry sites); each "
                             "must be in-image and 4-byte aligned")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    try:
        if not args.arm9:
            if args.rom:
                raise BootError(
                    "--rom only supplies the entry; pass the decompressed image with --arm9"
                )
            raise BootError("--arm9 is required")
        image = load_image(args.arm9)
        if len(image) < 8:
            raise BootError("image is too small to decode")
        if len(image) % 4:
            raise BootError("image size is not a multiple of 4")

        header = None
        base = int(args.base, 0) if args.base else None
        entry = int(args.entry, 0) if args.entry else None
        if args.rom:
            try:
                header = dqixrom.parse(Path(args.rom).read_bytes())
            except (OSError, dqixrom.RomError) as exc:
                raise BootError(f"cannot read ROM header: {exc}") from exc
            if base is None:
                base = header["arm9"]["ram_addr"]
            if entry is None:
                entry = header["arm9"]["entry"]
        if base is None:
            base = 0x02000000
        if entry is None:
            raise BootError("no entry: pass --entry or --rom")
        if args.size <= 0:
            raise BootError("--size must be positive")
        if args.trace_depth < 0:
            raise BootError("--trace-depth must be >= 0")

        if entry % 4:
            raise BootError(f"entry 0x{entry:08x} is not word-aligned")
        if not (base <= entry <= base + len(image) - 4):
            raise BootError(
                f"entry 0x{entry:08x} is outside the image window "
                f"0x{base:08x}-0x{base + len(image) - 1:08x}"
            )

        watches = [parse_range(text) for text in args.watch]

        window = []
        pc = entry
        for _ in range(args.size):
            if not in_image(pc, base, len(image)):
                break
            window.append(decode(u32(image, pc - base), pc, image, base))
            pc += 4

        trace = explore(image, base, entry, args.trace_depth, watches,
                        follow_literals=args.follow_literals,
                        roots=args.roots)

        result = {
            "image": {
                "path": str(args.arm9),
                "size": len(image),
                "base": base,
                "end": base + len(image),
                "entry": entry,
                "entry_offset": entry - base,
            },
            "header": None if header is None else {
                "game_code": header["game_code"],
                "region": header["region"],
                "arm9_entry": header["arm9"]["entry"],
                "arm9_load": header["arm9"]["ram_addr"],
                "arm9_size": header["arm9"]["size"],
                "size_matches_image": header["arm9"]["size"] == len(image),
            },
            "instructions": window,
            "sp_writes": trace["sp_writes"],
            "trace": [
                {
                    "addr": addr,
                    "depth": trace["bodies"][addr]["depth"],
                    "stop": trace["bodies"][addr]["stop"],
                    "terminal_count": trace["bodies"][addr]["terminal_count"],
                    "insns": trace["bodies"][addr]["insns"],
                    "targets": trace["bodies"][addr]["targets"],
                    "terminals": trace["bodies"][addr]["terminals"],
                    "indirect": trace["bodies"][addr]["indirect"],
                }
                for addr in trace["order"]
            ],
            "reachable": {
                "functions": len(trace["order"]),
                "instructions": trace["insns"],
                "follow_literals": args.follow_literals,
                "literal_edges": trace["literal_edges"],
                "depth_limited": trace["depth_limited"],
                "outside": trace["outside"],
                **({"roots": [f"0x{root:08x}" for root in args.roots]}
                   if args.roots else {}),
            },
            "watches": [
                {
                    "range": f"0x{lo:08x}:0x{hi:08x}",
                    "direct_hits": trace["direct_hits"],
                    "literal_hits": trace["literal_hits"],
                    "reachable": bool(trace["direct_hits"]),
                }
                for lo, hi in watches
            ],
        }

        if args.json:
            print(json.dumps(result, indent=2))
            return 0

        print(f"image   {args.arm9}: {len(image)} bytes at "
              f"0x{base:08x}-0x{base + len(image) - 1:08x}")
        if header is not None:
            print(
                f"header  {header['game_code']} ({header['region']}) entry "
                f"0x{header['arm9']['entry']:08x} load 0x{header['arm9']['ram_addr']:08x} "
                f"size 0x{header['arm9']['size']:x} "
                f"({'matches' if header['arm9']['size'] == len(image) else 'DIFFERS from'} image)"
            )
        print(f"entry   0x{entry:08x} (image offset 0x{entry - base:x})")
        print(f"window  {len(window)} instructions")
        for insn in window:
            print(f"  {insn['addr']:08x}  {insn['text']}")
        mode = "direct+literal" if args.follow_literals else "direct"
        print(f"trace   {mode} edges, depth<={args.trace_depth}: "
              f"{len(trace['order'])} functions, {trace['insns']} instructions")
        if args.roots:
            print(f"roots   {len(args.roots)} extra depth-0 seed(s): "
                  + ", ".join(f"0x{root:08x}" for root in args.roots))
        for addr in trace["order"]:
            body = trace["bodies"][addr]
            extra = ""
            if body["indirect"]:
                item = body["indirect"]
                extra = f" via {item['text']}"
                if item["pool"] is not None:
                    extra += f" pool 0x{item['pool']:08x} = 0x{item['value']:08x}"
            print(f"  d{body['depth']} {addr:08x}  {body['stop']:<12} "
                  f"{body['insns']:>4} insns/"
                  f"{body['terminal_count']} terms{extra}")
        if trace["sp_writes"]:
            print("sp      writes:")
            for item in trace["sp_writes"]:
                print(f"  {item['addr']:08x}  {item['text']}")
        if trace["depth_limited"]:
            print(f"depth   {len(trace['depth_limited'])} target(s) not followed: "
                  + ", ".join(f"0x{a:08x}" for a in trace["depth_limited"][:16])
                  + (" ..." if len(trace["depth_limited"]) > 16 else ""))
        for watch in result["watches"]:
            print(f"watch   {watch['range']} reachable={str(watch['reachable']).lower()} "
                  f"direct={len(watch['direct_hits'])} literal={len(watch['literal_hits'])}")
            for hit in watch["direct_hits"][:8]:
                print("  direct  " + " -> ".join(f"0x{a:08x}" for a in hit["path"]))
            for hit in watch["literal_hits"][:8]:
                print(f"  literal {hit['addr']:08x} loads [0x{hit['pool']:08x}] = "
                      f"0x{hit['value']:08x} on "
                      + " -> ".join(f"0x{a:08x}" for a in hit["path"]))
        return 0
    except BootError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
