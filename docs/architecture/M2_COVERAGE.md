# M2 coverage — banked versus entry-reachable

Status: **verified-host** for the report tool itself (2026-12-04, re-run on the
real USA image: 236 banked, 586 reset-path-reachable, 0
banked-not-reachable, 40.3%). The ratio is **not gate evidence**: it counts
generated bodies, not compared ones. Every one of the 236 reset-bank functions
is now inside the closure, so the closure no longer under-approximates the
reset bank. That is a statement about the seed manifest, not about the gate's
trace: comparing the executed set is CTR-050's replay, not this report.

Related records: `TASKS.md` CTR-016 / CTR-050 / CTR-064 / CTR-065 / CTR-066 /
CTR-067 / CTR-069, the M2 row in
`ROADMAP.md`, `docs/re/ARM9_ENTRY.md` section 2 (the closure), and
`docs/architecture/M2_DIFF.md` (the differential harness).

## Definitions

- **banked**: a function whose emitted generated body exists in one of the
  committed CTR-016 seed manifests (`tools/ctr016/arm9_wide_seeds.json`,
  `arm9_reset_seeds.json`, `itcm_reset_seeds.json`). Being listed means the
  emitter produced a body; it does **not** mean that body was compared.
- **entry-reachable**: a function named by the direct-branch plus
  PC-relative-literal closure from the crt0 entry at `0x02000800` on its own
  (321 / 8,087; the `351 / 8,420` figure is the same set *with* the pointer
  model), while the ratio's denominator below is the reset-path set (586)
  (`docs/re/ARM9_ENTRY.md` section 2), re-derived on the real image:
  321 functions and 8,087 instructions at depth 12 (300 / 6,867 at
  depth 6, 134 / 2,844 at depth 3, max depth 10). The decoder treats
  `pop {...,pc}` / `ldm ...,{...,pc}` as a return and `blx rN` as a call,
  and a body is clamped at its own decomp symbol end. Before that a body
  decoded through every return into the next function and a cold path
  past the symbol inflated the extent, and the figures this section used
  to quote were inflated that way.
- **reset-path-reachable**: the same walk plus the zero-terminated
  initializer table at `0x020EEB18` as roots, because the reset path calls
  each non-zero word (CTR-069; `--no-constructors` turns it off), plus every
  **named function pointer passed as a call argument** (see the pointer model
  below; `--no-pointers` turns it off). On the real image the 42 table
  targets and 113 named pointer arguments bring the set to 586 functions /
  12,896 instructions at depth 12 (493 / 11,895 without the pointer model,
  max depth 9; 475 / 10,988 is the table set at depth 6, not this one). It is the set the reset path executes, and it is still not
  execution. It is not a superset of the direct set (3 direct-only, 238
  table-only, 348 shared): a body decoded from a table or pointer root can
  run into an earlier-started body, so the roots change which decode wins.
- **coverage ratio**: 100 × (banked and entry-reachable) / entry-reachable.
- **bank coverage**: 100 × (banked and entry-reachable) / banked -- a
  different question from the ratio. They coincide only when the closure is at
  least the bank; the ITCM is the reversed case (ratio 100.0%, bank coverage
  23.7%), and the report now prints both (`ratio=...% coverage=...%`).

## The pointer model

Two runtime mechanisms install code pointers that no branch names, and both
are followed now:

- **`__cxa_vec_ctor`'s constructor argument.** The runtime helper's signature
  is `__cxa_vec_ctor(array, count, size, ctor, dtor)`, so a caller loads the
  constructor into `r3` (and the destructor into a stack slot) from a
  PC-relative literal. `func_0201C014` passes `func_0201C0E8` and
  `Model3D::Model3D` (`0x0207E23C`), `func_0203C2C0` passes `func_0203BE64`,
  `func_02003C80` passes `func_02003C3C`, `func_02028C8C` passes
  `func_02028CCC` and `__sinit_020E6420` passes `func_020A1FFC`, all at
  `bl 0x0200EE94` sites inside the closure.
- **The runtime-installed callback table.** A body the new edges bring in
  passes further callbacks the same way: `func_0201C0E8` calls
  `SPRSprite::Names::Reset` (`0x02048080`), and the table installs reach
  `StringList::StringList` (`0x020DFC2C`), `StringList::Reset`
  (`0x020DFC40`) and `StringList::StopLoad` (`0x020DFE88`). (Earlier records
  wrote these three as `0x0200DFC2C`/`C40`/`E88` — one extra hex zero. The
  typo is corrected here: the decomp's symbols are at `0x020DFC2C`,
  `0x020DFC40` and `0x020DFE88`, and with the correct addresses the image
  holds 25 branch references to them, including
  `StringList::StringList` from `0x02010A5C` and `0x020E4408`.)

The rule is: at a `bl`/`blx`, an `r0`-`r3` value that came from an
PC-relative literal and points at a **named** function start is a call target,
so the walk queues it as a body at depth + 1. The named-function bound is
deliberate: without the symbol map any in-image word in `r0`-`r3` can be data,
so `--no-pointers` (or running without `--symbols`) reproduces the older
closure. All 113 pointer edges are listed in the closure manifest.

