# Decisions

## ADR-001 — Baseline: ndsrecomp static recompilation, own CTR runtime

**Status:** accepted (M0). **Date:** 2026-12-02.

**Context.** Four candidates were audited from pinned checkouts:

| Candidate | What it is | Relevant strengths | Relevant costs |
|---|---|---|---|
| `sackchief/dqix-enhanced` | Recompiled DQIX runtime, Windows/Linux/macOS | Verified classic mode, DS hardware behavior documented, test suites | GPL-3.0 with translated melonDS code; Windows-centric runtime; giant AI-assisted codebase; no ARM32 story |
| `birabittoh/DQ9Recompiled` | ndsrecomp-based static recompilation, cross-platform | Emits C, documented ARM9/ARM7/overlay layout, Android port proves non-x86 path, MIT source (runner GPL via melonDS) | Runtime is SDL3 + melonDS-derived GPU; no ARM11/PICA backend |
| `DQIX/dqix-decomp` | Matching decompilation | Public domain; real symbol names/boundaries; config for three regions | Incomplete; builds the DS ROM, not a native app |
| `SebastienBreton/sm64ds-3ds` | Native DS->CTR port precedent | Citro3d renderer, display capture, memory modes, stereo, CIA packaging | Different game/runtime; cannot be reused wholesale |

**Decision.** Use the ndsrecomp static-recompilation approach as the code
source for guest code, and write a DQIX-specific CTR runtime. Use
dqix-decomp for names and dqix-enhanced as *documentation* of DS behavior
(not as a code source, to avoid GPL entanglement and desktop assumptions).

**Reasons.**

1. ndsrecomp emits C, not host assembly: the same generated code can be
   compiled by devkitARM for ARMv6K. This is the only candidate with a
   plausible path to native ARM11 execution without a new backend.
2. Its ROM layout is documented and concrete (ARM9/ARM7 entry, 35 overlays,
   EEPROM save type), which makes bring-up measurable.
3. Its Android target proves the codebase is not inherently x86-only.
4. Writing our own runner avoids SDL, desktop windowing, melonDS linkage and
   its GPL obligations, and gives direct control of PICA200 state.
5. dqix-enhanced's per-frame classical verification remains valuable as a
   *behavioral oracle* and its documentation informs our DS hardware model,
   but porting its runtime would import exactly what the handoff forbids.

**Consequences.** We own the memory bus, scheduler, GPU backend, audio and
platform layer. The recompiler output must be audited for ARM32 hazards
(64-bit arithmetic, pointer width, alignment, computed goto). CTR-016 proves
one bounded bank before committing to the full path.

## ADR-002 — No shared runtime with DQIX-NX

**Status:** accepted. Research and host tools may be exchanged; runtime code
and build systems stay separate. No cross-platform abstraction layer.

## ADR-003 — Bottom-screen-first faithful presentation

**Status:** accepted. The bottom screen is DQIX's touch/UI surface and is 4:3
like the native 320x240 output, so it exercises RGB565 presentation, rotation
and touch mapping with minimal unverified code. The top screen has a 5:3
aspect; its adaptation (pillarbox vs extended view) needs camera/culling work
and is deferred. The console occupies the top screen during M1.

## ADR-004 — Toolchain: official devkitARM for shipping, xpack for audits

**Status:** accepted with limitation. devkitPro hosts are unreachable from this
environment. A pinned xpack ARM EABI GCC compiles and audits ARMv6K code and
validates libctru header usage, but cannot link a `.3dsx`. Shipping builds
require official devkitARM; the limitation is tracked in TOOLCHAIN.lock and
OA-002.

## ADR-005 — `.dqx3` asset container

**Status:** accepted. Versioned header, ROM SHA-1, FNV-1a names, CRC-32
payloads, 32-bit offsets, 16-byte data alignment. Chosen over a directory of
loose files because validation and single-read streaming matter more on slow
SD, and over a 64-bit container because 32-bit arithmetic is cheaper on ARM11
and packages are bounded. Python writer and C reader are cross-tested.

## ADR-006 — Integer-only pacing and reporting

**Status:** accepted. Simulation time is integer ticks at a measured frequency;
interpolation is Q16.16; reports use integer microseconds and fixed-point
formatting. Soft-float formatting on ARM11 is slow and locale-dependent, and
floating-point accumulation would make pacing non-reproducible across builds.

## ADR-007 — No untrusted guest code execution

**Status:** accepted. Guest code is never executed directly as raw ARM; it is
recompiled or explicitly interpreted with bounds checks. Privileged opcodes,
CP15, MMIO, DMA and exception modes require modeled replacements. This is both
a correctness and a safety property.

## ADR-009 — Verification scope and packaging polish (owner decisions)

**Status:** accepted 2026-12-02.

1. **New 3DS XL is the only verification device for now.** The owner has no
   Old 3DS/2DS hardware. M1 is closed on New; the Old tier stays a stated
   compatibility target but is deferred, and no result may imply it was tested.
   Revisit before release certification (M13) or if hardware becomes available.
2. **The CIA banner is deferred to release polish.** No maintained banner tool
   exists in this environment; the M1/M2 test packages ship without one. This
   affects Home Menu presentation only and is tracked in CTR-029.

Neither decision weakens a correctness requirement: the Old-tier compatibility
work still has to exist before release, and a missing banner must not be
described as a finished release package.

## ADR-008 — Acquire the target toolchain from the container image

**Status:** accepted for the M1 artifact. devkitPro's package hosts return HTTP
403 from this environment while Docker Hub is reachable, so the official
`devkitpro/devkitarm:latest` image is exported with crane and its
`/opt/devkitpro` tree is used unmodified. The image digest is recorded in
TOOLCHAIN.lock, and `scripts/fetch_image_toolchain.sh` reproduces the export
and refuses a changed digest without an explicit override.

**Trade-off:** the image's libctru is not the pinned commit, so the artifact is
reproducible by image digest rather than by source. Building pinned libctru
from source stays the goal once a non-image toolchain path is available.

**Why not vendor the toolchain:** the exported tree is ~1.5 GB and would blow
the repository and checkpoint budgets; the script plus digest is the
repeatable, reviewable form.
