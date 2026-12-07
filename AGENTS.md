# DQIX-3DS — governing contract (agent-maintained)

The owner's handoff document is the authority. This file restates the binding
rules in repository-local form and records project-specific clarifications
(amendments). Amendments may add precision; they must never weaken the
handoff. When the two disagree, the handoff wins and this file is corrected.

The owner's Development Efficiency Directive now lives in the repository as
[OBJECTIVES.md](OBJECTIVES.md): prioritization order, verification categories
and reporting format are governed there.

## Mission

Deliver the most performant, faithful, feature-complete native CTR port of
Dragon Quest IX that can be verified on real hardware, on New 3DS/XL and New
2DS XL first, with Old 3DS/XL and 2DS as explicit compatibility targets. This
is a separate repository and build from DQIX-NX; research and host-side tooling
may be exchanged, runtimes may not be forced together. Do not modify the Switch
project.

## Non-negotiables

- Native ARM11 application code (devkitARM, libctru, citro3d/PICA200, NDSP).
  No OpenGL translation layer, desktop windowing requirement, full-frame
  software 3D renderer as the shipping path, or general-purpose engine.
- Preserve original combat, progression, quests, RNG, timers, collisions, item
  data, DLC unlock semantics, save format and multiplayer rules. Presentation
  enhancements must not change simulation. Original bugs only as documented
  opt-in patches.
- Owner-supplied legally obtained ROM. Never fetch copyrighted game data.
  Never commit or upload ROMs, extracted assets, generated game-derived code,
  proprietary SDK material, saves or firmware. Public CI uses synthetic
  fixtures only.
- ARMv6K + VFPv2 + hard-float AAPCS only. No NEON, Thumb-2, AArch64 or Cortex
  tuning. PICA200 has no programmable fragment/compute pipeline: use TEV,
  LUTs, blend/depth states, native vertex operations.
- Measure on hardware. Emulator timings never satisfy a performance gate.
  Report device, launch type, memory mode, clock mode, build ID and workload
  with every result.
- No fabricated timings, hidden feature disabling, misleading FPS counters or
  stubs described as complete. Unverified target code is labelled
  `implemented-unverified` / `experimental`.
- Proceed autonomously on reversible engineering decisions. Ask the owner only
  for physical actions, ROM supply, consequential/irreversible changes or a
  genuinely exhausted blocker — batched in OWNER_ACTIONS.md.

## Working rules

- Every task follows the cycle: inspect source → identify behavior/license →
  baseline → reversible design with criteria → implement → test → measure →
  review → accept/revise/revert → update records.
- One owner per interface at a time. Parallel work uses isolated scopes.
- Reference checkouts live in the ignored, read-only `references/` tree. Only
  notes and provenance go into tracked docs.
- Status vocabulary: queued, in progress, blocked, implemented-unverified,
  verified-host, verified-emulator, verified-hardware, accepted, rejected.
  Hardware verification is never inferred from an emulator run.
- No emulator stays running: close every emulator (Azahar) as soon as its
  run finishes, and leave none open between tasks. The owner never runs one,
  so any instance found belongs to a test run and is closed.
- Prefer small commits. Keep records current before any handoff or compaction.

## Code intelligence (local, optional)

- The local `dq9-code` server (`tools/dq9-code.sh --version usa …`) is a
  **conditional aid, not the default search**: use it for type/return records
  and declaration-versus-use questions (`returns`, `types`, `definition`), and
  use `rg` first for names, fields and constants. Its measured cost is 22–29 s
  per query and it can miss a reference, so every hit that feeds a code change
  is cross-checked against `rg` or `symbols.txt`. Full matrix, the three-task
  comparison and its limits: [docs/tools/DQ9_CODE_INTEL.md](docs/tools/DQ9_CODE_INTEL.md).
- It does **not** give function addresses, boundaries or field offsets: join a
  source hit with `config/usa/arm9/symbols.txt`, and never assume JPN/EUR
  addresses match.
- Decompiled output is evidence to verify, not an oracle. Confirm consequential
  findings against the owner's image before changing code.
- Development tool only: `.tools/` is git-ignored, nothing from it is committed,
  uploaded or shipped, and the 3DS application never links or reads it.

## Amendments

| ID | Amendment | Rationale |
|---|---|---|
| A1 | Baseline is the `ndsrecomp` static-recompilation family as integrated by DQ9Recompiled; DQIX-3DS writes its own CTR runtime rather than porting SDL/melonDS-linked code. | ndsrecomp emits C with goto dispatch and documented ARM9/ARM7/overlay boundaries: retargetable to ARM32. DQ9Recompiled's runtime is SDL3 + melonDS-derived GPU (GPL); reusing it would import desktop assumptions and a GPL linkage we do not need. Evidence: DECISIONS.md ADR-001. |
| A2 | Until devkitARM is available in the build environment, ARM verification uses a pinned xpack ARM EABI GCC for compile/instruction audits only. Linked builds gate on the official toolchain. | The workspace cannot reach devkitPro package hosts. A non-linking compiler still proves ARMv6K code generation, ABI tags and libctru header usage; it cannot produce a `.3dsx`. Recorded in TOOLCHAIN.lock and OWNER_ACTIONS OA-002. |
| A6 | devkitARM is installed on the 2026-12-05 host (`C:\devkitPro\devkitARM`, arm-none-eabi-gcc 16.1.0), so `make` links the CTR build: `dqix3ds.elf` (1,543,104 B; `Tag_CPU_arch v6K`, `Tag_FP_arch VFPv2`, `Tag_ABI_VFP_args VFP registers`; only weak undefined symbols) and `dqix3ds.3dsx` (200,148 B), with `dq_game_runtime_enter_interpreted` linked in. A2's non-linking fallback stays for hosts without devkitARM. | A2's premise that the workspace cannot reach devkitPro package hosts is no longer true on this host, and a compile-only audit no longer covers the boot wiring. This does not weaken the handoff: a linked build is `implemented-unverified`, never hardware evidence, and the owner still verifies it on a console. |
| A3 | The DS-faithful software presentation path is implemented bottom-screen-first; the top screen keeps libctru's console during M1. | DQIX's touch/UI screen is the bottom one, so it exercises the native RGB565 path, rotation and touch mapping with the least unverified code. Top-screen native output shares the same mapping function and is enabled in M2. |
| A4 | All host↔target boundaries are libctru-free C modules with host tests (arena, clock, JSON, package format, ROM header, input mapping, framebuffer rotation). | ARM11 cannot be debugged as cheaply as the host; a bug in pacing, package parsing or touch mapping must be caught before hardware. |
| A5 | The asset container (`.dqx3`) is versioned, hash-identified and validated on load; the Python writer and C reader are cross-tested. | A package extracted from the wrong dump must fail loudly, not render garbage. |
