#!/usr/bin/env python3
"""Build and verify .dqx3 asset packages.

Examples:
    python3 tools/dqixpack.py build manifest.json assets/ -o out/dqix.dqx3
    python3 tools/dqixpack.py verify out/dqix.dqx3
    python3 tools/dqixpack.py list out/dqix.dqx3

A manifest is JSON:
    {
      "rom_sha1": "<40 hex chars of the owner's dump>",
      "build_id": "m1",
      "entries": [
        {"name": "textures/tiles.bin", "path": "tiles.bin", "type": "texture", "align_log2": 6}
      ]
    }

No ROM or extracted data ever belongs in this repository; packages produced
here are local, git-ignored artefacts.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import dqx3  # noqa: E402


def cmd_build(args: argparse.Namespace) -> int:
    manifest_path = Path(args.manifest)
    manifest = json.loads(manifest_path.read_text())
    root = Path(args.assets) if args.assets else manifest_path.parent
    pack = dqx3.collect(manifest, root)
    blob = dqx3.write_pack(pack)
    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(blob)

    problems = dqx3.verify(blob)
    if problems:
        for problem in problems:
            print(f"error: {problem}", file=sys.stderr)
        return 1
    print(
        f"wrote {output} ({len(blob)} bytes, {len(pack.entries)} entries, "
        f"rom_sha1 {pack.rom_sha1.hex()})"
    )
    return 0


def cmd_verify(args: argparse.Namespace) -> int:
    data = Path(args.package).read_bytes()
    problems = dqx3.verify(data)
    if problems:
        for problem in problems:
            print(f"FAIL {problem}")
        return 1
    pack = dqx3.read_pack(data)
    print(f"ok: {len(pack.entries)} entries, build_id {pack.build_id!r}")
    return 0


def cmd_list(args: argparse.Namespace) -> int:
    data = Path(args.package).read_bytes()
    pack = dqx3.read_pack(data)
    print(f"rom_sha1 {pack.rom_sha1.hex()}")
    for entry in pack.entries:
        print(
            f"{entry.offset:08x} {len(entry.payload):8d} "
            f"{dqx3.TYPE_NAMES[entry.type]:8s} align 2^{entry.align_log2}  "
            f"hash {entry.name_hash:08x}"
        )
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    build = sub.add_parser("build", help="build a package from a manifest")
    build.add_argument("manifest")
    build.add_argument("assets", nargs="?", help="directory the manifest paths are relative to")
    build.add_argument("-o", "--output", required=True)
    build.set_defaults(func=cmd_build)

    verify = sub.add_parser("verify", help="validate structure and CRCs")
    verify.add_argument("package")
    verify.set_defaults(func=cmd_verify)

    list_cmd = sub.add_parser("list", help="list entries")
    list_cmd.add_argument("package")
    list_cmd.set_defaults(func=cmd_list)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
