#!/usr/bin/env python3
"""Coverage from the code that was emitted, not from a remembered figure.

Reads a bank directory written by `scripts/emit_target_bank.sh` -- its
`manifest.txt` (what was emitted: config hash, function counts) and the emitted
`arm9_reset.toml` / `arm9_itcm.toml` entry extents -- and prints one canonical
figure: functions, bytes and percent of the 4 MiB ARM9 window (994,912 B).

Extents, not declared seed sizes: the generator trims data-in-code pools out of
a function's extent, so the seed manifest runs ~800 B above what is linked
(CTR-251). Quoting the TOML removes that gap by construction.

    python3 tools/ctr016/emitted_coverage.py --bank build/bank/reset-both
    python3 tools/ctr016/emitted_coverage.py --bank build/bank/reset-both --json
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

WINDOW_BYTES = 994912
ENTRY_RE = re.compile(
    r'\[\[entry_point\]\](?:(?!\[\[).)*?addr = (0x[0-9a-fA-F]+)'
    r'(?:(?!\[\[).)*?size = (0x[0-9a-fA-F]+)'
    r'(?:(?!\[\[).)*?name = "([^"]*)"',
    re.S,
)


def parse_toml(path: Path) -> list[tuple[int, int, str]]:
    text = path.read_text()
    return [(int(a, 16), int(s, 16), n)
            for a, s, n in ENTRY_RE.findall(text)]


def manifest_field(text: str, key: str) -> str | None:
    for line in text.splitlines():
        if line.startswith(key + ":"):
            return line.split(":", 1)[1].strip()
    return None


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--bank", required=True)
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args(argv)

    bank = Path(args.bank)
    manifest = bank / "manifest.txt"
    if not manifest.exists():
        print(f"error: no manifest.txt in {bank}", file=sys.stderr)
        return 2
    text = manifest.read_text()
    parts = []
    for toml_name, key in (("arm9_reset.toml", "arm9"), ("arm9_itcm.toml", "itcm")):
        toml = bank / toml_name
        if not toml.exists():
            print(f"error: no {toml_name} in {bank}", file=sys.stderr)
            return 2
        entries = parse_toml(toml)
        if not entries:
            print(f"error: {toml_name} has no entry extents", file=sys.stderr)
            return 2
        total = sum(size for _, size, _ in entries)
        parts.append({"bank": key, "functions": len(entries), "bytes": total})

    arm9, itcm = parts[0], parts[1]
    together = arm9["bytes"] + itcm["bytes"]
    result = {
        "config_sha256": manifest_field(text, "config_sha256"),
        "manifest_functions": manifest_field(text, "functions"),
        "arm9": {**arm9, "percent": round(100.0 * arm9["bytes"] / WINDOW_BYTES, 3)},
        "itcm": {**itcm, "percent": round(100.0 * itcm["bytes"] / WINDOW_BYTES, 3)},
        "together": {"bytes": together,
                     "percent": round(100.0 * together / WINDOW_BYTES, 3)},
        "window_bytes": WINDOW_BYTES,
    }
    if args.json:
        print(json.dumps(result, indent=2))
    else:
        print(f"bank    {bank}")
        print(f"config  {result['config_sha256']} "
              f"(manifest claims {result['manifest_functions']} ARM9 functions)")
        print(f"arm9    {arm9['functions']} fn {arm9['bytes']} B "
              f"= {result['arm9']['percent']}%")
        print(f"itcm    {itcm['functions']} fn {itcm['bytes']} B "
              f"= {result['itcm']['percent']}%")
        print(f"together {together} B = {result['together']['percent']}% "
              f"of {WINDOW_BYTES}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
