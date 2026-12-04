# HLE contracts

Status: **register only** — no high-level emulation is implemented yet.

Rule: a DS service is replaced only after its contract is established from
evidence (headers where public, decompilation, trace, or differential test).
A function is never replaced because its name looks like something.

## Contract template

For each replaced service record:

```
Service / command:
Guest entry point(s) and calling convention:
Inputs, outputs, register/memory side effects:
Error paths and error codes:
Timing/visibility contract (when results become observable):
Evidence (trace, decomp path, differential test):
Fallback while unverified:
Status: implemented-unverified | verified-emulator | verified-hardware
```

## Candidate register

| Area | Candidate HLE | What must be proven first | Status |
|---|---|---|---|
| Scheduling | idle-loop detection, next-event timer | exact IRQ ordering and observable timing | queued |
| Timers | ARM9/ARM7 timer reload/overflow | divider behaviour and read-back | queued |
| IPC | FIFO command pairs actually used | command IDs, payload layout, error codes | queued |
| DMA | card/VRAM/main-RAM copies | completion visibility, channel priorities | queued |
| Card/FS | NitroFS reads, overlay loads | FAT/FNT semantics, read timing, error paths | queued |
| Touch | panel inset → DS coordinates | calibration values from firmware settings | **implemented-unverified**: raw (005,005)-(314,234) read by 3DSident (2026-12-04), host-tested, on-device crosshair check pending (CTR-061) |
| RTC | clock/date reads | timezone offsets, save timestamp use | queued |
| Power | lid/backlight events | APT mapping and pause expectations | queued |
| Sound | ARM7 sound commands, SDAT | sequence timing, channel priority | queued |
| Wi-Fi | WFC/DWC used by DQVC and multiplayer | protocol, offline substitution | queued |

## Non-negotiables

- Keep the original ARM7 runtime as the oracle until every used command and
  error path has a test.
- Preserve interrupt ordering, queue backpressure and DMA visibility at
  gameplay-observable boundaries.
- No "unsupported command succeeded" catch-all: unknown commands must report
  a diagnostic and fail predictably.
- Multiplayer audio/IPC paths get their own tests before LAN claims.

## Instrumentation

Each HLE entry counts calls and time-to-return in the diag ring; benchmark
reports include the counters so CPU savings are measured, not assumed.
