# Performance

## Targets (from the owner handoff)

| Metric | Old hardware | New hardware |
|---|---|---|
| Primary mono presentation | sustained 30 FPS | sustained 60 FPS |
| Frame budget | 33.33 ms | 16.67 ms |
| On-time presentations | >= 99% over steady-state runs | >= 99% |
| Memory headroom | >= 15% of measured usable budget | >= 20% |
| Fallback | validated original-rate profile, misses reported | stable 30 FPS, timing unchanged |

No number in this file is a result. Results require tier-3/4 evidence and are
recorded per build, model, clock mode, launch type and workload.

## Measurement rules

- Report p50/p95/p99 and max, never only an average or a best run.
- Distinguish simulation steps, unique render frames, presented frames and
  missed deadlines. Repeated frames are never counted as unique work.
- Instrumentation overhead is measured and reported.
- Emulator timings never satisfy a gate.
- Simulation cadence is measured from game behaviour (CTR-014), not inferred
  from a 30/60 FPS presentation target.

## What the M1 benchmark measures

A synthetic 600-frame presentation loop paced by VBlank:

- elapsed ticks between frame starts, converted to microseconds;
- fixed-step 60 Hz simulation steps and dropped steps from stalls;
- on-time ratio against a 16.667 ms budget;
- audio underruns;
- device fields (model, memory, measured tick rate, speedup effectiveness).

It measures **the platform loop**, not DQIX. A "pass" means the presentation
path and pacing are stable in isolation; it says nothing about game frame cost.

Current status: unrun on hardware. The report format is verified on host.

## M1 artifact size (not a performance result)

| Artifact | Size |
|---|---|
| `dist/dqix3ds.3dsx` | 169,176 B |
| linked ELF | 1,211,904 B |
| `.text` / `.data` / `.bss` | 145,988 / 7,600 / 708,776 B |

These are image sizes, not timings. They say nothing about frame cost or
throughput; see the measurement rules above. The first real numbers will come
from `dqix3ds-report.json` on a console (OA-002).

## Budget bookkeeping (to be filled after profiling)

| Subsystem | Budget | Measured | Notes |
|---|---|---|---|
| CPU simulation | TBD | — | after CTR-016/CTR-020 |
| Renderer submit | TBD | — | after M3 |
| Audio | TBD | — | 1024-frame buffers at 32728 Hz = ~31 ms per buffer |
| Asset streaming | TBD | — | SD latency dominates; chunked |
| Command buffer | TBD | — | PICA capacity checked in M3 |

Placeholders are explicit: no invented numbers.
