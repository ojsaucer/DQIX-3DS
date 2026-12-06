#!/usr/bin/env python3
"""Loopback JSON oracle server (ADR-013).

The real backend is **melonDS built as a separate binary** (GPL-3.0, never
linked into ours): `nds_oracle` (tools/m2/nds_oracle.cpp) links the pinned
melonDS 1.1 core and speaks a **line protocol** on stdin/stdout. It needs
no host C++ compiler on `PATH`: the executable is built by
`scripts/m2_oracle.sh build` with the MSYS2 UCRT64 toolchain and the
pinned checkout in `build/tmp/melonds-src`. This Python process owns the
loopback JSON side and translates each command; the C++ frontend never
parses JSON. It reports all nine events; the build is identified by the
SHA-256 of the executable, so two runs of one binary are refused as
identity rather than reported as a differential.

The `fake` backend is a deterministic synthetic state machine: same
commands produce the same bytes, different seeds produce different bytes.
It exists to test the protocol, the comparison and the first-divergence
bisection without a ROM, and it is **never** presented as melonDS or
hardware evidence.

    python tools/m2/oracle_server.py --backend fake --port 0
    python tools/m2/oracle_server.py --backend melonds \\
        --oracle-exe build/tmp/nds_oracle.exe \\
        --rom "roms/...USA....nds" --bios7 roms/bios7.bin
"""

from __future__ import annotations

import argparse
import json
import os
import re
import socketserver
import subprocess
import sys
import threading

from oracle_protocol import ENGINES, EVENTS, REGIONS, OracleError

FAKE_SEED = 0x5A17
REGION_SIZES = {
    "mainram": 4 * 1024 * 1024,
    "vram": 0x10000,
    "pal": 0x800,
    "oam": 0x800,
    "itcm": 0x8000,
    "dtcm": 0x4000,
}
FRAMEBUFFER_BYTES = 256 * 192 * 2
# The runtime addresses the regions are exposed at; a read may name either
# the runtime address or the region offset.
REGION_BASES = {
    "mainram": 0x02000000,
    "vram": 0x06000000,
    "pal": 0x05000000,
    "oam": 0x07000000,
    "itcm": 0x01FF8000,
    "dtcm": 0x027C0000,
}


class FakeBackend:
    """A deterministic synthetic guest: no ROM, no melonDS, no hardware."""

    def __init__(self, seed: int = FAKE_SEED):
        self._seed = seed & 0xFF
        self._counts = {name: 0 for name in EVENTS}
        self._step = 0

    def reset(self) -> dict:
        self._counts = {name: 0 for name in EVENTS}
        self._step = 0
        return {"ok": True}

    def run_to_event(self, event: str, count: int) -> dict:
        if event not in self._counts:
            raise OracleError(f"unknown event {event!r}")
        self._step += 1
        target = max(self._counts[event], count)
        delta = target - self._counts[event]
        self._counts[event] = target
        # Deterministic coupling: every other counter advances with the
        # same rule, so a differential run can compare all of them.
        for name in EVENTS:
            if name != event:
                self._counts[name] += delta // 8
        return {"reached": True, "terminal": False}

    def event_counts(self) -> dict:
        return {"counts": dict(self._counts)}

    def identity(self) -> dict:
        return {"backend": "fake", "build": "synthetic"}

    def _byte(self, region: str, address: int) -> int:
        return (self._seed + (address * 13) + (self._step * 7)
                + (len(region) * 31)) & 0xFF

    def read_mem(self, region: str, addr: int, length: int) -> dict:
        if region not in REGIONS:
            raise OracleError(f"unknown region {region!r}")
        base = REGION_BASES.get(region, 0)
        offset = addr - base if 0 <= base <= addr else addr
        if offset < 0 or length < 0 or offset + length > REGION_SIZES[region]:
            raise OracleError(f"read outside {region}")
        addr = offset
        step = self._step
        self._step = 0
        try:
            data = bytes(self._byte(region, addr + i) for i in range(length))
        finally:
            self._step = step
        return {"bytes": data.hex()}

    def framebuffer(self, engine: str) -> dict:
        if engine not in ENGINES:
            raise OracleError(f"unknown engine {engine!r}")
        seed = self._seed + (0x40 if engine == "a" else 0x80)
        data = bytes((seed + i * 11) & 0xFF for i in range(FRAMEBUFFER_BYTES))
        return {"bytes": data.hex()}

    def touch(self, x: int, y: int, down: bool) -> dict:
        if not (0 <= x <= 255 and 0 <= y <= 191):
            raise OracleError("touch outside the panel")
        return {"ok": True}

    def keys(self, buttons: str, down: bool) -> dict:
        if not buttons:
            raise OracleError("keys needs at least one button")
        return {"ok": True}

    def dispatch(self, request: dict) -> dict:
        command = request.get("cmd")
        try:
            if command == "reset":
                return self.reset()
            if command == "run_to_event":
                return self.run_to_event(str(request.get("event")),
                                         int(request.get("count", 0)))
            if command == "event_counts":
                return self.event_counts()
            if command == "identity":
                return self.identity()
            if command == "read_mem":
                return self.read_mem(str(request.get("region")),
                                     int(request.get("addr", 0)),
                                     int(request.get("length", 0)))
            if command == "framebuffer":
                return self.framebuffer(str(request.get("engine", "a")))
            if command == "touch":
                return self.touch(int(request.get("x", 0)),
                                  int(request.get("y", 0)),
                                  bool(request.get("down")))
            if command == "keys":
                return self.keys(str(request.get("buttons", "")),
                                 bool(request.get("down")))
            if command == "close":
                return {"ok": True}
            raise OracleError(f"unknown command {command!r}")
        except (OracleError, TypeError, ValueError) as exc:
            return {"error": str(exc) or exc.__class__.__name__}


