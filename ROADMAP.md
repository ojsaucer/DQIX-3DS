# Roadmap

Milestones follow the owner handoff (Section 6). A gate is evidence, not
elapsed time. Status reflects this repository only.

| Milestone | Status | Gate summary |
|---|---|---|
| M0 Audit, baseline, records | **Complete** | Baseline decision, reuse/license matrix, pinned references, backlog |
| M1 Native CTR foundation and build loop | **Partial** | Host + ARMv6K compile verified; linked `.3dsx` and hardware boot not verified |
| M2 Functional game baseline | Not started (blocked on OA-001/OA-002) | Recompiled ARM9 boots to first town; scripted differential evidence |
| M3 Native PICA200 faithful graphics | Not started | Fixture + scene comparison, bounded GPU usage |
| M4 ARM11 recompilation and memory specialization | Not started | Deterministic state match, measured code-size/CPU delta |
| M5 HLE and event-driven DS services | Not started | Contract tests, measurable CPU reduction |
| M6 Asset pipeline, budgets, SD streaming | Partial | Container + validator + identity tool exist; extraction not implemented |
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

1. **CTR-012** Linked target build. Blocked on devkitARM (OWNER_ACTIONS OA-002).
2. **CTR-013** Hardware boot: model/memory/clock probe, bottom-screen pattern,
   report retrieval. Blocked on hardware.
3. **CTR-014** Confirm the `.3dsx` and CIA memory modes actually grant the
   application region the probe reports (64 MB retail default is not enough for
   the game; see MEMORY_BUDGET.md).

## M2 entry conditions

- Owner ROM identified (OA-001) and its header matches the recorded layout.
- CTR-016 spike proves the chosen recompiler's C output compiles and runs a
  bounded guest region on ARM32 with matching state.
- Memory bus and arena budgets measured, not estimated.