## Numbers (2026-12-04, measured on the real image)

The closure was re-derived on the real USA image (`c7bd3a50…`, 994,912 B).
Two sets, because the initializer table and pointer arguments are different
kinds of edge:

| Closure | functions | instructions (depth 12) | max depth |
|---|---|---|---|
| direct roots + literals, no pointer model | 321 | 8,087 | 10 |
| direct roots + literals + pointer model | 351 | 8,420 | 10 |
| plus the initializer table at `0x020EEB18`, no pointer model | 493 | 11,895 | 9 |
| plus the initializer table and the pointer model | 586 | 12,896 | 9 |

Why the maximum depth falls from 10 to 9 when the table is followed
(measured with `reach_closure.walk`, not with the manifest):

- The 42 targets are roots at depth 0 beside the entry (the depth-0 row
  goes from 1 to 43), so a call chain that used to start below the entry
  is now reached from a depth-0 root. 36 of the 348 shared direct bodies
  change depth and none rises; the two bodies the direct set found at
  depth 10 (`0x0200CDA0`, `0x0200D158`) are at depth 7 in the table set.
- Depth is a **discovery distance**, not a code property: it is the
  breadth-first step count from the nearest root, so a shorter figure does
  not mean less reachable code (instructions rise, 8,420 -> 12,896).
- Before the 2026-12-04 return fix and symbol clamp (max depth 12 -> 8)
  the table set was **not** a superset either (100 direct-only, 278
  table-only, 1,337 shared), because a body that ran past a return also
  carried the clamp target's own edge.

Membership of CTR-050's banks in the reset-path set, not a count-only
assumption:

| Bank set | banked | reachable | banked-not-reachable | ratio |
|---|---|---|---|---|
| reset ARM9 (236) | 236 | 586 | **0** | **40.3%** |
| reset ARM9 + wide bank (262; one address is in both) | 262 | 586 | 26 | **40.3%** |

The count-only figure of 19.3% that earlier records quoted is **withdrawn**:
it assumed every banked function is in the closure, and its denominator was
itself the figure that the return fix replaced.

## Cross-checks (2026-12-04, before keeping the figures)

Against the decomp's exact-size ARM symbols
(`references/dqix-decomp/config/usa/arm9/symbols.txt`, 6,179 ARM starts) the
586 bodies are:

| Kind | Count |
|---|---|
| starts at a decomp ARM symbol with the same size | **254** |
| starts at a decomp ARM symbol, shorter than the symbol | **328** |
| no decomp ARM symbol at that start | **4** (`0x0200CAB0`, `0x0200CDA0`, `0x0200D158`, `0x020ED6C8`) |

No body is longer than its decomp symbol: `_fadd` is **0x21C** (the symbol's
own size) and `func_02000A1C` is **0x90** (also the symbol's size) once the
body is clamped at its symbol end. Before that clamp `_fadd` decoded its cold
`bmi 0x0200CAB0` path and reached 0x804 B, the same edge the gate records as
its escape; `0x0200CAB0` is now its own 4-byte body, not code inside
`_fadd`. The 328 shorter extents end at the return while the decomp's symbol
includes the post-return literal pool (the same data tails CTR-067 audits):
226 end at `pop {...,pc}` / `ldm ...,{...,pc}`, 55 at `bx rN` and 47
elsewhere, and 142 are followed by an in-image literal. The 4 with no decomp
ARM symbol are the tool's own body starts, not verified function starts.

Against the gate's executed set (the 236-function startup trace bank, all 236
of which are exact symbol+size matches): **all 236 are inside the closure**
(`banked=236 reachable=586 ratio=40.3% banked-not-reachable=0 coverage=100.0%`),
so the reset
bank is now a subset of the closure. (The trace comparison is CTR-050's; this
report compares the seed manifest.) It also
contains 350 bodies the replay did not execute before its stop: the replay
stops at the first unmapped I/O access (`0x04000100` at `0x020C8D74`), so
its set is a prefix of the static closure, not a contradiction. The gate's own escape record is now
a body: its `_fadd 0x0200B9C4 -> 0x0200CAB0` edge targets `0x0200CAB0`,
which the clamped walk discovers as a body start.

Why the old gap closed (measured 2026-12-04):

- Recognising `pop {...,pc}` / `ldm ...,{...,pc}` as a return recovered 26
  of the old 37 as real bodies: the over-extended bodies that swallowed
  their starts now end at the return (table bodies are 4-2,140 B now
  instead of up to 699,100 B). The symbol clamp recovered
  `AutoloadCallback` (`0x02000AAC`): it was `func_02000A1C`'s tail-call
  target, so it is now its own 4-byte body.
- The pointer model recovered the remaining 10: the 6 `__cxa_vec_ctor`
  constructor arguments, `SPRSprite::Names::Reset` through
  `func_0201C0E8`, and the three `StringList` methods through the
  runtime-installed table (the last three were the ones held open by the
  address typo above; with the decomp's real addresses they are ordinary
  bodies, and `TASKS.md` CTR-069's older "no static reference" paragraph
  is corrected).
