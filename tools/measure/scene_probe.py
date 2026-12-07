#!/usr/bin/env python3
"""Scene probe for the pinned melonDS oracle: per-segment event counters.

WHAT THIS MEASURES
    Event counters (vblank, irq, ipc sync, fifo, spi) sampled at the start and
    end of a named scene segment, plus the host wall time it took to emulate
    that segment.  Wall time here is the speed of melonDS on this PC; it is
    not guest throughput and never a performance figure for the port.

WHAT THIS DOES NOT MEASURE
    Guest instruction counts.  The pinned core counts events
    (build/tmp/melonds-src/src/oracle_counters.h) but not executed
    instructions, so there is no such number to report yet.  The exact patch
    that adds one, and the protocol command that exposes it, are in
    docs/measure/DRAGONQUEST_IX_THROUGHPUT.md.

WHY A SEGMENT LABEL IS TYPED IN
    The oracle has no idea what is on screen.  A label is only as good as the
    person who typed it after watching the run: the probe records it as given,
    with the frame window it covers, and never infers a scene name.

USAGE
    py -3 tools/measure/scene_probe.py \\
        --rom roms/<owner rom>.nds --bios7 roms/bios7.bin \\
        --segment boot=300 --segment title=300 --out build/tmp/scene_probe.json

    Segments run back to back in one emulated boot: each one advances the
    vblank9 counter by its frame count, so the windows are consecutive.

EXIT CODES
    0 ran and wrote JSON, 2 refused (missing piece, unreadable reply).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import queue
import subprocess
import sys
import threading
import time

# Line protocol of tools/m2/nds_oracle.cpp (M2-113).  Every command replies on
# one line; "counts" replies with the nine event counters as k=v pairs.
DEFAULT_ORACLE = os.path.join("build", "tmp", "nds_oracle.exe")


def refuse(message: str) -> "NoReturn":
    """Refusals exit 2, like the other scripts here; "refused:" is the prefix."""
    print(f"refused: {message}", file=sys.stderr)
    raise SystemExit(2)


def counters_from_line(line: str) -> dict[str, int]:
    counts: dict[str, int] = {}
    for field in line.split():
        key, _, value = field.partition("=")
        if not key or not value:
            continue
        try:
            counts[key] = int(value)
        except ValueError:
            refuse(f"bad-counts ({field!r})")
    return counts


class Oracle:
    """The pinned melonDS frontend as a separate process (GPL-3.0, unshipped)."""

    def __init__(self, exe: str, rom: str, bios7: str | None) -> None:
        if not os.path.isfile(exe):
            refuse(f"oracle-missing ({exe}); run scripts/m2_oracle.sh build")
        if not os.path.isfile(rom):
            refuse("rom-missing (pass the owner's ROM with --rom)")
        command = [exe, "--rom", rom]
        if bios7:
            command += ["--bios7", bios7]
        self.process = subprocess.Popen(
            command,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        self.lines: queue.Queue[str] = queue.Queue()
        self.errors: list[str] = []
        threading.Thread(target=self._pump_stdout, daemon=True).start()
        threading.Thread(target=self._pump_stderr, daemon=True).start()

    def _pump_stdout(self) -> None:
        assert self.process.stdout is not None
        for line in self.process.stdout:
            self.lines.put(line.rstrip("\r\n"))

    def _pump_stderr(self) -> None:
        assert self.process.stderr is not None
        for line in self.process.stderr:
            self.errors.append(line.rstrip("\r\n"))

    def send(self, command: str) -> str:
        assert self.process.stdin is not None
        if self.process.poll() is not None:
            refuse(f"oracle-exited ({self.process.returncode})")
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()
        try:
            return self.lines.get(timeout=600.0)
        except queue.Empty:
            refuse(f"oracle-timeout (waiting for {command!r})")

    def counts(self) -> dict[str, int]:
        return counters_from_line(self.send("counts"))

    def run_frames(self, frames: int) -> tuple[int, float]:
        """Advance the ARM9 vblank counter by `frames`; return (target, wall)."""
        target = self.current_vblank + frames
        started = time.perf_counter()
        reply = self.send(f"run vblank9 {target}")
        wall = time.perf_counter() - started
        if not reply.startswith("reached 1"):
            refuse(f"run-did-not-reach ({reply!r})")
        self.current_vblank = target
        return target, wall

    current_vblank = 0

    def close(self) -> None:
        # "quit" breaks the frontend's command loop without replying, so this
        # must not go through send() (which waits for a reply line).
        if self.process.poll() is None:
            try:
                assert self.process.stdin is not None
                self.process.stdin.write("quit\n")
                self.process.stdin.flush()
            except (BrokenPipeError, ValueError):
                pass
            try:
                self.process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=15)


def file_identity(path: str) -> dict[str, object]:
    """Size and SHA-256, never bytes or a path that names the owner's file."""
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return {"sha256": digest.hexdigest(), "bytes": os.path.getsize(path)}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--oracle", default=DEFAULT_ORACLE)
    parser.add_argument("--rom", required=True)
    parser.add_argument("--bios7")
    parser.add_argument(
        "--segment",
        action="append",
        default=[],
        metavar="LABEL=FRAMES",
        help="named window of emulated frames; repeat for consecutive windows",
    )
    parser.add_argument("--out", help="write the JSON report here (untracked build/ path)")
    args = parser.parse_args(argv)

    segments: list[tuple[str, int]] = []
    for spec in args.segment:
        label, _, frames = spec.rpartition("=")
        if not label or not frames.isdigit() or int(frames) <= 0:
            refuse(f"bad-segment ({spec!r}); use LABEL=FRAMES")
        segments.append((label, int(frames)))
    if not segments:
        refuse("no-segments; pass at least one --segment LABEL=FRAMES")

    oracle = Oracle(args.oracle, args.rom, args.bios7)
    report: dict[str, object] = {
        "tool": "scene_probe",
        "oracle": file_identity(args.oracle),
        "rom": file_identity(args.rom),
        "labels": "typed by the operator; the oracle cannot identify a scene",
        "guest_instruction_counts": "unavailable: the pinned core counts events, not instructions",
        "wall_time_meaning": "melonDS speed on this host; not guest throughput, not a port result",
        "segments": [],
    }
    try:
        before = oracle.counts()
        for label, frames in segments:
            target, wall = oracle.run_frames(frames)
            after = oracle.counts()
            delta = {key: after.get(key, 0) - before.get(key, 0) for key in after}
            report["segments"].append(
                {
                    "label": label,
                    "frames": frames,
                    "vblank9_target": target,
                    "wall_seconds": round(wall, 3),
                    "frames_per_wall_second": round(frames / wall, 2) if wall > 0 else None,
                    "counters_start": before,
                    "counters_end": after,
                    "counters_delta": delta,
                }
            )
            before = after
    finally:
        oracle.close()

    text = json.dumps(report, indent=2)
    if args.out:
        os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
        with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
            handle.write(text + "\n")
        print(f"wrote {args.out}")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
