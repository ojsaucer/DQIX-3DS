# Hardware constraints

Facts here are tied to a source. Anything not tied to a source is marked
**assumption** and must be measured before a performance claim depends on it.

## CPU / memory

| Fact | Value | Source |
|---|---|---|
| CPU core family | ARM11 MPCore, one to four MP11 CPUs, ARMv6K, ARM + 16-bit Thumb, VFP11/VFPv2 | Arm DDI 0360F §1.1, §1.2, §1.6, §18.1; Arm DDI 0274H §1.1, §2.1 |
| Old 3DS CPU clock | 268 MHz | **Unverified platform input** — no public primary Arm or Nintendo source located; the Arm TRM specifies no clock rate |
| New 3DS CPU mode | supported high-speed mode; L2 cache is a platform feature | libctru `osSetSpeedupEnable`; **no primary Arm source** (DDI 0360F Chapter 8 is the MPCore external L2 interface, not an integrated L2 cache) |
| Old 3DS physical FCRAM | 128 MiB | **Unverified platform input** — no public primary source located |
| New 3DS physical FCRAM | 256 MiB | **Unverified platform input** — no public primary source located |
| Application region | model/launch dependent; query at runtime | `osGetMemRegionSize(MEMREGION_APPLICATION)` |
| Retail default app memory (Old) | 64 MiB — **not enough for the game** | sm64ds-3ds CIA notes, to confirm with our probe |
| CIA memory modes used by precedent | Old 96 MiB / New 124 MiB | sm64ds-3ds `cia/*.rsf` |
| VRAM | 6 MiB | libctru `OS_VRAM_SIZE` |
| Linear heap | runtime dependent | `linearSpaceFree()` |

Rows marked **unverified platform input** are 3DS integration facts with no
public primary source; they are not Arm architecture evidence and must be
confirmed by the device probe or owner documentation before a gate depends on
them.

**Assumptions to measure:** how much application memory a `.3dsx` from the
Homebrew Launcher receives on each model; whether the high-speed mode is
granted; how many cores are usable; the actual system-tick frequency.

## Clock measurement

`svcGetSystemTick` is the monotonic source. It is a 3DS OS interface, not an
Arm architecture interface; no public primary 3DS OS manual was located. The
relationship between tick frequency and CPU clock mode is therefore an
assumption until the probe measures it. The first probe measures ticks/ms by
sleeping 50 ms and dividing. The result is reported;
`cpu_mhz_estimate = ticks_per_ms / 1000` is labelled an estimate. A speedup
request is considered effective only if the measured tick rate rises by more
than 50% — a request that silently fails must be visible.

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
`x*240 + (239-y)`. Unit-tested as a bijection for both screen sizes. The
New 3DS XL hardware packet confirmed upright orientation (CTR-013); Old/2DS
orientation remains deferred until that tier is tested.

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
  Primary sources: Arm DDI 0360F §1.1/§1.2/§18.1, Arm DDI 0274H §1.1/§2.1,
  and AAPCS32 2026Q3 §6.1.2.1/§7.1.2.3.
- No NEON, no Thumb-2, no ARMv7 divide instructions. ARMv6K is a variant of
  ARMv6; Thumb-2 belongs to ARMv6T2 (Arm DDI 0406C Appendix L).
  `scripts/check_arm.sh` rejects forbidden instructions.
- `uint32_t` is `unsigned long` in newlib; all `printf`/`snprintf` arguments
  are cast to `unsigned`.

## References

- [ARM11 MPCore Processor TRM r2p0, ARM DDI 0360F](https://developer.arm.com/documentation/ddi0360/f)
- [VFP11 Coprocessor TRM r1p5, ARM DDI 0274H](https://developer.arm.com/documentation/ddi0274/h)
- [Armv7-A/R ARM DDI 0406C, Appendix L: ARMv6 Differences](https://developer.arm.com/documentation/ddi0406/c/Appendices/ARMv6-Differences)
- [AAPCS32 2026Q3](https://github.com/ARM-software/abi-aa/releases/tag/2026Q3)

Claim-to-section mapping and the remaining platform-source gaps are recorded in
[docs/re/ARM_REFERENCES.md](docs/re/ARM_REFERENCES.md).
