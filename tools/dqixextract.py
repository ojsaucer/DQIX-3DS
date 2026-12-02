#!/usr/bin/env python3
"""Extract files from an owner's dump, locally and byte-exactly.

Writes only to the chosen output directory, plus a manifest of what was written
(path, FAT id, ROM offset, size, SHA-256) bound to the dump's SHA-1. Nothing is
printed from file contents and nothing is uploaded.

    python3 tools/dqixextract.py dump.nds --dry-run --only data/scenario
    python3 tools/dqixextract.py dump.nds --out extracted --only data/scenario
    python3 tools/dqixextract.py dump.nds --out extracted      # whole tree

`--dry-run` lists matches and sizes without writing. Paths are validated against
the output root, so a malformed FNT name cannot escape it.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import mmap
import sys
from pathlib import Path

import dqixfs
from dqixrom import RomError, parse as parse_rom


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom")
    parser.add_argument("--out", type=Path, help="output directory (created if missing)")
    parser.add_argument("--only", action="append", default=[],
                        help="path prefix to extract; repeatable")
    parser.add_argument("--dry-run", action="store_true",
                        help="list matching files and sizes, write nothing")
    parser.add_argument("--manifest", default="manifest.json",
                        help="manifest filename inside --out (default manifest.json)")
    args = parser.parse_args(argv)

    if not args.dry_run and args.out is None:
        parser.error("--out is required unless --dry-run")

    rom_path = Path(args.rom)
    with rom_path.open("rb") as handle, mmap.mmap(handle.fileno(), 0, access=mmap.ACCESS_READ) as rom:
        try:
            info = parse_rom(rom)
            info["sha1"] = hashlib.sha1(rom).hexdigest()
            inv = dqixfs.inventory(rom, info)
        except (RomError, dqixfs.FsError) as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2

        prefixes = [p.replace("\\", "/").strip("/") for p in args.only]

        def selected(entry: dqixfs.FileEntry) -> bool:
            if not prefixes:
                return True
            return any(entry.path == p or entry.path.startswith(p + "/") for p in prefixes)

        chosen = sorted((f for f in inv.files if selected(f)), key=lambda f: f.path)
        if not chosen:
            print("error: no files match the requested prefixes", file=sys.stderr)
            return 1

        total = sum(f.size for f in chosen)
        print(f"{len(chosen)} files, 0x{total:x} bytes ({total / 1048576:.1f} MiB)")
        if args.dry_run:
            for entry in chosen:
                print(f"0x{entry.size:08x}  {entry.path}")
            return 0

        out_root = args.out.resolve()
        records = []
        for entry in chosen:
            target = (out_root / entry.path).resolve()
            if target != out_root and out_root not in target.parents:
                print(f"error: refusing to write outside the output directory: {entry.path}",
                      file=sys.stderr)
                return 2
            target.parent.mkdir(parents=True, exist_ok=True)
            data = rom[entry.start:entry.start + entry.size]
            target.write_bytes(data)
            records.append(
                {
                    "path": entry.path,
                    "file_id": entry.file_id,
                    "offset": entry.start,
                    "size": entry.size,
                    "sha256": hashlib.sha256(data).hexdigest(),
                }
            )

        manifest = {
            "rom_sha1": info["sha1"],
            "fingerprint": inv.fingerprint,
            "file_count": len(records),
            "total_bytes": total,
            "files": records,
        }
        manifest_path = out_root / args.manifest
        manifest_path.write_text(json.dumps(manifest, indent=1))
        print(f"wrote {len(records)} files and {manifest_path}")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
