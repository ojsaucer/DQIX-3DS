# Memory budget

Planning-only. This file separates **measured values** from **M2 caps and
targets**. Nothing in the target table is a measurement, and no cap is accepted
until a hardware report exercises the workload.

## Evidence basis

| Input | Value | Status / source |
|---|---:|---|
| New 3DS XL application region, CIA launch | **124 MB** | **Measured** in the M1 hardware report (`launch: "cia"`, New 3DS XL). Treat as 124 MiB for planning; use the exact reported byte value if it differs. |
| New 3DS XL clock | 804 MHz measured | **Measured** in the M1 pass (`e3626a3`); not a memory result. |
| Current-source `.text` | 146,292 B (0.14 MiB) | **Measured** from `arm-none-eabi-size dqix3ds.elf` (2026-12-02). |
| Current-source `.data` | 7,600 B (0.007 MiB) | **Measured** from the same ELF. |
| Current-source `.bss` | 862,384 B (0.82 MiB) | **Measured** from the same ELF/map. |
| Current-source `.rodata` | 7,376 B (0.007 MiB) | **Measured** from the map. |
| Current `.3dsx` | 169,488 B (0.16 MiB) | **Measured** build artifact; not resident memory by itself. |
| Current linear framebuffer/audio allocation | 1,083,392 B (1.03 MiB) | **Derived** from libctru `gfxInit` allocation formulas and the project’s RGB565 setup, not a hardware measurement. |
| `.3dsx` application region | unknown | **Not measured**; CTR-040. |
| Peak arena / guest / asset / VRAM usage | unknown | **Not measured**; no M2 workload yet. |
| Old 3DS application region | unknown | **Not measured**; Old/2DS hardware is deferred (ADR-009). The 96 MiB precedent is not a measurement. |

## VRAM is one 6 MiB pool, shared — a constraint, not a measurement

The console has **6 MiB of VRAM**, and textures, render targets and GPU
surfaces all compete for that same 6 MiB: a texture budget is **not additive**
with a render-target budget. (3dbrew `Hardware`, as restated in
`Alexispher/pocketport-anything` `docs/HARDWARE.md`, MIT, read 2026-12-06.)
The per-asset figures in this file are sizes, not VRAM allocations, and no
VRAM cap is accepted until a hardware report measures the workload. The
citro3d textures the presentation phase will use are a further constraint:
sides are typically power-of-two 8–1024 in RGBA8/RGB565/RGBA4/ETC1, so a
source PNG is not a GPU-ready texture and its VRAM cost must be derived from
the chosen format.

The current static footprint is therefore **1,016,276 B (0.97 MiB)** for
`.text + .data + .bss`, before any M2 guest state or asset cache. The `.3dsx`
file size is not added to resident memory.

## Current `.bss` breakdown

These are single-purpose statics in the M1 build, not per-frame duplicates:

| Allocation | Bytes | Note |
|---|---:|---|
| `s_asset_bytes` | 524,288 | 512 KiB asset window |
| `s_pattern` | 153,600 | 320x240 RGB565 test pattern |
| `s_bottom_pixels` | 153,600 | 320x240 RGB565 bottom surface |
| `s_report_json` | 8,192 | report buffer |
| other static/libctru BSS | 22,704 | libctru, runtime and small project statics |
| **total** | **862,384** | matches the linked `.bss` section |

The two 153,600-byte surfaces are CPU-side M1 fixtures. M2 may move them to the
GPU-visible path; the static cap below intentionally does not assume that
reclamation.

## M2 region caps

These are **targets**, chosen to fit the measured New-tier region with the
required headroom. They are not measured allocations. Caps are reservations:
a workload may use less, but crossing a cap is a memory-gate failure until the
budget is re-approved.