# melonDS KeyType bit positions (the C++ frontend takes a numeric mask).
MELONDS_KEYS = {
    "a": 0, "b": 1, "select": 2, "start": 3,
    "right": 4, "left": 5, "up": 6, "down": 7,
    "r": 8, "l": 9, "x": 10, "y": 11,
}


class MelondsBackend:
    """The pinned melonDS frontend as a separate process.

    The C++ side speaks ``command [args]`` lines and replies on stdout.
    This adapter is the JSON side: it owns the TCP server state and never
    exposes melonDS types. Every error the frontend reports by name is
    raised as ``OracleError`` with that name preserved.
    """

    def __init__(self, exe, rom: str, bios7: str | None = None):
        # exe is the oracle binary (a list is a launcher, used by the host
        # tests to run a stub; it is not a melonDS path). Absolute paths
        # because Windows CreateProcess does not resolve the relative path
        # here.
        if isinstance(exe, (list, tuple)):
            command = list(exe)
        else:
            command = [os.path.abspath(exe)]
        command += ["--rom", os.path.abspath(rom)]
        if bios7:
            command += ["--bios7", os.path.abspath(bios7)]
        self._proc = subprocess.Popen(
            command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=None, text=True, bufsize=1)
        self._lock = threading.Lock()
        self._exe = exe
        self._build = None

    def _line(self, command: str) -> str:
        with self._lock:
            if self._proc.poll() is not None:
                raise OracleError(
                    f"oracle-exited (code {self._proc.returncode})")
            self._proc.stdin.write(command + "\n")
            self._proc.stdin.flush()
            reply = self._proc.stdout.readline()
        if not reply:
            raise OracleError("oracle-exited (no reply)")
        return reply.rstrip("\n")

    def close(self) -> None:
        with self._lock:
            if self._proc.poll() is None:
                self._proc.stdin.write("quit\n")
                self._proc.stdin.flush()
                try:
                    self._proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    self._proc.kill()

    def identity(self) -> dict:
        """Who this end is, so two runs of one binary cannot pose as two.

        The build is the SHA-256 of the executable the server spawns. A
        launcher (the host tests' stub) reports ``launcher``: it is not a
        melonDS build.
        """
        if self._build is None:
            if isinstance(self._exe, (list, tuple)):
                self._build = "launcher"
            else:
                import hashlib

                path = os.path.abspath(self._exe)
                with open(path, "rb") as exe:
                    self._build = hashlib.sha256(exe.read()).hexdigest()
        return {"backend": "melonds", "build": self._build}

    def _ok(self, line: str) -> dict:
        if line != "ok":
            raise OracleError(line.removeprefix("error ") or line)
        return {"ok": True}

    def reset(self) -> dict:
        return self._ok(self._line("reset"))

    def run_to_event(self, event: str, count: int) -> dict:
        line = self._line(f"run {event} {count}")
        match = re.fullmatch(r"reached (\d) terminal (\d)", line)
        if not match:
            raise OracleError(line.removeprefix("error ") or line)
        return {"reached": match.group(1) == "1",
                "terminal": match.group(2) == "1"}

    def event_counts(self) -> dict:
        line = self._line("counts")
        if line.startswith("error "):
            raise OracleError(line.removeprefix("error "))
        counts = {}
        for pair in line.split():
            name, _, value = pair.partition("=")
            if name and value:
                counts[name] = int(value)
        if not counts:
            raise OracleError("counts reply is empty")
        return {"counts": counts}

    def _hex(self, line: str) -> dict:
        if not line.startswith("hex "):
            raise OracleError(line.removeprefix("error ") or line)
        return {"bytes": line[4:]}

    def read_mem(self, region: str, addr: int, length: int) -> dict:
        return self._hex(self._line(f"mem {region} {addr} {length}"))

    def framebuffer(self, engine: str) -> dict:
        return self._hex(self._line(f"fb {engine}"))

    def touch(self, x: int, y: int, down: bool) -> dict:
        return self._ok(self._line(f"touch {x} {y} {1 if down else 0}"))

    def keys(self, buttons: str, down: bool) -> dict:
        mask = 0
        for name in buttons.replace("+", ",").split(","):
            name = name.strip().lower()
            if name not in MELONDS_KEYS:
                raise OracleError(f"unknown button {name!r}")
            mask |= 1 << MELONDS_KEYS[name]
        if down:
            return self._ok(self._line(f"keys {mask:#x}"))
        return self._ok(self._line("keys 0"))

    dispatch = FakeBackend.dispatch


