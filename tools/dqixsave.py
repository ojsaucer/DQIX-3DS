#!/usr/bin/env python3
"""Read the 64 KiB Dragon Quest IX EEPROM save image (structure only).

Layout observed on the owner's 85-save corpus (USA dump, every file 65,536 B):

    0x00000  32,768 B  slot 0
    0x08000  32,768 B  slot 1

Each slot:

    0x0000  16 B  marker "DRAGON QUEST IX\\0"; 0xFF * 16 while the slot is
                  not current
    0x0010   4 B  CRC-32 of 0x0014..0x0024
    0x0014  16 B  header record (0x0100, two varying fields and an 8-byte tag)
    0x0024   4 B  CRC-32 of 0x0028..0x0084 (inferred: that block is zero in
                  every corpus file, so it cannot be told from a constant)
    0x0028  92 B  reserved block, zero in every corpus file
    0x0084   4 B  CRC-32 of 0x0088..0x6FE4
    0x0088 28,508 B  save data (structural field map below; the semantics
                  of no field are decoded)
    0x6FE4  16 B  reserved block, zero in every corpus file
    0x6FF4  4,108 B  0xFF padding to the slot end

Data block field map, measured on the corpus (counts are for that 85-image
corpus, not a property of the format):

  - 9,833 of 28,508 bytes vary between saves (34.5%), 18,675 never do; the
    85 images hold 53 distinct data blocks, so 32 repeat another save.
  - the never-varying bytes form 1,938 constant runs, 204 of them 8 B or
    longer; those 204 are the ones the map lists and each is one byte value
    across the corpus (runs split at a byte-value change). The largest are
    2,860 B `0x00` at +0x11E0, 757 B `0x00` at +0x5B0F, 578 B `0x00` at
    +0x69FA, 408 B `0xFF` at +0x1FB8 and four 192 B runs of `0xFF`.
  - 68 distinct text-style runs (NUL-terminated bytes in `0x20..0x3F`, at
    least 2 long) occur; the alphabet uses 31 of those 32 values, one
    32-symbol alphabet's worth, so they are neither ASCII nor UTF-16 text
    (one 4-character ASCII + NUL coincidence exists in the corpus). Four sit
    at fixed offsets in 84 of the 85 images (+0x013F, +0x037B, +0x05B9,
    +0x07F7): those are the character records' names, cut where a glyph code
    leaves `0x20..0x3F` (see `docs/re/SAVE_FORMAT.md`).
  - 9,014 bytes take exactly two values across the corpus, and no single
    split explains them (932 distinct two-value patterns), so the corpus is
    not two variants of one save.
  - 37,920 of the 228,064 bits vary; in file-name order 26,286 are clear in
    the first image and set in the last, and 24,969 of those never clear
    again (progressive unlock-style bits, `inferred`), while 5,442 are set
    first and only clear afterwards.

The character records, their level and experience, the gold and an item
entry are named from controlled save pairs; the item numbering behind an
entry is not decoded (see `docs/re/SAVE_FORMAT.md`).

The checksum is the standard CRC-32 (reflected polynomial 0xEDB88320, initial
and final XOR 0xFFFFFFFF) stored little-endian: zlib's crc32. Both proven
windows match on all 85 corpus saves, in both slots.

This reader prints structural fields only; it never prints save data, and the
slot tag is shown as hex. It never modifies an input. `--copy` writes a
separate image and refuses a destination inside this repository. `.duc`/`.dsv`
wrappers have to be reduced to the 65,536 bytes after the marker first (the
reference converter does that); this tool reads the raw image.

`--map DIR` builds the field map of the data block over every `*.sav` in a
directory (at least two), so it needs a corpus rather than one image. It
writes nothing, shows at most four preview bytes of a non-text run, and
refuses to scan the repository or one of its parents. `--json` prints the
map as JSON instead of text; `--copy`, `--reseal` and `--verify` apply to one
image and are refused with `--map`.

`--pair BASE CHANGE` diffs the current slot's data block of two images and
prints only the runs that differ, as offsets relative to the data block, with
each run's length and, for 8 B or fewer, the value and its signed delta; a
text-style run prints no value. Both images must parse, carry the marker and
pass the two proven CRC windows, and `--pair` is refused with `--map`,
`--verify`, `--copy`, `--reseal`, `--json` or a third image.

    python3 tools/dqixsave.py save.sav
    python3 tools/dqixsave.py save.sav --verify
    python3 tools/dqixsave.py save.sav --copy /tmp/save-copy.sav
    python3 tools/dqixsave.py save.sav --copy /tmp/save-resealed.sav --reseal
    python3 tools/dqixsave.py --map /tmp/saves
    python3 tools/dqixsave.py --map /tmp/saves --json
    python3 tools/dqixsave.py --pair /tmp/save-before.sav /tmp/save-after.sav
"""
from __future__ import annotations

