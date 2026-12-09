#!/usr/bin/env python3
"""Check that every runtime slot the emitted bank calls is declared.

The recompiler lowers some instructions to runtime helpers (`runtime_coproc_cdp`
for `CDP`, for example). A helper that does not exist is invisible until the
ARM link fails, or worse, until the bank is never linked and the gap is not
noticed at all. This reads the emitted `.c` files, collects the `runtime_*`
names they call, and compares them with the declarations the runtime headers
make. A name used but not declared is a hard error, and the message names it.

    python3 tools/ctr016/runtime_slots.py --bank build/bank/reset-both
    python3 tools/ctr016/runtime_slots.py --bank DIR --headers include

Exit status: 0 all declared, 1 a slot is missing, 2 usage error.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CALL_RE = re.compile(r"\b(runtime_[a-z0-9_]+)\s*\(")
DECL_RE = re.compile(r"\b(runtime_[a-z0-9_]+)\s*\(")


def used_slots(sources: list[Path]) -> dict[str, Path]:
    """Map each called runtime slot to one file that calls it."""
    used: dict[str, Path] = {}
    for path in sources:
        for name in CALL_RE.findall(path.read_text(errors="replace")):
            used.setdefault(name, path)
    return used


def declared_slots(headers: list[Path]) -> set[str]:
    declared: set[str] = set()
    for path in headers:
        declared.update(DECL_RE.findall(path.read_text(errors="replace")))
    return declared


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--bank", required=True, help="emitted bank directory")
    ap.add_argument("--headers", action="append", default=None,
                    help="where the runtime ABI is declared (repeatable)")
    args = ap.parse_args(argv)
    # The ABI the emitted bank includes is the recompiler's `runtime_arm.h`;
    # this project's headers add the slots it defines itself. Both count as a
    # declaration, so a name is missing only when neither has it.
    roots = [Path(p) for p in args.headers] if args.headers else [
        ROOT / "include",
        ROOT / "references" / "ndsrecomp" / "recompiler" / "armv4t",
    ]

    bank = Path(args.bank)
    sources = sorted(bank.glob("*.c"))
    if not sources:
        print(f"error: no emitted sources in {bank}", file=sys.stderr)
        return 2
    headers = [path for root in roots for path in sorted(root.rglob("*.h"))]
    if not headers:
        print("error: no headers under " + ", ".join(str(r) for r in roots),
              file=sys.stderr)
        return 2

    used = used_slots(sources)
    declared = declared_slots(headers)
    missing = {name: where for name, where in used.items() if name not in declared}
    print(f"slots: {len(used)} used by {len(sources)} emitted file(s), "
          f"{len(declared)} declared")
    for name in sorted(missing):
        print(f"missing: {name} (called from {missing[name].name})")
    return 1 if missing else 0


if __name__ == "__main__":
    raise SystemExit(main())
