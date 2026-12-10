#!/usr/bin/env python3
"""Validate a differential script and normalize it for the M2 diff harness.

A script describes a bounded sequence of generated-bank calls: global setup
memory writes and default register seeds, then one `step` line per call. The
harness runs every step through the generated bank and through the reference
IR interpreter and compares the state, so the script is the *only* input that
decides what is compared.

Format (one directive per line, `#` starts a comment):

    limit <dec>                 instruction budget per step (default 400000)
    entry <hex>                 default entry PC (required for a step)
    r0 <hex> ... r3 <hex>       default register seeds (default 0)
    r13 <hex>                   default stack pointer (default 0x022FFF00)
    r14 <hex>                   default link register (default 0xDEADBEEF)
    mem32 <addr> <value>        setup write, applied before every step
    mem16 <addr> <value>
    mem8  <addr> <value>
    step [entry=<hex>] [r0=<hex>] ... [limit=<dec>]

Every value is a 32-bit word in the 4 MiB main-RAM window, entries are
4-byte aligned, and a setup write is aligned to its width. Unknown
directives, unknown keys and out-of-range values are rejected instead of
guessed.

`--check` prints only the summary; `--json` prints it as an object. The
normalized plan is printed on stdout and never written to a file.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path

BASE = 0x02000000
WINDOW = 0x00400000
STACK = 0x022FFF00
SENTINEL = 0xDEADBEEF
DEFAULT_LIMIT = 400000
MAX_STEPS = 4096
MAX_LIMIT = 20000000
MAX_WRITES = 4096
# CTR-366: r4..r12 are seedable too, so a fixture that uses a high register as a
# loop counter or table index can be reached. They default to zero.
REGS = ("r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9",
        "r10", "r11", "r12", "r13", "r14")
STEP_KEYS = ("entry",) + REGS + ("limit",)
WIDTHS = {"mem8": 1, "mem16": 2, "mem32": 4}


class ScriptError(ValueError):
    """The script cannot be validated safely."""


@dataclass
class Write:
    width: int
    addr: int
    value: int


@dataclass
class Step:
    entry: int
    regs: dict[str, int]
    limit: int


@dataclass
class Script:
    writes: list[Write] = field(default_factory=list)
    steps: list[Step] = field(default_factory=list)


def _integer(text: str, what: str) -> int:
    if not text:
        raise ScriptError(f"{what} is empty")
    try:
        return int(text, 0)
    except ValueError:
        raise ScriptError(f"{what} is not an integer: {text!r}") from None


def _word(value: int, what: str) -> int:
    if not 0 <= value <= 0xFFFFFFFF:
        raise ScriptError(f"{what} {value:#x} is not a 32-bit word")
    return value


def _in_window(value: int, what: str) -> int:
    _word(value, what)
    if not BASE <= value < BASE + WINDOW:
        raise ScriptError(f"{what} {value:#x} is outside the 4 MiB window")
    return value


def _aligned(value: int, width: int, what: str) -> int:
    if value % width:
        raise ScriptError(f"{what} {value:#x} is not aligned to {width}")
    return value


def _entry(value: int, what: str) -> int:
    """An ARM entry is 4-byte aligned; a Thumb entry carries bit 0 (CTR-381).

    The runtime reads the mode from bit 0 of the entry, so `0x...C3` runs Thumb
    code at `0x...C2`. An address that is 2 mod 4 is neither form.
    """
    _in_window(value, what)
    if value & 3 == 2:
        raise ScriptError(
            f"{what} {value:#x} is 2 mod 4: use 4-byte alignment for ARM or "
            "an odd address (bit 0) for Thumb"
        )
    return value


def _set_register(regs: dict[str, int], name: str, text: str) -> None:
    if name not in REGS:
        raise ScriptError(f"unknown register {name!r}")
    regs[name] = _word(_integer(text, f"register {name}"), f"register {name}")


def parse(text: str) -> Script:
    script = Script()
    defaults = {"entry": None, "limit": DEFAULT_LIMIT}
    regs = {name: 0 for name in REGS}
    regs["r13"] = STACK
    regs["r14"] = SENTINEL
    seen = set()
    for number, raw in enumerate(text.splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        parts = line.split()
        directive = parts[0]
        if directive in WIDTHS:
            width = WIDTHS[directive]
            if len(parts) != 3:
                raise ScriptError(
                    f"line {number}: {directive} needs an address and a value"
                )
            addr = _aligned(_in_window(_integer(parts[1], "address"),
                                       "address"), width, "address")
            value = _integer(parts[2], "value")
            if not 0 <= value < (1 << (8 * width)):
                raise ScriptError(
                    f"line {number}: value {value:#x} does not fit {width} "
                    "bytes"
                )
            if len(script.writes) >= MAX_WRITES:
                raise ScriptError(f"line {number}: too many setup writes")
            script.writes.append(Write(width=width, addr=addr, value=value))
            continue
        if directive == "step":
            keys = set()
            step_regs = dict(regs)
            step_entry = defaults["entry"]
            step_limit = defaults["limit"]
            for pair in parts[1:]:
                if "=" not in pair:
                    raise ScriptError(f"line {number}: {pair!r} is not k=v")
                name, value = pair.split("=", 1)
                if name not in STEP_KEYS:
                    raise ScriptError(f"line {number}: unknown key {name!r}")
                if name in keys:
                    raise ScriptError(f"line {number}: duplicate key {name!r}")
                keys.add(name)
                if name == "entry":
                    step_entry = _entry(_integer(value, "entry"), "entry")
                elif name == "limit":
                    step_limit = _integer(value, "limit")
                else:
                    _set_register(step_regs, name, value)
            if step_entry is None:
                raise ScriptError(
                    f"line {number}: step has no entry (set `entry` first)"
                )
            if not 1 <= step_limit <= MAX_LIMIT:
                raise ScriptError(
                    f"line {number}: limit {step_limit} is outside "
                    f"1..{MAX_LIMIT}"
                )
            if len(script.steps) >= MAX_STEPS:
                raise ScriptError(f"line {number}: too many steps")
            script.steps.append(
                Step(entry=step_entry, regs=step_regs, limit=step_limit)
            )
            continue
        # Remaining directives set the defaults; they may repeat.
        if directive in ("entry", "limit"):
            if len(parts) != 2:
                raise ScriptError(f"line {number}: {directive} needs one value")
            if directive == "entry":
                defaults["entry"] = _entry(_integer(parts[1], "entry"), "entry")
            else:
                limit = _integer(parts[1], "limit")
                if not 1 <= limit <= MAX_LIMIT:
                    raise ScriptError(
                        f"line {number}: limit {limit} is outside "
                        f"1..{MAX_LIMIT}"
                    )
                defaults["limit"] = limit
            continue
        if directive in REGS:
            if len(parts) != 2:
                raise ScriptError(f"line {number}: {directive} needs a value")
            _set_register(regs, directive, parts[1])
            continue
        raise ScriptError(f"line {number}: unknown directive {directive!r}")

    if not script.steps:
        raise ScriptError("the script has no steps")
    seen.update(step.entry for step in script.steps)
    return script


def normalized(script: Script) -> str:
    """Return the canonical plan the C++ harness consumes."""

    lines = [f"m{8 * write.width} {write.addr:#010x} {write.value:#010x}"
             for write in script.writes]
    for step in script.steps:
        regs = " ".join(f"{step.regs[name]:#010x}" for name in REGS)
        lines.append(f"s {step.entry:#010x} {regs} {step.limit}")
    return "\n".join(lines) + "\n"


def summary(script: Script, plan: str) -> dict:
    return {
        "steps": len(script.steps),
        "writes": len(script.writes),
        "entries": sorted({step.entry for step in script.steps}),
        "plan_sha256": hashlib.sha256(plan.encode("ascii")).hexdigest(),
        "plan_bytes": len(plan),
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--script", type=Path, required=True)
    parser.add_argument("--json", action="store_true")
    parser.add_argument(
        "--check",
        action="store_true",
        help="validate only; print the summary, not the plan",
    )
    args = parser.parse_args(argv)

    try:
        text = args.script.read_text(encoding="ascii")
    except (OSError, UnicodeError) as exc:
        print(f"error: cannot read {args.script}: {exc}", file=sys.stderr)
        return 1
    try:
        script = parse(text)
    except ScriptError as exc:
        print(f"error: {args.script}: {exc}", file=sys.stderr)
        return 1

    plan = normalized(script)
    report = summary(script, plan)
    if args.check:
        if args.json:
            print(json.dumps(report, indent=1))
        else:
            print(f"script: {args.script.name}: {report['steps']} steps, "
                  f"{report['writes']} writes, "
                  f"{len(report['entries'])} entries, "
                  f"plan sha256 {report['plan_sha256']}")
        return 0
    print(plan, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
