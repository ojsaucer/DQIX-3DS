#!/usr/bin/env python3
"""First-divergence comparison between the native runtime and the oracle.

Both ends are driven to the same *hardware event* count and then compared:
the event counters themselves, the guest memory regions asked for and the
two engine framebuffers. The first differing byte is reported with its
offset (and address, when a region base is known), so a divergence names
where to bisect, not just that one exists.

Exit codes: 0 equal, 1 divergent, 2 refused or unreachable. Nothing here
is hardware evidence: the backend is melonDS (GPL-3.0, separate process)
or, for host tests only, the fake synthetic backend.

Both ends identify themselves first (`identity`: backend kind + build
fingerprint). If both are the **same real binary**, the run is refused by
name (`identity-not-a-differential`): two runs of one emulator agreeing
is identity, not a differential. A run that involves the `fake` backend
is printed as a synthetic fixture, never as a differential verdict.

    python tools/m2/oracle_compare.py --native-port 19842 \\
        --oracle-port 19843 \\
        --region mainram:0x02000000:0x1000 --framebuffer a

(no --event means the seeded target, vblank9:60000.)

    python tools/m2/oracle_compare.py --selfcheck \\
        --native-port 19842 --oracle-port 19843 --event vblank9:100
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from oracle_protocol import (  # noqa: E402
    EVENTS,
    OracleClient,
    OracleError,
    describe_divergence,
    first_divergence,
    parse_event,
)

# The seeded comparison target: the first event count where every counter
# the oracle reports has settled into its steady behaviour, so a future
# native-vs-oracle run has a defined, reproducible stopping point. The
# oracle's own counts there are in docs/architecture/M2_ORACLE.md; they
# are reference counts, not a differential result.
SEEDED_EVENT = "vblank9:60000"


def _parse_region(spec: str) -> tuple[str, int, int]:
    parts = spec.split(":")
    if len(parts) != 3:
        raise OracleError(f"region {spec!r} is REGION:BASE:LENGTH")
    name, base, length = parts
    try:
        base_value = int(base, 0)
        length_value = int(length, 0)
    except ValueError as exc:
        raise OracleError(f"region {spec!r} needs numbers") from exc
    if not name or length_value <= 0:
        raise OracleError(f"region {spec!r} is empty")
    return name, base_value, length_value


def _identity(client: OracleClient) -> tuple[str, str]:
    reply = client.cmd("identity")
    backend = reply.get("backend")
    build = reply.get("build")
    if (not isinstance(backend, str) or not isinstance(build, str)
            or not backend or not build):
        raise OracleError("identity reply is not a backend/build pair")
    return backend, build


def _event_counts(client: OracleClient) -> dict:
    reply = client.cmd("event_counts")
    counts = reply.get("counts")
    if not isinstance(counts, dict):
        raise OracleError("event_counts reply has no counts")
    return counts


def _read(client: OracleClient, region: str, base: int, length: int) -> bytes:
    reply = client.cmd("read_mem", region=region, addr=base, length=length)
    try:
        return bytes.fromhex(reply["bytes"])
    except (KeyError, ValueError) as exc:
        raise OracleError("read_mem reply is not hex") from exc


def _frame(client: OracleClient, engine: str) -> bytes:
    reply = client.cmd("framebuffer", engine=engine)
    try:
        return bytes.fromhex(reply["bytes"])
    except (KeyError, ValueError) as exc:
        raise OracleError("framebuffer reply is not hex") from exc


def compare(args) -> int:
    event, count = parse_event(args.event)
    regions = [_parse_region(spec) for spec in args.region]
    engines = list(args.framebuffer or ())

    with OracleClient(port=args.native_port) as native, \
            OracleClient(port=args.oracle_port) as oracle:
        native_id = _identity(native)
        oracle_id = _identity(oracle)
        synthetic = "fake" in (native_id[0], oracle_id[0])
        print(f"provenance: native={native_id[0]}/{native_id[1][:12]} "
              f"oracle={oracle_id[0]}/{oracle_id[1][:12]}")
        if native_id == oracle_id and not synthetic:
            raise OracleError(
                "identity-not-a-differential (both ends are "
                f"{native_id[0]}/{native_id[1][:12]})")

        for client in (native, oracle):
            client.cmd("reset")
            reached = client.cmd("run_to_event", event=event, count=count)
            if not reached.get("reached"):
                raise OracleError(
                    f"neither end reached {event}:{count}"
                    + (" (terminal state)" if reached.get("terminal") else ""))

        native_counts = _event_counts(native)
        oracle_counts = _event_counts(oracle)
        problems = []
        skipped = []
        compared_events = 0
        for name in EVENTS:
            left = native_counts.get(name)
            right = oracle_counts.get(name)
            if left is None or right is None:
                # An end that cannot report a counter is not compared as
                # zero: the field is skipped and named, never hidden.
                if left is None and right is None:
                    skipped.append(name)
                else:
                    problems.append(
                        f"events {name}: native {left} oracle {right}"
                        " (one end does not report it)")
                continue
            compared_events += 1
            if left != right:
                problems.append(
                    f"events {name}: native {left} oracle {right}")

        native_bytes = {}
        oracle_bytes = {}
        for name, base, length in regions:
            native_bytes[(name, base, length)] = _read(native, name, base,
                                                      length)
            oracle_bytes[(name, base, length)] = _read(oracle, name, base,
                                                      length)
        for engine in engines:
            native_bytes[("engine", engine, 0)] = _frame(native, engine)
            oracle_bytes[("engine", engine, 0)] = _frame(oracle, engine)

        if args.selfcheck:
            # Negative control: perturb one copy and prove the comparator
            # notices, so an "equal" result is never vacuous.
            probe = dict(native_bytes)
            key = next(iter(probe)) if probe else None
            if key is None:
                raise OracleError("--selfcheck needs a region or framebuffer")
            mutated = bytearray(probe[key])
            mutated[0] ^= 0xFF
            probe[key] = bytes(mutated)
            delta = first_divergence(probe[key], oracle_bytes[key])
            if delta is None:
                raise OracleError("selfcheck failed: a perturbed copy "
                                  "compared equal")
            print(f"selfcheck: perturbed {key[0]} detected=YES "
                  f"({describe_divergence(*delta, base=key[1] if key[1] else None)})")

        for key in native_bytes:
            left = native_bytes[key]
            right = oracle_bytes[key]
            delta = first_divergence(left, right)
            if delta is None:
                continue
            name, base, _length = key
            label = (f"engine {name}" if name == "engine"
                     else f"{name} at {base:#x}")
            problems.append(
                f"{label}: {describe_divergence(*delta, base=base)}")

        if problems:
            for problem in problems:
                print(f"diverged: {problem}", file=sys.stderr)
            print(f"verdict: divergent ({len(problems)} field(s))", file=sys.stderr)
            return 1

        if skipped:
            print("skipped: " + ", ".join(skipped)
                  + " (not reported by both ends)")
        compared = compared_events + len(native_bytes)
        note = " (synthetic fixture, not a differential)" if synthetic else ""
        print(f"verdict: equal ({compared} fields, event {event}:{count}){note}")
        return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--native-port", type=int, default=19842)
    parser.add_argument("--oracle-port", type=int, default=19843)
    parser.add_argument("--event", default=SEEDED_EVENT,
                        help="EVENT:COUNT, default the seeded target")
    parser.add_argument("--region", action="append", default=[],
                        help="REGION:BASE:LENGTH, repeatable")
    parser.add_argument("--framebuffer", action="append", default=[],
                        choices=("a", "b"), help="engine to compare")
    parser.add_argument("--selfcheck", action="store_true",
                        help="also prove a perturbed copy is detected")
    args = parser.parse_args(argv)
    try:
        return compare(args)
    except (OracleError, OSError) as exc:
        print(f"refused: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