import argparse
import json
import os
import struct
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path

MARKER = b"DRAGON QUEST IX\x00"
IMAGE_SIZE = 65536
SLOT_SIZE = 32768

HEADER_CRC_OFFSET = 0x10
HEADER_BLOCK = (0x14, 16)
RESERVED_CRC_OFFSET = 0x24
RESERVED_BLOCK = (0x28, 0x5C)
DATA_CRC_OFFSET = 0x84
DATA_BLOCK = (0x88, 28508)
TRAILER_BLOCK = (0x6FE4, 16)
PADDING_BLOCK = (0x6FF4, SLOT_SIZE - 0x6FF4)

TEXT_FIRST = 0x20
TEXT_LAST = 0x3F
TEXT_RUN_MIN = 2
CONSTANT_RUN_MIN = 8
DIFF_VALUE_MAX = 8
PREVIEW_BYTES = 4


class SaveError(ValueError):
    """The image shape is invalid."""


@dataclass(frozen=True)
class SaveHeader:
    version: int
    field_16: int
    tag: bytes
    field_20: int

    def as_json(self) -> dict:
        return {
            "version": self.version,
            "field_16": self.field_16,
            "field_20": self.field_20,
            "tag": self.tag.hex(),
        }


@dataclass(frozen=True)
class SaveSlot:
    index: int
    marker: bool
    header: SaveHeader
    header_crc: bool
    data_crc: bool
    reserved_crc: bool
    data_last_nonzero: int | None
    trailer_zero: bool
    padding_ff: bool


@dataclass(frozen=True)
class FieldRun:
    start: int
    length: int
    distinct: int
    minimum: int
    maximum: int
    fill: int | None
    text: bool
    preview: bytes

    def as_json(self) -> dict:
        return {
            "start": self.start,
            "length": self.length,
            "distinct": self.distinct,
            "min": self.minimum,
            "max": self.maximum,
            "fill": self.fill,
            "text": self.text,
            "preview": self.preview.hex(),
        }


@dataclass(frozen=True)
class TextRun:
    start: int
    length: int
    files: int
    distinct: int


@dataclass(frozen=True)
class SaveMap:
    path: str
    images: int
    distinct: int
    varying_bytes: int
    varying: tuple[FieldRun, ...]
    constant: tuple[FieldRun, ...]
    text: tuple[TextRun, ...]
    text_runs: int
    progress_bits: int
    cleared_bits: int


@dataclass(frozen=True)
class SaveImage:
    path: str
    size: int
    slots: tuple[SaveSlot, ...]

    @property
    def active(self) -> tuple[int, ...]:
        return tuple(slot.index for slot in self.slots if slot.marker)

    @property
    def crc_ok(self) -> bool:
        return all(
            slot.header_crc and slot.data_crc
            for slot in self.slots
            if slot.marker
        )


@dataclass(frozen=True)
class DiffRun:
    start: int
    length: int
    base_value: int | None
    change_value: int | None
    text: bool

    @property
    def delta(self) -> int | None:
        if self.base_value is None or self.change_value is None:
            return None
        return self.change_value - self.base_value


@dataclass(frozen=True)
class PairDiff:
    base: SaveImage
    change: SaveImage
    runs: tuple[DiffRun, ...]

    @property
    def bytes(self) -> int:
        return sum(run.length for run in self.runs)


def _u16(data: bytes, offset: int) -> int:
    return struct.unpack_from("<H", data, offset)[0]


