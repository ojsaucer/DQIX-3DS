# Threading model

## Current (M1)

Single-threaded. The main thread owns:

- the frame clock and simulation step;
- HID sampling (late in the frame, before the step);
- the only renderer and the only framebuffer writes;
- NDSP buffer requeue (polled once per frame);
- APT lifecycle via `aptMainLoop`.

There are **no** worker threads, no locks and no shared mutable state. This is
deliberate: the M1 benchmark measures the platform loop without concurrency
noise, and a race in pacing would invalidate every later measurement.

## Target model

- **Simulation** has a single owner (main thread). Guest state is never touched
  by a worker.
- **Render snapshot**: the simulation publishes an immutable snapshot per
  presented frame; the renderer reads only that. No tearing of game state.
- **Workers**: only for bounded, independently verifiable jobs (asset IO,
  decode, audio refill, network). Bounded queues, no unbounded thread creation,
  no spinlocks in hot paths.
- **GPU commands**: a single submitting thread unless the API proves
  otherwise.
- **Audio** deadlines outrank optional worker work.
- **Shutdown**: quiesce workers before GPU/DSP/IO teardown; APT suspend/resume
  stops workers, not just the main loop.

## Core and clock policy

| Platform | Cores | Policy |
|---|---|---|
| Old 3DS | one reliable application core | cooperative slices, GPU/DSP offload, no assumption of a second core |
| New 3DS | probe what is granted | optional worker on core 1 only after `APT_SetAppCpuTimeLimit` succeeds and a test proves benefit |

`APT_SetAppCpuTimeLimit` grants a percentage of the system core; it is a
capability, not a guarantee. A failed call must degrade gracefully and be
visible in diagnostics.

## Determinism

- Fixed-step simulation; no wall-clock-dependent gameplay.
- Worker results are applied at defined frame boundaries, never mid-step.
- No cross-core cache-line sharing of hot simulation state.
- Instrumentation counters are per-thread and merged at frame end.

## Verification

- Sleep/lid/HOME/resume: no deadlock, no audio underrun storm, no lost save.
- Long-run stress (20-30 min) with workers enabled once they exist.
- Race detection is not available on target; design for absence of sharing and
  test the lifecycle transitions instead.
