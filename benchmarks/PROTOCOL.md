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

`build_id` is the **git short hash of the tree the binary was linked from**,
with `-dirty` appended when tracked files differ from that commit, and `local`
only for a tree with no git repository at all. It is never a hand-maintained
label: the Makefile derives it at link time and `scripts/build_cia.sh` derives
the same string for `update.json` (CTR-176). The app says it out loud as well —
`DQIX-3DS <version> (<build_id>)` on the console at boot, and
`dqix3ds build <build_id> (<version>)` as the first line of the sprite view —
so a screenshot of the screen names the binary even when no report was written.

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

### Optional `smoke` object (M2)

A build made with `make SMOKE_BANK=<gen>` adds one `smoke` object; a normal
build omits the key entirely, so an M1 document is unchanged and still schema
1. It records one recompiled ARM9 function run with a synthetic fixture, no
ROM access:

```json
"smoke": {
  "state": "returned", "entry": 34134504, "budget": 200000, "insns": 46,
  "dispatches": 1, "pushes": 1, "returns": 1, "misses": 0,
  "fault": 5, "fault_pc": 4294901760, "fault_addr": 0,
  "r0": 48, "r1": 3, "r2": 3, "r3": 0, "r13": 36699904, "r14": 48,
  "r15": 4294901760, "cpsr": 536871123, "mem_hash": 2998209236
}
```

- `state` is `returned` when the generated function returned through the
  startup's non-RAM caller marker, `budget` when the instruction budget stopped
  it, `not-built` when the build linked no bank, and `fault-*` (with `fault`,
  `fault_pc`, `fault_addr`) when the bridge recorded a bus, dispatch, stack or
  unimplemented fault. A fault is reported, never hidden.
- `mem_hash` is FNV-1a over every 16th 32-bit word of the 4 MiB window. The
  host twin (`scripts/check_m2_smoke.sh`) must print the same digest; a
  mismatch is the finding, not a passing run.
- These values are a smoke test, not a performance measurement. Nothing in
  this object may be quoted as a frame time or throughput figure.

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
