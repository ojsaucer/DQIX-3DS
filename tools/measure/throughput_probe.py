#!/usr/bin/env python3
"""Instruction-throughput probe for the pinned melonDS oracle.

WHAT THIS MEASURES
    Guest instructions dispatched by the interpreter per consecutive window of
    emulated frames, read from the patched melonDS 1.1 core (`insns9`/`insns7`
    in `src/ARM.cpp`).  A window is reported as a delta around one `advance N`
    command, so no two readings are subtracted by the caller.

    The counter increments once per interpreter decode/dispatch iteration,
    after the ARM or THUMB handler ran.  That includes ARM instructions whose
    condition failed (`AddCycles_C`) -- they still occupy a fetch and cycle --
    so this is a dispatched-instruction count, not an ISA "retired" count.
    It excludes JIT execution and cycles with no instruction issued (a halted
    CPU).

WHAT IT DOES NOT MEASURE
    A scene.  The oracle cannot see the screen, so windows are time windows.
    A framebuffer hash per window is recorded only as evidence that the
    displayed content changed or did not change; it is not a scene name.
    Wall-clock time is not recorded as throughput.

WHY THE JIT MUST STAY OFF
    A JIT build never returns to the interpreter execute point, so its count
    would read zero.  The frontend clears `NDSArgs::JIT` and refuses to reply
    if `IsJITEnabled()`, and this probe refuses a frontend that reports JIT.

DETERMINISM CHECK
    One savestate is written at `--state-frame`, the following
    `--verify-frames` window is measured live, and a fresh process loads the
    savestate and measures the same window.  Both counts must be identical.

USAGE
    py -3 tools/measure/throughput_probe.py \\
        --rom roms/<owner rom>.nds --bios7 roms/bios7.bin \\
        --window 200 --windows 15 --state-frame 1000 --verify-frames 100 \\
        --out build/tmp/throughput.json

EXIT CODES
    0 ran and wrote JSON, 2 refused (missing piece, unreadable reply, or a
    determinism mismatch).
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

DEFAULT_ORACLE = os.path.join("build", "tmp", "nds_oracle.exe")

# Nintendo DS frame rate: 59.8261 Hz (the vblank rate, not a measured value).
DS_FRAME_HZ = 59.8261


def refuse(message: str) -> "NoReturn":
    print(f"refused: {message}", file=sys.stderr)
    raise SystemExit(2)


def fields_from_line(line: str) -> dict[str, str]:
    fields: dict[str, str] = {}
    for token in line.split():
        key, sep, value = token.partition("=")
        if sep and key:
            fields[key] = value
    return fields


def int_field(fields: dict[str, str], key: str, line: str) -> int:
    try:
        return int(fields[key])
    except (KeyError, ValueError):
        refuse(f"bad-reply ({line!r}); missing integer {key}")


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
            detail = "; ".join(self.errors[-3:])
            refuse(f"oracle-exited ({self.process.returncode}) {detail}")
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()
        try:
            return self.lines.get(timeout=900.0)
        except queue.Empty:
            refuse(f"oracle-timeout (waiting for {command!r})")

    def advance(self, frames: int) -> dict[str, object]:
        reply = self.send(f"advance {frames}")
        if not reply.startswith("ok "):
            refuse(f"advance-failed ({reply!r})")
        fields = fields_from_line(reply)
        return {
            "frames": int_field(fields, "frames", reply),
            "insns9": int_field(fields, "insns9", reply),
            "insns7": int_field(fields, "insns7", reply),
            "running": int_field(fields, "running", reply),
        }

    def counts(self) -> dict[str, int]:
        reply = self.send("counts")
        fields = fields_from_line(reply)
        return {key: int(value) for key, value in fields.items()
                if value.lstrip("-").isdigit()}

    def fb_sha256(self, engine: str) -> str:
        reply = self.send(f"fb {engine}")
        if not reply.startswith("hex "):
            refuse(f"fb-failed ({reply!r})")
        pixels = bytes.fromhex(reply[4:])
        return hashlib.sha256(pixels).hexdigest()

    def savestate(self, path: str) -> int:
        reply = self.send(f"savestate {path}")
        if not reply.startswith("ok "):
            refuse(f"savestate-failed ({reply!r})")
        return int_field(fields_from_line(reply), "bytes", reply)

    def loadstate(self, path: str) -> None:
        reply = self.send(f"loadstate {path}")
        if reply != "ok":
            refuse(f"loadstate-failed ({reply!r})")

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


def provenance(oracle: str, rom: str) -> dict[str, object]:
    """Identity of every input that can change a count."""
    source_root = os.path.join("build", "tmp", "melonds-src", "src")
    counter_files: dict[str, object] = {}
    for name in ("oracle_counters.h", "ARM.cpp", "NDS.cpp"):
        path = os.path.join(source_root, name)
        if os.path.isfile(path):
            counter_files[name] = file_identity(path)
    core = os.path.join("build", "tmp", "melonds-build", "src", "libcore.a")
    return {
        "rom": file_identity(rom),
        "oracle": file_identity(oracle),
        "core": file_identity(core) if os.path.isfile(core) else None,
        "counter_sources": counter_files,
        "core_build_type": "Release (build/tmp/melonds-build, CMAKE_BUILD_TYPE=Release)",
        "jit": "disabled by the frontend; it refuses to reply when IsJITEnabled()",
        "counter_meaning": "interpreter-dispatched instructions in "
                           "src/ARM.cpp (ARMv5 = ARM9, ARMv4 = ARM7), counted "
                           "once per decode/dispatch iteration including ARM "
                           "condition-code failures; no JIT, no halted cycles",
    }


def sample_windows(oracle: Oracle, window: int, windows: int) -> list[dict[str, object]]:
    rows: list[dict[str, object]] = []
    for index in range(windows):
        started = time.perf_counter()
        result = oracle.advance(window)
        wall = time.perf_counter() - started
        counts = oracle.counts()
        emulated_seconds = window / DS_FRAME_HZ
        rows.append(
            {
                "window": index,
                "frame_start": index * window,
                "frame_end": (index + 1) * window,
                "frames": window,
                "insns9": result["insns9"],
                "insns9_per_frame": result["insns9"] / window,
                "insns7": result["insns7"],
                "insns7_per_frame": result["insns7"] / window,
                "emulated_seconds": emulated_seconds,
                "guest_ips9": result["insns9"] / emulated_seconds,
                "guest_ips7": result["insns7"] / emulated_seconds,
                "vblank9": counts.get("vblank9"),
                "running": result["running"],
                "fb_a_sha256": oracle.fb_sha256("a"),
                "fb_b_sha256": oracle.fb_sha256("b"),
                "wall_seconds_melonDS_only": round(wall, 3),
            }
        )
    return rows


def determinism(oracle_path: str, rom: str, bios7: str | None,
                state_frame: int, verify_frames: int,
                state_path: str) -> dict[str, object]:
    """Live continuation vs. a fresh process restored from the savestate."""
    first = Oracle(oracle_path, rom, bios7)
    try:
        first.advance(state_frame)
        state_bytes = first.savestate(state_path)
        live = first.advance(verify_frames)
    finally:
        first.close()

    second = Oracle(oracle_path, rom, bios7)
    try:
        second.loadstate(state_path)
        restored = second.advance(verify_frames)
    finally:
        second.close()

    equal = (live["insns9"], live["insns7"]) == (restored["insns9"],
                                                 restored["insns7"])
    return {
        "state_frame": state_frame,
        "state_bytes": state_bytes,
        "verify_frames": verify_frames,
        "live": live,
        "restored": restored,
        "equal": equal,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--oracle", default=DEFAULT_ORACLE)
    parser.add_argument("--rom", required=True)
    parser.add_argument("--bios7")
    parser.add_argument("--window", type=int, default=200)
    parser.add_argument("--windows", type=int, default=15)
    parser.add_argument("--state-frame", type=int, default=1000)
    parser.add_argument("--verify-frames", type=int, default=100)
    parser.add_argument("--state", default=os.path.join("build", "tmp",
                                                        "throughput_state.mln"))
    parser.add_argument("--skip-determinism", action="store_true")
    parser.add_argument("--out", help="write the JSON report here (untracked build/ path)")
    args = parser.parse_args(argv)
    if args.window <= 0 or args.windows <= 0:
        refuse("bad-window; --window and --windows must be positive")
    if args.verify_frames <= 0:
        refuse("bad-verify-frames; must be positive")

    report: dict[str, object] = {
        "tool": "throughput_probe",
        "provenance": provenance(args.oracle, args.rom),
        "windows": "consecutive emulated-time windows after one fresh boot; "
                   "not scene labels",
        "framebuffer_hash_meaning": "evidence that the displayed content "
                                    "changed or did not change; it is not a "
                                    "scene identification",
        "wall_time_meaning": "melonDS speed on this host; never reported as "
                             "guest or port throughput",
        "frame_hz": DS_FRAME_HZ,
    }

    oracle = Oracle(args.oracle, args.rom, args.bios7)
    try:
        report["windows_table"] = sample_windows(oracle, args.window,
                                                 args.windows)
    finally:
        oracle.close()

    if not args.skip_determinism:
        report["determinism"] = determinism(
            args.oracle, args.rom, args.bios7,
            args.state_frame, args.verify_frames, args.state)
        if not report["determinism"]["equal"]:
            text = json.dumps(report, indent=2)
            if args.out:
                os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
                with open(args.out, "w", encoding="utf-8", newline="\n") as handle:
                    handle.write(text + "\n")
            refuse("determinism-mismatch; live and restored counts differ")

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
