# Benchmark protocol

## Principles

1. Scripted, no manual timing.
2. Same build, same workload, same save/state when comparing.
3. At least three warm runs; report median and spread; never the best run.
4. Separate cold load, steady state and explicit loading transitions.
5. Record device, model, launch type, memory mode, clock mode, stereo, build
   ID, test ID and workload.
6. Any test that cannot run is reported as blocked, never silently skipped.

## Report

Written by the console to `sdmc:/3ds/dqix3ds/dqix3ds-report.json`; the previous
run is preserved as `dqix3ds-report.prev.json`. The file contains no ROM,
save, credential or identifying data.

```json
{
  "schema": 1,
  "tool": "dqix3ds",
  "version": "0.1.0-m1",
  "build_id": "<git short hash>",
  "test_id": "m1-presentation",
  "workload": "synthetic-4:3-pattern-600f",
  "result": "pass | fail | incomplete",
  "frame": {
    "frames": 600,
    "sim_steps": 600,
    "dropped_steps": 0,
    "budget_us": 16667,
    "p50_us": 16750,
    "p95_us": 16750,
    "p99_us": 16750,
    "min_us": 16600,
    "max_us": 16800,
    "mean_us": 16700,
    "missed": 0,
    "on_time_bp": 10000
  },
  "device": {
    "model": "new3ds_xl",
    "launch": "3dsx",
    "new3ds": true,
    "stereo": false,
    "speedup_requested": true,
    "speedup_enabled": true,
    "app_mem_kb": 126976,
    "app_mem_free_kb": 120000,
    "linear_free_kb": 20000,
    "ticks_per_ms": 268164,
    "cpu_mhz_nominal": 804,
    "display_mode": "top-console/bottom-rgb565"
  },
  "audio": { "available": true, "channels": 1, "underruns": 0, "sample_rate": 32728 },
  "memory": { "arena_capacity": 0, "arena_high_water": 0, "asset_entries": 0 },
  "events": { "boot": 1, "env_probed": 1, "display_ready": 1 }
}
```

Percentiles come from a 0.25 ms histogram and are reported as the bucket's
upper edge: a conservative deadline that never understates a frame time.
`budget_us` is derived from the measured VBlank interval, rounded up to the
250 us histogram bucket: about 16750 us on New models and 33500 us on
Old/2DS (30 Hz target). It is measured, not 1000/60, because the panel
refreshes at 59.83 Hz; a 16.667 ms budget marks every correctly VBlank-locked
frame as late. The pass threshold is 99% on time either way.

### Device fields that are easy to misread

- `ticks_per_ms` is the system tick rate. It is ~268.1 MHz in **both** clock
  modes; on hardware it read 268164 before and after the speedup request, so
  it does not indicate CPU clock. It is measured, not hard-coded, because a
  wrong value would corrupt every microsecond figure.
- `speedup_enabled` is measured by timing a fixed integer workload before and
  after `osSetSpeedupEnable(true)`: a >= 1.5x work-rate gain sets it. The API
  returns `void`, so this inference is the only local evidence.
- `cpu_mhz_nominal` is 804 only when that check passed, otherwise 268. It is a
  nominal mode label, not a measurement.
- `app_mem_free_kb` and `linear_free_kb` can be 0 on a CIA because the OS
  reports the whole application region as assigned to the process. They are
  informational, never used as a gate.

`result` for the M1 synthetic run:
- `incomplete` if aborted before 600 frames or the loop exits (HOME/lid);
- `fail` if 600 frames completed but the on-time ratio is below 99%;
- `pass` otherwise.

## Required scenes (M2+)

Boot/title/new game; village traversal; crowded town + equipment; outdoor
traversal with camera rotation; map/door transitions cold and warm;
menu/inventory/skill allocation with touch; routine battle; effect-heavy boss;
grotto generation/traversal; equipment appearance stress; save/load/migration
including interrupted writes; music changes with simultaneous SFX; two/four
player local sessions; sleep/lid/HOME/resume/exit; missing/corrupt SD asset;
20-30 minutes sustained play.

Concrete saves and routes are chosen during M2 and recorded in TASKS.md.

## Owner packet

One batch per build:
1. copy `dqix3ds.3dsx` to `sdmc:/3ds/dqix3ds/`;
2. launch from the Homebrew Launcher once per model;
3. send `dqix3ds-report.json` and (optionally) one photo of both screens.

No manual timing, no debugging, no save files. Reports are text and safe to
share after checking they contain no personal data (they do not by design).
