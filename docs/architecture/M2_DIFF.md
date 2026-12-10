# M2 scripted differential harness

Status: **implemented and exercised on host** (2026-12-04, re-run on the real
USA image after the re-pin): both scripts PASS, the skip paths and the
self-check negative control ran. A scripted PASS is host evidence on the steps
a script selects; it is **not** the M2 gate, which needs whole-game
differential evidence.

Related records: `TASKS.md` CTR-043/CTR-045/CTR-047, `docs/architecture/
M2_RUNTIME.md`, `tools/m2/replay.cpp` (per-function coverage),
`tools/m2/diff.cpp` (this harness), `scripts/check_m2_diff.sh`.

## What it does

`tools/m2/diff.cpp` runs a bounded sequence of generated-bank calls twice on
identical memory and registers: once through `src/core/generated_runtime.c` on
the emitted bank, once through the reference IR interpreter. After every step
it compares R0-R15, CPSR, a 4 MiB memory hash and the completion state, and
it folds every compared value into one FNV-1a digest. A step is classified
as `executed` (both reached the stop marker), `fault-parity` (both stopped at
the same instruction outside the 4 MiB window, comparing the fault-point
state), `bounded` (both hit the instruction budget), `skipped` (the guest
left the generated bank, printed with the target) or `FAIL`. A dispatch miss
is always a `FAIL`, and a skip never counts as a comparison.

The script is the only input that selects calls. `tools/m2/diff_script.py`
validates and normalizes it; the harness rejects anything that is not the
normalized plan, so a malformed or half-written plan cannot be compared by
accident.

## Script format (`.dqs`)

One directive per line; `#` starts a comment.

| Directive | Meaning |
|---|---|
| `limit <dec>` | instruction budget per step (default 400000) |
| `entry <hex>` | default entry PC: 4-byte aligned for ARM, odd (bit 0) for a Thumb entry, inside the 4 MiB window |
| `r0`..`r3`, `r13`, `r14` `<hex>` | default register seeds (defaults: 0, 0, 0, 0, `0x022FFF00`, `0xDEADBEEF`) |
| `mem8`/`mem16`/`mem32 <addr> <value>` | setup write, applied before every step, aligned to its width |
| `step [entry=…] [r0=…] … [limit=…]` | one call; keys override the defaults |

Unknown directives, unknown keys, duplicate keys, non-32-bit values, entries
outside the window or not 4-byte aligned, writes that are misaligned or too
wide for their value, and an empty step list are rejected. `--check` prints
only the summary (`steps`, `writes`, entries, plan SHA-256); the normalized
plan is printed on stdout and never written into a tracked file.

## Results on this machine

Run with `--objects build/m2_replay` (the wide bank compiled before the
re-pin) and the real USA image from `dsd` (994,912 bytes, sha1 `c7bd3a50…`,
CTR-062 / CTR-070).

| Script | Outcome | Digest |
|---|---|---|
| `tools/m2/scripts/agreement.dqs` (2 steps) | `executed=0 faultparity=2 mismatched=0 result=PASS` | `0x82039C75` |
| `tools/m2/scripts/basic.dqs` (2 steps) | `executed=1 faultparity=1 mismatched=0 result=PASS` | `0x8E102E63` |

- The agreement script's two steps both stop at the first read outside the
  4 MiB window on both sides, with the fault-point registers, CPSR and memory
  equal (`fault_delta=1` because the bridge counts the faulting instruction).
- The basic script's first step now runs 66 instructions on both sides and the
  second stops at the same fault point. On the stored region the two sides
  diverged at the start body's first instruction and the memory hash differed,
  so the recorded `FAIL` (`0xC07728C7`) is **not reproduced**; the digests are
  image-dependent and do not carry over.
- Negative control: `--selfcheck` perturbs the reference seed of the first
  step and reports `perturbed reference detected=YES`, so the comparator is
  not vacuous.
- Skip paths: no ARM9 image → `exit 2` with `skip: …`; no bank → `exit 2`
  with `skip: …`; a malformed script → `exit 1` with its line and key.
  Nothing prints PASS when an input is missing.
- The runtime `skipped` outcome (the guest leaving the bank) is implemented
  and printed with its target, but none of these two scripts reached it; it
  was observed in `tools/m2/replay.cpp` (8 cases), whose rule this harness
  reuses.

## Limits

- Host only: no interrupts, timing, target CPU or game boot are modelled.
- A PASS is host evidence of agreement on the steps the script selects, not
  the M2 gate: the gate needs whole-game differential evidence, not two
  scripts, and the constructor closure (CTR-050) still lacks its table walk.
- The script cannot seed a switch object, so `func_0208da18`'s selectors are
  covered by `replay.cpp`, not here.
