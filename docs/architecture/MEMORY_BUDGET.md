# Memory budget

CTR memory is model- and launch-dependent. Nothing here is assumed available:
the probe reports `osGetMemRegionSize(MEMREGION_APPLICATION)`,
`osGetMemRegionFree` and `linearSpaceFree()` at runtime, and every report
records them.

## Measured now (M1 build)

From `arm-none-eabi-size` on the ARMv6K objects (debug, `-O2 -g`):

| Section | Bytes | Note |
|---|---|---|
| `.text` | 21,854 | 12 core + 5 platform objects |
| `.data` | 4 | |
| `.bss` | 686,168 | see below |

`.bss` breakdown (the only large statics):

| Allocation | Bytes |
|---|---|
| asset package window (`s_asset_bytes`, 512 KiB) | 524,288 |
| bottom RGB565 surface (320x240x2) | 153,600 |
| report JSON buffer (8 KiB) | 8,192 |
| everything else | 88 |

These are single-purpose buffers; none is duplicated per frame.

## Linear heap (GPU/DSP-visible)

Computed from libctru `gfxInit` (`source/gfx.c`): the top screen reserves
`240 * bpp * 800` per buffer (2x height for stereo), the bottom
`240 * bpp * 320`, two buffers each.

| Allocation | Bytes |
|---|---|
| top framebuffers, RGB565 | 768,000 |
| bottom framebuffers, RGB565 | 307,200 |
| audio buffers (2 x 1024 frames x 2 ch x 2 B) | 8,192 |
| **total** | **1,083,392** (~1.03 MiB) |

Using RGB565 from initialisation instead of BGR8 saves ~525 KiB: `gfxInit`
only grows its framebuffers, so a later format change would not reclaim the
larger allocation.

## Planned guest memory (M2 — unverified)

| Region | Size | Source |
|---|---|---|
| DS main RAM | 4 MiB | DS hardware |
| Shared WRAM | 32 KiB | DS hardware |
| ARM7 WRAM | 64 KiB | DS hardware |
| VRAM (banked) | 656 KiB | DS hardware |
| Palette / OAM / MMIO windows | small, modeled | DS hardware |
| Recompiled code (ARM9 + ARM7 + overlays) | unknown until generated | CTR-016 |
| Asset cache / streaming window | budget after measurement | M6 |

Design intent: guest memory is explicit host arrays (not a huge sparse
reservation), so peak usage is visible and 32-bit address arithmetic is
straightforward. Total resident target before assets should stay well under
24 MiB, leaving room in the 96 MiB Old mode; this is a goal, not a result.

## Budget policy

| Tier | Headroom target |
|---|---|
| Old 3DS | >= 15% of measured usable application memory |
| New 3DS | >= 20% |

Rules:

- Every arena reports capacity, high water and failure count.
- A failed allocation is a visible diagnostic, never a silent NULL dereference.
- Scene/frame arenas are rewound, not freed piecemeal, to avoid fragmentation.
- No duplicate decoded + GPU copies; no full-ROM preload; no unbounded caches.
- Eviction waits for GPU/DSP completion.
- Texture and render-target choices are measured against VRAM, not guessed.

## Instrumentation already available

`dq_arena_*` high water, `linearSpaceFree`, application region size/free, audio
buffer count, and the report's `memory` block. The M1 benchmark writes zeros for
arena fields because it has no arena yet; that is an explicit gap, not a result.
