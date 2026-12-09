# DQIX-3DS — Critical Path Handoff

**Baseline:** `e0eca89033a8c4b6748917ab78647c8c9d6fef09` (December 9, 2026)
**Repository:** https://github.com/ojsaucer/DQIX-3DS
**Audience:** Development coordinator and implementation agents

## 1. Mission and governing rules

Deliver a faithful, performant native Dragon Quest IX port for Nintendo 3DS, prioritizing New 3DS, original gameplay correctness, responsive controls, stable frame pacing, native-resolution rendering and optional battle fast-forward. Preserve the existing ARM9 static-recompilation and native PICA200 architecture unless controlled measurements establish a better alternative.

This is a game port, not a general-purpose Nintendo DS emulator. Follow `OBJECTIVES.md` and `AGENTS.md`. Where this handoff changes the order of active work, prioritize the demonstrated blockers below. Do not discard working code or duplicate existing tools. Keep original ROM/BIOS data and ROM-derived builds local; do not publish them.

## 2. Starting state and evidence

Confirm the current HEAD and local work before starting; this handoff is a baseline, not a claim that later work has not occurred.

| Area | Baseline evidence | Remaining gap |
|---|---|---|
| ARM9/ITCM | Both banks execute on hardware; 655 ARM9 functions / 63,140 emitted bytes and 38 ITCM functions reported in CTR-279 | Boot blocked at IPC handler registration; overlays and later gameplay not demonstrated |
| ARM7 | Main RAM/private WRAM alias corrected; full 167,876-byte image loaded in diagnostic probe; BSS clear now completes | Diagnostic run ends at poison return `0xFFFF0000`; relocation divergence unconfirmed; second core not integrated into application |
| IPC | Existing HLE peer handles synchronization, registrations 12/13 and one documented readiness response | Registration of handler 8 not yet supported by sufficient behavioral evidence |
| Timing | Initial VBlank IRQ source, IntrWait and poll parking implemented | No complete independent guest-event scheduler; generic repeated-PC parking unsafe as a permanent mechanism |
| Graphics | Original sprite verified on hardware; six-shape textured enemy model rendered in Azahar | Assembled model physical verification and game-driven draw path outstanding |
| Tests | Host record: 277,108 checks, zero failures with exception-return test skipped (CTR-298) | Skipped test remains unresolved; do not describe suite as fully green |
| Build | Stable-address shards, incremental reuse and parallel builds; measured cold build ~9.4 min instead of ~32 min | Preserve these gains; avoid more infrastructure unless needed |

### Hardware performance baseline

| Report | Guest instructions | Guest-step time | Effective rate | Missed frames | Dropped steps | Guest IRQs |
|---|---:|---:|---:|---:|---:|---:|
| `93f0e16`, 600 frames | 38,266,834 | 129.941291 s | 0.2945 MIPS | 580/600 | 5,820 | 0 |
| `153ba35-dirty`, 1,800 frames | 116,910,034 | 397.241438 s | 0.2943 MIPS | 1,780/1,800 | 17,866 | 0 |

These are initialization/polling workloads, not representative gameplay or controlled comparisons. The earlier melonDS measurements of 9.5 MIPS average and 16.9 MIPS in the busiest measured 200-frame window are useful workload references, not definitive gameplay requirements. Do not interpret their ratios to the current rate as proven speedup requirements. No new physical graphics milestone has been established.

## 3. Workstream allocation and ownership

Recommended effort allocation, not measured historical allocation:

| Workstream | Effort | Priority |
|---|---:|---|
| A — ARM11 execution performance | 35% | P0 |
| B — Game-specific HLE, initialization and event scheduling | 30% | P0 |
| C — Native graphics integration | 25% | P0/P1 |
| D — Bounded ARM7 diagnostic research | 5% | P1, only if needed by B |
| E — Verification and records | 5% | Cross-cutting |

The coordinator assigns disjoint ownership and merges small, verified changes. Run A, B and C concurrently where resources permit. D serves B and must not monopolize development. E supplies shared acceptance gates. Do not spawn additional workstreams without a demonstrated dependency.

## 4. Workstream A — Resolve performance feasibility

**Goal:** Reduce execution cost on physical ARM11 hardware while preserving game semantics.

1. Freeze a reproducible baseline: same ROM identity, bank manifest, input state, workload, clock configuration and build settings.
2. Measure useful guest instructions, guest cycles, wait/poll time, dispatches, memory operations, CPU execution time, presentation time and dropped steps separately. Use a non-rendering pass to isolate execution cost; benchmark presentation independently.
3. Profile the current IPC wait and at least one non-polling original-code workload. Identify the largest measured costs before optimizing.
4. Review the prior lean-emitter/local-counter experiments (approximately 27.4 host instructions per guest instruction in limited host experiments versus much higher baseline expansion). Confirm which variants were actually validated and which are in the target build. Do not extrapolate desktop results into ARM11 speedup claims.
5. Integrate the most promising correctness-preserving improvement in small A/B-testable changes. Candidates include unnecessary per-instruction instrumentation, redundant register/PC stores, dispatch overhead, memory fast paths and verified idle-loop elimination.
6. Preserve precise guest state at interrupts, calls, faults, yields and resume boundaries. Compare against the unoptimized reference before accepting a candidate.
7. Measure identical optimized/unoptimized workloads on New 3DS. Report wall time, throughput, code size, memory cost and correctness. Reject or revise changes that do not improve the target or break semantics.
8. If optimized C generation and game-specific service replacements remain insufficient, prepare a measured feasibility comparison for a specialized ARM32 backend. Do not start a rewrite solely on speculation.

