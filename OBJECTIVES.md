# DQIX-3DS — Development Efficiency Directive

## Mission

Deliver a complete, performant, modernized native Nintendo 3DS port of Dragon Quest IX. The primary objectives are playable game execution, native hardware utilization, battle fast-forward, responsive controls, stable frame pacing and enhanced rendering.

The project is a game port, not a general-purpose DS emulator, reverse-engineering encyclopedia or collection of research utilities.

## Prioritization

Select tasks by their impact on the current critical path, never by task number alone.

Prioritize in this order:

1. Resolve fundamental architectural and performance feasibility.
2. Remove demonstrated execution blockers.
3. Advance actual game execution.
4. Establish playable vertical slices.
5. Implement owner-prioritized enhancements.
6. Optimize measured bottlenecks.
7. Complete secondary features and polish.

Do not create additional tasks merely because a subsystem could theoretically be researched further.

Every task must identify which gameplay objective or verified blocker it serves.

## Implementation ethos

- Reuse existing research and implementations wherever licensing and architectural requirements permit.
- Prefer game-specific HLE over unnecessary low-level hardware recreation.
- Preserve original game semantics using differential evidence.
- Use interpretation as a diagnostic, reference or bounded fallback mechanism, not the intended shipping execution path.
- Use the same runtime core for host verification and native hardware execution.
- Prefer small, working vertical slices over exhaustive subsystem completeness.
- Investigate existing solutions before developing new tooling.
- Do not duplicate tools, data, records or implementations without a demonstrated need.

## Agent orchestration

The coordinator owns the critical path, task assignment and integration.

Maintain no more concurrent workstreams than can be meaningfully integrated and verified.

Each agent receives a scoped task containing:

- Objective.
- Relevant source files and references.
- Dependencies.
- Acceptance criteria.
- Expected deliverable.

Agents should operate autonomously within those boundaries.

A task that repeatedly fails to advance its objective must be reassessed, decomposed or replaced. Do not continue expanding its research scope indefinitely.

## Verification

Maintain rigorous correctness requirements for CPU execution, memory, saves, combat, interrupts and multiplayer.

However, distinguish:

- Successful compilation.
- Synthetic fixture verification.
- Host game execution.
- Differential correctness.
- Hardware execution.
- Hardware gameplay performance.

Never substitute one category for another.

Every new execution boundary should produce a reproducible result identifying the next blocker.

Passing a test that confirms an existing blocker is not equivalent to removing that blocker.

## Documentation and context

Maintain one authoritative active task list and one concise current project-state summary.

Archive completed tasks and historical research. Retrieve archived material only when relevant.

Record detailed findings once. Other documents should reference the authoritative record rather than duplicate it.

Avoid expanding administrative records after every minor implementation step.

Documentation must remain proportional to engineering value.

## Immediate architectural corrections

1. Resolve recompiler code expansion and ARM11 throughput uncertainty.
2. Correct the distinction between guest ARM946E-S CP15 behavior and physical ARM11 configuration.
3. Establish a verified ARM7 peer or game-specific service replacement.
4. Implement guest scheduling, timers and interrupt delivery.
5. Integrate the shared runtime with the existing melonDS differential oracle.
6. Correct the CPU speed verification comparison.
7. Investigate the game's existing speed-control function and upstream battle acceleration independently of full game bring-up.

## Owner interaction

Minimize owner involvement.

Do not request information that can be recovered from public documentation, local reference repositories, the local ROM, automated traces or existing project records.

Batch hardware verification requests into meaningful milestones. Prefer builds that automatically exercise several related acceptance tests and produce a single concise report.

## Reporting

At the end of each development batch, report only:

- What now works that did not work previously.
- Evidence demonstrating that improvement.
- The current critical blocker.
- The next implementation objective.
- Any genuinely unavoidable owner action.

Do not use commit counts, assertion counts, research volume or completed administrative tasks as substitutes for functional progress.

## Governing principle

The measure of success is how effectively the project advances toward a playable, performant Dragon Quest IX experience on physical 3DS hardware.
