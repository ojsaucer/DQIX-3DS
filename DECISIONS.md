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

## ADR-010 — Modernization is opt-in and never the default

**Status:** accepted 2026-12-03 (owner intent recorded; nothing implemented).

**Context.** The owner wants a modernized port: a feature to speed up battles
and 60 fps presentation. The handoff requires preserving original combat,
progression, RNG, timers, save format and multiplayer rules, and permits
presentation enhancements only when they do not change simulation.

**Decision.**

1. **The faithful baseline is the default build.** Every modernization is an
   opt-in patch, off by default, named in the options menu and in records;
   the default path stays comparable with the original and with the
   30 fps cap in ADR-009 / PERFORMANCE.md.
2. **Battle speed is simulation-affecting and therefore opt-in.** It may scale
   battle animation and message pacing only through the fixed-step clock, with
   RNG, damage/experience arithmetic, turn order and item consumption left
   bit-identical. It must be off in multiplayer and recorded as a behaviour
   change, not as a faithful mode (CTR-054).
3. **60 fps is presentation-only.** It interpolates presented frames between
   simulation ticks (Q16.16, ADR-006); it must not add simulation steps,
   change input/touch sampling, or alter timers. It is measured, not assumed,
   and stays `experimental` until a New 3DS XL result and an A/B comparison
   exist (CTR-055).
4. Neither feature may be described as "faithful" or as a performance result
   before its gate, and neither may hide frame drops or stub behaviour.

**Consequences.** Two queued tasks; the fixed-step clock (CTR-014/M10) is
their prerequisite. Multiplayer work must prove that both default off paths
still match the original byte-for-byte in simulation.

## ADR-011 — Reproducible CIA packaging: zero the volatile signing metadata

**Status:** accepted 2026-12-03.

**Context.** `dist/SHA256SUMS` and every recorded artifact hash changed on
every build. The inputs (ELF, RSF, icon, `.3dsx`) were identical,
but makerom 0.19 signs the ticket and the TMD with a freshly generated RSA
key every run and fills the ticket identity fields and two TMD records with
random values, so two builds differed in 598 bytes of signature/hash
metadata only.

**Decision.** `scripts/normalize_cia.py` zeroes exactly those fields, and
`scripts/build_cia.sh` builds twice a second apart and publishes the package
only when both normalize to the same bytes. Sizes, offsets, title IDs and
the content (including its hashes) are untouched.

**Reasons.** Reproducible hashes are what make the manifest and the recorded
digests meaningful. The zeroed fields are makerom's throwaway-key
signatures, which never verify against the Test certs anyway - Luma3DS
signature patches are already required to install this package - so zeroing
them changes nothing about installability, while refusing to touch them
would leave the manifest unstable.

**Consequences.** The normalizer is tied to makerom 0.19's layout; the
double build makes a layout change fail the build instead of shipping a
package whose digest changes. If makerom gains a fixed signing key, the
normalizer can be retired.

## ADR-013 — melonDS 1.1 (pinned) is the differential oracle

**Status:** accepted 2026-12-05 (owner decision: "pinned melonDS build").

