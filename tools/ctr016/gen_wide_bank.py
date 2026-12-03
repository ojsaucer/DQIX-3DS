#!/usr/bin/env python3
"""Generate the CTR-016 wide ARM9 ndsrecomp bank from a symbol manifest.

The manifest is produced locally from the read-only dqix-decomp checkout. It
contains only names, addresses and sizes; no game bytes or generated guest
code enter this repository.

Usage:
    python tools/ctr016/gen_wide_bank.py
    python tools/ctr016/gen_wide_bank.py --seeds PATH --out PATH
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_SEEDS = ROOT / "tools" / "ctr016" / "arm9_wide_seeds.json"
DEFAULT_OUT = ROOT / "tools" / "ctr016" / "arm9_wide.toml"
# The bank's start address is the constant the host harness resolves. A bank for
# another entry path (the reset path) passes --entry instead; the manifest rule
# is the same: the entry must be one of the selected functions.
HARNESS_START = 0x0208D9E8
BANK_NAME = "arm9_block"
SHA1_RE = re.compile(r"^[0-9a-fA-F]{40}$")
NAME_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
# A recorded data-in-code extent: a literal pool that follows the function's
# final control transfer. `end` is exclusive, matching check_tail_exclusions.py.
TAIL_RE = re.compile(
    r"^post-(?P<kind>return|branch) literal pool "
    r"0x(?P<start>[0-9A-Fa-f]+)-0x(?P<end>[0-9A-Fa-f]+) "
    r"\((?P<count>\d+) PC-relative load targets?; no branch target\)$"
)


class ManifestError(ValueError):
    """The supplied symbol manifest cannot produce a safe bank."""


def _integer(value: Any, field: str) -> int:
    if isinstance(value, bool):
        raise ManifestError(f"{field} must be an integer, not a boolean")
    if isinstance(value, int):
        return value
    if isinstance(value, str):
        text = value.strip()
        try:
            return int(text, 0)
        except ValueError:
            pass
    raise ManifestError(f"{field} is not an integer: {value!r}")


def _string(value: Any, field: str) -> str:
    if not isinstance(value, str) or not value:
        raise ManifestError(f"{field} must be a non-empty string")
    return value


def load_manifest(path: Path) -> dict[str, Any]:
    try:
        with path.open("r", encoding="utf-8") as handle:
            payload = json.load(handle)
    except OSError as exc:
        raise ManifestError(f"cannot read manifest {path}: {exc}") from exc
    except json.JSONDecodeError as exc:
        raise ManifestError(f"invalid JSON in {path}: {exc}") from exc
    if not isinstance(payload, dict):
        raise ManifestError("manifest root must be an object")
    return payload


def validate_manifest(payload: dict[str, Any],
                      entry: int = HARNESS_START) -> dict[str, Any]:
    """Validate and normalize a symbol manifest.

    Strings are accepted for hex values so the collector can emit either JSON
    numbers or readable ``0x...`` values. Returned entries are sorted by
    address so regenerating from reordered input is byte-stable.
    """

    arm9_sha1 = _string(payload.get("arm9_sha1"), "arm9_sha1")
    if not SHA1_RE.fullmatch(arm9_sha1):
        raise ManifestError("arm9_sha1 must be exactly 40 hexadecimal characters")

    load_address = _integer(payload.get("load_address"), "load_address")
    size = _integer(payload.get("size"), "size")
    if load_address < 0 or load_address > 0xFFFFFFFF:
        raise ManifestError("load_address is outside the 32-bit address space")
    if size <= 0 or load_address + size > 0x100000000:
        raise ManifestError("size must be positive and fit the 32-bit address space")
    if load_address % 4 != 0 or size % 4 != 0:
        raise ManifestError("load_address and size must be 4-byte aligned")

    rows = payload.get("functions")
    if not isinstance(rows, list) or not rows:
        raise ManifestError("functions must be a non-empty array")

    normalized: list[dict[str, Any]] = []
    names: set[str] = set()
    addresses: set[int] = set()
    for index, row in enumerate(rows):
        if not isinstance(row, dict):
            raise ManifestError(f"functions[{index}] must be an object")
        name = _string(row.get("name"), f"functions[{index}].name")
        if not NAME_RE.fullmatch(name):
            raise ManifestError(f"functions[{index}].name is not a C identifier: {name!r}")
        addr = _integer(row.get("addr"), f"functions[{index}].addr")
        func_size = _integer(row.get("size"), f"functions[{index}].size")
        mode = row.get("mode")
        if mode != "arm":
            raise ManifestError(f"functions[{index}] ({name}) must have mode 'arm'")
        if func_size <= 0:
            raise ManifestError(f"functions[{index}] ({name}) has zero or negative size")
        if addr % 4 != 0 or func_size % 4 != 0:
            raise ManifestError(f"functions[{index}] ({name}) is not 4-byte aligned")
        if addr < load_address or addr + func_size > load_address + size:
            raise ManifestError(
                f"functions[{index}] ({name}) [{addr:#010x}, {addr + func_size:#010x}) "
                f"lies outside [{load_address:#010x}, {load_address + size:#010x})"
            )
        if name in names:
            raise ManifestError(f"duplicate function name: {name}")
        if addr in addresses:
            raise ManifestError(f"duplicate function address: {addr:#010x}")
        names.add(name)
        addresses.add(addr)
        normalized.append(
            {
                "name": name,
                "addr": addr,
                "size": func_size,
                "mode": "arm",
            }
        )

    normalized.sort(key=lambda item: (item["addr"], item["name"]))
    for previous, current in zip(normalized, normalized[1:]):
        previous_end = previous["addr"] + previous["size"]
        if current["addr"] < previous_end:
            raise ManifestError(
                "function ranges overlap: "
                f"{previous['name']} ends at {previous_end:#010x}, "
                f"{current['name']} starts at {current['addr']:#010x}"
            )

    starts = {item["addr"]: item for item in normalized}
    unsupported_rows = payload.get("unsupported", [])
    if not isinstance(unsupported_rows, list):
        raise ManifestError("unsupported must be an array when present")
    for index, row in enumerate(unsupported_rows):
        if not isinstance(row, dict):
            raise ManifestError(f"unsupported[{index}] must be an object")
        name = _string(row.get("name"), f"unsupported[{index}].name")
        addr = _integer(row.get("addr"), f"unsupported[{index}].addr")
        declared = _integer(row.get("size"), f"unsupported[{index}].size")
        reason = _string(row.get("reason"), f"unsupported[{index}].reason")
        function = starts.get(addr)
        if function is not None and (
                function["name"] != name or function["size"] != declared):
            raise ManifestError(
                f"unsupported[{index}] ({name}) must repeat the function's "
                "name and size"
            )
        match = TAIL_RE.fullmatch(reason)
        if match is None:
            raise ManifestError(
                f"unsupported[{index}] ({name}) reason is not an auditable "
                "literal-pool claim"
            )
        tail_start = int(match.group("start"), 16)
        tail_end = int(match.group("end"), 16)
        # The recorded range names its last byte (check_tail_exclusions.py
        # treats the end as an inclusive last address), so the pool is the
        # whole 4-byte words it covers.
        tail_bytes = (tail_end - tail_start + 4) & ~3
        if (tail_start < addr or tail_end >= addr + declared
                or tail_end < tail_start or tail_start % 4 != 0):
            raise ManifestError(
                f"unsupported[{index}] ({name}) tail "
                f"{tail_start:#010x}-{tail_end:#010x} is not an aligned "
                "range inside the function"
            )
        if function is None:
            # Already-omitted extent (the wide bank's style): absence from
            # the entry list is the exclusion; the range only has to be
            # well-formed against the declared size.
            continue
        code_size = declared - tail_bytes
        if code_size <= 0 or code_size % 4 != 0:
            raise ManifestError(
                f"unsupported[{index}] ({name}) leaves no aligned code"
            )
        function["code_size"] = code_size
        function["tail_start"] = tail_start
        function["tail_end"] = tail_end

    if entry not in starts:
        raise ManifestError(
            f"manifest must include the harness entry point {entry:#010x}"
        )

    source = payload.get("source")
    if source is not None:
        source = _string(source, "source")
    return {
        "source": source,
        "arm9_sha1": arm9_sha1.lower(),
        "load_address": load_address,
        "size": size,
        "functions": normalized,
    }


def _quote(value: str) -> str:
    # JSON string escaping is valid TOML basic-string escaping for the
    # identifier characters accepted above, and keeps this generator stdlib-only.
    return json.dumps(value, ensure_ascii=True)


def render_config(manifest: dict[str, Any],
                  entry: int = HARNESS_START) -> str:
    functions = manifest["functions"]
    lines = [
        "# Generated by tools/ctr016/gen_wide_bank.py; do not edit by hand.",
        "# The generated bank keeps the name arm9_block because the host harness",
        "# resolves g_dispatch_arm9_block.",
    ]
    source = manifest.get("source")
    if source:
        lines.append(f"# Source: {source.replace(chr(10), ' ').replace(chr(13), ' ')}")
    lines.extend(
        [
            "",
            "[program]",
            'name = "DQ9 USA ARM9 CTR-016 wide bank"',
            'id = "dq9_ydqe_ctr016_arm9_wide"',
            'cpu = "arm9"',
            'isa = "armv5te"',
            f"load_address = 0x{manifest['load_address']:08x}",
            f"size = 0x{manifest['size']:08x}",
            f"entry_pc = 0x{entry:08x}",
            "authoritative_entry_points = true",
            "",
            "[identity]",
            f'sha1 = "{manifest["arm9_sha1"]}"',
        ]
    )
    for row in functions:
        size = row.get("code_size", row["size"])
        if size != row["size"]:
            lines.append(
                f"# {row['name']}: 0x{row['tail_start']:08x}-"
                f"0x{row['tail_end']:08x} is a literal pool (data-in-code)"
            )
        lines.extend(
            [
                "",
                "[[entry_point]]",
                f"addr = 0x{row['addr']:08x}",
                'mode = "arm"',
                f"size = 0x{size:x}",
                f"name = {_quote(row['name'])}",
            ]
        )
    return "\n".join(lines) + "\n"


def generate(seeds_path: Path = DEFAULT_SEEDS, out_path: Path = DEFAULT_OUT,
             entry: int = HARNESS_START) -> dict[str, Any]:
    manifest = validate_manifest(load_manifest(seeds_path), entry)
    text = render_config(manifest, entry)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    # Write bytes so the generated config has LF endings on Windows too; the
    # checked-in file must be byte-stable across hosts.
    out_path.write_bytes(text.encode("utf-8"))
    return manifest


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seeds", type=Path, default=DEFAULT_SEEDS)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    parser.add_argument(
        "--entry",
        type=lambda text: int(text, 0),
        default=HARNESS_START,
        help="bank entry/start address; must be one of the selected functions",
    )
    args = parser.parse_args(argv)
    try:
        manifest = generate(args.seeds, args.out, args.entry)
    except ManifestError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    print(
        f"wrote {args.out}: {len(manifest['functions'])} functions, "
        f"ARM9 size 0x{manifest['size']:x}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