def _u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def _crc_matches(data: bytes, crc_offset: int,
                 block: tuple[int, int]) -> bool:
    start, length = block
    return zlib.crc32(data[start:start + length]) == _u32(data, crc_offset)


def _parse_slot(data: bytes, index: int) -> SaveSlot:
    base = index * SLOT_SIZE
    slot = data[base:base + SLOT_SIZE]
    header = SaveHeader(
        version=_u16(slot, HEADER_BLOCK[0]),
        field_16=_u16(slot, HEADER_BLOCK[0] + 2),
        tag=bytes(slot[HEADER_BLOCK[0] + 4:HEADER_BLOCK[0] + 12]),
        field_20=_u32(slot, HEADER_BLOCK[0] + 12),
    )
    start, length = DATA_BLOCK
    span = slot[start:start + length]
    last = None
    for index_in_span in range(len(span) - 1, -1, -1):
        if span[index_in_span]:
            last = start + index_in_span
            break
    tstart, tlen = TRAILER_BLOCK
    pstart, plen = PADDING_BLOCK
    return SaveSlot(
        index=index,
        marker=bytes(slot[:len(MARKER)]) == MARKER,
        header=header,
        header_crc=_crc_matches(slot, HEADER_CRC_OFFSET, HEADER_BLOCK),
        data_crc=_crc_matches(slot, DATA_CRC_OFFSET, DATA_BLOCK),
        reserved_crc=_crc_matches(slot, RESERVED_CRC_OFFSET, RESERVED_BLOCK),
        data_last_nonzero=last,
        trailer_zero=not any(slot[tstart:tstart + tlen]),
        padding_ff=all(byte == 0xFF for byte in slot[pstart:pstart + plen]),
    )