**Acceptance:** At least one reproducible, correctness-preserving ARM11 performance improvement, with actual before/after measurements. Increasing the instruction budget, skipping work without proof, or executing more polling instructions does not count.

## 5. Workstream B — Advance genuine initialization

**Goal:** Resolve IPC handler 8 through verified game behavior and progress to a new initialization subsystem.

### B1. Investigate the service, not the entire second CPU

- Start with `IsIPCCommandHandlerRegistered(8, 1)` in `func_020ce270`. Records identify the peer registration mask, ARM9 setter at `0x020CAE24`, ARM7 registration routines at `0x02386B80` / `0x02386C48`, and ARM7 table at `0x0380918C`. Verify addresses against the actual image and symbols before using them.
- Read `docs/re/ARM7_IMAGE.md`, `docs/re/NDS_IO_MODEL.md`, the existing IPC implementation and any existing HLE contracts. The three regional ARM7 images are byte-identical. This supports investigating shared SDK services, but does not by itself prove every service's semantics.
- Reuse the existing high-level peer, SDK/decompilation references, static call/data-flow analysis and the melonDS oracle. Capture the registration operation and relevant FIFO messages, timing, masks, memory writes and return values.
- Existing oracle measurements show IPCSYNC activity between VBlanks 6 and 9 and first FIFO transfers/ARM9 IRQ by VBlank 18. Use these as observed reference checkpoints, not a reason to hard-code the timing or a registration bit.
- Implement the smallest evidence-backed service contract that permits legitimate progress. Never force handler-8 registration, guard flags, IRQ state or arbitrary success values merely to bypass a wait. Keep unsupported requests visible.

### B2. Correct scheduling and interrupt behavior

- Establish one guest-cycle timeline, independent of presentation cadence. Drive required timers, VBlank transitions and other observed events from guest time, with proper interrupt enable/pending/acknowledgement semantics.
- Investigate and reuse the original NitroSDK task/context-switch behavior before implementing a replacement scheduler. The need for multiple ARM9 task contexts remains a hypothesis until traced.
- Replace generic repeated-PC parking with validated wait contracts tied to known functions, observed memory conditions or IRQ events. Never park useful loops merely because their entry PC repeats.
- Check IntrWait discard/wake semantics against reference behavior. Verify complete IRQ entry, handler execution, acknowledgement and return through the production runtime.
- Use short, event-targeted differential runs. Record consequential state transitions and the first divergence, not only total instructions or elapsed frames.
- Expand bank coverage in automated, coherent batches from newly established execution frontiers; do not compile unrelated functions simply to increase coverage.

**Acceptance:** Original guest advances beyond IPC registration with a verified service response or another demonstrated correct fix; a trace identifies a newly reached subsystem and the next genuine blocker. Verify complete interrupt handling on hardware when the corresponding path is reached.

## 6. Workstream C — Native graphics vertical slice

**Goal:** Connect original game-controlled data to native PICA200 output.

1. Verify the assembled six-shape `z077a_e2` model on physical New 3DS, using the committed digest table `benchmarks/model_z077a_e2_digests.json`. Check geometry, textures, palette associations, relative placement, alpha and camera orientation against reference images. Matching decoder digests alone do not establish pixel fidelity.
2. Reuse the existing model decoder and citro3d path. Keep the standalone viewer as a diagnostic, not an independent product.
3. Integrate the existing `dq_render_guest_copy` proof into a shared render-source interface. The present viewer reads an SD file; a host-staged copy is not game-driven output.
4. Prove a banked original-game function loads or prepares a model/resource in guest memory, then pass that data and its original draw request to the native renderer. Trace the originating guest call and addresses.
5. Progress to game-controlled matrices, texture/palette bindings, multiple draw commands and animation as needed by the first playable slice. Do not require exhaustive asset-format or character-customization support before achieving the first integrated frame.
6. Keep the final path efficient: avoid byte-by-byte bus copies and repeated allocations/uploads for every frame once correctness has been established; cache or use validated bulk access and invalidate when guest state changes.

**Acceptance:** Physical textured model verification, followed by an authentic frame generated in response to original game logic. Clearly distinguish standalone asset rendering, emulator verification, host tests and physical game-driven graphics.

## 7. Workstream D — ARM7 diagnostic research, strictly bounded

