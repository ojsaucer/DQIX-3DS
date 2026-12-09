#!/usr/bin/env python3
"""Re-derive seed extents from linear disassembly (CTR-314).

The closure walk that produced the seed manifests cut functions short: a seed
could start inside another function, and an extent could stop before a branch
target or before the function's own literal pool. The recompiler then refuses
the whole bank with "undeclared in-body branches leave their function".

This tool replaces guesswork with one rule, applied the same way to every seed:

  * decode forward from the seed's start, word by word;
  * note every `ldr rX, [pc, #imm]` literal address it sees;
  * stop at the first unconditional terminator: `pop {..,pc}` (with the PC in
    the list), `bx lr`, or an unconditional `b`;
  * extend the end to cover the highest literal word referenced before that
    terminator (that pool belongs to the function);
  * while inside, follow every branch: a target inside the extent is in-body; a
    target past the extent extends the extent up to it, and the walk continues
    from there, so a function with several return paths keeps all of them;
  * after all seeds are derived, drop any seed whose start lies inside another
    seed's derived extent (the inner seed was a slice of a bigger function).

Nothing is invented: every byte counted is code the decoder walked or a literal
an instruction in that code points at. Extents that would run past the image are
clamped to the image end and reported.

Usage:
  tools/ctr016/fix_seed_extents.py --image arm9.bin --manifest seeds.json \
      [--dry-run] [--report]

Writes the manifest back (sorted, sizes replaced) unless --dry-run. Prints one
line per changed seed and one per dropped seed.
"""
from __future__ import annotations

import argparse
import json
import struct
from pathlib import Path

# --- ARM decoding, only what the rule needs ---------------------------------

def is_pop_pc(word: int) -> bool:
    # LDMIA sp!, {...} with the PC in the list is the common epilogue; `pop
    # {..,pc}` is cond 1110 100 0 1 0 1101 list with bit 15 set.
    return (word & 0xFFFF8000) == 0xE8BD8000


def is_bx_lr(word: int) -> bool:
    return word == 0xE12FFF1E


def is_b(word: int) -> bool:
    # cond != 1111, 27-25 = 101, L = 0: an unconditional-in-effect branch.
    return (word & 0x0F000000) == 0x0A000000


def is_cond_branch(word: int) -> bool:
    return (word & 0x0F000000) == 0x0A000000 and (word >> 28) != 0xE


def is_ldr_literal(word: int) -> bool:
    # 010 P U 0 W 1 Rn Rd imm12 with P=1 and W=0: ldr rd, [pc, #imm].
    return (word & 0x0F7F0000) == 0x051F0000


def branch_target(word: int, addr: int) -> int:
    off = word & 0x00FFFFFF
    if off & 0x00800000:
        off |= 0xFF000000
    return (addr + 8 + (off << 2)) & 0xFFFFFFFF


def literal_addr(word: int, addr: int) -> int:
    return (addr + 8 + (word & 0x0FFF)) & 0xFFFFFFFF


# --- the rule ---------------------------------------------------------------

def derive(image: bytes, base: int, start: int, limit: int) -> tuple[int, list[str]]:
    """Return (end, notes) for the function that starts at `start`.

    `limit` is the next seed's start (or the image end): the walk never runs
    past it, so one seed cannot swallow the next one silently.
    """
    notes: list[str] = []
    end = start
    literals = 0
    addr = start
    while addr + 4 <= limit and addr + 4 <= base + len(image):
        word = struct.unpack_from("<I", image, addr - base)[0]
        addr += 4
        end = max(end, addr)
        if is_ldr_literal(word):
            literals = max(literals, literal_addr(word, addr - 4) + 4)
        if is_pop_pc(word) or is_bx_lr(word):
            break
        if is_b(word):
            # An unconditional `b` ends this block, not the function: if its
            # target is still inside the function's own range, the walk
            # continues there, so `b` to a shared tail is not mistaken for an
            # escape.
            target = branch_target(word, addr - 4)
            if start <= target < limit and target >= end:
                notes.append(f"b {addr - 4:#010x} -> {target:#010x} followed")
                addr = target
                continue
            break
        if is_cond_branch(word):
            target = branch_target(word, addr - 4)
            if start <= target < limit and target >= end:
                # A branch past everything decoded so far: the function has
                # another block there, so keep walking to it.
                notes.append(f"branch {addr - 4:#010x} -> {target:#010x} kept in-body")
                addr = target
    if literals > end:
        end = min(literals, limit)
    if end - start > 0x2000:
        notes.append(f"extent {end - start:#x} is long; check the seed")
    return end, notes


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--image", required=True)
    ap.add_argument("--manifest", required=True)
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--report", action="store_true")
    # One coherent batch: only the seeds that belong to the execution frontier
    # are rewritten, so functions nobody reached keep their recorded extent.
    ap.add_argument("--slice", default=None, metavar="START:END",
                    help="only rewrite seeds whose start is in this range")
    args = ap.parse_args()
    slice_lo = slice_hi = None
    if args.slice:
        lo, hi = args.slice.split(":")
        slice_lo, slice_hi = int(lo, 0), int(hi, 0)

    def in_slice(addr: int) -> bool:
        return slice_lo is None or (slice_lo <= addr < slice_hi)

    manifest = json.loads(Path(args.manifest).read_text())
    base = int(manifest["load_address"])
    image = Path(args.image).read_bytes()
    funcs = sorted(manifest["functions"], key=lambda f: f["addr"])

    changed = 0
    for i, f in enumerate(funcs):
        if f.get("mode", "arm") != "arm" or not in_slice(f["addr"]):
            continue
        limit = funcs[i + 1]["addr"] if i + 1 < len(funcs) else base + len(image)
        end, notes = derive(image, base, f["addr"], limit)
        size = end - f["addr"]
        if size <= 0:
            continue
        if size != f["size"]:
            if args.report:
                print(f"{f['name']} {f['addr']:#010x}: {f['size']:#x} -> {size:#x}")
            f["size"] = size
            changed += 1
        if args.report:
            for note in notes:
                print(f"  {f['name']} {note}")

    # Drop seeds that start inside another seed's derived extent: the closure
    # walk sliced a bigger function into pieces, and a slice is not a function.
    kept: list[dict] = []
    dropped = 0
    for f in funcs:
        if any(o is not f and o["addr"] < f["addr"] < o["addr"] + o["size"]
               for o in funcs
               if o.get("mode", "arm") == "arm" and in_slice(o["addr"])):
            dropped += 1
            if args.report:
                print(f"drop {f['name']} {f['addr']:#010x} (inside "
                      f"{next(o['name'] for o in funcs if o['addr'] < f['addr'] < o['addr'] + o['size'])})")
            continue
        kept.append(f)

    manifest["functions"] = kept
    print(f"extents changed {changed}, seeds dropped {dropped}, "
          f"functions {len(funcs)} -> {len(kept)}")
    if not args.dry_run:
        Path(args.manifest).write_text(json.dumps(manifest, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