class _Handler(socketserver.StreamRequestHandler):
    def handle(self) -> None:
        backend = self.server.backend  # type: ignore[attr-defined]
        for raw in self.rfile:
            try:
                request = json.loads(raw.decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError) as exc:
                reply = {"error": f"bad request: {exc.__class__.__name__}"}
            else:
                if not isinstance(request, dict):
                    reply = {"error": "bad request: not an object"}
                else:
                    reply = backend.dispatch(request)
                    if request.get("cmd") == "close":
                        self.wfile.write(
                            (json.dumps(reply) + "\n").encode("utf-8"))
                        self.wfile.flush()
                        return
            self.wfile.write((json.dumps(reply) + "\n").encode("utf-8"))
            self.wfile.flush()


class OracleServer(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, address, backend):
        super().__init__(address, _Handler)
        self.backend = backend


def serve(backend, host: str = "127.0.0.1", port: int = 0):
    """Start a server on a thread; return ``(server, port, thread)``."""

    server = OracleServer((host, port), backend)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server, server.server_address[1], thread


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", choices=("fake", "melonds"),
                        default="fake")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=19843)
    parser.add_argument("--oracle-exe",
                        help="nds_oracle executable (--backend melonds)")
    parser.add_argument("--rom",
                        help="owner-supplied ROM (--backend melonds)")
    parser.add_argument("--bios7",
                        help="owner-supplied bios7.bin, optional")
    args = parser.parse_args(argv)

    if args.backend == "melonds":
        if not args.oracle_exe or not args.rom:
            print("refused: melonds-backend-needs --oracle-exe and --rom",
                  file=sys.stderr)
            return 2
        backend = MelondsBackend(args.oracle_exe, args.rom, args.bios7)
        server, port, _thread = serve(backend, args.host, args.port)
        print(f"melonDS 1.1 oracle on {args.host}:{port} "
              f"(oracle evidence only, never hardware)", file=sys.stderr)
        try:
            threading.Event().wait()
        except KeyboardInterrupt:
            pass
        finally:
            server.shutdown()
            server.server_close()
            backend.close()
        return 0

    backend = FakeBackend()
    server, port, _thread = serve(backend, args.host, args.port)
    print(f"fake oracle on {args.host}:{port} (synthetic, not melonDS)",
          file=sys.stderr)
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        pass
    finally:
        server.shutdown()
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
