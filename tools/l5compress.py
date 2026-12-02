#!/usr/bin/env python3
"""Level-5 block compression, as used inside GPC2 archives.

A block starts with ``u32 size << 3 | method``. Methods are the GBA BIOS ones,
without their own headers: 0 raw, 1 LZ10, 2 Huffman over nibbles, 3 Huffman
over bytes, 4 RLE.

This is a from-scratch implementation written against the format notes and the
public-domain decompilation (references/dqix-decomp, Unlicense; behaviour
cross-checked with DQ9Recompiled's MIT l5_archive). No reference code is copied.
"""
from __future__ import annotations

import struct

MAX_BLOCK = 0x08000000


class CompressError(ValueError):
    pass


def _u32(data: bytes | memoryview, pos: int) -> int:
    if pos + 4 > len(data):
        raise CompressError("truncated block header")
    return struct.unpack_from("<I", data, pos)[0]


def decompress(data: bytes | memoryview, pos: int = 0) -> tuple[bytes, int]:
    """Decode the block at ``pos``; returns its bytes and the position after it."""
    head = _u32(data, pos)
    method = head & 7
    size = head >> 3
    pos += 4
    if size > MAX_BLOCK:
        raise CompressError(f"implausible block size 0x{size:x}")
    if method == 0:
        if pos + size > len(data):
            raise CompressError("raw block runs past the end")
        return bytes(data[pos:pos + size]), pos + size
    if method == 1:
        return _lz10(data, pos, size)
    if method in (2, 3):
        return _huffman(data, pos, size, 4 if method == 2 else 8)
    if method == 4:
        return _rle(data, pos, size)
    raise CompressError(f"unknown compression method {method}")


def _lz10(data, pos: int, size: int) -> tuple[bytes, int]:
    out = bytearray()
    while len(out) < size:
        if pos >= len(data):
            raise CompressError("LZ10 flags run past the end")
        flags = data[pos]
        pos += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if flags & (0x80 >> bit):
                if pos + 2 > len(data):
                    raise CompressError("LZ10 reference runs past the end")
                first, second = data[pos], data[pos + 1]
                pos += 2
                distance = ((first & 0x0F) << 8 | second) + 1
                if distance > len(out):
                    raise CompressError("LZ10 back-reference before the start")
                for _ in range((first >> 4) + 3):
                    out.append(out[-distance])
            else:
                if pos >= len(data):
                    raise CompressError("LZ10 literal runs past the end")
                out.append(data[pos])
                pos += 1
    if len(out) > size:
        del out[size:]
    return bytes(out), pos


def _huffman(data, pos: int, size: int, bits: int) -> tuple[bytes, int]:
    if pos >= len(data):
        raise CompressError("Huffman tree missing")
    tree = pos
    pos = tree + (data[tree] + 1) * 2
    root = tree + 1
    node = root
    out = bytearray()
    low = None
    while len(out) < size:
        if pos + 4 > len(data):
            raise CompressError("Huffman bitstream runs past the end")
        word = struct.unpack_from("<I", data, pos)[0]
        pos += 4
        for index in range(32):
            if node >= len(data):
                raise CompressError("Huffman node outside the block")
            value = data[node]
            child = (node & ~1) + (value & 0x3F) * 2 + 2
            if (word >> (31 - index)) & 1:
                leaf = value & 0x40
                node = child + 1
            else:
                leaf = value & 0x80
                node = child
            if not leaf:
                continue
            if node >= len(data):
                raise CompressError("Huffman symbol outside the block")
            symbol = data[node]
            node = root
            if bits == 8:
                out.append(symbol)
            elif low is None:
                low = symbol & 0x0F
            else:
                out.append(low | (symbol & 0x0F) << 4)
                low = None
            if len(out) >= size:
                break
    return bytes(out[:size]), pos


def _rle(data, pos: int, size: int) -> tuple[bytes, int]:
    out = bytearray()
    while len(out) < size:
        if pos >= len(data):
            raise CompressError("RLE flags run past the end")
        flag = data[pos]
        pos += 1
        if flag & 0x80:
            if pos >= len(data):
                raise CompressError("RLE run byte missing")
            out.extend(bytes([data[pos]]) * ((flag & 0x7F) + 3))
            pos += 1
        else:
            count = flag + 1
            if pos + count > len(data):
                raise CompressError("RLE literals run past the end")
            out.extend(data[pos:pos + count])
            pos += count
    return bytes(out[:size]), pos


def block_method(data: bytes | memoryview, pos: int) -> tuple[int, int]:
    """(method, decompressed size) from a block header, without decoding."""
    head = _u32(data, pos)
    return head & 7, head >> 3