| Region | M2 cap | Basis | Current / measured status |
|---|---:|---|---|
| Static image + BSS | 2 MiB | current 0.97 MiB plus growth room | measured 0.97 MiB |
| Guest main RAM | 4 MiB | DS main RAM (4 MiB); explicit host array | hardware fact, not measured in app |
| Guest shared WRAM / ARM7 WRAM / MMIO/VRAM windows | 1 MiB | DS-side small regions plus modeled windows | not measured |
| Recompiled ARM9/ARM7 code + dispatch | 12 MiB | CTR-016 is 0.22 MiB for 27 functions; full game unknown | current bank measured, full target not |
| Asset cache / SD streaming | 24 MiB | bounded cache; no full-ROM preload; M6 measurement pending | not measured |
| GPU-visible / linear staging | 8 MiB | framebuffers, texture staging, command/vertex buffers | 1.03 MiB derived current |
| Audio buffers / mixer | 1 MiB | current NDSP buffers are 8 KiB; SDAT/mixer growth room | 8 KiB derived current |
| Runtime arenas (scene/frame/diagnostics) | 8 MiB | bounded scene/frame arenas with high-water telemetry | not measured |
| Stack + OS/libctru reserve | 12 MiB | main thread stack, libctru, OS overhead, fragmentation reserve | not measured |
| **Total application-region cap** | **72 MiB** | sum of the rows above | **not a measurement** |
| VRAM (separate physical budget) | 6 MiB | PICA200/OS VRAM; shared by render targets and textures | not measured |

The 72 MiB cap is a deliberate **soft ceiling**. It leaves:

- **New 3DS XL, 124 MiB measured:** 52 MiB headroom (41.9% of the region), above
  the required 20%.
- **Old 3DS, 96 MiB precedent (not measured):** 24 MiB headroom (25%), above
  the required 15% **only if** that mode is actually 96 MiB. This is a planning
  check, not an Old-tier result.

The 6 MiB VRAM budget is separate from the application-region sum. VRAM
allocations must fit inside it and are rejected independently.

## Headroom rules

| Tier | Required headroom | M2 hard ceiling against measured region | Planned 72 MiB |
|---|---:|---:|---|
| New 3DS | >= 20% | 99.2 MiB (80% of 124 MiB) | 52 MiB free (41.9%) |
| Old 3DS | >= 15% | 81.6 MiB (85% of 96 MiB precedent) | 24 MiB free (25%), **unverified** |

Rules:

1. Use the **exact** `osGetMemRegionSize(MEMREGION_APPLICATION)` value from the
   launch under test. Do not substitute 124 MiB for a `.3dsx` run or an Old run.
2. Measure peak committed/used bytes, not just static sections or a single
   post-frame snapshot. A peak above a region cap is a failure.
3. Keep at least 20% of the measured New-tier region and 15% of the measured
   Old-tier region free after all caps and runtime overhead.
4. A new subsystem must fit its cap or the budget must be revised with measured
   evidence; do not borrow from stack/OS reserve silently.
5. No unbounded cache, full-ROM preload, duplicate decoded/GPU copy, or
   per-frame allocation without an arena rewind.
6. Evict from the asset/GPU caches only after the consumer (CPU/GPU/DSP) has
   completed; eviction bookkeeping is part of the memory result.
7. A failed allocation is a visible diagnostic and a failed gate, never a
   silent NULL dereference or a hidden fallback.

## Measured M2 probe (host, 2026-12-04)

`tools/m2/budget_probe.c` + `scripts/check_m2_budget.sh` drive the real host
runtime through labelled phases; two runs are byte-identical (digest
`0xA1157F2A`). These are **host counts and models**, not 3DS measurements
and not the game's workload:

| Phase | Kind | Result |
|---|---|---|
| declared | compiled sizes | guest window 4,194,304; CPU 180; palette/OAM 1,024 each; `dq_bus` 344; `dq_ds_io` 16; `dq_ds_vram` 2,064; `dq_runtime` 65,632 |
| guest | bus-counted | 4,096 B written (one word per 4 KiB page), 1,026 reads, high-water 4,194,304 (the declared window), 0 faults |
| mmio | bus-counted | 6 B, 2 reads, 2 writes; the VCOUNT write is ignored and IME reads back 1 |
| vram | bus-counted | 2,048 B, 256 palette + 256 OAM word writes, 256 palette reads |
| bounds | bus-counted | one read at `0x03000000` faults (deliberate), 0 B |
| asset | model | cap 25,165,824; high-water 19,922,944 over 6 host heap chunks |
| arena | model | cap 8,388,608; high-water 6,291,456 over 4 host heap chunks |

