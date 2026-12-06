# First-town differential gate (scaffolding)

Status: `verified-host` (CTR-090). The gate validates documents only; nothing
here is a hardware or gameplay result, and it never prints PASS.

The harness is `scripts/check_m2_gate.sh`. It is a Python program in a shell
heredoc, so it adds no C unit and no dependency, and it never needs the game,
a ROM or an emulator.

    bash scripts/check_m2_gate.sh --trace TRACE --report REPORT

## Verdicts

| Verdict | Exit | Meaning |
|---|---|---|
| `consistent` | 0 | every compared field agrees **and** at least one CPU/memory/render digest was compared |
| `inconsistent` | 1 | a compared field differs; the first mismatch is named |
| `incomplete` | 3 | both documents are valid, but no digest could be compared |
| `refused` | 2 | a required field is missing or malformed; nothing else is evaluated |

## What is not evidence

A cross-compilation is **buildable**, not **launches**: a linked ELF or `.3dsx`
is a build result, never proof that the port runs. An emulator run or a desktop
screenshot is **never hardware evidence** either: launch type, memory mode and
clock mode must be recorded with a real device result. (`Alexispher/`
`pocketport-anything` `docs/VALIDATION.md`, MIT, read 2026-12-06, draws the same
line — L2 buildable, L3 launches, L6 hardware validated — cited as a
comparison, not as authority.)

A metadata agreement alone is never `consistent`. The current app report has no
state digests, so a real report yields `incomplete` until the report carries
them.

## Captured trace

Synthetic fixtures only; no game bytes.

```json
{
  "schema": 1,
  "kind": "dqix3ds-tracedump",
  "tool": "dqix3ds",
  "build_id": "m2-2026-12-05.1",
  "workload": "first-town",
  "device": {
    "model": "new3ds",
    "launch": "cia",
    "memory_mode": "124MB",
    "clock_mode": "804MHz",
    "display_mode": "dual-native"
  },
  "frames": 600,
  "digests": {"cpu": "<64 hex>", "memory": "<64 hex>", "render": "<64 hex>"}
}
```

`digests` is optional and each of its three values is optional; a digest that is
present must be exactly 64 hexadecimal characters.

## Report

The app's own `dqix3ds-report.json`. The gate reads `schema`, `tool`,
`build_id`, `workload`, `result`, `frame.frames`, and
`device.{model,launch,display_mode,new3ds,speedup_enabled}`. The app now
writes an optional `digests` object (CTR-091): `cpu` over the 45 CPU words
field by field as little-endian, `memory` over every 16th 32-bit word of the
guest RAM window, `render` over the presented 320×240 RGB565 bottom
surface, each exactly 64 lowercase hex. A digest is written only if it was
computed: the M1 build has no initialised guest CPU or RAM, so its report
carries only `render`, and a run aborted before the first present carries
none. The document is byte-identical when no digest is computed. An equal
digest is state equality, not correctness, and no verdict built on digests
is hardware evidence.

The clock mode is derived from the report's own fields: a New 3DS with
`speedup_enabled` is `804MHz`, everything else is `268MHz`. A missing
`new3ds` or `speedup_enabled` is a named refusal, never an assumption.

## Compared fields

`build_id`, `workload`, `frames`, `device.model`, `device.launch`,
`device.display_mode`, the derived clock mode, and every digest present in both
documents.

`memory_mode` is recorded by the trace but **not compared**: the report carries
`app_mem_kb`, not a mode name.

## Refusal names

- Trace: `trace-missing`, `trace-unreadable`, `trace-schema`, `trace-kind`,
  `trace-tool`, `trace-build-id`, `trace-workload`, `trace-device`,
  `trace-device-model`, `trace-device-launch`, `trace-memory-mode`,
  `trace-clock-mode`, `trace-frames`, `trace-digests`.
- Report: `report-missing`, `report-unreadable`, `report-schema`,
  `report-tool`, `report-build-id`, `report-workload`, `report-result`,
  `report-frames`, `report-device`, `report-device-model`,
  `report-device-launch`, `report-display-mode`, `report-clock-mode`.

## Limits

- This is scaffolding: a `consistent` verdict says the documents agree, not that
  the guest state matched the oracle.
- A trace is a document this harness validates; it is not yet produced by a
  capture tool, and no console capture path exists.
- Nothing here replaces hardware evidence, and no number from a verdict may be
  cited as a measurement.
