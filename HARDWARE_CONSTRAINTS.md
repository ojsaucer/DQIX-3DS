# Hardware constraints

Facts here are tied to a source. Anything not tied to a source is marked
**assumption** and must be measured before a performance claim depends on it.

## CPU / memory

| Fact | Value | Source |
|---|---|---|
| Old 3DS CPU | ARM11 MPCore, 268 MHz, ARMv6K + VFPv2 | 3dbrew Hardware (to re-verify against primary docs) |
| New 3DS CPU mode | supported high-speed mode with L2 cache | libctru `osSetSpeedupEnable` |
| Old 3DS physical FCRAM | 128 MiB | 3dbrew Memory layout |
| New 3DS physical FCRAM | 256 MiB | 3dbrew Memory layout |
| Application region | model/launch dependent; query at runtime | `osGetMemRegionSize(MEMREGION_APPLICATION)` |
| Retail default app memory (Old) | 64 MiB — **not enough for the game** | sm64ds-3ds CIA notes, to confirm with our probe |
| CIA memory modes used by precedent | Old 96 MiB / New 124 MiB | sm64ds-3ds `cia/*.rsf` |
| VRAM | 6 MiB | libctru `OS_VRAM_SIZE` |
| Linear heap | runtime dependent | `linearSpaceFree()` |

**Assumptions to measure:** how much application memory a `.3dsx` from the
Homebrew Launcher receives on each model; whether the high-speed mode is
granted; how many cores are usable; the actual system-tick frequency.

## Clock measurement

`svcGetSystemTick` is the monotonic source. Its frequency follows the CPU clock
mode, so the first probe measures ticks/ms by sleeping 50 ms and dividing. The
result is reported; `cpu_mhz_estimate = ticks_per_ms / 1000` is labelled an
estimate. A speedup request is considered effective only if the measured tick
rate rises by more than 50% — a request that silently fails must be visible.

A hard-coded tick frequency would mis-measure every benchmark on one of the
two tiers, so the frequency is measured before any timing result is trusted.

## Display

| Fact | Value | Source |
|---|---|---|
| Top logical | 400x240 (5:3) | libctru gfx.h |
| Bottom logical | 320x240 (4:3) | libctru gfx.h |
| Framebuffer storage | portrait, 240 px wide | libctru gfx.h, source/gfx.c |
| Scan-out rotation | 90° counter-clockwise | libctru gfx.h |
| Framebuffer formats | RGBA8, BGR8, RGB565 | gspgpu.h |
| Top 3D | optional; 2DS has no stereo | platform constraint |

Mapping used by this project: landscape `(x,y)` → portrait index
`x*240 + (239-y)`. Unit-tested as a bijection for both screen sizes. **Hardware
orientation is not yet verified** (CTR-013).

Aspect policy: DS image 256x192 (4:3) maps exactly onto 320x240 (4:3) for the
bottom screen. Top-screen 256x192 onto 400x240 (5:3) must not stretch: M2
pillarboxes to 320x240; revealing extra width is a later, culling-verified
option.

## GPU

PICA200: programmable vertex/geometry stage, fixed-function fragment stage
(TEV combiners, texture units, depth/stencil/alpha tests, fog, lighting LUTs,
blending). **No** programmable fragment or compute pipeline, no SSBOs, no
arbitrary GLSL fragment port, no bindless textures. 6 MiB VRAM is shared with
render targets and textures.

## Audio

NDSP, PCM8/16/ADPCM, 24 channels available through libctru, DSP firmware file
required (`sdmc:/3ds/dspfirm.cdc`, owner-dumped). Missing firmware must degrade
to "audio unavailable", never crash.

## Build/ABI

- ARMv6K, VFPv2, hard-float AAPCS (`-mfloat-abi=hard -mtp=soft`).
- No NEON, no Thumb-2, no ARMv7 divide instructions. `scripts/check_arm.sh`
  rejects them.
- `uint32_t` is `unsigned long` in newlib; all `printf`/`snprintf` arguments
  are cast to `unsigned`.