Still unknown: GPU staging (no PICA path exists yet), audio growth, the real
game workload's high-water and the Old/2DS region. The M2 entry condition
"measured, not estimated" is therefore **partly** met: declared and
bus-counted usage is measured, the asset/arena figures are models, and no
game workload has run.

## Measurements required before M2 acceptance

1. **`.3dsx` launch region** (CTR-040): exact application bytes on New 3DS XL;
   repeat on Old if hardware becomes available.
2. **Guest/system peak:** guest main RAM, shared/ARM7 WRAM, VRAM windows,
   recompiled code and overlays resident at once. The host probe counts guest
   window traffic only (4,096 B written, high-water = the declared window).
3. **Arena high-water:** scene/frame arenas, report buffer, diagnostics ring and
   any transient upload buffers. The M1 report’s zero arena fields are a gap,
   not a zero measurement. The host probe models 6,291,456 B of the 8,388,608
   cap with 4 heap chunks — a model, not the game.
4. **Asset cache peak:** bytes resident, evictions, SD read latency and the
   largest single package entry. The host probe models 19,922,944 B of the
   25,165,824 cap with 6 heap chunks; the M6 cache does not exist yet.
5. **GPU/linear peak:** framebuffer allocation, texture/render-target staging,
   command/vertex buffers and `linearSpaceFree()` behavior. Current 1.03 MiB is
   derived, not measured under load.
6. **VRAM peak:** textures plus render targets against the separate 6 MiB
   budget. The host probe counts 2,048 B of palette/OAM traffic only.
7. **Stack/OS high-water:** main-thread stack guard/high-water and libctru/OS
   overhead for the actual M2 workload.
8. **Old-tier region and headroom:** only when Old hardware is available; do
   not infer it from the 96 MiB precedent.

Each hardware packet must report model, launch type (`cia`/`.3dsx`), memory
mode/application region, clock mode, build ID, workload and the memory fields
above. Emulator measurements do not satisfy these gates.

## Rejection criteria

Reject the M2 memory gate if any of the following is true:

- The measured application region is below the value used for the budget, or
  the exact region size was not recorded.
- Peak application-region use exceeds a region cap, or leaves less than 20%
  headroom on New / 15% on a measured Old region.
- The guest/asset/GPU/audio totals cannot be reconstructed from counters; a
  missing counter makes the usage unverified.
- The `.3dsx` mode is substituted with the CIA measurement (or vice versa).
- VRAM use exceeds 6 MiB, linear allocation fails, or a GPU-visible buffer is
  used before its upload/cache operation completes.
- The asset cache grows without a bound or evicts data still in use.
- A stack overflow, allocation failure, OOM, or silent fallback occurs during
  the workload.
- An Old-tier claim is made from the 96 MiB precedent without measuring an Old
  device.

## Instrumentation already available

`dq_arena_*` high-water and failure counters, the report’s `memory` block,
application region size, audio status/underruns and the M1 frame telemetry.
The M1 benchmark currently writes zero for arena fields because it has no
arena; M2 must replace those zeros with real capacity/high-water/failure data
before this budget can be accepted.

## Open planning questions

- What is the exact `.3dsx` application region on New 3DS XL?
- How large is the largest co-resident overlay/code set after full ARM9
  recompilation?
- What asset working set is needed for the first town, and how much can be
  streamed instead of cached?
- Does the GPU-visible/linear allocation grow with texture uploads or remain
  bounded by the 8 MiB cap?
- What is the Old-tier application region and headroom if Old hardware becomes
  available?
- Should the M1 CPU-side pattern/bottom surfaces be removed or reused when the
  M2 renderer takes over, recovering up to 0.3 MiB of static BSS?
