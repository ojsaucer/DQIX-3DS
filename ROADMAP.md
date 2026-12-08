# Roadmap

Milestones follow the owner handoff (Section 6). A gate is evidence, not
elapsed time. Status reflects this repository only.

| Milestone | Status | Gate summary |
|---|---|---|
| M0 Audit, baseline, records | **Complete** | Baseline decision, reuse/license matrix, pinned references, backlog |
| M1 Native CTR foundation and build loop | **Complete on New 3DS XL**; Old/2DS deferred (owner has no such hardware, ADR-009) | Linked `.3dsx`/CIA boot on hardware; the 600-frame platform-loop gate passed (600/600, 100% on time, build `e3626a3`) — a synthetic loop, not DQIX frame cost; the original baseline is the owner-accepted 30 fps assumption (OA-008), not a capture |
| M2 Functional game baseline | **In progress — closure evidence `verified-host`**: reset path compares at 601,346 instructions on both sides (601 entries, stop at the `WaitByLoop` wrapper, i.e. the IPC wait); interpreter coverage executes its 1,048,576-instruction prefix to the documented IPCSYNC poll (`0x020CADD8`); whole-image census `words=248728 refused=8502 bus=609 swi=950`; device census `functions=491 touching=20 clean=471`. Recompiler bank + reset replay as recorded in `PROJECT_STATE.md`; the M2 smoke build ran one recompiled function on a New 3DS XL with a host-matching digest; memory budgets still estimates; no game boot, no hardware run of the reset path. Remaining: the delivery layer (exception entry, interrupt source, ARM7 peer for IPC `0xD`) — first cycle in progress, `docs/re/M3_DELIVERY_PLAN.md` | Recompiled ARM9 boots to first town; scripted differential evidence |
| M3 Native PICA200 faithful graphics | **Not started** | Fixture + scene comparison, bounded GPU usage. Note: ADR-015 calls the exception-entry/peer stage "M3 delivery"; that is the stage needed to complete this table's M2 gate, not this milestone |
| M4 ARM11 recompilation and memory specialization | Not started | Deterministic state match, measured code-size/CPU delta |
| M5 HLE and event-driven DS services | Not started | Contract tests, measurable CPU reduction |
| M6 Asset pipeline, budgets, SD streaming | Partial | Container, validator, identity and extraction tools plus GPC2/NARC/NAT/Script readers exist (validated on the dump); runtime streaming not started |
| M7 Game-level native renderer | Not started | Per-category A/B, measured frame-time win |
| M8 Native audio, scheduling, parallelism | Not started | No underruns, original sound event timing |
| M9 Native dual-screen UI, controls, camera | Not started | All menus/touch on both tiers |
| M10 Frame pacing and presentation | Partial | Fixed-step clock and histogram exist; not validated with game simulation |
| M11 Profile-driven optimization | Not started | Measured hotspots resolved or quantified |
| M12 Saves, network, mods, lifecycle | Partial | Save container, CRC round-trip, structural field map and named fields proven host-side (records, level, experience, gold, item entry; 85/85 corpus gate). Three-region dumps are local (ARM7 and overlay table compared, CTR-051/CTR-057); item ids mapped (CTR-060), quest flags and story progress open; DLC + multiplayer scope accepted (ADR-012, CTR-058/CTR-059); four-player and suspend/resume not started |
| M13 Release certification | Not started | Full playthrough on hardware, packaging audit |

## Modernization track (owner intent, 2026-12-03)

The owner wants a modernized port: an option to speed up battles and 60 fps
presentation. Both are **opt-in**, off by default, and never replace the
faithful baseline (DECISIONS ADR-010).

| Item | Status | Gate |
|---|---|---|
| CTR-054 opt-in battle speed | queued | identical simulation result at 1x and faster; off in multiplayer; measured on New 3DS XL |
| CTR-055 60 fps presentation | queued, `experimental` | simulation steps unchanged, >= 99% on-time presented frames, A/B state comparison, New 3DS XL |

They depend on the fixed-step clock (M10) and the cadence baseline
(CTR-014). Neither may be described as a performance result before its
gate, and the default build stays comparable with the original.

## M0 exit evidence

- [DECISIONS.md](DECISIONS.md) ADR-001 selects the ndsrecomp approach from
  four audited candidates.
- [REUSE_MATRIX.md](REUSE_MATRIX.md) and [DEPENDENCY_MAP.md](DEPENDENCY_MAP.md)
  record what may be reused and under which license.
- [REFERENCES.md](REFERENCES.md) pins every checkout with commit and license.
- [TASKS.md](TASKS.md) holds the granular backlog with acceptance criteria.

## M1 remaining work — all owner- or hardware-dependent

M1's gate is met (600/600 frames on time, New 3DS XL, build `e3626a3`; CIA
installs and launches). What is left cannot be closed host-side:

1. **CTR-013** Old 3DS / 2DS hardware run — deferred: the owner has no such
   hardware (ADR-009).
2. **CTR-040** Measure the **`.3dsx`** (Homebrew Launcher) memory mode. The CIA
   path is measured at a 124 MB application region; the HBL path is queued and
   needs a console run.
3. **CTR-029** CIA banner — deferred to release polish per the owner (ADR-009).
4. **CTR-061** Touch mapping — **verified-emulator** (tier 3, 2026-12-05); the
   on-device crosshair check waits for the next OA-004 session.

## M2 entry conditions — met

- Owner ROM identified (OA-001) and its header matches the recorded layout.
- CTR-016 proved the recompiler's C output compiles and runs a bounded guest
  region on ARM32 with matching state.
- The guest bus and device map are modelled (one RAM, one MMIO registry);
  **arena and memory budgets are still estimates**, not measurements, and are
  recorded as such rather than as an exit condition that passed.

M2 is therefore no longer gated by owner actions; its remaining work is
engineering plus the peer.

## M2 exit gate and where it stands

Gate: *recompiled ARM9 boots to first town; scripted differential evidence.*

- Met: the reset path compares instruction-for-instruction at 601,346 on both
  sides and stops at the ARM7 IPC wait, which ADR-015 defines as the M2 exit
  (not a failure); the interpreter, image census and device census gates pass;
  the M2 smoke build ran one recompiled function on a New 3DS XL with a
  host-matching digest.
- In progress: the delivery layer ADR-015 assigns to M3 — CLZ executes,
  `dq_guest_irq_enter()` has masked-case fixtures, the harness takes an
  exception at a dispatch boundary, and the IPC peer answers command 13 with
  the ARM7's decoded readiness word, so IF bit 18 is pending at the stop
  (`if=0x00040000`). Delivery stays opt-in until the reference half of the
  comparison models exceptions too; the stop is still 601,346.
- Not started: the ARM7 peer for IPC command `0xD`, which is the only way past
  the wait and is deliberately last.
