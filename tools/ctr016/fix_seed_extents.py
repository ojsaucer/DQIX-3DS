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

def derive(image: bytes, base: int, start: int, limit: int) -> tuple[int, list[str], list[int]]:
    """Return (end, notes, escapes) for the function that starts at `start`.

    `limit` is the next seed's start (or the image end): the walk never runs
    past it, so one seed cannot swallow the next one silently. A branch target
    outside [start, limit) is returned in `escapes` so the caller can add it as
    a seed instead of refusing the bank.
    """
    notes: list[str] = []
    escapes: list[int] = []
    end = start
    literals = 0
    last_target = 0
    addr = start
    while addr + 4 <= limit and addr + 4 <= base + len(image):
        word = struct.unpack_from("<I", image, addr - base)[0]
        addr += 4
        end = max(end, addr)
        if is_ldr_literal(word):
            literals = max(literals, literal_addr(word, addr - 4) + 4)
        branch = is_b(word) or is_cond_branch(word)
        if branch:
            target = branch_target(word, addr - 4)
            if start <= target < limit:
                # In range, even when it is the very next word or the shared
                # tail of several returns: the end must cover it.
                last_target = max(last_target, target)
            else:
                escapes.append(target)
        if is_pop_pc(word) or is_bx_lr(word):
            break
        if is_b(word):
            # An unconditional `b` ends this block, not the function: follow a
            # target still inside the range, so a `b` to a shared tail is not
            # read as an escape.
            if start <= target < limit:
                if target >= end:
                    notes.append(f"b {addr - 4:#010x} -> {target:#010x} followed")
                    addr = target
                continue
            break
        if is_cond_branch(word) and start <= target < limit and target >= end:
            notes.append(f"branch {addr - 4:#010x} -> {target:#010x} kept in-body")
            addr = target
    end = max(end, last_target + 4)
    if literals > end:
        end = min(literals, limit)
    if end - start > 0x2000:
        notes.append(f"extent {end - start:#x} is long; check the seed")
    return end, notes, escapes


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
    added_total = 0
    # A branch that leaves its function is work, never a refusal: seed its
    # target and derive again, so one pass cannot hide a second escape behind
    # the first. The loop ends when a pass adds nothing.
    for _round in range(8):
        funcs = sorted(manifest["functions"], key=lambda f: f["addr"])
        added: list[dict] = []
        for i, f in enumerate(funcs):
            if f.get("mode", "arm") != "arm":
                continue
            # Walk to the image end, not to the next seed's start: the next
            # seed is often a slice of this function, and clamping the walk to
            # it would make the extent short forever. The drop pass below is
            # what removes a seed that turns out to be inside this extent.
            limit = base + len(image)
            end, notes, escapes = derive(image, base, f["addr"], limit)
            size = end - f["addr"]
            if size <= 0:
                continue
            if size != f["size"] and in_slice(f["addr"]):
                if args.report:
                    print(f"{f['name']} {f['addr']:#010x}: {f['size']:#x} -> {size:#x}")
                f["size"] = size
                changed += 1
            if args.report:
                for note in notes:
                    print(f"  {f['name']} {note}")
            # Unknown escapes only: a target the slice already covers is
            # somebody's function and needs no new seed.
            known = {g["addr"] for g in manifest["functions"]}
            # A branch into a routine the symbols name (libgcc, an SDK
            # helper) is covered by that routine: seeding a function inside it
            # would split a named routine, which the manifest must never do.
            named_extents = [(g["addr"], g["addr"] + g["size"], g["name"])
                             for g in manifest["functions"]
                             if not g["name"].startswith("func_")]
            for target in escapes:
                inside_named = any(lo < target < hi
                                   for lo, hi, _name in named_extents)
                if (base <= target < base + len(image) and target not in known
                        and not inside_named):
                    if args.report:
                        print(f"  seed {target:#010x} (branch target of {f['name']})")
                    known.add(target)
                    added.append({
                        "name": f"func_{target:08x}",
                        "addr": target,
                        "size": 4,
                        "mode": "arm",
                        "reason": f"branch target of {f['name']} ({f['addr']:#010x}), "
                                  f"seeded by fix_seed_extents",
                    })
        if not added:
            break
        manifest["functions"].extend(added)
        added_total += len(added)
        funcs = sorted(manifest["functions"], key=lambda f: f["addr"])
    if added_total:
        print(f"auto-seeded {added_total} branch target(s)")

    # Resolve every overlap, across the whole manifest: a seed that starts
    # inside another seed's derived extent is a slice of a bigger function, not
    # a function. A named routine always wins: a heuristic `func_` seed that
    # covers a named one is shrunk to stop at it, and any seed inside a named
    # routine is dropped. Only heuristic seeds are ever shrunk.
    funcs = sorted(manifest["functions"], key=lambda f: f["addr"])
    for _pass in range(4):
        moved = False
        for f in funcs:
            for o in funcs:
                if o is f or o.get("mode", "arm") != "arm":
                    continue
                if not (o["addr"] < f["addr"] < o["addr"] + o["size"]):
                    continue
                if o["name"].startswith("func_") and not f["name"].startswith("func_"):
                    new_size = f["addr"] - o["addr"]
                    if new_size > 0 and new_size < o["size"]:
                        if args.report:
                            print(f"shrink {o['name']} {o['addr']:#010x}: "
                                  f"{o['size']:#x} -> {new_size:#x} (named {f['name']})")
                        o["size"] = new_size
                        moved = True
        if not moved:
            break

    kept: list[dict] = []
    dropped = 0
    for f in funcs:
        container = next((o for o in funcs if o is not f
                          and o["addr"] < f["addr"] < o["addr"] + o["size"]),
                         None)
        if container is not None:
            dropped += 1
            if args.report:
                print(f"drop {f['name']} {f['addr']:#010x} (inside {container['name']})")
            continue
        kept.append(f)

    manifest["functions"] = kept
    # A dropped seed takes its record with it: a name/size pair in these lists
    # that no longer has a function is a stale claim the emitter rejects.
    live = {f["addr"] for f in kept}
    by_addr = {f["addr"]: f for f in kept}
    for key in ("unsupported", "escapes"):
        if isinstance(manifest.get(key), list):
            kept_records = []
            for e in manifest[key]:
                f = by_addr.get(e["addr"])
                if f is None:
                    continue
                # The record must repeat the function it describes, so a
                # corrected size is copied into the record, not left stale.
                e["name"] = f["name"]
                e["size"] = f["size"]
                kept_records.append(e)
            manifest[key] = kept_records
    print(f"extents changed {changed}, seeds dropped {dropped}, "
          f"functions {len(funcs)} -> {len(kept)}")
    if not args.dry_run:
        Path(args.manifest).write_text(json.dumps(manifest, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
