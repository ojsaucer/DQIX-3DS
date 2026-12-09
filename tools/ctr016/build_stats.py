#!/usr/bin/env python3
"""Generate the build figures from the manifest and the build itself.

Handwritten coverage and build numbers go stale the moment a batch lands. This
reads the emitted bank's `manifest.txt` (written by `emit_target_bank.sh`), the
coverage tool, and the bank source/object files, and writes one small table.
Nothing here invents a number: a missing input is reported as missing.

    python3 tools/ctr016/build_stats.py --bank build/bank/reset-both \\
        --objects build/ctr-bank --out build/BUILD_STATS.md

The output is under `build/`, so it is generated, not tracked.
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def manifest_fields(path: Path) -> dict[str, str]:
    if not path.is_file():
        return {}
    fields: dict[str, str] = {}
    for line in path.read_text(errors="replace").splitlines():
        if ":" in line:
            key, value = line.split(":", 1)
            fields.setdefault(key.strip(), value.strip())
    return fields


def coverage(bank: Path) -> str:
    tool = ROOT / "tools" / "ctr016" / "emitted_coverage.py"
    if not tool.is_file():
        return "missing emitted_coverage.py"
    result = subprocess.run([sys.executable, str(tool), "--bank", str(bank)],
                            capture_output=True, text=True)
    if result.returncode != 0:
        return "coverage failed"
    for line in result.stdout.splitlines():
        if line.startswith("together "):
            return line[len("together "):].strip()
    return "no together line"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--bank", required=True)
    ap.add_argument("--objects", default=str(ROOT / "build" / "ctr-bank"))
    ap.add_argument("--out", default=str(ROOT / "build" / "BUILD_STATS.md"))
    ap.add_argument("--seconds", type=float, default=None,
                    help="measured wall time of the last build")
    args = ap.parse_args(argv)

    bank = Path(args.bank)
    fields = manifest_fields(bank / "manifest.txt")
    shards = sorted(p for p in bank.glob("arm9_block_*.c")
                    if "dispatch" not in p.name)
    objects = sorted(Path(args.objects).glob("arm9_block*.o"))
    source_bytes = sum(p.stat().st_size for p in shards)

    lines = [
        "# Build statistics (generated)",
        "",
        "Written by `tools/ctr016/build_stats.py`; do not edit by hand.",
        "",
        "| Figure | Value | Source |",
        "|---|---|---|",
        f"| ARM9 functions | {fields.get('functions', 'unknown')} | manifest.txt |",
        f"| ITCM functions | {fields.get('itcm_functions', '0')} | manifest.txt |",
        f"| Body shards | {len(shards)} | emitted `arm9_block_*.c` |",
        f"| Sharded source | {source_bytes} B | sum of shard sizes |",
        f"| Bank objects | {len(objects)} | compiled `arm9_block*.o` |",
        f"| Coverage | {coverage(bank)} | emitted_coverage.py |",
        f"| Profile | {fields.get('profile', 'unknown')} | manifest.txt |",
        f"| Recompiler | {fields.get('recompiler', 'unknown')} | manifest.txt |",
    ]
    if args.seconds is not None:
        lines.append(f"| Last build | {args.seconds:.1f} s | measured wall time |")
    text = "\n".join(lines) + "\n"
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(text, encoding="utf-8")
    print(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
