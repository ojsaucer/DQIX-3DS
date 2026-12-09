#!/usr/bin/env python3
"""Seed a validated dependency batch from a frontier address, not one function.

The console report names one dispatch miss per build, which made every bank
cycle cost a hardware run. This tool turns the same evidence into a batch: from
a frontier PC it walks the code's own branch graph (direct `B`/`BL`, plus a
register-indirect transfer whose target is a PC-relative literal inside the
image) to a bounded depth, keeps what the manifest does not already bank, and
appends the batch in address order.

Two rules are inherited from `add_seed.py` and never relaxed here:

  * the extent is code evidence -- the decomp's `symbols.txt` size when it has
    one, otherwise the decoded body the walk reached (prologue to return);
  * an overlapping extent is refused. A batch that would overlap an existing
    seed is rejected whole, so a partial write cannot leave an inconsistent
    manifest behind.

Names, addresses and sizes only: no image bytes, no disassembly text.

    python3 tools/ctr016/seed_batch.py --from 0x020CD5D4 --depth 2
    python3 tools/ctr016/seed_batch.py --from 0x020CD5D4 --depth 2 --apply \\
        --reason "IPC command-receive chain reached by the reset walk"

`--arm9` defaults to the USA image the emitter pins; `DQIX_ARM9_BIN` overrides
it, the same variable the other bank tools read.
"""

from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = Path(__file__).resolve().parents[1]
for path in (TOOLS, HERE):
    if str(path) not in sys.path:
        sys.path.insert(0, str(path))

import collect_arm9_symbols  # noqa: E402
import dqixboot  # noqa: E402
import gen_wide_bank  # noqa: E402
import reach_closure  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_ARM9 = ROOT / "build/tmp/extract-usa/arm9/arm9.bin"
DEFAULT_SYMBOLS = ROOT / "references/dqix-decomp/config/usa/arm9/symbols.txt"
DEFAULT_MANIFEST = HERE / "arm9_reset_seeds.json"
LOAD_ADDRESS = 0x02000000


class BatchError(ValueError):
    """The batch cannot be described or inserted safely."""


def symbol_sizes(text: str) -> tuple[dict[int, int], dict[int, str], dict[int, str]]:
    """Return (start -> size, start -> name, start -> mode) for sized symbols.

    Thumb bodies are kept: the bank already carries one (`thunk_020001c0`, a
    `swi; bx lr` leaf) and the guest reached a second (`WaitByLoop`), so the
    batch has to be able to say "this seed is Thumb" instead of refusing it as
    misaligned (CTR-272).
    """

    functions, _ = collect_arm9_symbols.parse_symbols(text)
    sizes: dict[int, int] = {}
    names: dict[int, str] = {}
    modes: dict[int, str] = {}
    for function in functions:
        if function.mode not in ("arm", "thumb") or function.size <= 0:
            continue
        sizes.setdefault(function.addr, function.size)
        names.setdefault(function.addr, function.name)
        modes.setdefault(function.addr, function.mode)
    return sizes, names, modes


def overlaps(existing: list[dict], addr: int, size: int) -> dict | None:
    for item in existing:
        if item["addr"] == addr:
            continue
        if addr < item["addr"] + item["size"] and item["addr"] < addr + size:
            return item
    return None


def plan(image: bytes, sizes: dict[int, int], names: dict[int, str],
         modes: dict[int, str], manifest: dict, frontier: int, depth: int,
         limit: int, reachable: bool, entry: int) -> list[dict]:
    if not dqixboot.in_image(frontier, LOAD_ADDRESS, len(image)):
        raise BatchError(f"frontier {frontier:#010x} is outside the image")
    frontier &= ~1  # a Thumb call site may hand over the address with bit 0
    mode = modes.get(frontier, "arm")
    if mode == "thumb":
        # ARM instruction decoding does not apply, so there is no graph walk
        # and no escape scan for this seed: it is one Thumb body with the
        # extent the symbols give it. A body with no symbol extent is refused
        # rather than guessed.
        size = sizes.get(frontier, 0)
        if size <= 0:
            raise BatchError(
                f"Thumb frontier {frontier:#010x} has no symbol extent")
        if overlaps(manifest["functions"], frontier, size) is not None:
            raise BatchError(
                f"Thumb frontier {frontier:#010x} overlaps a banked seed")
        return [{"name": names.get(frontier) or reach_closure.sanitized_name(
                    None, frontier), "addr": frontier, "size": size,
                 "mode": "thumb", "depth": 0}]
    if frontier % 4 != 0:
        raise BatchError(f"frontier {frontier:#010x} is not 4-byte aligned")
    if reachable:
        # Static closure from the reset entry: every function the path can
        # reach, including the constructor table. The frontier only orders the
        # batch, so a leaf that branches nowhere still gets its neighbours.
        closure = reach_closure.build_manifest(
            image, LOAD_ADDRESS, entry, depth,
            names=names, clamp_extents=reach_closure.parse_extents(
                (HERE / "..").resolve().as_posix() and
                DEFAULT_SYMBOLS.read_text()),
        )
        candidates = [
            {"addr": item["addr"], "size": item["size"],
             "name": item["name"], "depth": 0}
            for item in closure["functions"]
        ]
        candidates.sort(key=lambda c: (abs(c["addr"] - frontier), c["addr"]))
    else:
        walked = dqixboot.explore(image, LOAD_ADDRESS, frontier, depth,
                                  watches=[], follow_literals=True)
        candidates = []
        for addr in walked["order"]:
            body = walked["bodies"][addr]
            # A walked body can be recorded without an extent (for example a
            # target that decodes to no return). `get` keeps that a refused
            # batch with a named address instead of a KeyError mid-run.
            candidates.append({
                "addr": addr,
                "size": sizes.get(addr) or body.get("size", 0),
                "name": reach_closure.sanitized_name(names.get(addr), addr),
                "depth": body["depth"],
            })
    banked = {item["addr"] for item in manifest["functions"]}
    chosen: list[dict] = []
    for item in candidates:
        addr, size = item["addr"], item["size"]
        # Already banked: nothing to size. The check comes first because a walk
        # that passes through a banked body may record it without an extent,
        # and refusing the whole batch for that would hide the new roots.
        if addr in banked:
            continue
        if size <= 0:
            raise BatchError(f"body at {addr:#010x} has no positive extent")
        hit = overlaps(manifest["functions"], addr, size)
        if hit is not None:
            continue
        hit = overlaps(chosen, addr, size)
        if hit is not None:
            continue
        chosen.append({"name": item["name"], "addr": addr, "size": size,
                       "mode": "arm", "depth": item["depth"]})
        if len(chosen) >= limit:
            break
    return keep_branch_safe(image, manifest, chosen)


