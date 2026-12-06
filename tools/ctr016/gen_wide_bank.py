#!/usr/bin/env python3
"""Generate the CTR-016 wide ARM9 ndsrecomp bank from a symbol manifest.

The manifest is produced locally from the read-only dqix-decomp checkout. It
contains only names, addresses and sizes; no game bytes or generated guest
code enter this repository.

Usage:
    python tools/ctr016/gen_wide_bank.py
    python tools/ctr016/gen_wide_bank.py --seeds PATH --out PATH
    python tools/ctr016/gen_wide_bank.py --bank-name overlay_30

--bank-name names the runtime bank this config emits. It is the id a
`dq_generated_bank` registers under (M2-102), so an overlay bank can sit
beside the ARM9 bank in one binary; it is not the recompiler's C symbol,
which stays `g_dispatch_arm9_block` until the recompiler can name one per
bank.
"""

from __future__ import annotations

import argparse
import hashlib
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


def c_identifier(name: str) -> tuple[str, bool]:
    """Map a decomp symbol to a stable C identifier.

    Returns the identifier and whether the original had to change. An overlay's
    init symbol is e.g. ``__sinit_Ov33BackgroundLoader.cpp``, which the config
    and the emitted C cannot use; characters outside ``[A-Za-z0-9_]`` become
    ``_`` and a leading digit gets a ``_`` prefix. The manifest keeps the
    original name, and two different originals must never share one C name:
    the caller refuses that instead of renaming either of them.
    """

    if NAME_RE.fullmatch(name):
        return name, False
    mapped = re.sub(r"[^A-Za-z0-9_]", "_", name)
    if not mapped or mapped[0].isdigit():
        mapped = "_" + mapped
    if not NAME_RE.fullmatch(mapped):
        raise ManifestError(f"cannot map symbol {name!r} to a C identifier")
    return mapped, True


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


def _branch_target(word: int, pc: int) -> int | None:
    """Return an in-body branch target for one ARM word, else None.

    Only B is a branch here. BL (bit 24 set) and BLX immediate (cond 0xF)
    are *calls*: the bank dispatches them, and the first one outside the
    bank is the gate's derived stop. Treating a call as a branch would
    record every call site as an escape and hide the real boundary.
    """

    condition = word >> 28
    opcode = (word >> 25) & 0b111
    if opcode != 0b101:
        return None
    if condition == 0xF or (word >> 24) & 1:
        return None
    offset = word & 0x00FFFFFF
    if offset & 0x00800000:
        offset -= 0x01000000
    return (pc + 8 + (offset << 2)) & 0xFFFFFFFC


def source_offset(image: bytes, manifest: dict[str, Any],
                  address: int) -> int | None:
    """Map a runtime address to its file offset through code copies."""

    load_address = manifest["load_address"]
    if load_address <= address < load_address + manifest["size"]:
        offset = address - load_address
        return offset if offset + 4 <= len(image) else None
    for copy in manifest.get("code_copies", []):
        if (copy["runtime_start"] <= address
                < copy["runtime_start"] + copy["size"]):
            offset = (copy["source_start"] + address
                      - copy["runtime_start"] - load_address)
            if 0 <= offset and offset + 4 <= len(image):
                return offset
    return None


def decode_escapes(image: bytes,
                   manifest: dict[str, Any]) -> list[dict[str, Any]]:
    """Find every B in a seed whose target leaves the selected functions.

    A target inside another selected function is a real inter-function branch,
    not an escape. Calls (BL/BLX), indirect transfers (BX, LDR pc, table
    dispatch) and conditional fall-through cannot be resolved as escapes here.
    Only the code part is scanned: a declared ``unsupported`` tail is data,
    and a literal pool there can itself decode as branches (overlay 31's
    SHA-1 constants), so scanning it would demand escapes for data.
    """

    functions = manifest["functions"]
    decoded: list[dict[str, Any]] = []
    for function in functions:
        if function["mode"] != "arm":
            # A thumb body is not decoded here: no escape rule claims it.
            continue
        start = function["addr"]
        end = start + function.get("code_size", function["size"])
        for pc in range(start, end, 4):
            offset = source_offset(image, manifest, pc)
            if offset is None:
                raise ManifestError(
                    f"{function['name']} at {pc:#010x} is outside the image"
                )
            word = int.from_bytes(image[offset:offset + 4], "little")
            target = _branch_target(word, pc)
            if target is None or start <= target < end:
                continue
            if any(item is not function
                   and item["addr"] <= target < item["addr"] + item["size"]
                   for item in functions):
                continue
            decoded.append({"name": function["name"], "pc": pc, "target": target})
    return decoded