**Context.** Differential evidence needs the *original* game's behaviour; the
port cannot provide it (it does not boot the game yet, CTR-099 compares only
the port's own documents). `REUSE_MATRIX.md` names melonDS as oracle-only with
no code reuse, `CTR-020` was blocked on a lawful ROM and a pinned build, and
`TEST_MATRIX.md` tier 5 is "not started".

**Decision.** Reference behaviour for the differential is captured with
**melonDS 1.1** (release 2025-11-18), pinned as the Windows x86_64 asset
(`melonDS-1.1-windows-x86_64.zip`, 19,484,283 B, SHA-256
`9f3f8a244103be20b5b657af5b0ed1b2a66bb20a7181476a6d294c9a53d4f8c8`),
kept in the ignored `build/tmp/melonds/` and run only with the owner's ROM.

Rules: it is GPL-3.0, **never linked into our binary** and never a build
dependency; its results are **emulator-oracle evidence**, labelled as such,
never hardware performance or a console measurement; no game data is
committed or uploaded; no emulator stays running; and the ROM used is the
owner's lawful dump.

**Findings (binary inspected, not run).** Savestates are `*.mln` and a GDB
stub is present, so deterministic *state* capture exists; there is **no
movie or scripted-input support** and no Lua scripting, so CTR-020's
"scripted input" half is not available in the released build. It needs one
of: a local, unshipped input-injection patch to a from-source melonDS
build (GPL allows it; still never linked into ours), driving input through
the GDB stub, or a different oracle (deSmuME's Lua/movie support) for
input transcripts while melonDS provides states.

**Consequences.** CTR-020 is unblocked as a real task with that gap named;
the M2 differential compares the port against the original game, and
CTR-099's self-consistency stays explicitly that.

## ADR-012 — DLC and multiplayer preservation scope

**Status:** accepted 2026-12-03 (owner decision on OA-010).

**Context.** The owner wants the DLC activated from in-game and online
multiplayer if possible. Nintendo Wi-Fi Connection is discontinued. Two
public DQIX recompilations document that the 64 downloadable quests and 23
special guests ship on the cartridge and WFC only enabled them in the save,
and both provide local/LAN multiplayer with an optional online path
(Netplay, direct STUN or a relay) instead of Nintendo's service
(`birabittoh/DQ9Recompiled`, `sackchief/dqix-enhanced`). Neither claim is
verified on our own dump yet.

**Decision.**

1. DLC quests and guests are activated from the owner's own cartridge data
   by setting the save's quest flags with a verified writer; nothing is
   downloaded from a third party and no Nintendo service is contacted.
2. Local wireless multiplayer is preserved as the faithful path, using the
   game's own protocol between instances. Online play is an optional modern
   feature (direct or relay), off by default, and is never presented as
   Nintendo WFC.
3. Both work only from the owner's own data; game data never enters the
   repository or a release, and every save edit is reversible.

**Consequences.** CTR-058 (DLC) and CTR-059 (multiplayer) are queued and
depend on the save's quest/story flags and the M2 game loop. Neither may
change single-player simulation semantics, and no Wi-Fi restoration is
promised.

## ADR-014 — CP15 register transfers: the documented subset only

**Status:** accepted (M2). **Date:** 2026-12-05.

**Context.** The real reset entry stops at `0x02000AB0` on `0xEE110F10`
(`mrc p15,0,r0,c1,c0,0`, the control-register read) after 6 executed
instructions, as `DQ_RUNTIME_FAULT_UNIMPLEMENTED` / `coprocessor`. The ARM11
MPCore TRM (ARM DDI 0360 r2p0) documents the encoding and a *generic* reset
value — Table 3.2 lists `c1 | 0 | c0 | 0 | Control | R/W | 0x00054078` — and
§3.4.7 states that every defined bit resets to zero except V, which follows
the VINITHI input, plus the U/EE endian inputs. Nothing reachable here
records the 3DS's VINITHI level, endian configuration or TCM geometry, and
`references/libctru` exposes no CP15 API. A read alone would not advance the
path either: `func_02000ab0` follows with CR1 writes, CRn 7 cache maintenance
and CR6 DTCM setup.

**Decision.**

1. CP15 CRn 7 cache-maintenance accesses are modelled as documented no-ops
   (drain-write-buffer, invalidate-all), which is the only CP15 behaviour a
   reachable document pins for this use.
2. Every other CP15 access — read or write, any encoding — records
   `DQ_RUNTIME_FAULT_UNIMPLEMENTED` with detail `coprocessor`, on **both**
   sides: the interpreter (`src/core/guest_interp.c`) and the generated-bank
   helper (`runtime_coproc_read` / `runtime_coproc_write`).
3. No value is fabricated for a refused access: not a zero, not the generic
   MPCore reset value, and no register is modelled from inference about the
   3DS's wiring (e.g. from the high-vector `lr` the entry itself uses).
4. Extending the modelled set requires a source that documents the specific
   register and the device's configuration inputs; that is a new decision,
   not a patch. OA-019 requests that source.

**Consequences.** The reset path stops at the CP15 read until OA-019 supplies
that source; the stop is the result, not a failure, and nothing is claimed
about boot. The two sides stay in lockstep, so the CTR-050 interpreter/bank
equality cannot be broken by one side learning a register. The rule is
recorded as one place: `docs/architecture/M2_RUNTIME.md` §2.14.

## ADR-015 — M2 exits at the IPC boundary; delivery and the peer are M3

**Status:** accepted (M2 scope). **Date:** 2026-12-06.

**Context.** The reset walk reaches 598,325 instructions with the ITCM slice
and stops writing IPCFIFOCNT; the post-IPC sub-boundary continues for 189
instructions (63 distinct PCs, 8 call targets) and stops reading IPCSYNC.
CTR-157 established that the poll cannot exit on a zero reading —
`0x020CADD8 movle r5, r1` resets the retry counter — so satisfying it requires
the other CPU to return a non-zero value the hardware never guaranteed. The
IRQ audit (CTR-166) adds that the CPU has no exception entry at all, and the
opcode censuses (CTR-164/165) found the remaining refusals on real code to be
instruction forms, not the peer.

**Decision.** M2 owns faithful ARM9 interpretation and an honest device map.
It exits at the IPC boundary. The ARM7 peer, exception entry, interrupt
sources and guest timing belong to M3. M2 does not fabricate a peer to move
the stop.

**Consequences.** M2's completion is a proof, not a feature: every encoding on
a reachable path implemented or refused by name, every device modelled or
refused by name, the three stops pinned, and the boundary documented as out of
scope with CTR-157 cited. Two defects found by the censuses stay in M2 because
they are the interpreter's own, not the peer's: SWI logged as `coprocessor`
(G4) and the refused load/store forms at real code addresses (G6).
