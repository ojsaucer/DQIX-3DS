#!/usr/bin/env python3
"""Line-delimited JSON protocol for the differential oracle (ADR-013).

The oracle is a **separate process**, never linked into our binary: it
runs melonDS (GPL-3.0) with the owner's BIOS/firmware and lawful ROM, and
it answers one JSON object per line. The native runtime and the oracle are
both driven to the same *hardware event* count - VBlank IRQ per CPU,
IPCSYNC writes, FIFO sends, SPI writes, IRQ and sound-bias writes - never
to a raw frame number, because a frame number is not a synchronisation
point across two implementations.

Nothing here is hardware evidence, and no emulator may stay running.

Requests (all replies are one JSON object per line):

    {"cmd": "reset"}
    {"cmd": "run_to_event", "event": "vblank9", "count": 1100}
    {"cmd": "event_counts"}
    {"cmd": "read_mem", "region": "mainram", "addr": 33554432, "length": 4096}
    {"cmd": "framebuffer", "engine": "a"}
    {"cmd": "touch", "x": 128, "y": 96, "down": true}
    {"cmd": "keys", "buttons": "a,start", "down": true}
    {"cmd": "close"}

Replies:

    {"ok": true}
    {"reached": true, "terminal": false}
    {"counts": {"vblank9": 1100, ...}}
    {"bytes": "<lowercase hex>"}
    {"error": "<named refusal>"}
"""

from __future__ import annotations

import json
import socket

# The counters a differential run must agree on (the event-sync model).
EVENTS = (
    "vblank9",
    "vblank7",
    "ipcsync_w",
    "fifo9to7",
    "fifo7to9",
    "spi_w",
    "irq9",
    "irq7",
    "soundbias_w",
)

# The memory regions the oracle can expose, per CPU bus view where it
# matters: main RAM is the shared 4 MiB window both CPUs see.
REGIONS = ("mainram", "vram", "pal", "oam", "itcm", "dtcm")

ENGINES = ("a", "b")


class OracleError(ValueError):
    """The oracle protocol refused a request."""


def parse_event(spec: str) -> tuple[str, int]:
    """Parse ``"vblank9:30"`` into ``("vblank9", 30)``.

    A missing count means 0; an unknown event or a negative count is
    refused by name.
    """

    name, sep, count = spec.partition(":")
    if not name:
        raise OracleError("an event needs a name, e.g. vblank9:30")
    if name not in EVENTS:
        raise OracleError(
            f"unknown event {name!r}; choose from {', '.join(EVENTS)}")
    if sep and not count:
        raise OracleError(f"event {name!r} has an empty count")
    try:
        value = int(count or 0)
    except ValueError as exc:
        raise OracleError(f"event count {count!r} is not a number") from exc
    if value < 0:
        raise OracleError("an event count cannot be negative")
    return name, value


def first_divergence(left: bytes, right: bytes):
    """Return ``(index, left_byte, right_byte)`` of the first difference.

    ``None`` means the two buffers are equal. A length mismatch reports
    the shorter length as the index and ``None`` for the missing byte, so
    a truncated buffer can never look equal.
    """

    for index, (a, b) in enumerate(zip(left, right)):
        if a != b:
            return index, a, b
    if len(left) != len(right):
        index = min(len(left), len(right))
        return (index,
                left[index] if index < len(left) else None,
                right[index] if index < len(right) else None)
    return None


def describe_divergence(index: int, left, right, base: int | None = None,
                        width: int = 16) -> str:
    """Render a divergence as ``offset 0x…: left … right …`` for a log."""

    where = f"offset {index:#x}"
    if base is not None:
        where = f"offset {index:#x} (address {base + index:#010x})"
    lrepr = "end" if left is None else f"{left:#04x}"
    rrepr = "end" if right is None else f"{right:#04x}"
    return f"{where}: left {lrepr}, right {rrepr}"


class OracleClient:
    """A tiny blocking client for one oracle process."""

    def __init__(self, port: int = 19843, host: str = "127.0.0.1",
                 timeout: float = 600.0):
        self._sock = socket.create_connection((host, port), timeout=timeout)
        self._buffer = bytearray()

    def close(self) -> None:
        try:
            self._sock.close()
        except OSError:
            pass

    def __enter__(self) -> "OracleClient":
        return self

    def __exit__(self, *_exc) -> None:
        self.close()

    def cmd(self, command: str, **params) -> dict:
        """Send one request and return its reply, or raise by name."""

        request = {"cmd": command}
        request.update(params)
        self._sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
        reply = json.loads(self._read_line())
        if reply.get("error"):
            raise OracleError(f"{command}: {reply['error']}")
        return reply

    def _read_line(self) -> str:
        while b"\n" not in self._buffer:
            chunk = self._sock.recv(65536)
            if not chunk:
                raise OracleError("the oracle closed the connection")
            self._buffer.extend(chunk)
        line, _, rest = self._buffer.partition(b"\n")
        self._buffer = bytearray(rest)
        return line.decode("utf-8")
