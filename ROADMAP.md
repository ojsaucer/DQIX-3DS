# Roadmap

Milestones follow the owner handoff (Section 6). A gate is evidence, not
elapsed time. Status reflects this repository only.

| Milestone | Status | Gate summary |
|---|---|---|
| M0 Audit, baseline, records | **Complete** | Baseline decision, reuse/license matrix, pinned references, backlog |
| M1 Native CTR foundation and build loop | **Complete on New 3DS XL**; Old/2DS deferred (owner has no such hardware, ADR-009) | Linked `.3dsx`/CIA boot on hardware; 60 Hz presentation gate passed (100% on time) |
| M2 Functional game baseline | Entry work in progress: 27-function recompiler bank replayed per function against the IR interpreter (23/27 fully, 4 partial, 4 skipped with named targets), host guest bus, ARM9 state, target-side `g_cpu` storage compiled for ARMv6K, a reset-path replay covering the whole crt0 body, all 42 game static initializers (the crt0, all 42 static initializers, their constructor call-tree closure, the ITCM module, `main` and `main`'s trace-derived closure now compare) (236 ARM9 + 38 ITCM functions; the reset path now runs the documented bus model — VCOUNT + IME only, every other I/O address recorded as unmapped — and the IPC init is compared exactly at 561,027 instructions through its poll to the first undocumented device `0x04000100` at `0x020C8D74`; the poll is a timing wait and stays unseeded; finder undefined=2), and a target smoke build that ran one recompiled function on a New 3DS XL with a digest matching the host bit-for-bit; memory budgets still estimates; no game boot | Recompiled ARM9 boots to first town; scripted differential evidence |
| M3 Native PICA200 faithful graphics | Not started | Fixture + scene comparison, bounded GPU usage |
| M4 ARM11 recompilation and memory specialization | Not started | Deterministic state match, measured code-size/CPU delta |
| M5 HLE and event-driven DS services | Not started | Contract tests, measurable CPU reduction |
| M6 Asset pipeline, budgets, SD streaming | Partial | Container, validator, identity and extraction tools plus GPC2/NARC/NAT/Script readers exist (validated on the dump); runtime streaming not started |
| M7 Game-level native renderer | Not started | Per-category A/B, measured frame-time win |
| M8 Native audio, scheduling, parallelism | Not started | No underruns, original sound event timing |
| M9 Native dual-screen UI, controls, camera | Not started | All menus/touch on both tiers |
| M10 Frame pacing and presentation | Partial | Fixed-step clock and histogram exist; not validated with game simulation |
| M11 Profile-driven optimization | Not started | Measured hotspots resolved or quantified |
| M12 Saves, network, mods, lifecycle | Not started | Save round-trip, four-player, suspend/resume |
| M13 Release certification | Not started | Full playthrough on hardware, packaging audit |

## M0 exit evidence

- [DECISIONS.md](DECISIONS.md) ADR-001 selects the ndsrecomp approach from
  four audited candidates.
- [REUSE_MATRIX.md](REUSE_MATRIX.md) and [DEPENDENCY_MAP.md](DEPENDENCY_MAP.md)
  record what may be reused and under which license.
- [REFERENCES.md](REFERENCES.md) pins every checkout with commit and license.
- [TASKS.md](TASKS.md) holds the granular backlog with acceptance criteria.

## M1 remaining work

1. **CTR-013** Old 3DS / 2DS hardware run — **deferred**: the owner has no such
   hardware (ADR-009). The New 3DS XL gate passes (build `e3626a3`).
2. **CTR-040** Measure the **`.3dsx`** memory mode. The CIA path is confirmed at
   a 124 MB application region; the Homebrew Launcher path is not yet measured.
   (This item was previously mislabelled CTR-014, which is simulation cadence.)
3. **CTR-029** CIA banner — deferred to release polish per the owner (ADR-009).

M2 entry is no longer gated by owner actions: the dump (OA-001) and the
New-tier hardware gate (OA-002) are closed. It needs the CTR-016 recompiler
spike and measured memory budgets.

## M2 entry conditions

- Owner ROM identified (OA-001, resolved) and its header matches the recorded
  layout.
- CTR-016 spike proves the chosen recompiler's C output compiles and runs a
  bounded guest region on ARM32 with matching state.
- Memory bus and arena budgets measured, not estimated.