def parse(data: bytes, path: str = "") -> SaveImage:
    """Validate one raw 64 KiB image and return structural metadata only."""
    if len(data) != IMAGE_SIZE:
        raise SaveError(
            f"image is {len(data)} bytes, expected {IMAGE_SIZE} (64 KiB)")
    slots = tuple(
        _parse_slot(data, index) for index in range(IMAGE_SIZE // SLOT_SIZE))
    if not any(slot.marker for slot in slots):
        raise SaveError("no slot carries the save marker")
    return SaveImage(path=path, size=len(data), slots=slots)


def load(path: Path) -> SaveImage:
    try:
        data = path.read_bytes()
    except OSError as exc:
        raise SaveError(f"cannot read {path}: {exc}") from exc
    return parse(data, str(path))


def reseal(data: bytes) -> tuple[bytes, list[int]]:
    """Rewrite the two proven CRC fields of every slot with a marker."""
    image = bytearray(data)
    done: list[int] = []
    for index in range(IMAGE_SIZE // SLOT_SIZE):
        base = index * SLOT_SIZE
        if bytes(image[base:base + len(MARKER)]) != MARKER:
            continue
        payload = bytes(image[base:base + SLOT_SIZE])
        start, length = HEADER_BLOCK
        struct.pack_into(
            "<I", image, base + HEADER_CRC_OFFSET,
            zlib.crc32(payload[start:start + length]))
        start, length = DATA_BLOCK
        struct.pack_into(
            "<I", image, base + DATA_CRC_OFFSET,
            zlib.crc32(payload[start:start + length]))
        done.append(index)
    return bytes(image), done


def _data_block(path: Path) -> bytes:
    """Return the current slot's save data block of one image."""
    try:
        data = path.read_bytes()
    except OSError as exc:
        raise SaveError(f"cannot read {path}: {exc}") from exc
    image = parse(data, str(path))
    current = [slot for slot in image.slots if slot.marker]
    base = current[0].index * SLOT_SIZE
    start, length = DATA_BLOCK
    return data[base + start:base + start + length]


def corpus(directory: Path) -> list[tuple[str, bytes]]:
    """Read the data block of every *.sav in a directory, in name order."""
    if not directory.is_dir():
        raise SaveError(f"not a directory: {directory}")
    paths = sorted(directory.glob("*.sav"))
    if len(paths) < 2:
        raise SaveError(
            f"need at least two *.sav files in {directory}, found {len(paths)}")
    return [(path.name, _data_block(path)) for path in paths]


def _slice_runs(flags: list[bool], value: bool) -> list[tuple[int, int]]:
    """Return the (start, length) runs where every flag equals value."""
    runs = []
    start = None
    for offset, flag in enumerate(flags):
        if flag == value and start is None:
            start = offset
        elif flag != value and start is not None:
            runs.append((start, offset - start))
            start = None
    if start is not None:
        runs.append((start, len(flags) - start))
    return runs


def _image_block(path: Path) -> tuple[SaveImage, bytes]:
    """Return one image and its current slot's save data block."""
    try:
        data = path.read_bytes()
    except OSError as exc:
        raise SaveError(f"cannot read {path}: {exc}") from exc
    try:
        image = parse(data, str(path))
    except SaveError as exc:
        raise SaveError(f"{path}: {exc}") from exc
    start, length = DATA_BLOCK
    base = image.active[0] * SLOT_SIZE
    return image, data[base + start:base + start + length]


def _diff_runs(base: bytes, change: bytes) -> tuple[DiffRun, ...]:
    """Return the differing runs of two data blocks, data-block relative."""
    flags = [left != right for left, right in zip(base, change)]
    runs = []
    for start, length in _slice_runs(flags, True):
        left = base[start:start + length]
        right = change[start:start + length]
        text = all(TEXT_FIRST <= byte <= TEXT_LAST for byte in left + right)
        shown = length <= DIFF_VALUE_MAX
        runs.append(DiffRun(
            start=start,
            length=length,
            base_value=int.from_bytes(left, "little") if shown else None,
            change_value=int.from_bytes(right, "little") if shown else None,
            text=text,
        ))
    return tuple(runs)


def build_pair(base_path: Path, change_path: Path) -> PairDiff:
    """Diff the current data block of two images (structure only)."""
    base_image, base_block = _image_block(base_path)
    change_image, change_block = _image_block(change_path)
    return PairDiff(base=base_image, change=change_image,
                    runs=_diff_runs(base_block, change_block))


def _field_run(start: int, length: int, blocks: list[bytes],
               constant: bool) -> FieldRun:
    spans = [block[start:start + length] for block in blocks]
    minimum = min(min(span) for span in spans)
    maximum = max(max(span) for span in spans)
    text = (all(TEXT_FIRST <= byte <= TEXT_LAST
                for span in spans for byte in span)
            and all(block[start + length] == 0 for block in blocks))
    return FieldRun(
        start=start,
        length=length,
        distinct=len(set(spans)),
        minimum=minimum,
        maximum=maximum,
        fill=spans[0][0] if constant and minimum == maximum else None,
        text=text,
        preview=b"" if text else spans[0][:PREVIEW_BYTES],
    )


def _uniform_runs(blocks: list[bytes],
                  constant: list[bool]) -> list[tuple[int, int]]:
    """Split the constant offsets into runs of one repeated byte value."""
    runs = []
    start = None
    value = None
    for offset in range(len(constant) + 1):
        same = (offset < len(constant) and constant[offset]
                and (start is None or blocks[0][offset] == value))
        if same:
            if start is None:
                start, value = offset, blocks[0][offset]
            continue
        if start is not None:
            runs.append((start, offset - start))
            start, value = None, None
        if offset < len(constant) and constant[offset]:
            start, value = offset, blocks[0][offset]
    return runs


def _text_runs(block: bytes) -> list[tuple[int, int]]:
    """Return the NUL-terminated 0x20..0x3F runs of one data block."""
    runs = []
    offset = 0
    while offset < len(block):
        if not TEXT_FIRST <= block[offset] <= TEXT_LAST:
            offset += 1
            continue
        end = offset
        while end < len(block) and TEXT_FIRST <= block[end] <= TEXT_LAST:
            end += 1
        if (end < len(block) and block[end] == 0
                and end - offset >= TEXT_RUN_MIN):
            runs.append((offset, end - offset))
        offset = end
    return runs


def _progress_bits(blocks: list[bytes], varying: list[int]) -> tuple[int, int]:
    """Count bits that only change one way along the corpus order."""
    set_later = 0
    clear_later = 0
    for offset in varying:
        for bit in range(8):
            sequence = [(block[offset] >> bit) & 1 for block in blocks]
            if sequence[0] == sequence[-1]:
                continue
            rising = all(a <= b for a, b in zip(sequence, sequence[1:]))
            falling = all(a >= b for a, b in zip(sequence, sequence[1:]))
            if sequence[0] == 0 and rising:
                set_later += 1
            elif sequence[0] == 1 and falling:
                clear_later += 1
    return set_later, clear_later


def build_map(path: str, blocks: list[bytes]) -> SaveMap:
    """Describe which data-block bytes vary and which never do."""
    if len(blocks) < 2:
        raise SaveError("need at least two images to compare")
    start, length = DATA_BLOCK
    for block in blocks:
        if len(block) != length:
            raise SaveError(
                f"data block is {len(block)} bytes, expected {length}")
    constant = [len({block[offset] for block in blocks}) == 1
                for offset in range(length)]
    varying = tuple(
        _field_run(at, size, blocks, False)
        for at, size in _slice_runs(constant, False))
    fills = tuple(
        _field_run(at, size, blocks, True)
        for at, size in _uniform_runs(blocks, constant)
        if size >= CONSTANT_RUN_MIN)
    seen: dict[tuple[int, int], int] = {}
    for block in blocks:
        for key in _text_runs(block):
            seen[key] = seen.get(key, 0) + 1
    text = tuple(
        TextRun(start=at, length=size, files=files,
                distinct=len({block[at:at + size] for block in blocks}))
        for (at, size), files in sorted(seen.items())
        if files * 2 >= len(blocks))
    rows = [offset for offset in range(length) if not constant[offset]]
    set_later, clear_later = _progress_bits(blocks, rows)
    return SaveMap(
        path=path,
        images=len(blocks),
        distinct=len(set(blocks)),
        varying_bytes=len(rows),
        varying=varying,
        constant=fills,
        text=text,
        text_runs=len(seen),
        progress_bits=set_later,
        cleared_bits=clear_later,
    )


def format_runs(runs: tuple[FieldRun, ...]) -> list[str]:
    lines = []
    for run in runs:
        lines.append(
            "  0x%04X..0x%04X %6d B  distinct=%-4d min=%3d max=%3d%s" % (
                run.start,
                run.start + run.length - 1,
                run.length,
                run.distinct,
                run.minimum,
                run.maximum,
                "" if run.fill is None
                else "  fill=%02X" % run.fill,
            )
        )
        if run.fill is None:
            lines.append(
                "              %s%s" % (
                    "text" if run.text else "data",
                    "" if not run.preview
                    else " " + run.preview.hex(),
                )
            )
    return lines


def format_map(field_map: SaveMap) -> str:
    start, length = DATA_BLOCK
    lines = [
        f"corpus        {field_map.path}",
        f"images        {field_map.images} (distinct data blocks: "
        f"{field_map.distinct})",
        f"data block    slot+0x{start:04X}..slot+0x{start + length - 1:04X} "
        f"({length:,} B)",
        f"varying       {field_map.varying_bytes:,} B in "
        f"{len(field_map.varying):,} runs",
        f"constant      {length - field_map.varying_bytes:,} B; "
        f"{len(field_map.constant):,} single-value runs of "
        f"{CONSTANT_RUN_MIN} B or more",
        f"text-style    {field_map.text_runs:,} distinct runs; "
        f"{len(field_map.text):,} in at least half the images",
        f"progress bits {field_map.progress_bits:,} become set along name "
        f"order, {field_map.cleared_bits:,} become clear",
        "varying runs",
    ]
    lines.extend(format_runs(field_map.varying))
    lines.append("constant runs")
    lines.extend(format_runs(field_map.constant))
    lines.append("text-style runs")
    for run in field_map.text:
        lines.append(
            "  0x%04X..0x%04X %6d B  in %d/%d images  distinct=%d" % (
                run.start,
                run.start + run.length - 1,
                run.length,
                run.files,
                field_map.images,
                run.distinct,
            )
        )
    return "\n".join(lines)


def map_json(field_map: SaveMap) -> dict:
    start, length = DATA_BLOCK
    return {
        "corpus": field_map.path,
        "images": field_map.images,
        "distinct": field_map.distinct,
        "data_block": [start, length],
        "varying_bytes": field_map.varying_bytes,
        "progress_bits": field_map.progress_bits,
        "cleared_bits": field_map.cleared_bits,
        "varying": [run.as_json() for run in field_map.varying],
        "constant": [run.as_json() for run in field_map.constant],
        "text": [
            {
                "start": run.start,
                "length": run.length,
                "files": run.files,
                "distinct": run.distinct,
            }
            for run in field_map.text
        ],
    }


def _pair_status(pair: PairDiff) -> list[str]:
    lines = []
    for role, image in (("base", pair.base), ("change", pair.change)):
        index = image.active[0]
        slot = image.slots[index]
        lines.append(
            "%-13s %s  slot %d  header-crc=%s data-crc=%s" % (
                role,
                image.path,
                index,
                _flag(slot.header_crc),
                _flag(slot.data_crc),
            )
        )
    return lines


def format_pair(pair: PairDiff) -> str:
    start, length = DATA_BLOCK
    lines = _pair_status(pair)
    lines.append(
        "data block    slot+0x%04X..slot+0x%04X (%s B); offsets below are "
        "relative to it" % (start, start + length - 1, f"{length:,}"))
    if not (pair.base.crc_ok and pair.change.crc_ok):
        lines.append("differing     not computed: a proven CRC window fails")
        return "\n".join(lines)
    lines.append("differing     %s B in %s runs" % (
        f"{pair.bytes:,}", f"{len(pair.runs):,}"))
    for run in pair.runs:
        if run.text:
            lines.append(
                "  0x%04X..0x%04X %6d B  text-style (not shown)" % (
                    run.start,
                    run.start + run.length - 1,
                    run.length,
                )
            )
            continue
        if run.base_value is None or run.change_value is None:
            lines.append(
                "  0x%04X..0x%04X %6d B  values not shown (over %d B)" % (
                    run.start,
                    run.start + run.length - 1,
                    run.length,
                    DIFF_VALUE_MAX,
                )
            )
            continue
        lines.append(
            "  0x%04X..0x%04X %6d B  u%-3d 0x%0*x -> 0x%0*x  (delta %+d)" % (
                run.start,
                run.start + run.length - 1,
                run.length,
                run.length * 8,
                run.length * 2, run.base_value,
                run.length * 2, run.change_value,
                run.delta,
            )
        )
    return "\n".join(lines)


def _repo_root() -> Path:
    return Path(__file__).resolve().parents[1]


def _contains(path: Path, root: Path) -> bool:
    """True when path is root or one of its parents."""
    try:
        root.resolve().relative_to(path.resolve())
        return True
    except ValueError:
        return False


def _is_inside(path: Path, root: Path) -> bool:
    try:
        path.resolve().relative_to(root.resolve())
        return True
    except ValueError:
        return False


def _flag(ok: bool) -> str:
    return "ok" if ok else "BAD"


def format_image(image: SaveImage) -> str:
    active = ", ".join(str(index) for index in image.active) or "none"
    lines = [
        f"file          {image.path}",
        f"size          {image.size}",
        f"slots         {len(image.slots)} (active: {active})",
    ]
    for slot in image.slots:
        lines.append(
            "slot %d        marker=%-3s header-crc=%-3s data-crc=%-3s "
            "reserved-crc=%s" % (
                slot.index,
                "yes" if slot.marker else "no",
                _flag(slot.header_crc),
                _flag(slot.data_crc),
                "ok (inferred)" if slot.reserved_crc else "BAD (inferred)",
            )
        )
        lines.append(
            "              header  version=0x%04x field-16=0x%04x "
            "field-20=0x%08x tag=%s" % (
                slot.header.version,
                slot.header.field_16,
                slot.header.field_20,
                slot.header.tag.hex(),
            )
        )
        lines.append(
            "              data    0x%04x..0x%04x last-nonzero=%s "
            "trailer=%s padding=%s" % (
                DATA_BLOCK[0],
                DATA_BLOCK[0] + DATA_BLOCK[1],
                "none" if slot.data_last_nonzero is None
                else "0x%04x" % slot.data_last_nonzero,
                "zero" if slot.trailer_zero else "NONZERO",
                "ff" if slot.padding_ff else "NOT-FF",
            )
        )
    return "\n".join(lines)


def image_json(image: SaveImage) -> dict:
    return {
        "file": image.path,
        "size": image.size,
        "active": list(image.active),
        "crc_ok": image.crc_ok,
        "slots": [
            {
                "index": slot.index,
                "marker": slot.marker,
                "header_crc": slot.header_crc,
                "data_crc": slot.data_crc,
                "reserved_crc": slot.reserved_crc,
                "data_last_nonzero": slot.data_last_nonzero,
                "trailer_zero": slot.trailer_zero,
                "padding_ff": slot.padding_ff,
                "header": slot.header.as_json(),
            }
            for slot in image.slots
        ],
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "file", type=Path, nargs="?", default=None,
        help="raw 64 KiB save image")
    parser.add_argument(
        "--map", type=Path, metavar="DIR", dest="directory", default=None,
        help="map the data block across every *.sav in DIR (two or more)")
    parser.add_argument(
        "--pair", type=Path, nargs=2, metavar=("BASE", "CHANGE"),
        default=None,
        help="diff the data blocks of two images, offsets relative")
    parser.add_argument(
        "--verify", action="store_true",
        help="check the two proven CRC windows of every slot with a marker")
    parser.add_argument(
        "--copy", type=Path, metavar="OUT",
        help="write a separate image; the input is never modified")
    parser.add_argument(
        "--reseal", action="store_true",
        help="with --copy: rewrite the two proven CRC fields")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    if args.pair is not None:
        if (args.file is not None or args.directory is not None
                or args.verify or args.copy is not None or args.reseal
                or args.json):
            parser.error("--pair takes two images and no other mode")
    if args.file is None and args.directory is None and args.pair is None:
        parser.error("give a save image or --map DIR (or --pair BASE CHANGE)")
    if args.file is not None and args.directory is not None:
        parser.error("--map takes a directory and no image")
    if args.pair is not None:
        try:
            pair = build_pair(args.pair[0], args.pair[1])
        except SaveError as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        print(format_pair(pair))
        failed = [image for image in (pair.base, pair.change)
                  if not image.crc_ok]
        for image in failed:
            print(f"error: {image.path}: a proven CRC window does not match",
                  file=sys.stderr)
        return 2 if failed else 0

    if args.directory is not None:
        if args.verify or args.copy is not None or args.reseal:
            parser.error(
                "--verify, --copy and --reseal apply to one image")
        try:
            if _contains(args.directory, _repo_root()):
                raise SaveError(
                    f"refusing to scan the repository: {args.directory}")
            blocks = [block for _, block in corpus(args.directory)]
            field_map = build_map(str(args.directory), blocks)
        except SaveError as exc:
            print(f"error: {exc}", file=sys.stderr)
            return 2
        print(json.dumps(map_json(field_map), indent=2)
              if args.json else format_map(field_map))
        return 0

    if args.reseal and args.copy is None:
        parser.error("--reseal requires --copy")

    try:
        data = args.file.read_bytes()
        image = parse(data, str(args.file))
        if args.copy is not None:
            out = args.copy
            if _is_inside(out, _repo_root()):
                raise SaveError(
                    f"refusing to write inside the repository: {out}")
            if out.exists() and out.resolve() == args.file.resolve():
                raise SaveError("refusing to overwrite the input image")
            payload = data
            if args.reseal:
                payload, done = reseal(data)
                if not done:
                    raise SaveError("no slot carries the marker to reseal")
            try:
                out.write_bytes(payload)
            except OSError as exc:
                raise SaveError(f"cannot write {out}: {exc}") from exc
            print(f"wrote {out} ({len(payload)} bytes)")
            image = parse(payload, str(out))
        print(json.dumps(image_json(image), indent=2)
              if args.json else format_image(image))
        if args.verify:
            passed = image.crc_ok
            print(f"verify        {'PASS' if passed else 'FAIL'}")
            return 0 if passed else 1
        return 0
    except SaveError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except BrokenPipeError:
        # A reader that closes early (`... | head`) is not a failure: the
        # output was truncated on purpose. Rebind stdout so interpreter
        # shutdown does not flush into the closed pipe and print a traceback.
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
        raise SystemExit(0) from None
