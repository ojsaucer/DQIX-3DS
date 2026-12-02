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
throughput; see the measurement rules above.

## First hardware result (2026-12-02) — FAIL, and why

New 3DS XL, launch type `cia`, build `b78f805`, 600 frames:

| Metric | Value | Target |
|---|---|---|
| p50 / p95 / p99 | 33.50 / 33.50 / 33.50 ms | 16.667 ms (New) |
| min / max | 23.69 / 33.45 ms | — |
| missed | 599 / 600 | 0 |
| on-time | 0.00% | >= 99% |
| sim steps | 1200 (2 per frame) | 600 |
| dropped steps | 0 | 0 |
| audio underruns | 0 | 0 |

Diagnosis, from the code and the numbers:

1. A 33.4 ms median is two VBlanks. The frame body was overrunning 16.7 ms, so
   every `gspWaitForVBlank()` landed one VBlank late. The body did a 64-bit
   multiply and divide **per pixel** in the framebuffer blit (76,800 pixels),
   plus regenerated the whole test pattern every frame.
2. `speedup_enabled` was false because it compared tick rates. The tick rate
   is fixed at ~268.1 MHz in both clock modes (268164 measured), so no tick
   comparison can ever detect 804 MHz. The field, and the "268 MHz" display,
   were wrong even if the speedup had applied.
3. `app_mem_free_kb` and `linear_free_kb` read 0 because the OS reports the
   application region as assigned to the process; they are not usable metrics.

Fixes applied (source): tiled 16.16 nearest-neighbour blit with no division in
the pixel loop, a prebuilt static pattern with only the bar/crosshair redrawn,
a cache flush of only the written framebuffer, a per-model budget, and a
work-rate measurement for the speedup check. **The fixed build has not been
re-measured on hardware yet; this failure stays on the record until it is.**

## Budget bookkeeping (to be filled after profiling)

| Subsystem | Budget | Measured | Notes |
|---|---|---|---|
| CPU simulation | TBD | — | after CTR-016/CTR-020 |
| Renderer submit | TBD | — | after M3 |
| Audio | TBD | — | 1024-frame buffers at 32728 Hz = ~31 ms per buffer |
| Asset streaming | TBD | — | SD latency dominates; chunked |
| Command buffer | TBD | — | PICA capacity checked in M3 |

Placeholders are explicit: no invented numbers.