def verify_escapes(image: bytes, manifest: dict[str, Any]) -> None:
    """Require the manifest's escapes to match the image exactly."""

    sha1 = hashlib.sha1(image).hexdigest()
    if sha1 != manifest["arm9_sha1"]:
        raise ManifestError(
            f"image SHA-1 {sha1} does not match the manifest's "
            f"{manifest['arm9_sha1']}"
        )
    if len(image) != manifest["size"]:
        raise ManifestError(
            f"image is {len(image)} bytes; the manifest declares "
            f"{manifest['size']}"
        )
    declared = sorted((row["name"], row["pc"], row["target"])
                      for row in manifest.get("escapes", []))
    decoded_rows = decode_escapes(image, manifest)
    decoded = sorted((row["name"], row["pc"], row["target"])
                     for row in decoded_rows)
    if declared == decoded:
        return
    missing = [row for row in decoded if row not in declared]
    stale = [row for row in declared if row not in decoded]
    parts = []
    if missing:
        parts.append(
            "undeclared in-body branches leave their function: "
            + ", ".join(f"{name} {pc:#010x} -> {target:#010x}"
                        for name, pc, target in missing)
        )
    if stale:
        parts.append(
            "declared escapes do not match a decoded branch: "
            + ", ".join(f"{name} {pc:#010x} -> {target:#010x}"
                        for name, pc, target in stale)
        )
    raise ManifestError("; ".join(parts))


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

    # Autoload copies: code the loader places at a runtime address from a
    # different source offset in the same image (the ITCM module lives below
    # the image base). They are informational to the finder: a seed inside a
    # copy is read from the copy's source bytes.
    code_copies: list[dict[str, Any]] = []
    copy_rows = payload.get("code_copies")
    if copy_rows is not None:
        if not isinstance(copy_rows, list):
            raise ManifestError("code_copies must be an array when present")
        for index, row in enumerate(copy_rows):
            if not isinstance(row, dict):
                raise ManifestError(f"code_copies[{index}] must be an object")
            runtime_start = _integer(
                row.get("runtime_start"),
                f"code_copies[{index}].runtime_start")
            source_start = _integer(
                row.get("source_start"),
                f"code_copies[{index}].source_start")
            copy_size = _integer(row.get("size"), f"code_copies[{index}].size")
            name = row.get("name")
            if name is not None:
                name = _string(name, f"code_copies[{index}].name")
            if copy_size <= 0:
                raise ManifestError(
                    f"code_copies[{index}] has zero or negative size")
            if (runtime_start % 4 or source_start % 4 or copy_size % 4):
                raise ManifestError(
                    f"code_copies[{index}] is not 4-byte aligned")
            if (source_start < load_address
                    or source_start + copy_size > load_address + size):
                raise ManifestError(
                    f"code_copies[{index}] source "
                    f"[{source_start:#010x}, {source_start + copy_size:#010x})"
                    f" lies outside the image"
                )
            if (runtime_start < load_address + size
                    and load_address < runtime_start + copy_size):
                raise ManifestError(
                    f"code_copies[{index}] runtime span overlaps the image")
            code_copies.append({
                "name": name,
                "runtime_start": runtime_start,
                "source_start": source_start,
                "size": copy_size,
            })
        for index, row in enumerate(code_copies):
            for other in code_copies[index + 1:]:
                if (row["runtime_start"] < other["runtime_start"]
                        + other["size"]
                        and other["runtime_start"] < row["runtime_start"]
                        + row["size"]):
                    raise ManifestError("code copies overlap each other")

    rows = payload.get("functions")
    if not isinstance(rows, list) or not rows:
        raise ManifestError("functions must be a non-empty array")

    normalized: list[dict[str, Any]] = []
    names: set[str] = set()
    origins: dict[str, str] = {}
    addresses: set[int] = set()
    for index, row in enumerate(rows):
        if not isinstance(row, dict):
            raise ManifestError(f"functions[{index}] must be an object")
        original_name = _string(row.get("name"), f"functions[{index}].name")
        name, renamed = c_identifier(original_name)
        addr = _integer(row.get("addr"), f"functions[{index}].addr")
        func_size = _integer(row.get("size"), f"functions[{index}].size")
        mode = row.get("mode")
        if mode not in ("arm", "thumb"):
            raise ManifestError(
                f"functions[{index}] ({original_name}) must have mode "
                "'arm' or 'thumb'")
        width = 4 if mode == "arm" else 2
        if func_size <= 0:
            raise ManifestError(
                f"functions[{index}] ({original_name}) has zero or negative size")
        if addr % width != 0 or func_size % width != 0:
            raise ManifestError(
                f"functions[{index}] ({original_name}) is not {width}-byte "
                f"aligned for mode '{mode}'")
        if addr < load_address or addr + func_size > load_address + size:
            covered = any(
                cc["runtime_start"] <= addr
                and addr + func_size <= cc["runtime_start"] + cc["size"]
                for cc in code_copies
            )
            if not covered:
                raise ManifestError(
                    f"functions[{index}] ({name}) "
                    f"[{addr:#010x}, {addr + func_size:#010x}) lies "
                    f"outside [{load_address:#010x}, "
                    f"{load_address + size:#010x}) and outside every "
                    "code copy"
                )
        if name in names:
            other = origins[name]
            if other != original_name:
                raise ManifestError(
                    f"symbols {other!r} and {original_name!r} both map to "
                    f"the C identifier {name!r}")
            raise ManifestError(f"duplicate function name: {name}")
        if addr in addresses:
            raise ManifestError(f"duplicate function address: {addr:#010x}")
        names.add(name)
        origins[name] = original_name
        addresses.add(addr)
        entry_row: dict[str, Any] = {
            "name": name,
            "addr": addr,
            "size": func_size,
            "mode": mode,
        }
        if renamed:
            entry_row["original_name"] = original_name
        normalized.append(entry_row)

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
    by_name = {item["name"]: item for item in normalized}
    escape_rows = payload.get("escapes", [])
    if not isinstance(escape_rows, list):
        raise ManifestError("escapes must be an array when present")
    escapes: list[dict[str, Any]] = []
    for index, row in enumerate(escape_rows):
        if not isinstance(row, dict):
            raise ManifestError(f"escapes[{index}] must be an object")
        name = _string(row.get("name"), f"escapes[{index}].name")
        pc = _integer(row.get("pc"), f"escapes[{index}].pc")
        target = _integer(row.get("target"), f"escapes[{index}].target")
        reason = _string(row.get("reason"), f"escapes[{index}].reason")
        function = by_name.get(name)
        if function is None:
            raise ManifestError(
                f"escapes[{index}] names an unknown function: {name}"
            )
        if function["mode"] != "arm":
            raise ManifestError(
                f"escapes[{index}] ({name}) is a thumb function; in-body "
                "branch escapes are an ARM decoding rule")
        start = function["addr"]
        end = start + function["size"]
        if pc % 4 != 0 or not start <= pc < end:
            raise ManifestError(
                f"escapes[{index}] ({name}) branch site {pc:#010x} is not an "
                "aligned address inside the function"
            )
        if target % 4 != 0:
            raise ManifestError(
                f"escapes[{index}] ({name}) target {target:#010x} is not aligned"
            )
        if start <= target < end:
            raise ManifestError(
                f"escapes[{index}] ({name}) target {target:#010x} is inside "
                "the function; that is not an escape"
            )
        owner = next(
            (item for item in normalized
             if item is not function
             and item["addr"] <= target < item["addr"] + item["size"]),
            None,
        )
        if owner is not None:
            raise ManifestError(
                f"escapes[{index}] ({name}) target {target:#010x} is inside "
                f"{owner['name']}; that is an inter-function branch, not an "
                "escape"
            )
        escape = {"name": name, "pc": pc, "target": target, "reason": reason}
        escapes.append(escape)
        function.setdefault("escapes", []).append(escape)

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
        if function is not None and function["mode"] != "arm":
            raise ManifestError(
                f"unsupported[{index}] ({name}) is a thumb function; a "
                "data-in-code literal pool is an ARM rule")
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
        "code_copies": code_copies,
        "functions": normalized,
        "escapes": escapes,
    }