def keep_branch_safe(image: bytes, manifest: dict,
                     chosen: list[dict]) -> list[dict]:
    """Drop candidates whose body branches out of every selected extent.

    The emitter refuses a manifest with an undeclared in-body branch, and one
    seed can undo a whole batch that way (`_fdiv` at 0x0200C1C0 branches to
    three addresses far outside its 0x3B8-byte extent when its literal pool is
    decoded as code). Checking here means a batch is only written when the
    emitter would accept it; dropping one candidate can expose another's
    branch, so this repeats until nothing changes.
    """

    trial = dict(manifest)
    while chosen:
        trial["functions"] = list(manifest["functions"]) + chosen
        escapes = gen_wide_bank.decode_escapes(image, trial)
        if not escapes:
            break
        offenders = {row["name"] for row in escapes}
        kept = [item for item in chosen if item["name"] not in offenders]
        if len(kept) == len(chosen):
            break
        chosen = kept
    return chosen


def apply_batch(path: Path, batch: list[dict], reason: str,
                frontier: int, depth: int, reachable: bool) -> None:
    data = json.loads(path.read_text())
    how = (f"in the depth-{depth} reset closure nearest the {frontier:#010x} "
           f"frontier" if reachable else
           f"reached from the {frontier:#010x} frontier by a depth-{depth} "
           f"branch walk")
    for item in batch:
        data["functions"].append({
            "name": item["name"],
            "addr": item["addr"],
            "size": item["size"],
            "mode": item["mode"],
            "reason": f"{reason}: {how} (CTR-253)",
        })
    data["functions"].sort(key=lambda f: f["addr"])
    # An escape is a branch that left every banked extent. Banking the function
    # it pointed at turns that branch into an internal one, and the emitter then
    # refuses the manifest as an inter-function branch (`_fadd` -> 0x0200CAB0
    # did exactly this when the frontier batch banked func_0200cab0), so drop
    # the escapes the new batch has just resolved.
    banked = [(f["addr"], f["size"]) for f in data["functions"]]
    kept = []
    for escape in data.get("escapes", []):
        target = escape.get("target")
        if isinstance(target, int) and any(
                addr <= target < addr + size for addr, size in banked):
            continue
        kept.append(escape)
    if len(kept) != len(data.get("escapes", [])):
        print(f"pruned {len(data.get('escapes', [])) - len(kept)} resolved escape(s)")
    data["escapes"] = kept
    path.write_text(json.dumps(data, indent=2) + "\n")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--arm9", default=os.environ.get("DQIX_ARM9_BIN")
                    or str(DEFAULT_ARM9))
    ap.add_argument("--symbols", default=str(DEFAULT_SYMBOLS))
    ap.add_argument("--manifest", default=str(DEFAULT_MANIFEST))
    ap.add_argument("--from", dest="frontier", required=True,
                    type=lambda s: int(s, 0))
    ap.add_argument("--depth", type=int, default=2)
    ap.add_argument("--limit", type=int, default=48)
    ap.add_argument("--apply", action="store_true")
    ap.add_argument("--reason", default="dependency batch")
    ap.add_argument("--reachable", action="store_true",
                    help="pick the nearest reachable functions from the reset "
                         "closure instead of walking out of the frontier")
    ap.add_argument("--entry", type=lambda s: int(s, 0), default=0x02000800)
    args = ap.parse_args(argv)

    if args.depth < 0 or args.limit <= 0:
        print("error: --depth must be >= 0 and --limit > 0", file=sys.stderr)
        return 2
    image = Path(args.arm9).read_bytes()
    sizes, names, modes = symbol_sizes(Path(args.symbols).read_text())
    manifest_path = Path(args.manifest)
    manifest = json.loads(manifest_path.read_text())
    try:
        batch = plan(image, sizes, names, modes, manifest, args.frontier,
                     args.depth, args.limit, args.reachable, args.entry)
    except BatchError as error:
        print(f"refused: {error}", file=sys.stderr)
        return 1

    print(f"frontier {args.frontier:#010x} depth {args.depth} "
          f"mode {'closure' if args.reachable else 'graph'} "
          f"banked {len(manifest['functions'])} batch {len(batch)}")
    total = 0
    for item in batch:
        total += item["size"]
        print(f"  {item['addr']:#010x}+{item['size']:#06x} d{item['depth']} "
              f"{item['name']}")
    print(f"batch bytes {total} ({total:#x})")
    if not args.apply:
        print("dry run: pass --apply to insert")
        return 0
    apply_batch(manifest_path, batch, args.reason, args.frontier, args.depth,
                args.reachable)
    print(f"inserted {len(batch)} into {manifest_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