- So no banked function is now outside the closure, and `banked-not-reachable`
  is 0 — a real result, not a suppressed check: the report still names any
  address the closure lacks, and the widened set is a superset by
  construction of the narrower one only where the roots do not change a
  decode.
- The ITCM bank is a **separate program** at `0x01FF8000` and its manifest pins
  the ITCM image (`d76b5a10…`). `coverage_report.py` refuses to validate it
  against an ARM9 closure (exit 2, "names image `c7bd3a50…`, not the expected
  `d76b5a10…`"), which is the correct guard: the ITCM needs its own closure,
  (`--roots`). Of its 27 wide-bank functions, 1 is inside this ARM9 closure
  (`func_0208E4BC`, `0x0208E4BC`) and 26 are outside. Its measured closure:
  seeded from the six ARM9 entry sites (`0x01FF85B8`, `0x01FF860C`,
  `0x01FF8810`, `0x01FF8F00`, `0x01FF96FC`, `0x01FF9718`) alone it is
  **8 / 70 at depth 1**; with the ITCM's own first function as the entry
  (`--entry 0x01FF8000 --roots ...`, the CLI example) it is **9 / 94**,
  adding `func_01ff8000` itself; one entry from `0x01FF8000` alone is
  1 / 24. So 9 of the 38-function bank are inside (23.7%) and the 29
  `VRAMStagingManager` methods need runtime vtables. Its report prints
  `ratio=100.0% coverage=23.7%`: the ratio is banked/reachable (9/9) and the
  coverage is reachable/banked (9/38), so only the second is bank coverage.
- Both figures are static and depth-bounded: reachability in the decoded
  control-flow graph plus named function pointers, not execution, and not a
  count of functions that run.

## What the ratio is not

- It is not the M2 gate. A banked function's generated body may itself be
  unverified where its manifest entry is a seed rather than a replayed case; the
  per-function replay covers 27 functions (`tools/m2/replay.cpp`) and the scripted
  harness covers two scripts (`docs/architecture/M2_DIFF.md`).
- The gate's PASS now runs on the **pinned real image** (`c7bd3a50…`,
  CTR-062 / CTR-070): 236 ARM9 + 38 ITCM functions, stop `0x020C8D74`,
  523,055 instructions, all checks PASS. The stored region (`62bf5719…`)
  is still not the gate's input.
- A higher ratio is not progress towards a PASS by itself: it is the size of the
  set a future gate would have to compare.

## How to re-run

```bash
# counts only, no closure file: membership is assumed, not checked
python3 tools/ctr016/coverage_report.py \
    --bank tools/ctr016/arm9_reset_seeds.json \
    --reachable-count 321   # the direct set; the report's denominator is 586

# the reset-path closure (the tool follows the initializer table and the
# named pointer arguments by default; `--no-constructors` reproduces the
# direct-branch set and `--no-pointers` the closure without the pointer
# model; `--symbols` clamps each body at its decomp symbol end)
python3 tools/ctr016/reach_closure.py --arm9 arm9.bin --depth 12 \
    --symbols symbols.txt --out /tmp/arm9-closure.json

# with a closure file produced outside the repository
# one image identity per run: the ITCM manifest pins another image and is
# refused here (that guard is correct, not a bug)
python3 tools/ctr016/coverage_report.py \
    --bank tools/ctr016/arm9_reset_seeds.json \
    --bank tools/ctr016/arm9_wide_seeds.json \
    --reachable /tmp/arm9-closure.json \
    --expect-image-sha1 c7bd3a50bb95fcd0f4b8469d509718c549ffabc1

python3 -m unittest discover -s tools/tests -p 'test_coverage_report.py'
```

A closure file has the shape
`{"image_sha1", "load_address", "size", "entry", "depth_limit", "roots":
[<addr>...], "functions": [{"addr", "size", "name"}], "counts": {...},
"symbol_clamp": <count>, "pointers": <count>, "transfers": [{"from", "at",
"to", "region"}], "constructor_table": {"address", "entries"} | null}` (the
CLI prints `transfers N roots N`, and `--region NAME:START:SIZE` adds an
out-of-image
region such as the ITCM) and is written outside this repository: it
names game functions, so only counts belong in tracked files.
`--floor PERCENT` exits 1 below the floor; an empty or malformed closure, a
duplicated address inside one closure, and a manifest that disagrees with
`--expect-image-sha1` are refused with exit 2.

## Limits

- The tool reads names, addresses and sizes only; it never opens game bytes, never
  disassembles and never prints string contents.
- Reachability is static and bounded: a deeper traversal, a branch inside another
  function, or a literal value that is data rather than code can change the 586
  figure. It is not a count of functions that run in the game.
- The pointer model follows only pointers to *named* functions; a stub installed
  through an unnamed slot stays outside, and the 4 no-symbol bodies above are
  the tool's own starts, not decomp symbols.