def _quote(value: str) -> str:
    # JSON string escaping is valid TOML basic-string escaping for the
    # identifier characters accepted above, and keeps this generator stdlib-only.
    return json.dumps(value, ensure_ascii=True)


def render_config(manifest: dict[str, Any], entry: int = HARNESS_START,
                  bank_name: str = BANK_NAME) -> str:
    functions = manifest["functions"]
    lines = [
        "# Generated by tools/ctr016/gen_wide_bank.py; do not edit by hand.",
        "# The generated bank keeps the name arm9_block because the host harness",
        "# resolves g_dispatch_arm9_block.",
        f"# runtime bank name: {bank_name} (the id dq_generated_bank registers;",
        "# not the recompiler's C symbol, which is still g_dispatch_arm9_block).",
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
    for copy in manifest.get("code_copies", []):
        lines.extend(
            [
                "",
                "[[code_copy]]",
                f"runtime_start = 0x{copy['runtime_start']:08x}",
                f"source_start = 0x{copy['source_start']:08x}",
                f"size = 0x{copy['size']:x}",
            ]
        )
        if copy.get("name"):
            lines.append(f"name = {_quote(copy['name'])}")
    for row in functions:
        size = row.get("code_size", row["size"])
        if size != row["size"]:
            lines.append(
                f"# {row['name']}: 0x{row['tail_start']:08x}-"
                f"0x{row['tail_end']:08x} is a literal pool (data-in-code)"
            )
        for escape in row.get("escapes", []):
            reason = escape["reason"].replace(chr(10), " ").replace(chr(13), " ")
            lines.append(
                f"# {row['name']}: in-body branch at "
                f"0x{escape['pc']:08x} leaves the function to "
                f"0x{escape['target']:08x} ({reason})"
            )
        lines.extend(
            [
                "",
                "[[entry_point]]",
                f"addr = 0x{row['addr']:08x}",
                f'mode = "{row["mode"]}"',
                f"size = 0x{size:x}",
                f"name = {_quote(row['name'])}",
            ]
        )
        if row.get("original_name"):
            lines.append(
                f"note = {_quote('decomp symbol ' + row['original_name'])}"
            )
    return "\n".join(lines) + "\n"


def generate(seeds_path: Path = DEFAULT_SEEDS, out_path: Path = DEFAULT_OUT,
             entry: int = HARNESS_START,
             arm9_path: Path | None = None,
             bank_name: str = BANK_NAME) -> dict[str, Any]:
    if not isinstance(bank_name, str) or not NAME_RE.fullmatch(bank_name):
        raise ManifestError(
            f"bank name {bank_name!r} is not a C identifier")
    manifest = validate_manifest(load_manifest(seeds_path), entry)
    manifest["bank_name"] = bank_name
    if arm9_path is None:
        if manifest["escapes"]:
            raise ManifestError(
                "the manifest declares in-body branch escapes; pass --arm9 so "
                "they are verified against the image"
            )
    else:
        try:
            image = Path(arm9_path).read_bytes()
        except OSError as exc:
            raise ManifestError(
                f"cannot read ARM9 image {arm9_path}: {exc}"
            ) from exc
        verify_escapes(image, manifest)
    text = render_config(manifest, entry, bank_name)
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
    parser.add_argument(
        "--arm9",
        type=Path,
        help="decompressed ARM9 image; required to verify in-body branch "
        "escapes (a seed whose branch leaves its function must be declared)",
    )
    parser.add_argument(
        "--bank-name",
        default=BANK_NAME,
        help="runtime bank id this config registers under (a C identifier; "
        "default arm9_block)",
    )
    args = parser.parse_args(argv)
    try:
        manifest = generate(args.seeds, args.out, args.entry, args.arm9,
                            args.bank_name)
    except ManifestError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    print(
        f"wrote {args.out}: {len(manifest['functions'])} functions, "
        f"ARM9 size 0x{manifest['size']:x}, bank {manifest['bank_name']}"
    )
    for escape in manifest["escapes"]:
        print(
            f"escape: {escape['name']} {escape['pc']:#010x} -> "
            f"{escape['target']:#010x} ({escape['reason']})"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
