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

## Baseline cadence (owner report, 2026-12-03) — assumption, not a result

The original presentation is capped at 30 fps (33.33 ms per frame). The owner
reports that four party members on screen in the overworld can drop the
original into the 20s (about 50 ms). That is the original's own behaviour, so
the port targets the same cap rather than a 60 fps baseline.

| Scene | Budget | Status |
|---|---|---|
| Overworld, 1-3 party members | 33.33 ms (30 fps cap) | target |
| Overworld, 4 party members | ~50 ms accepted floor (~20 fps) | target; matches the owner's report |
| Any scene | a frame faster than the 30 fps cap is not required | — |

The owner cannot record the original and accepted these numbers as the
baseline on 2026-12-03 (OA-008), so this is an owner-accepted **assumption**
that defines "no slower than the original" for our gates. It is not a
measurement: CTR-014 is accepted as an assumption, the synthetic M1 loop keeps
its measured VBlank budget, and nothing in `src/` may hard-code a cadence from
this table.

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

Current status: the New 3DS XL gate passed (build `e3626a3`, third result
below); Old 3DS/2DS and the `.3dsx` launch path are untested. The report format
is verified on host. Only the platform loop is measured, not DQIX.

## M1 artifact size (not a performance result)

| Artifact | Size |
|---|---|
| `dist/dqix3ds.3dsx` | 169,472 B (build `e3626a3`) |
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
work-rate measurement for the speedup check.

## Second hardware result (2026-12-02) — pacing fixed, gate definition wrong

New 3DS XL, build `de3b9c3`, 600 frames:

| Metric | Value |
|---|---|
| p50 / p95 / p99 | 16.750 / 16.750 / 16.750 ms |
| min / max | 2.908 / 16.732 ms |
| mean | 16.683 ms |
| missed | 598 / 600 (0.16% on time) |
| speedup | measured on, 804 MHz nominal |
| audio underruns | 0 |

The frame body now fits one refresh: every sample sits at 16.7 ms, i.e. one
VBlank at 59.83 Hz. The **pacing fix worked**, and the work-rate check confirms
the 804 MHz mode applied.

The run still reports `fail`, but the cause is the gate, not the frame: the
budget was 16667 us while the panel interval is 16.715 ms (16.750 us bucket),
so every correctly paced frame was counted late by ~80 us. The budget is now
the measured VBlank interval (rounded to the report bucket), doubled for the
Old/2DS 30 Hz target. **A rerun is required before claiming a pass.** The
remaining `min` outlier (2.9 ms) is a pending-VBlank event, not a fast frame;
percentiles are unaffected.

## Third hardware result (2026-12-02) — PASS

New 3DS XL, build `e3626a3`, 600 frames, budget 16750 us:

| Metric | Value |
|---|---|
| p50 / p95 / p99 | 16.750 / 16.750 / 16.750 ms |
| min / max | 16.669 / 16.718 ms |
| mean | 16.707 ms |
| missed | 0 / 600 |
| on-time | 100.00% |
| sim steps / dropped | 600 / 0 |
| speedup | measured on, 804 MHz nominal |
| audio underruns | 0 |

The M1 presentation gate **passes on New 3DS XL**. The raw maximum (16.718 ms)
is below the 16.750 ms budget; p50 equals the budget only because the report
uses the conservative bucket edge. Old 3DS/2DS are still untested, so M1 is
complete for the New tier only.

## Re-sent packet (2026-12-04) — reproducibility, not a new measurement

The packet the owner returned on 2026-12-04 is the 2026-12-02 run: same
`build_id` (`5fc3bf5-dirty`), same 600/600 frames, same p50/p95/p99
(16.750 ms), min 16.685, max 16.731, mean 16.707, 0 missed, 100.00% on
time, and the same `smoke.mem_hash` (2998209236) and `fault_pc`
(4294901760). It is recorded as evidence that the report reproduces across
sends, not as another sample: no budget, gate or row above changes.

## Budget bookkeeping (to be filled after profiling)

| Subsystem | Budget | Measured | Notes |
|---|---|---|---|
| CPU simulation | TBD | — | after CTR-016/CTR-020 |
| Renderer submit | TBD | — | after M3 |
| Audio | TBD | — | 1024-frame buffers at 32728 Hz = ~31 ms per buffer |
| Asset streaming | TBD | — | SD latency dominates; chunked |
| Command buffer | TBD | — | PICA capacity checked in M3 |

Placeholders are explicit: no invented numbers.
