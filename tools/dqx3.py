"""Reference implementation of the .dqx3 asset package format.

The C reader (src/core/assetpack.c) is the runtime authority; this module is
the host-side writer/verifier and must agree with it byte for byte. The test
fixtures are generated through this module so the two implementations are
cross-checked on every test run.

Layout (little-endian), version 1:
    0x00 u32 magic 'DQX3'
    0x04 u16 version
    0x06 u16 flags (bit 0: compressed entries)
    0x08 u32 entry_count
    0x0C u32 header_size (64 + entry_count * 24)
    0x10 u32 data_offset (header_size aligned up to 16)
    0x14 u8  rom_sha1[20]
    0x28 u8  build_id[8]
    0x30 u8  reserved[16]
    entries at 0x40, 24 bytes each:
        u32 name_hash (FNV-1a of the manifest name)
        u32 offset, u32 size, u32 crc32
        u16 type, u16 align_log2, u32 reserved
"""
from __future__ import annotations

import struct
import zlib
from dataclasses import dataclass, field
from pathlib import Path
from typing import Iterable

MAGIC = 0x33585144  # 'D','Q','X','3' little-endian
VERSION = 1
HEADER_SIZE = 64
ENTRY_SIZE = 24
MAX_ENTRIES = 65535

TYPE_NAMES = {
    0: "blob",
    1: "mesh",
    2: "texture",
    3: "audio",
    4: "ui",
    5: "table",
    6: "code",
}
TYPE_IDS = {name: value for value, name in TYPE_NAMES.items()}


class PackError(ValueError):
    """Raised for anything the C reader would reject."""


@dataclass
class Entry:
    name: str
    type: int
    align_log2: int
    payload: bytes = b""
    offset: int = 0
    crc32: int = 0

    @property
    def name_hash(self) -> int:
        return fnv1a(self.name)


@dataclass
class Pack:
    rom_sha1: bytes = b"\x00" * 20
    build_id: bytes = b""
    entries: list[Entry] = field(default_factory=list)


def fnv1a(text: str) -> int:
    value = 2166136261
    for byte in text.encode("utf-8"):
        value ^= byte
        value = (value * 16777619) & 0xFFFFFFFF
    return value


def crc32(payload: bytes) -> int:
    return zlib.crc32(payload) & 0xFFFFFFFF


def write_pack(pack: Pack) -> bytes:
    if len(pack.entries) > MAX_ENTRIES:
        raise PackError(f"too many entries: {len(pack.entries)}")
    if len(pack.rom_sha1) != 20:
        raise PackError("rom_sha1 must be 20 bytes")
    package_build_id = (pack.build_id or b"")[:8].ljust(8, b"\x00")

    header_end = HEADER_SIZE + len(pack.entries) * ENTRY_SIZE
    data_offset = (header_end + 15) & ~15

    header = bytearray(HEADER_SIZE)
    struct.pack_into(
        "<IHHIII",
        header,
        0,
        MAGIC,
        VERSION,
        0,
        len(pack.entries),
        header_end,
        data_offset,
    )
    header[0x14:0x28] = pack.rom_sha1
    header[0x28:0x30] = package_build_id

    table = bytearray()
    blob = bytearray()
    for entry in pack.entries:
        if not 0 <= entry.type < len(TYPE_NAMES):
            raise PackError(f"unknown type {entry.type} for {entry.name}")
        if not 0 <= entry.align_log2 <= 12:
            raise PackError(f"align_log2 out of range for {entry.name}")
        alignment = 1 << entry.align_log2
        while (data_offset + len(blob)) % alignment != 0:
            blob.append(0)
        entry.offset = data_offset + len(blob)
        entry.crc32 = crc32(entry.payload)
        table += struct.pack(
            "<IIIIHHI",
            entry.name_hash,
            entry.offset,
            len(entry.payload),
            entry.crc32,
            entry.type,
            entry.align_log2,
            0,
        )
        blob += entry.payload

    payload = bytes(header) + bytes(table)
    if len(payload) < data_offset:
        payload += b"\x00" * (data_offset - len(payload))
    return payload + bytes(blob)


def read_pack(data: bytes) -> Pack:
    if len(data) < HEADER_SIZE:
        raise PackError("file smaller than package header")
    magic, version, _flags, count, header_size, data_offset = struct.unpack_from(
        "<IHHIII", data, 0
    )
    if magic != MAGIC:
        raise PackError("bad magic")
    if version != VERSION:
        raise PackError(f"unsupported version {version}")
    if count > MAX_ENTRIES:
        raise PackError("entry count out of range")
    if header_size != HEADER_SIZE + count * ENTRY_SIZE:
        raise PackError("header size inconsistent with entry count")
    if data_offset % 16 or data_offset < header_size or data_offset > len(data):
        raise PackError("invalid data offset")

    pack = Pack(rom_sha1=bytes(data[0x14:0x28]), build_id=bytes(data[0x28:0x30]))
    for index in range(count):
        base = HEADER_SIZE + index * ENTRY_SIZE
        name_hash, offset, size, crc, kind, align_log2, _reserved = struct.unpack_from(
            "<IIIIHHI", data, base
        )
        if kind not in TYPE_NAMES:
            raise PackError(f"entry {index}: unknown type {kind}")
        if align_log2 > 12:
            raise PackError(f"entry {index}: alignment out of range")
        if offset < data_offset or offset + size > len(data):
            raise PackError(f"entry {index}: outside file bounds")
        if offset % (1 << align_log2):
            raise PackError(f"entry {index}: misaligned offset")
        pack.entries.append(
            Entry(
                name=f"#{index}",
                type=kind,
                align_log2=align_log2,
                payload=bytes(data[offset : offset + size]),
                offset=offset,
                crc32=crc,
            )
        )
    return pack


def verify(data: bytes) -> list[str]:
    """Returns human-readable problems; empty means the package is valid."""
    try:
        pack = read_pack(data)
    except PackError as exc:
        return [str(exc)]
    problems = []
    for entry in pack.entries:
        if crc32(entry.payload) != entry.crc32:
            problems.append(f"{entry.name}: crc mismatch")
    seen = set()
    for entry in pack.entries:
        if entry.name_hash in seen:
            problems.append(f"{entry.name}: duplicate name hash")
        seen.add(entry.name_hash)
    return problems


def collect(manifest: dict, root: Path) -> Pack:
    pack = Pack(
        rom_sha1=bytes.fromhex(manifest.get("rom_sha1", "00" * 20)),
        build_id=manifest.get("build_id", "").encode("ascii"),
    )
    for item in manifest.get("entries", []):
        kind = item.get("type", "blob")
        if kind not in TYPE_IDS:
            raise PackError(f"unknown entry type {kind!r}")
        path = root / item["path"]
        pack.entries.append(
            Entry(
                name=item["name"],
                type=TYPE_IDS[kind],
                align_log2=int(item.get("align_log2", 4)),
                payload=path.read_bytes(),
            )
        )
    return pack


def total_entries(entries: Iterable[Entry]) -> int:
    return sum(1 for _ in entries)