**Goal:** Obtain missing service evidence for B without turning ARM7 emulation into the product.

- Retain the ARM7 interpreter as an isolated diagnostic reference. Do not wire continuous ARM7 interpretation into the shipping application without explicit, measured justification and coordinator approval.
- Preserve the corrected separate main RAM/private WRAM mapping and full-image loading. The current unresolved diagnostic failure concerns relocation to `0x037F8000` and a later return through `0xFFFF0000`.
- The latest proposed missing BIOS transition is a hypothesis. Establish equivalent initial states in the diagnostic core and melonDS, then compare instruction-level PC, registers, flags, memory and event order around the first mismatch. Resolve inconsistencies in bytes versus words and alias ranges before modifying code.
- Only implement interpreter/device fixes required to obtain evidence for the current service. Prefer an existing verified reference or static analysis when available.
- Allocate one bounded diagnostic batch; if it does not produce new service evidence, reassess with the coordinator and switch to targeted static/trace analysis. Do not repeat long boot runs or invent a missing transition.

**Acceptance:** Reproducible evidence supporting handler 8 or another explicitly requested service contract. More standalone firmware instructions or additional generic CPU coverage are not deliverables on their own.

## 8. Workstream E — Verification and integration discipline

- Restore the skipped `test_interp_exception_return` and resolve the standalone/harness disagreement. Start with a minimal fixture and verify the instruction actually reaches the intended decoder path. Do not mark the test passed until it runs and passes. Track any remaining known failures explicitly.
- Maintain one canonical headless runtime frontier and use the same production core for target comparisons wherever feasible. Preserve existing shard and incremental-build workflows.
- Record build identity, actual bank manifest, local ROM/BIOS identities, test conditions and raw reports. Do not publish ROM-derived bytes or binaries.
- Distinguish compiled, synthetic-tested, original-game host-tested, differential-tested, emulator-verified and hardware-verified outcomes. A passed synthetic presentation report is not playable gameplay.
- Archive completed entries; keep current blockers and acceptance evidence concise. Avoid duplicate status documents. Administrative records are not functional progress.
- Batch hardware requests across A/B/C. Ask the owner only for unavoidable physical actions. No dependency on remote CI for local iteration; preserve reproducible local checks.

## 9. Next-batch gate and stop rules

A batch is successful only when it establishes at least one of these substantive results:

- Verified advancement beyond IPC handler registration into a new original-game subsystem.
- Measurable, correctness-preserving ARM11 runtime acceleration on matched workloads.
- Authentic assembled textured 3D model verified on physical hardware.
- Original-game-controlled graphical output from the native renderer.

Continue the other critical workstreams even when one milestone passes. Do not claim full boot, gameplay, speed or graphical fidelity on the basis of a narrower result.

Stop and reassess a workstream when repeated attempts produce no new consequential evidence, a proposed fix requires fabricated guest state, a test regression cannot be explained, or a performance improvement is not observed on its intended target. Report the blocker and a narrower alternative instead of expanding scope. Do not request a rebuild/install only to discover a condition already reproducible headlessly.

## 10. Handoff reporting contract

At the end of each batch, return a concise report using this exact structure:

- **New functionality:** What works now that did not work before.
- **Evidence:** Commit/build ID, environment, commands or report paths, expected and actual results.
- **Performance:** Matched before/after results, or explicitly not measured.
- **Blocker:** First consequential unresolved divergence or failing acceptance gate.
- **Next action:** One concrete action for each active workstream.
- **Owner action:** Only genuinely unavoidable action; otherwise `None`.

Do not report instruction counts, assertion counts, commit volume or documentation volume as substitutes for functionality. No need for owner confirmation for ordinary scoped implementation and local verification. Escalate material architectural changes, destructive actions or decisions with external consequences.

## 11. Baseline reference index

- [OBJECTIVES.md](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/OBJECTIVES.md)
- [TASKS.md — CTR-277–303](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/TASKS.md)
- [ARM7 image identity](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/docs/re/ARM7_IMAGE.md)
- [Original-game IPC oracle measurements](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/docs/architecture/M2_ORACLE.md)
- [Existing IPC model](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/src/core/ipc.c)
- [Production runtime](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/src/core/game_runtime.c)
- [Render integration plan](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/docs/architecture/RENDER_INTEGRATION.md)
- [Build performance](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/docs/architecture/BUILD_PERFORMANCE.md)
- [600-frame physical report](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/benchmarks/2026-12-09-dqix3ds-report.cia-93f0e16.json)
- [1,800-frame physical report](https://github.com/ojsaucer/DQIX-3DS/blob/e0eca89/benchmarks/2026-12-09-dqix3ds-report.cia-153ba35.json)

**Evidence caveat:** This handoff is derived from the repository audit and recorded measurements, not independently reproduced builds or hardware tests. The effort split, work order and stop rules are recommended engineering decisions, not established historical facts. The coordinator must reconcile any newer repository state before execution.
