# Project state

Updated: 2026-12-08. Branch `main`, fresh local history starting at `593f9cb`;
the old `freebuff/710e3da86c73d0f2ad8b4a7a` history was not transferred and was
deliberately not recreated. The `origin` remote is
`https://github.com/ojsaucer/DQIX-3DS.git`; it is **public**, not private as
this file said before 2026-12-07 (GitHub API, 2026-12-07: `"private": false`),
and `main` is pushed there as a backup on the owner's request (OA-021 decides
whether it should stay public). Every CI job is blocked before it starts by an
account billing lock (OA-003). A preview install page was deployed earlier from
the hosted workspace (see "What exists").

## Current position (2026-12-08, CTR-268)

The single status line for the bank loop; everything else here is history.

- **Shipped bank:** 654 ARM9 functions, **63,108 B = 6.343%** of the 994,912 B
  window, plus the ITCM bank's 38 functions / 5,596 B = 0.562%, together
  **68,704 B = 6.906%**. CTR-271 banked `CartridgeReadContextLoop`
  (`0x020D0F74`); CTR-272 banked the first **Thumb** frontier, `WaitByLoop`
  (`0x02000466`, `swi #3` / `bx lr`), and taught the seeder to take one;
  CTR-273 banked `func_020ce39c` + 2 callees, `func_020ce1d8` and the Thumb
  LZ77 thunk, added BIOS LZ77 (SWI 0x11/0x12) and the IRQ-gate fields that
  show the guest waits with `ime 0`, `ie 0x40000`, `if 0`. CTR-274 read that
  block's literals: it polls **IME (0x04000208) until it reads 0**, so it is
  an interrupt-mask handshake, not a buffer wait, and the run ends on its
  frame budget (600 frames × ~3.9 steps × 16,384 insns ≈ 38.3M) instead.
  CTR-275 then found the honest gap behind `irq 0`: the IRQ model advances
  timers only and has **no VBlank source**, so a VBlank interrupt cannot be
  raised at all; IME itself is guest-writable and modelled. CTR-276 added
  DISPSTAT (`0x04000004`) and the VBlank tick; CTR-277 banked the guest's
  `VBlankIntrWait` thunk and models **SWI 5 as a halt** (no instruction retires,
  IME held at 0, resume on a matching IF bit). The run length is now read from
  `/3ds/dqix3ds/frames.txt` (default 600, max 20,000) with a progress snapshot
  every 100 frames. CTR-270 added `func_0208d9e8` and
  `func_0208d994` (the smoke entry that faulted on hardware before any
  instruction); Azahar and then the console run that path to its return, 46
  instructions, `fault_pc 0xFFFF0000`.
   Measured from the emitted TOML by
  `tools/ctr016/emitted_coverage.py`, printed by the emit script itself
  (CTR-251, CTR-256), and it reproduces from `tools/ctr016/arm9_reset_seeds.json`
  at `HEAD`. The older `65,712 B / 7.167%` pair did not reproduce and is retired
  (CTR-259).
- **Build turnaround (CTR-265, CTR-266), measured on this machine:** the bank
  body is emitted as 8 shards (`--shards 8 --stable-address-shards`), the
  makefile now passes `-j$(JOBS)` to the sub-make that does the work (before
  that, `-j8` started one job and the whole bank compiled on one core), and
  only `report main model_view spr_view update` depend on the build-id stamp.
  A cold bank build is **563 s** against about 32 min for the single 19 MB body;
  a re-emit with unchanged sources then `make` is **6 s, 0 compiles**; a
  build-id change is **10 s, 5 objects**. Figures regenerate with
  `tools/ctr016/build_stats.py`; method in
  `docs/architecture/BUILD_PERFORMANCE.md`.
- **Icon and banner (CTR-269), verified on the console:** the HOME menu shows
  the owner's 48x48 IX icon, and the `.cia` carries his 256x128 banner in the
  ExeFS `banner` file (the SMDH has no banner field). The first attempt still
  showed the placeholder because the HOME menu caches a replaced title's icon and
  his screen was the older M1 package; deleting the title and restarting fixed
  it. `tools/ctr016/smdh_check.py` compares the embedded icon with the PNG.
- **Render integration point (CTR-267):** defined in
  `docs/architecture/RENDER_INTEGRATION.md`, with the first piece landed —
  `dq_render_guest_copy` stages draw data through the guest bus and verifies the
  read-back, so the renderer can decode from guest memory instead of a file.
  No guest-side render call runs yet.
- **The reset closure is complete** (CTR-260): a depth-14 reachable walk from
  `0x020CD5D4` finds one body, `0x020ED6C8+0x28`, which is now banked. Growth now
  comes from new roots: CTR-262 banked the seven jump-table arms cited inside
  `func_020ed6c8` (nine functions), and a scan of the banked bodies found 71 such
  unbanked pointer words, 17 of them real prologues, as the next root pool.
- **A missing runtime slot fails the emit** (CTR-264):
  `tools/ctr016/runtime_slots.py` checks the emitted bank's `runtime_*` calls
  against the declared ABI and `scripts/emit_target_bank.sh` refuses the bank if
  one is absent. 29 used, 71 declared, none missing.
- **Graphics (CTR-258, CTR-261):** all six shapes of `data/enemy/z077a_e2.chr`
  are decoded and drawn, each with the texture and palette its own material
  pairs with, and each with its own frame digest in Azahar (shape 0 takes
  `z028b_02` palette 1; shapes 1-5 take `z028b_00` palette 0). `verified-emulator`,
  not hardware.
- **Last hardware report** `40203a7-dirty`   (installed package, collected
  2026-12-08 18:17, the icon-and-banner build): presentation `pass`, 600 frames,
  3 missed, mean 17,488 µs, max 367,578 µs. Guest `itcm-reset`, `pc 0x020D0F74`, **no fault**, 25 step
  slices / 403,215 instructions / **2,376 dispatches** (`itcm-reset: 397`,
  `arm9-reset: 1,978`) in an 853,943 µs slice, `irq 0`. Newer (`5b3b537-dirty`):
  27 executed, 2,388 dispatches, 403,588 instructions, `uncovered 580`, and a
  real `dispatch` fault at `0x02000466` — `WaitByLoop`, a 4-byte Thumb leaf —
  so the next frontier is named. The guest ran only 25
  of 604 steps because its PC left the bank; `guest.uncovered` now counts those
  steps instead of hiding them (CTR-271). The previous report
  (`dcc36de`) had 653 dispatches and stopped at `0x020CD5D4`, so the widened
  bank runs about 3.6x the dispatches to the same stop point with no fault. The
  smoke entry `0x0208D9E8` still faults with `dispatch` before any instruction
  (insns 0) — that path was not part of the batch.
- **Graphics:** a game model's decoded mesh **and** its `TEX0` texture now go
  through this port's own PICA200 path. Azahar draws `polygon0` of
  `data/enemy/z077a_e2.chr` textured, and the view's on-card digests equal the
  host tool's exactly (`0xB4AE539566532792` vertices, `0x6DAD3A9A36733095`
  texels). `verified-emulator`, not hardware (CTR-258).
- **Bank expansion is batched:** `tools/ctr016/seed_batch.py` takes the nearest
  reachable functions from the reset closure (`--reachable --from <frontier>`),
  refuses any overlap, and records a reason per function. One rebuild now buys
  a subsystem, not a function. The closure is now fully banked (CTR-260), so the
  next batch needs a new root rather than a deeper walk.
- **Interrupts (CTR-254):** production and the host harness now share one entry,
  `dq_guest_irq_enter`; the IRQ lands on the guest handler at `DTCM+0x3FFC` and
  the vector-table stub is gone.   DTCM is modelled at `0x027E0000` with the
  `0x02400000` mirror split around it, and a Thumb interrupt returns to
  `interrupted + 2`. Host tests: **276,877 checks, 0 failures**.
- **Graphics (CTR-255, CTR-257):** textured NSBMD works headlessly end to end.
  Shape entries are relative to the shape **dictionary** and the display list
  hangs off the shape record's `+0x08` (both measured); `MTX_SCALE` takes three
  parameters. Of 150 BMD0 containers **113 decode a mesh** (4,055 triangles; the
  other 37 have no shapes) and **51 decode a material's texture to RGBA8** —
  formats 3/6/4 — because the texture set is the BMD0's own **TEX0** chunk, not
  a `BTX0` (there are none under `data/`). The other 62 have flat-colour
  materials with no texture pairing.
- **Tests:** host suite **276,854 checks, 0 failures**; python **629 tests OK
  (17 skipped)**, seven of them new for the batch rules.
- **Next:** a device run of this 438-function package to see which frontier the
  guest reaches next, and the list-base fix that unblocks textured geometry.

## First hardware-verified PICA200 frame (2026-12-08, CTR-175)

The sprite view now works on the console: a real game sprite
(`data/ani/al_qu.spr` from the owner's USA dump, 494 B) is decoded on the device,
uploaded into a `GPU_RGBA8` texture and drawn through citro2d, with its
transparent margin showing the cleared background. The top screen printed
`24x24 rgba_fnv=0xA0AC41079DF7A2EB` — the value the host decoder computes for the
same file — and `bottom framebuffer RGB565 -> BGR8`, a line that only exists in
the package built for CTR-174, so the build that produced the result is named.

This is the first time game-derived pixels have gone through this port's own
PICA200 path and been seen on the console. Three separate defects had to fall
before it: the sprite piece layout (CTR-170), the GPU texture layout, which is
A,B,G,R inside 8x8 Morton blocks and is byte-identical to what devkitPro's
`tex3ds` emits (CTR-173), and the bottom framebuffer's 2-vs-4 bytes per pixel
mismatch with what citro2d presents (CTR-174).

What this does **not** establish: any timing (the view carries no clock
instrumentation, and it does not request the 804 MHz speedup, so no clock mode is
claimed for it), any sprite other than that one, or the background colour as
rendered — the photo reads brighter than the `24,24,40` the code clears to.

## Console reports for build `2397cce` (2026-12-08, CTR-198)

The owner installed the CIA and ran it twice; the console's own documents came
back over the card's FTP server and are tracked under `benchmarks/`.

| Run | Frames | p50/p95/p99 | mean | spread | missed |
|---|---|---|---|---|---|
| `dqix3ds-report.json` | 600 | 16,750 µs | 16,706 µs | 16,685–16,729 µs | 0 |
| `dqix3ds-report.prev.json` | 600 | 16,750 µs | 16,706 µs | 16,697–16,717 µs | 0 |

Device `new3ds_xl`, launch `cia`, app memory 126,976 kB (124 MB mode), 804 MHz
requested and enabled, top console / bottom RGB565, workload
`synthetic-4:3-pattern-600f`. All three digests are identical across the two
runs, and `scripts/check_m2_gate.sh` accepts the trace/report pair as
`consistent`.

The report's `entry` object is the first console measurement of the reset
entry: 1000 instructions (the configured budget), stop/`budget` at
`0x02000958`, IME 0 — past the VCOUNT poll and the CP15 setup that stopped it
at `0x02000AB0` before the guest CP15 model existed, inside the crt0's first
16 KiB word-fill loop. It is a truncation, not a fault.

This package links no bank, so its frame loop has nothing to execute and
retires zero guest instructions. The bank-linked package has since run — see
the `9ae2260` section below.

## Console report for build `9ae2260` (2026-12-08, CTR-199)

The bank-linked package (`/cias/dqix3ds-bank.cia`, 1,659,840 B, build
`9ae2260`) is the first bank build the console ran. Device `new3ds_xl`, launch
`cia`, app memory 126,976 kB, 804 MHz requested and enabled, top console /
bottom RGB565, workload `synthetic-4:3-pattern-600f`, 600 frames: `pass`, 0
missed steps, p50/p95/p99 16,750 µs, mean 16,706 µs, digests identical to the
no-bank run. `scripts/check_m2_gate.sh` → `consistent`, exit 0.

The frame loop retired **zero** guest instructions:

| bank | steps | executed | insns | irq |
|---|---|---|---|---|
| `ctr016-wide` | 600 | 0 | 0 | 0 |

`entry`: `pc 0x02000800`, `executed 0`, `fault dispatch`, `fault_pc
0x02000854`, `ime 0`. The linked bank covers `0x02000800`, so the entry hands
off to generated code on its first instruction; that body ends at `0x0200084C`
with `b 0x02000854`, and the bank has no block there (its dispatch table
resumes at `0x02000954`). The dispatch fault leaves the guest on that
uncovered PC, which is why every frame step advances time and executes
nothing.

Evidence: `benchmarks/2026-12-08-dqix3ds-report.cia-9ae2260.json`,
`…-report.prev.cia-9ae2260.json` and `…-trace.cia-9ae2260.json`. The `.prev`
document is the `2397cce` run the card still held, so it carries no `guest`
object.

## Bank coverage fix (2026-12-08, CTR-200)

The bank in the `9ae2260` package could not execute: its `Entry` body stopped
at `0x0200084C`. The pinned exact-size boundary patch had never been applied,
because `git apply` ran inside the extracted tree — which sits under this
repository's work tree — so git resolved the patch paths against the outer
repo root and skipped every hunk with exit 0. Both scripts now use `patch -p1`.

| | before | after |
|---|---|---|
| dispatch rows | 4,333 | 8,726 |
| `Entry` rows | 20 | 76 (`0x02000800`–`0x02000930`) |
| row at `0x02000854` | absent | present |

The fuller body needed `runtime_mrs_spsr`, `runtime_msr_spsr` and
`runtime_write_user_reg`; they are implemented in `src/core/generated_runtime.c`
with a host test. Host suite 276,066 checks / 0 failures (276,078 with the real
image), and the reset-path gate passes with 585,648 instructions identical on
both sides and `misses=0`.

Package: `build/bank/cia/dqix3ds-bank.cia`, 2,852,288 B, sha256 `7ce54cc5…`,
build `7a43dd0`, uploaded to `/cias/dqix3ds-bank.cia` (read-back identical).

### The console ran it (2026-12-08): guest code retires, then stops at ITCM

`new3ds_xl`, launch `cia`, 126,976 kB, 804 MHz, workload
`synthetic-4:3-pattern-600f`, build `7a43dd0`: 600 frames, `pass`,
`scripts/check_m2_gate.sh` → `consistent`.

| bank | steps | executed | insns | irq |
|---|---|---|---|---|
| `ctr016-wide` | 603 | 1 | 385,648 | 0 |

`entry` is `pc 0x02000800`, `executed 0`, `fault none`: the interpreted entry
hands off to generated code on its first instruction and the bank's own
200,000-instruction budget ends that run without a fault. 200,000 + 385,648 =
585,648, exactly the host reset-path gate's count, which ends at `0x01FF96D4`
— the first branch target outside the ARM9 bank, in ITCM code. The frame loop
then starts every step on that uncovered PC, so `executed` stays 1.

The slice cost the whole frame: `max_us 200,497` (12x the 16,750 µs budget),
1 missed frame, 8 dropped steps, mean 17,013 µs; p50/p95/p99 unchanged.

Evidence: `benchmarks/2026-12-08-dqix3ds-report.cia-7a43dd0.json` and its
`.prev`/trace companions. Next: link the ITCM bank beside the ARM9 bank, and
carry the loop's guest PC and fault in the `guest` object.

## Interrupt stack resolved from the guest image (2026-12-08, CTR-211)

With card + BIOS9 mapped the reset path runs **601,346 instructions** and both
sides agree exactly (`completion=PASS`, all categories PASS), parking with a
pending interrupt (`ie=if=0x00040000`, `ime=1`, `irqs=0`).

Delivering it (`--irq-entry`) now agrees exactly, at the same instruction on
both halves: `gen_pc=ref_pc=0x020CAF0C` at 601,327, `registers/cpsr/memory/
dispatch/completion/insns` all **PASS** (601,328/601,328), both ending at
`0x01FF8004` in IRQ mode with LR `0x020CAF10`.

That came from one rule: **before any instruction**, tested through the
per-instruction hook the emitted body already runs (`runtime_should_yield`),
which latches the boundary and unwinds to the driver, where the exception is
taken. The reference tests the same condition at the same place, and the
return-address off-by-one (the generated half built LR one instruction early)
is gone.

The run used to stop on `unmapped io: addr=0xFFFFFFFC pc=0x01FF8004`: the
guest's ITCM IRQ trampoline pushes to an unset IRQ-mode stack. Measured cause
(CTR-210): the guest *does* set SP_irq, at `0x02000830`–`0x02000850`, but that
block sits after `bl 0x02000AB0` at `0x02000814` and the run never reaches it
(`sw_to_irq=0`, all three banked SPs 0). Both consumers of SP_irq expect the
**firmware** to have supplied it — the BIOS9 entry `0xFFFF0274` pushes first,
and so does the guest trampoline at `0x01FF8000` — and that value is not in any
file this project holds. The port refuses the entry by name
(`refused=no-irq-stack`) and resumes rather than executing into 0xFFFFFFFC.

**Resolved (CTR-211):** the crt0's own arithmetic is the evidence — DTCM base
`0x027E0000` from `[0x02000930]`, `+0x3FC0`, `-0x40`, `-4`, bit-2 alignment —
which gives **SP_irq = 0x027E3F7C**. `dq_guest_irq_stack_from_constants()` holds
that arithmetic once and serves both the harness and the CTR runtime's
`take_irq()`. With it the run takes the interrupt at `0x020CAF0C` (601,327) on
both halves, the guest's trampoline pushes to `0x027E3F7C`, the handler
**acknowledges** the request (`IF 0x00040000 → 0`), the memory hash moves to
`A616C437` identically on both sides, and the run advances to **601,349
instructions**, stopping on a dispatch miss at the new boundary `0x020CAF1C`
with every comparison passing. The interrupt is executed and handled; its
**return** is the next thing to reach.

## Card window (2026-12-08, CTR-206)

The runtime serves card reads from `0x08000000` out of a file the owner puts on
the SD card (`/3ds/dqix3ds/rom.nds`), as a read-only bus region with counted
reads and refusals. The package contains no game bytes; a missing file is an
unmapped access, not zeroes. The report carries
`card {present,size,reads,refused}`, so the next console run says whether the
stall at the card-header DMA is gone. Host: 276,165 checks, 0 failures. Package
`37d54f4`, sha256 `dce1904c…`, awaiting OA-030 (install + ROM on SD).

## The reset path completes (2026-12-08, CTR-205)

With the card image mapped (`check_reset_path.sh --card …(USA).nds`) the ARM9 +
ITCM banks run the whole reset path to a terminal stop and match the reference
exactly: **600,262 instructions**, PC `0x020CA41C`, memory hash `6F4F798B`,
`registers/cpsr/memory/dispatch/completion/insns` all PASS.

Without the card the same run stalls: the guest's synchronous DMA reads the ROM
header at `0x08000080`, the bus refuses it (`refused=access at=0x08000080 w=0`),
enable never clears, and the guest spins at the `0x020C9D58` poll. CTR-202's
hardware 2.4 M instructions were that spin, not startup progress.

Next stop, also named: `unmapped io: addr=0xFFFF0020 pc=0x020CA41C` — a BIOS9
window read, which needs a BIOS9 dump rather than more banking.

## Frame budget and dispatch frequency (2026-12-08, CTR-204)

Dispatch frequency, measured on the gate's generated run: 593 resolved entries
for 2,000,000 instructions, **3,373 instructions per dispatch**. A linear scan
of 8,726 rows per dispatch is therefore ~1 % of the per-instruction cost, so
the lookup is not the bottleneck and the 0.499 µs lives in the emitted body.

The 4,096-instruction step cap measured 2,043 µs of a 16,750 µs frame with 0
dropped steps and a 16,753 µs maximum, so the cap was limiting progress, not
the frame. `DQ_GUEST_MAX_SLICE_INSNS` is **16,384** (≈8.2 ms at 0.499 µs per
instruction) for 4× guest progress per frame, with the next report's max, p99
and dropped count deciding whether it holds.

Memory is measured, not assumed: `osGetMemRegionSize/Free(MEMREGION_APPLICATION)`
and `linearSpaceFree()` fill the device block (CTR-202: 126,976 KB app region,
0 KB free, 0 KB linear free at probe time).

## What the emitted bank costs (2026-12-08, CTR-203)

`tools/ctr016/check_emitted_bank_cost.sh` counts the per-instruction shape of
an emitted bank. The paired bank behind the 2.0 MIPS measurement carries the
stock scaffolding on all 10,125 of its guest instructions:

| feature | call sites |
|---|---:|
| `++g_insn_count` (global counter) | 10,125 |
| `runtime_should_yield()` check | 10,113 |
| `g_insn_hook_armed` check | 10,125 |
| PC store | 23,326 |
| `nds_code_numc()` timing | 10,125 |
| `runtime_mem_cycles` | 4,957 |
| `runtime_tick` | 12,529 |

Verdict `scaffolding`: the CTR-170/171 lean transforms (55.3, then 27.5 ARM
instructions per guest instruction) were measured on a 27-function probe bank
and were never carried into the emitter this project drives, so no shipped
package has them. Separately, `rows_lookup` scans every row linearly (8,726
ARM9, 1,399 ITCM) although the emitted table is address-sorted.

The report now proves which banks ran: `guest.banks` counts dispatches per
registered bank id, and `guest.dispatches` gives instructions per block entry,
so the next measurement can size the lookup against the emitted code instead
of guessing.

## Paired banks on hardware (2026-12-08, CTR-202)

Report `046dd16` from the owner's new3ds_xl, launch `cia`, speedup on, 804 MHz:
the guest ran **600/600 steps, 2,457,600 instructions**, ended at
`pc 0x020CADD8` in ARM mode with **no fault and no IRQ entries**, having passed
both `0x01FF96D4` (the ARM9-only stop) and the `0x020C9D58` bounded wait. No
dispatch failed to resolve, so the ITCM table executed (the crt0's ITCM call
would otherwise fault; host gate shows the return at `r14=0x01FF8524`).

| measure | value |
|---|---|
| throughput | 2.005 M instructions/s (0.499 µs/insn) |
| per step | 4,096 — the cap is binding on every step |
| guest work per frame | 2,043 µs of 16,750 (12 %) |
| frame | 600 frames, 0 dropped, 1 missed, mean 16,707 µs, max 16,753 |
| digests | cpu `8cdbc2d8…`, memory `50584329…`, render `7804042c…` |

At 0.499 µs per instruction the whole 16.7 ms budget buys ~33.5k instructions
against the ~558k a 33.5 MHz frame wants, so the loop is ~17× short of real
time: per-instruction cost is the next blocker (CTR-202, objective 5).

## Paired banks (2026-12-08, CTR-201)

ARM9 and ITCM are emitted from their pinned images in one pass and both are
registered: the ITCM table is a weak symbol, so linking it registers a second
bank through the same row lookup and omitting it still links.

| bank | functions | dispatch rows |
|---|---|---|
| ARM9 reset | 315 | 8,726 (`Entry` 76, `0x02000854` present) |
| ITCM | 38 | 1,399 |

The two-bank reset gate retires the full 2,000,000-instruction budget and ends
at `0x020C9D58` with `ime=1`, `ie=0x00040000`, `if=0` and `r14=0x01FF8524` (a
return into ITCM) — a bounded interrupt wait, not a coverage miss. Registers,
CPSR, memory and dispatch compare PASS; `completion` is the one FAIL, at that
wait, which is objective 4's IRQ-boundary question.

The `guest` object now carries `pc`, `mode`, `fault`, `fault_pc` and
`slice_us`, so the console names its own stall and its own throughput
(`insns / slice_us`). One step is capped at 4,096 instructions
(`DQ_GUEST_MAX_SLICE_INSNS`) after a single 385,648-instruction slice cost
200 ms of a frame.

Package: `build/bank/cia/dqix3ds-bank.cia`, 3,303,360 B, sha256 `aa6c3fc4…`,
build `046dd16`, uploaded to `/cias/dqix3ds-bank.cia` (read-back identical).

## Backup and restore (verified 2026-12-07)

`origin` holds `main` and is the backup. A fresh clone from it was built and
checked in a temp folder: `git ls-files -s` matches this working copy's index
exactly (328 entries), `git fsck --full --strict` is clean, the checkout has no
dirty or untracked path, and after the two documented external steps
`make -f Makefile.host check` passes — **274,374 checks, 0 failures** and
**622 tests OK (29 skipped)** — with `scripts/check_records_artifacts.sh` PASS
and `sha256sum -c dist/SHA256SUMS` 4/4 OK (`dqix3ds.elf` restores as
`ffb05f3c…`, the recorded link).

```bash
git clone https://github.com/ojsaucer/DQIX-3DS.git dqix3ds && cd dqix3ds
bash scripts/bootstrap_references.sh
git clone --recurse-submodules https://github.com/mstan/ndsrecomp.git references/ndsrecomp
git -C references/ndsrecomp checkout 60f6652e815a5b07e5ba63457ec951e65ffcb75d
git -C references/ndsrecomp submodule update --init --recursive
make -f Makefile.host check
```

`references/` is third-party code and is never committed (`REFERENCES.md` pins
it), so those two checkouts are the only inputs a clone must fetch. The game
image the CTR-016 gate plays is the owner's ROM-derived `arm9.bin` and stays
local by contract, so that gate is not runnable from a clone alone — by design.
`build/`, `roms/`, `savs/` and three regenerated metadata files (`build-id.txt`,
`dist/update.json`, `site/public/update.json`) are local in the same way.

Three restore defects this proof found, now fixed: the two M2 smoke packages
were named by the records and the checksum manifest but git-ignored, so the
records gate failed in a clone; `dist/SHA256SUMS` came back CRLF under a Windows
`core.autocrlf` checkout and broke `sha256sum -c`; and four tests built their
helper with an absolute `make` target, which has no rule until the binary
already exists. The packages and the linked `dqix3ds.elf` are tracked now,
`.gitattributes` pins the manifest to LF and marks the packages binary, and the
tests build a repo-relative target.

## Environment

Local rows were measured here this session; the toolchain and network rows
describe the earlier hosted Linux workspace and were not re-verified on this
machine.

| Item | Value |
|---|---|
| Host | local Windows PC (Git Bash); the project now runs here, not on the hosted VM |
| Python | 3.14 (MSYS2, host suite) and 3.11.9 (direct shell) |
| Host C compiler | clang/LLVM and devkitARM 16.1 available; host C suite passes via `Makefile.host`; ARMv6K probes compiled locally |
| devkitARM (target link) | GCC 16.1.0, from `devkitpro/devkitarm:latest` on Docker Hub, image digest `sha256:15b79ce7…f0761b`, exported with crane 0.22.1 |
| libctru / 3ds tools (target link) | as shipped in that image (`libctru.a`, `3dsxtool`, `smdhtool`) |
| ARM compiler (independent audit) | xpack arm-none-eabi-gcc 15.2.1, sha256 `da6a49ad…1ff6` |
| Network | github.com and Docker Hub reachable; `pkg/downloads/apt.devkitpro.org` and ghcr.io return 403 |

## Verified results

The Python tools, overlay/ELF audits, recompiler host harness and the host C
suite were executed on this machine. The host suite now runs under Git Bash
through MSYS2 Python and LLVM clang.

```
$ make -f Makefile.host check
195025 checks, 0 failures

$ python3 -m unittest discover -s tools/tests
Ran 543 tests ... OK  # + overlay, opcode, ELF-attribute, block-bank, boot, SB2 models

$ python3 tools/dqixscript.py --dir <extracted data/scenario>
scripts      43395 (0 failed)
instructions 206545   opcodes distinct 8
string refs  231790   null 9040   data bytes 72593796

$ python3 tools/dqixscript.py --dir <extracted> --strings <temp outside project>
refs         222750  null 9040
strings      190422 unique per script, 40054 distinct
length       min 4  median 244  max 2375
bytes        72403374
# 43,395 files + manifest, all 43,395 hashes re-verified, 0 mismatches

$ python3 tools/dqixopcodes.py --dir <extracted data/scenario>
scripts      43395 (0 failed)
families     message_bank 135  message_entries 35  talk 42305  talk_debug_quest 920
# 0x0067 = message.entry (cmt/questmsg code-read); 0x0066 = count in banks, bookshelf entry otherwise

$ ./scripts/check_arm.sh
core: 16 objects; Tag_CPU_arch v6K; Tag_FP_arch VFPv2; VFP args
forbidden instruction scan: clean

$ make              # devkitARM 16.1.0
built ... dqix3ds.smdh
linking dqix3ds.elf
built ... dqix3ds.3dsx

$ DQIX_ARM9_BIN=<arm9.bin> DQIX_ITCM_BIN=<itcm.bin> tools/ctr016/check_reset_path.sh
# Run on the real USA image (994,912 B, SHA-1 c7bd3a50…). I/O model per
# docs/re/ARM9_ENTRY.md §4: VCOUNT + IME only, every other address
# recorded as unmapped. Both banks cover the path, so the miss run ends at
# the first unmapped device and the script derives that PC as the stop. The
# IPC init is compared exactly (523,055 instructions, all checks PASS)
# through its poll to 0x04000100 at 0x020C8D74.
reset-path gate: derived stop 0x020C8D74 and 30 dispatch entries from the miss run
[finder] functions=236 (arm=236 thumb=0) indirect=323 undefined=2
[finder] functions=38 (arm=38 thumb=0) indirect=71 undefined=0
unmapped io: addr=0x04000100 pc=0x020C8D74
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
completion=PASS insns=PASS (523055/523055)
CTR-016 exact-size boundary: PASS
# reset path through the unlabelled 0x0208660C (extent 0x16c from the
# matching symbols), entry 1's constructor func_0201c014 (0xd4), all 42
# constructor-table initializers 0x020E5920...0x020E68F4, the constructor
# call-tree closure they execute, and the ITCM module that closure calls,
# each pinned in both references; 213 ARM9 functions plus 38 ITCM functions
# (251 banked bodies), 51 unsupported extents, tail audit 51/51.
# The ARM9 and ITCM are separate programs with separate dispatch tables; the
# harness resolves either. The ITCM's ARM9 calls, func_020d84f8 (0x2c, whose
# CP15 clean/invalidate is a no-op on both sides) and the StringList
# constructor closure (StringList::StringList/Reset/StopLoad plus
# BackgroundLoader::GetInstance) execute and compare; main is banked and
# the trace-derived closure is banked too (236 functions: 14 SDK seeds
# that never execute were cut and the 8 executed bodies added). The stop
# is the instruction after the first unmapped I/O access (0x04000100 at
# 0x020C8D74); the IPC zero-init poll body is not a bank seed because the
# poll is a timing wait on the IPC peer (queued). Finder undefined=2.
# Constructor survey in
# docs/re/CTR050_CTOR_TABLE.md, closure in CTR050_RESET_CLOSURE.md
```

| Artifact | Size | Notes |
|---|---|---|
| `dqix3ds.3dsx` | 273,620 B | project-root link, rebuilt 2026-12-08 07:55; supersedes the 246,628 B copy in `dist/`, which is the 2026-12-07 link and still the file `dist/SHA256SUMS` pins by bare name; sha256 `af4b3f3add58a275a169a08a12f9681d4eaf5d526fd945bbd7f811042e31db98` |
| `dist/dqix3ds.cia` | 200,128 B | rebuilt 2026-12-08 from the current `dqix3ds.elf` with `scripts/build_cia.sh`; `dist/update.json` carries the same `build_id` `2397cce`; the owner installed and ran this package on 2026-12-08 — the console's own report says `launch: cia`, `build_id: 2397cce` (CTR-198); sha256 `2327a002f82b959dbdd244eadca044c4c2119e27ad3ea0a9bb206dff5adc4958` |
| `dist/qr-install.png` | 530 B | QR v5/ECC-M (70 chars) of the hosted CIA URL, regenerated 2026-12-05; the URL did not move, so it still points at the same file name |
| `dist/dqix3ds-source.zip` | 162,383 B | source archive; **stale** (built 2026-12-02): `scripts/make_source_zip.sh` needs `zip`, which is not installed on this PC, so it predates the calibrated touch mapping |
| `dqix3ds.elf` | 2,381,504 B | linked 2026-12-08 07:55 (CTR-176 build stamp; `Tag_CPU_arch v6K`, `Tag_FP_arch VFPv2`), sha256 `b7b03ff5387f7e1122d43ade0d6ebd6717197525db02658fa6255666368bdd0e` |
| `dist/dqix3ds-smoke.3dsx` | 216,912 B | the M2 smoke build's 3DSX, last built 2026-12-04, sha256 `adfbb3139ee874d10eee7d8d3458680a77b7b87d7a656b4fd36e63b19f8b5365`; **local only, not distributed** (CTR-167): it was linked with `SMOKE_BANK`, so it contains recompiled code generated from the owner's ROM. It predates CTR-061 and M2-157, so it is not the current link |
| `.text` / `.data` / `.bss` | 191,060 / 7,600 / 5,176,856 B | |
| `dist/dqix3ds-smoke.cia` | 177,088 B | M2 smoke build, title `0x000400000F093300`; rebuilt 2026-12-05 from HEAD, sha256 `d509fb1ce40b3dab05aee048502daf5f87d9c254bc22b013f7e606502c4f4572`; **local only, not distributed** (CTR-167, same reason as the 3DSX). The New 3DS XL install recorded 2026-12-02 ran the previous package (`6b214e6d20867fb2…c552989`, 268,736 B) |
| `dist/dqix3ds-bank.3dsx` | 11,731,592 B | 645-function ARM9 bank link (CTR-262, build stamp `0fa9b64-dirty`), sha256 `a9c01ddd12743cc358f9d04eca00b318f3f0d55b2b4a2a41ec923ec4a16545f5`; the same link drew all six shapes of `z077a_e2` at two camera distances (CTR-263); **local only, not distributed** (CTR-167): it contains recompiled code generated from the owner's ROM |
| `dist/dqix3ds-bank.cia` | 5,648,832 B | packaged from that link with `scripts/build_cia.sh dqix3ds-bank` on 2026-12-08 16:58, sha256 `d2faf54a325f950c9990da82c00f11eab7d30145fc940772f80e0050c84b06b4`; **local only, not distributed** (same reason). Uploaded to the console's own FTP as `/cias/dqix3ds-bank.cia` at 16:58 and read back over FTP with the same sha256, so the card holds this build; it is not installed or launched yet (the report on the card is still `dcc36de`) |

The 2026-12-04 current-source link (plain `make` from Git Bash, with the
calibrated touch mapping) was `dqix3ds.elf` 1,227,004 B with sha256
`231d7da2…f635ad6`; `.text`/`.data`/`.bss` are 147,468/7,600/862,400 B and
the 3DSX was 170,672 B (superseded by the 2026-12-05 rebuild in the table
above). It contains the local ARMv6K CP15 DMB barrier, merges
to `Tag_CPU_arch: v6K` / `Thumb-1` / VFPv2 (`VFP registers`), has no
`_sync_dmb.o` map member, and `scripts/check_elf_audit.sh` reports 0
instruction findings and `verdict: PASS` (`linked ELF passed`). Earlier local
links (1,219,576 B, `38dbc40e…68a1e67`; 1,221,648 B, `92a471e3…d80e7e3`;
1,212,616 B, `668e9e…3f2e`; 1,212,008 B, `10be748f…557c`) were not
preserved.

The previously recorded dist-ELF disassembly contains zero `movw`, `movt`,
`sdiv`, `udiv`, `dmb`, `dsb`, `isb`, `clrex`, `ubfx`, `sbfx`, `bfi`, `bfc`,
`rbit` instructions and no Thumb-2 `it` blocks. The same-source CTR-030
reproduction has four `clrex` (ARMv6K) and no v7-only instruction; CI now
checks the compiled VFP fixture in the host job and the linked ELF in the
target job with `scripts/check_elf_audit.sh`. The **linked** ELF also passes (0
instruction findings) and its signature is unchanged: four undefined symbols,
all weak.
**Caveat:** before the CTR-030 fix, the merged ELF attribute reported
`Tag_CPU_arch: v7` / `Thumb-2` even for a minimal hello-world link. Our objects,
`crt0.o` and every libctru member are `v6K`; devkitARM 16.1's libgcc multilib
ships v7-tagged members (e.g. `_sync_dmb.o`). `src/ctr/sync_armv6k.c` now
supplies the ARMv6K CP15 DMB symbol and the current-source link merges as
`v6K`/`Thumb-1`; the instruction scan remains the execution gate. The linked
ELF carries that tag (2026-12-03). Tracked as CTR-030.

Hardware packet received (2026-12-02, New 3DS XL, launch `cia`, build
`b78f805`): the app booted, probed the device, presented the bottom screen,
ran the loop and wrote the report. It **failed the 60 Hz gate**: p50 33.5 ms,
0% on time, 599/600 missed, 30 Hz effective. The frame body was overrunning
16.7 ms (per-pixel 64-bit divides in the blit plus a full pattern rebuild), and
the speedup check compared tick rates even though the tick is fixed at
~268 MHz. Details and fixes: PERFORMANCE.md.

Second packet (build `de3b9c3`): pacing fixed. Mean 16.683 ms, p50 16.750 ms,
804 MHz measured on, audio underruns 0; still `fail` because the budget was
16.667 ms while the panel interval is 16.715 ms.

Third packet (build `e3626a3`): **PASS**. 600/600 frames, missed 0, on-time
100.00%, mean 16.707 ms, max 16.718 ms, budget 16750 us, 804 MHz, 0 underruns,
0 dropped steps. The owner also confirmed the app returned to the Home Menu by
itself and the bottom-screen pattern was upright. M1's presentation gate is
closed on New 3DS XL. Old/2DS device gates are deferred until after the first
public release.

First real M2 differential pair (2026-12-05): the owner ran the published
build (`0.1.0-m2`, build id `m2-2026-12-05.1`) on the New 3DS XL and sent a
report (928 B) and a trace (359 B) from one run, both at 600 frames.
`scripts/check_m2_gate.sh` prints `digests: 1 compared, all equal` /
`verdict: consistent`, exit 0 (the `render` digest `7804042c…` matches the
report and CTR-094's install session). The gate's own caveat — metadata and
digests, not gameplay — is part of the record (CTR-099). This is **not** M2
acceptance: CPU/memory digests need the guest runtime, and whole-game
differential evidence is still missing.

The first `.3dsx` hardware packet (2026-12-05, CTR-117): the owner ran the
app from the Homebrew Launcher on the New 3DS XL, returning a report (929 B,
sha256 `78db6d49…0f4b52`) and trace (360 B, sha256 `103b0996…853cce`).
`scripts/check_m2_gate.sh` prints `digests: 1 compared, all equal` /
`verdict: consistent`, exit 0: 600/600 frames, 0 missed, 100.00% on time,
mean 16.704 ms, 16,750 µs budget, 0 audio underruns. The report has no
`entry` and no `smoke` object. **Which `.3dsx` ran is not established**:
the report carries neither its size nor its hash, and the card then held
only the 189,400 B file built before M2-128; the fresh 200,488 B app and
`boot/arm9.bin` (994,912 B, SHA-1 `c7bd3a50…`) were uploaded after the run
and verified by round-trip hash, so the next run should carry `entry`
(CTR-115 stays unverified until then). The same trace against the
previous `.cia` report is a negative control: `device-launch: trace '3dsx'
report 'cia'`, `verdict: inconsistent (1 field)`, exit 1.

The second `.3dsx` packet (2026-12-05, CTR-118) ran with `boot/arm9.bin`
present: the report (1,167 B, `4e9699…`) and trace (509 B, `41b8a9…`) now
carry cpu/memory/render digests (`a8189135…`, `79d41f75…`, `7804042c…`),
and the gate prints `digests: 3 compared, all equal` / `verdict:
consistent`, exit 0. Its `entry` is `pc=0x02000800 executed=0 fault=none
detail=none fault_pc=0 ime=0`: the image loaded, the runtime reset, and
the entry executed nothing with no named refusal. The cause was a guard
that required a generated bank, which this app never registers; CTR-119
removes that precondition. The 2026-12-05 rebuild (elf 1,544,664 B,
3dsx 200,552 B, sha256 `07b80790…f4581396`) went on the card for the next
run (since replaced by the 201,256 B CTR-123/CTR-125 build).

The run after the fix used the Home-Menu CIA, not the rebuild (2026-12-05,
CTR-120): the report (928 B, `98ba9c4a…7b581`) and trace (359 B,
`bf2c9025…e0781f`) say launch `cia` and carry no `entry`, so the older
installed title ran while the 200,552 B `.3dsx` stayed unused. The gate
finds that pair consistent (exit 0) and calls the same trace against the
1,167 B report `inconsistent (1 field)` on the launch field; the rebuilt CIA ran next (CTR-122).

The interpreted entry stops as predicted (2026-12-05, CTR-122): the owner
installed the rebuilt CIA from `sdmc:/cias/` with FBI, launched the Home-Menu
icon and sent a report (1,189 B, `32a1c2af…`) and trace (508 B, `304c9cea…`).
`entry` is `pc=0x02000800 executed=6 fault=unimplemented detail=coprocessor
fault_pc=0x02000AB0 ime=0` — the stop CTR-119 predicted — and the gate
prints `digests: 3 compared, all equal` / `verdict: consistent`, exit 0,
600/600 frames, 0 missed, 100.00% on time, mean 16.706 ms (16.678–16.736),
0 audio underruns, `ticks_per_ms 268211`, 124MB / 804MHz. The `entry` and
the cpu/memory digests also identify the fixed build, which CTR-120's old
CIA could not write, so CTR-119 is **verified-hardware** and M2-132 is done.
Next: the runtime's own execution past the stop, NDSP under sustained load,
and the Old/2DS gates.

Off-device workload (2026-12-05, CTR-123 / CTR-125): the CP15 refusal is now
a registered input — a libctru-free `cp15.c` with one resolver, the
interpreter's MRC/MCR routed there and the generated-bank helper asking the
same resolver — so OA-019 is a data input rather than a code blocker, and the
unregistered path is proven byte-identical (host **195,147 checks / 0
failures**, Python **546 OK**, `ctr-build: PASS`, elf 1,554,004 B, 3dsx
201,256 B). A host tool now counts the interpreter's classes (33 synthetic
words, `covered=3 refused=17 uncovered_classes=0 result=PASS`). The card then carried the pair rebuilt for that work (`dist/dqix3ds.cia` 168,896 B,
`36d682b8…`; `dist/dqix3ds.3dsx` 201,256 B, `e732d617…`, both round-trip
verified; superseded by CTR-124/CTR-126's and then CTR-127…CTR-130's package
below), and no resolver is registered in the app, so the console stop is
unchanged.

Off-device progress past the stop (2026-12-05, CTR-124 / CTR-126): the
interpreter now covers PSR transfer, multiply and block transfer (host
**195,390 checks / 0 failures**, Python **552 OK (1 skip)**, `ctr-build:
PASS`), and a host reset walk with a *test-configured* CP15 resolver runs the
pinned image's real prefix to `executed=8 next=data-processing-opcode
fault_pc=0x02000AB8` — the CP15 read is answered and the next refusal is
`bic r0,r0,r1`, so `BIC` and the other missing data-processing opcodes are
M2-137. The card carries the rebuilt pair (`dist/dqix3ds.cia` 170,432 B,
`01965885…`; `dist/dqix3ds.3dsx` 203,448 B, `996e7596…`, both re-uploaded
and round-trip verified). The walk's CP15 value is test data, not a 3DS
value, and no resolver is registered in the app, so the hardware stop is
still `0x02000AB0`.

More off-device progress (2026-12-05, CTR-127…CTR-130): the interpreter
now executes all 16 data-processing opcodes and the walk reaches
`executed=15 next=cp15-config next_pc=0x02000AD4` (the DTCM configuration
write, now a CP15 *write* gap rather than an interpreter one); a registered
write handler records writes without changing the memory map, and a
`--no-resolver` walk still equals the console stop exactly (`executed=6 next=
coprocessor fault_pc=0x02000AB0`, `console-stop=equal`). The trace tool
reports the same 15 executed addresses plus the refusal. Host **195,619
checks / 0 failures**, Python **561 OK (3 skipped)**, `ctr-build: PASS`; the
gate's `next=[a-z-]+` pattern was found to fail silently on a digit-bearing
class and is now `[a-z0-9-]+`. The rebuilt pair (`dist/dqix3ds.cia`
`f80c963a…`, `dist/dqix3ds.3dsx` `b7c8a204…`) is **built but not yet on
the card**: the FTP server did not answer on 2026-12-05 (connection timed
out), so the card still carries the previous pair. The walk registers no
writer yet, so that measurement past 15 is M2-141.

Further progress (2026-12-05, CTR-131…CTR-136): a test recorder and a
CP15-write hook let the prefix run through its memory-init loops — it
executes **488,159** instructions and refuses at `0x0200EDD4` as `thumb`
(a BLX exchange), so Thumb-mode execution is M2-147. The reset prefix
writes CP15 **37,094** times (mostly `crn=7` cache maintenance and DTCM
configuration), which is the list OA-019 must supply; both tools now group
every executed access per register with a count and first/last value, and
the bus digest is measured equal in both modes. Post-indexed loads/stores
execute, and a decoder bug (BLX read as MSR, post-indexed loads labelled
`data-processing`) was found and fixed. Host **195,722 checks / 0
failures**, Python **562 OK (3 skipped)**, coverage `covered=3 refused=18`,
`ctr-build: PASS`. The rebuilt pair (`dist/dqix3ds.cia` 170,944 B
`3aeda648…`; `dist/dqix3ds.3dsx` 204,132 B `4a7a8531…`) is built locally;
the FTP server did not answer, so the card still carries the earlier pair.

And further (2026-12-05, CTR-137/CTR-138): the stop at `0x0200EDD4` is a
`blx r0` whose target table (`0x020EEB18`) is all even addresses — ARM code
— so the reset path does **not** enter Thumb there; BX/BLX state exchange
is implemented and the Thumb-state refusal is renamed `thumb-mode`. The
prefix executes **488,183** instructions and refuses at `0x0200BA08` on
`MOVS r2,r1,LSL r2` as `register-shift` (M2-149). Both tools print the
stop's state as three deterministic host-only snapshot lines (r0-r15, CPSR,
bus digest; a budget end prints none), and the no-resolver mode names the
console's own state (`r15=0x02000AB0`), which still proves the app path is
unchanged. Host **195,729 checks / 0 failures**, Python **562 OK (3
skipped)**, coverage PASS, `ctr-build: PASS`; stdout hashes identically
(`858f265a…`). The rebuilt pair (`dist/dqix3ds.cia` 170,944 B `e6da2ba8…`;
`dist/dqix3ds.3dsx` 204,180 B `dbc44102…`) is built, and the FTP server
still did not answer, so the card is unchanged.

Further still (2026-12-05, CTR-139/CTR-140): register-specified shifts
and RRX execute, and the prefix reaches **488,419** instructions, refusing
at `0x020CA3C8` as `extra-load-store-register-offset` with the CPU in User
mode (`cpsr=0x8000001F`) — the game's own setup code. Past its init loops
the guest writes memory itself, so `bus=equal` was corrected deliberately
to `bus=changed` (the handler-changes-nothing claim is still proven by the
CP15 unit test and by `--no-resolver`, which reports `bus=equal` and the
console stop). A new cross-tool gate proves the walk and the trace print
the same count, class, PC and all three snapshot lines. Host **195,785
checks / 0 failures**, Python **567 OK (5 skipped)**, coverage PASS,
`ctr-build: PASS`; stdout hashes identically (`11fb3925…`). The rebuilt
pair (`dist/dqix3ds.cia` 170,944 B `4099d863…`; `dist/dqix3ds.3dsx`
204,452 B `960dd821…`) is built, and the FTP server did not answer again,
so the card is unchanged.

And then (2026-12-05, CTR-141/CTR-142): extra load/store with a register
offset executes, and the prefix reaches **488,732** instructions, refusing
at `0x020C9A44` on `0xE8BD8010` (`LDMIA r13!,{r4,pc}`) as `pc` — the
game's own function return (`POP {r4,pc}`), so LDM with the PC in the list
is M2-153 (every return currently stops the path). The tools now quantify
the guest's writes (`snapshot bus-write changed=45 first=0x020F33BA
last=0x023E3FFF`), and `--no-resolver` still reports `changed=0` with
`bus=equal` and the console stop. Host **195,822 checks / 0 failures**,
Python **567 OK (5 skipped)**, coverage PASS,
`check_m2_state_consistency.sh` PASS (`snapshots=4 equal`),
`ctr-build: PASS`; stdout hashes identically (`45bd7892…`). The rebuilt pair
(`dist/dqix3ds.cia` 170,944 B `dc33ebbd…`; `dist/dqix3ds.3dsx` 204,524 B
`1606646b…`) is built, and the FTP server did not answer, so the card is
unchanged.

Latest (2026-12-05/06, CTR-143/CTR-145): LDM with the PC in the list is
now the game's **function return** (writeback before the branch, PC loaded
last, an odd target refused), and the prefix reaches **489,472**
instructions, refusing at `0x0207C34C` as `load-store-register-offset`.
Before leaning on the write report, the differing bytes were dumped with a
temporary diagnostic (reverted): the 453 bytes are real guest writes —
word pushes at `0x023E3AAC…`, globals just past the image at `0x020F33BA`,
a 304-byte copied block at `0x020F5DE8`, and the first push at
`0x023E3FFD..0x023E3FFF` below the ARM9 stack top `0x023E4000`, which is
why `last` ends in `FFF`. Host **195,860 checks / 0 failures**, Python
**567 OK (5 skipped)**, coverage PASS, walk/trace/state-consistency
PASS, `ctr-build: PASS`; stdout hashes identically (`467802f5…`). The
rebuilt pair (`dist/dqix3ds.cia` 170,944 B `9dbc2878…`; `dist/dqix3ds.3dsx`
204,676 B `03a255cb…`) is built, and the FTP server did not answer, so
the card is unchanged. OA-019 now carries the concrete request: CR1 read
and write, CR2, CR3, CR5, CR6 c0-c7 and CR9 c1 (the cache maintenance
ops need no data), preferring a console-side CP15 trace over documented
values, and never a guess.

Newest (2026-12-06, CTR-144/CTR-146): register-offset loads and stores
(single word/byte) execute pre- and post-indexed, with odd shift amounts
kept as a named refusal because `SMULBB` shares their encoding. The prefix
now executes **496,558** instructions and refuses at `0x02001A4C` on
`0xE0D130D1` (`LDRSB r3,[r1],#0xD1`) — a post-indexed *extra*
load/store, M2-157. `r14` is a real return address (`0x020827D8`), so the
earlier `0xFFFFFFFF` observation is explained by the return path being
taken. Both tools also take `--max-steps N` now: the default is unchanged,
a lowered bound is a named budget failure with no snapshot, and invalid
values are `exit 2` usage errors. The guest's writes are up to 2,688
bytes (`first=0x020F33BA last=0x023E3FFF`). Host **195,918 checks / 0
failures**, Python **571 OK (7 skipped)**, coverage PASS (`fixtures=41`),
walk/trace/state-consistency PASS, `ctr-build: PASS`; stdout hashes
identically (`bce3ddde…`). The rebuilt pair (`dist/dqix3ds.cia` 171,456 B
`8832b8b3…`; `dist/dqix3ds.3dsx` 205,064 B `3a397645…`) is built and the
FTP server still did not answer.

Newest (2026-12-06, CTR-149…CTR-151): data-processing with the PC as
destination now branches (the game's computed switch jump), the guest's
stack runs through the mirror and its byte write into the **ITCM** at
`0x01FF8000` is served by a second RAM window (the alias premise was
wrong — the mirror already worked). The prefix reaches **589,524**
instructions and refuses on a fetch at `0x01FFD364` of `0xFFFFFFFF` (the
guest's own fill), which is M2-162's ITCM bank load. The walk and trace
`inside` criterion now covers every attached window, and their digest and
write report still cover main RAM only (M2-163). The records gate is now
part of `make check` (`records-artifacts`): a tree without `dist/` prints
a named `result=SKIP`, and its earlier hole — any "unknown" anywhere in
a row excusing a whole stale build — is closed (the mark must sit at the
row's lead), with a test for it. Host **196,040 checks / 0 failures**,
Python **589 OK (9 skipped)**, coverage PASS, walk/trace/state-consistency
PASS, `ctr-build: PASS`, records ARTIFACTS PASS. The rebuilt set is
`dqix3ds.elf` 1,599,504 B `195eb57b…`, `dist/dqix3ds.cia` 172,992 B
`ebe98287…`, `dist/dqix3ds.3dsx` 207,092 B `502af318…`; the FTP server
still did not answer.

Newest (2026-12-07, M2-218…M2-220 — the cartridge header is read, the release
pair walks, and the next card probe is named):

- **The reset path reads the card header and walks the GBA-bus release pair.**
  `--card ROM` (also `DQIX_ROM`) maps the first 0x200 bytes of the owner's ROM
  read-only at `0x08000000` in the differential harness and the gate; the DMA
  `DMAMemcpySynchronous16Bit(1, 0x08000080, 0x02112200, 0x40)` at `0x020D1760`
  retires (`dma: transfers=1 units=32 refusals=1`) and the run leaves the wait
  at `0x020C9D58`. Card writes and card-targeting DMAs are refused and
  recorded; without `--card` the old refusal is unchanged by construction.
  Seeding `_Z21InternalReleaseGBABust` (`0x020C6F94`, 313 -> 314) moves the stop
  to `_Z18MarkGBABusReleasedv` (`0x020C6FF8`, 315 seeds), the `r2` callback of
  the seeded `UnlockGamecardBusLock`.
- **Measured:** 314 seeds — 599,935 instructions both sides, 593 entries, every
  comparison PASS. 315 seeds with the whole ROM and the ARM9 BIOS mapped
  (`--card`, `--bios9`, M2-220/M2-221) — **601,346 instructions both sides**,
  601 dispatch entries, `misses=0`,
  registers/cpsr/memory/dispatch/completion/insns PASS, final
  `pc=0x02000466 lr=0x020D1850 r0=0x00000001 r1=0x40000010`,
  `card: header=0x08000000+268435456`, `bios9: mapped=0xFFFF0000+4096`. The run
  ends at `0x02000466`, the 4-byte Thumb `WaitByLoop` wrapper (`svc 3; bx lr`)
  called from `func_020d16b0` at `0x020D184C`; the wide bank does not decode
  Thumb, so that call is the derived stop (M2-222). Before the BIOS window it
  stopped one step earlier on the `0xFFFF0020` read, and before the whole-ROM
  window on the `0x0801FFFE` header read (M2-220 need).
- **BIOS services:** CpuSet (0x0B) and WaitByLoop (0x03) are modelled in
  `src/core/guest_bios.c` with unit tests. Modelling WaitByLoop showed that its
  caller is the IPC wait `func_020d16b0.cpp:125`, whose flag `0x0211214C` is set
  by the IPC command-0xD handler from a FIFO-receive IRQ — the M2 exit that
  ADR-015 already assigns to M3 (no peer, no exception entry in M2).
- **A harness defect was found and fixed by the 315-seed run:** the generated
  bank's own `NdsBus` read/write methods did not consult the card window (only
  the interpreter bus and the DMA callbacks did). Generated reads of
  `0x080000B2` returned zero; the sides diverged at `0x020D13F4` (600,154 vs
  600,146, `gen r0=0` vs `ref r0=0x08000000`, cpsr `0x80000010` vs `0x60000010`)
  and the gate exited 1. After the fix the twin matches. The first 315-seed
  failure was this, not the seed or the card model.
- **What the copied 64 bytes are:** offset `0x080` Total Used ROM Size, `0x084`
  ROM Header Size (`0x4000`), `0x088..0x0BF` reserved (GBATEK, *DS Cartridge
  Header*); the Nintendo logo starts at `0x0C0` and is not in the copied range.
  The bytes are read from the owner's local ROM at run time and never tracked.
- **Artifacts:** `dist/dqix3ds.cia` rebuilt at 177,600 B
  `13890505d1d9c62b6f71ab8ea270b1db4960cd9f4aa16718f1dbeb59ff2529d1`, two builds
  byte-identical, NCCH code sets matching the current ELF.
- **Battle acceleration stays disabled** (docs/re/OVERLAY_025_ANIMATION.md §11):
  the three handler waits are pose fractions (`[obj+0x24]` =
  `normalizedAnimationTime_`), not wall-clock deadlines; forcing completion is
  rejected, scaling the stored delta is the only viable mechanism, and it still
  needs the battle A/B (OA-022).
- **Tooling (accepted, development-side):** `dq9-code` v4 (clangd 23.1.0 +
  ripgrep) is installed under the git-ignored `.tools/dq9/`, queried with
  `tools/dq9-code.sh`; artifacts matched their published SHA-256 digests and the
  USA index was regenerated locally because the Windows clangd cannot read the
  Linux-compressed shards. Capabilities, limits and the Phase-4 cross-check are
  in `docs/tools/DQ9_CODE_INTEL.md`; usage rules in AGENTS.md. It answers source
  semantics only — addresses, boundaries and field offsets still come from
  `config/usa/arm9/symbols.txt` and the image. A three-task with/without
  measurement found an improvement in one (structured return-record fields,
  1 call vs 2) and none in the other two (rg was 21x faster on the caller
  lookup and both faster and complete on the field-reference scan, where the
  server missed one use), so it is a conditional aid, not a search
  replacement. Nothing from `.tools/` is committed or linked into the app.
- **Still unverified:** the runtime maps no card; no target or emulator run was
  performed; the derived stop is a matched prefix boundary, not boot completion.

Earlier (2026-12-07, M2-215…M2-217 — the sentinel claim corrected, DMA modelled,
and boot/title measured):

- **The reset path does not complete; `sentinel=1` was misread.** That counter is
  `g_stats.sentinel_dispatches`, which `call_generated_at` increments when the
  dispatched address equals `g_stop` — the comparing run stopping at its derived
  stop, not a return to `kSentinel`. The crt0 at `0x02000800` ends `bx r1` with
  `r1=0x02000C9C` and `lr=0xFFFF0000`, so it never returns to the harness. The
  derived stop was the unseeded `_Z18MarkGBABusAcquiredv` (`0x020C6FE0`), the
  GBA-bus callback; seeding it (312 -> 313 ARM9 functions) takes the path through
  the gamecard/GBA lock callbacks to the DMA copy below. PROJECT_STATE, TASKS and
  docs/re/NDS_IO_MODEL.md carried the wrong conclusion and are corrected.
- **The new stop is a 64-byte DMA from the game card.** `func_020d16b0` calls
  `DMAMemcpySynchronous16Bit(1, 0x08000080, 0x02112200, 0x40)` at `0x020D1760`,
  after clearing EXMEMCNT bit 15 so the ARM9 owns the cart. The source is the
  cartridge header, which neither the harness nor the runtime maps, so the DMA
  model refuses it, leaves enable set, and the guest waits at `0x020C9D58`
  (gate: bounded wait, 2,000,000 instructions, 593 entries, every comparison
  PASS, `dma: transfers=0 units=0 refusals=2`). A read-only card window fed from
  the owner's local ROM is M2-218; no header bytes are invented.
- **Immediate-start DMA is modelled.** `dq_ds_io` takes guest-memory accessors;
  a write raising enable on an immediate-start channel copies CNT_L units
  (16/32-bit, increment/decrement/fixed per GBATEK CNT_H bits 5-8) and clears
  enable, which is the edge `DMAMemcpySynchronous16Bit` polls. VBlank/HBlank/
  special start, IRQ-on-end, a prohibited source control, misalignment, a zero
  length, a missing accessor or a refused address increment `dma_refusals` and
  leave enable set. The production runtime points the accessors at its bus (I/O
  page excluded); the harness gives each side its own windows, and its state
  hash now covers ITCM. Host **274,667 checks, 0 failures**.
- **The animation hook stays disabled, and the presentation-only claim is
  refuted.** Animation completion (`animationReachedEnd_`/`animationEnded_`) is
  derived from the scaled clock, and overlay 025's actor state machine advances
  on those flags (three handlers), so a non-identity factor changes battle
  state timing. Identity remains the only enabled mode.
- **Boot/title guest throughput is measured; scenes are not.** The counter is
  interpreter-dispatch (condition-code failures included, JIT off). Boot to
  frame 3,000 over fifteen 200-frame windows totals 476,369,362 ARM9 and
  67,686,668 ARM7 instructions; a savestate at frame 1,000 reproduces a
  100-frame window exactly. The boot burst ends by ~frame 100 and sustained
  activity starts ~875. These are time windows, not scenes; overworld, battle,
  menu and loading remain blocked on OA-022.

Earlier (2026-12-07, M2-212…M2-214 — POSTFLG, the reset bank, the animation hook):

- **POSTFLG closed the last device stop, but start-up did not end.** The gate
  exits 0 with `CTR-016 exact-size boundary: PASS` at **599,773 instructions**,
  589 dispatch entries, `misses=0`, every comparison PASS. What followed was an
  unseeded callback, not the end of the chain (first bullet above).
- **`0x04000300` is `POSTFLG`, and the model is two bytes.** GBATEK (DS power
  control): bit 0 `0 = boot in progress, 1 = boot complete`, bits 2-7 always
  zero, bit 1 read/writeable on the NDS9, and bit 0 cannot be cleared except by
  reset. The guest's `0x020D16CC..0x020D16DC` reads it and returns early while
  bit 0 is clear. `ds_mmio` now latches bit 0 (seeded `0x01` before the guest
  runs, as melonDS's direct boot does), stores bit 1, zeroes bits 2-7, and
  answers `HALTCNT` at `+1` as write-only (reads zero; halting the CPU is not
  modelled). No write to `POSTFLG` appears in the ARM9 image, so a read returns
  the seed. Region count 11 -> 12 (`io=14` in `check_m2_reset.sh`), host tests
  for the latch, the refused clear, bit 1 and `HALTCNT`.
- **The `r14=0x020C6F70, r15=0x020C6FE0` state was the callback, not an entry.**
  `0x020C6FE0` was the last dispatched function (`MarkGBABusAcquired`) and
  `0x020C6F70` its return address inside `func_020C6F28`; nothing about it is a
  main or frame-loop entry. Continuing there was the wrong next step; seeding the
  callback and following the real call chain was M2-216.
- **The `reset` bank links now.** `runtime_swi` in `src/m2/smoke_bank.c` builds a
  `dq_bios_mem` over the application's real bus, calls the port's `dq_bios_swi`
  (the same service model the interpreter uses), resumes the bank at `R15` with
  the THUMB rule the emitted dispatch table already carries (`0x020001C0` and
  `0x020001C2` rows), and records a named gap for an unmodelled SWI. `make
  BANK=build/bank/reset` links `dqix3ds-bank.3dsx` 327,160 B /
  `dqix3ds-bank.elf` 2,417,208 B (312 ARM9 + 38 ITCM functions). Nothing of that
  path has executed on hardware.
- **The overlay-025 speed hook exists, off by default.** `anim_speed.{c,h}`
  scales a configured guest word by a fix4.12 factor (`(raw*factor+0x800)>>12`,
  64-bit, saturating, identity leaves the bytes untouched) and is applied in
  `dq_game_runtime_step` after the guest slice; the guest address is
  configuration (`0x020101F4` is documentation, not a constant), and a
  compounding guard leaves its own write alone until the guest changes the
  value. 52 host checks. **Simulation-unchanged is not established**: battle
  choreography polls animation completion, so a non-identity factor may change
  timing, which is why it is off and labelled experimental.
- **melonDS: exact instruction counting and savestates, plus a corrected claim.**
  The pinned frontend counts at the interpreter execute points (`ARM.cpp`,
  `ARMv5::Execute` and `ARMv4::Execute`), reports `insns9`/`insns7`, deltas over
  `advance N`, and `savestate`/`loadstate`. Verified twice on the owner's ROM:
  boot -> 200 frames `insns9=22,952,615 insns7=6,855,490` (identical across
  processes), next 200 frames `9,332`/`10,639`, and a savestate written at frame
  200 then reloaded into a fresh process reproduces one 100-frame window exactly
  (`1,220,655`/`1,033,161`). **Correction:** `NDSArgs::JIT` defaults to enabled
  in melonDS 1.1, so the earlier record's claim that the frontend ran the
  interpreters was wrong; the frontend now clears JIT and refuses to report
  counts from a JIT build. The earlier event-counter runs stay valid as event
  counts. Scene coverage still needs an owner save (OA-022).
- Host **274,526 checks, 0 failures**; Python **622 OK (16 skipped)**; `make`
  links `dqix3ds.3dsx` **213,888 B `2843caca…`**, installed to `dist/` and
  recorded in `dist/SHA256SUMS`.

M2-211 (2026-12-07 — the ARM9's two IPC waits; four workstreams in parallel):

- **The full reset path passes its gate.**
  `bash tools/ctr016/check_reset_path.sh --arm9 … --itcm …` exits 0:
  `CTR-016 exact-size boundary: PASS` at **599,698 instructions** (from a
  2,000,000-step bound), 588 dispatch entries, `misses=0`, and `registers`,
  `cpsr`, `memory`, `dispatch`, `completion`, `insns` all PASS. The stop is
  `unmapped io: addr=0x04000300 pc=0x020D16D8` — the guest's read of
  `0x04000300`, neither a hang nor a bound. That address is `POSTFLG`, not
  `POWCNT2` as this file said for one round; M2-212 below models it and the path
  then completes.
- **Both waits the ARM9 polls are supplied.** The side-1 mask carries bits 12
  and 13 (`dq_ipc_peer_command_mask()`), transcribed from the ARM7's own
  registration sites (`0x02386618/0x02386620`, `0x0238F8A4/0x0238F8B8`; setter
  `0x02386C48` ors into `0x027FFF8C`). `func_020d15fc` waits for id 13,
  registers its own handler 13, runs `func_020d16b0`, re-registers 13 with
  `0x020d18d0` and registers 17; its handler tests the low six bits of the
  argument (`1` clears `0x0211214C`, `17` runs the `0x02112160+0x18` callback),
  so 13 is a cross-CPU start-up event channel. The same ARM7 block's 16 and 17
  are deliberately not claimed: no reached ARM9 path polls them.
- **Next blocker, named from the code (M2-212 at the time): `0x04000300`.**
  At `0x020D16D4` the guest reads that halfword, tests bit 0 and returns early
  when it is clear, so the modelled value decides whether the rest of start-up
  runs. It was left unmodelled rather than defaulted, and M2-212 then identified
  it from GBATEK as `POSTFLG` and modelled it (next block).
- **A generated bank links into a 3DS package (verified-host, not hardware).**
  `scripts/emit_target_bank.sh` emits into the ignored `build/bank/<profile>/`
  from the owner's image behind pinned hashes; `make BANK=…` and `make bank`
  build `dqix3ds-bank.3dsx` (326,620 B) and `dqix3ds-bank.elf` (2,404,532 B)
  with the emit dispatch table and its bodies (`wide`: 27 functions; `reset`:
  312 + 38), while plain `make` is unchanged when no bank exists. The `reset`
  bank does not link: it calls `runtime_swi`, which only the CTR-016 harness
  defines — documented, not stubbed (`docs/BANK_BUILD.md`).
- **melonDS throughput: the probe works; the number does not exist.**
  `tools/measure/scene_probe.py` drove the oracle's line protocol on the
  owner's ROM for three 200-frame windows (boot and title): `ipcsync_w` 7819
  then 0, `irq9` 2246/1475/1496, host wall 0.79/0.56/0.61 s, labelled as
  emulator speed. Those are **events, not executed instructions**, and
  overworld/battle/menu/loading need a save or savestate the tree does not have
  (OA-022); nothing there is a performance result.
- **Overlay 025: analysis only, no code.** `docs/re/OVERLAY_025_ANIMATION.md`
  pins it to battle actor choreography (83 calls to `GetCombatantByIndex`), the
  simulation knob `gameSpeed_` and the presentational
  `animationDeltaTime_` at `0x020101F4`/`+0x3C0`, and records the
  counter-evidence (`HasAnimationReachedEnd` is polled, so "simulation
  unchanged" is unproven) plus a hook design. No patch, no measurement.
- Host **274,455 checks, 0 failures**; Python **622 OK (16 skipped)**. `make`
  links `dqix3ds.3dsx` **213,096 B `e7eac92a…`**, byte-identical to the
  recorded package because the seed change is a value, not code size. A transient
  drift (`213,356`/`ab5e5dba…`) came from two agent runs of `make` in one tree;
  the clean rebuild restored the recorded bytes.

M2-210 (2026-12-07 — the BIOS `CpuSet` call; the path continues into a wait):

- **`swi 0x0B` is executed, not stopped at.** `dq_bios_swi`
  (`src/core/guest_bios.c`, host-tested) runs CpuSet with the documented
  control bits: count in bits 0-20, 32-bit in bit 24, fill in bit 26, copy or
  fill through the guest bus. The call on the path is `func_020d12e4`:
  `r0` = a zero word on its stack, `r1` = 0x0211214C, `r2` = 0x05000001
  (fill, 32-bit, count 1) — one zero word written, and nothing else inferred.
  An unmodelled `swi` still records the boundary and stops, as before.
- **The thunk's `bx lr` executes too.** The emitter ends a function at its
  SWI, leaving the following instruction unreachable in that body,
  so `runtime_swi` resumes the same bank entry at the return address after a
  handled service. Targeted run from the caller (`--start 0x020D12E4 --stop
  0x020D1300`): **9/9 instructions**, registers, cpsr, memory, dispatch and
  insns all PASS, against a reference that executes `swi` and `bx lr`.
- **The next stop is a wait, and it is measured.** With the BIOS call passed,
  the full path runs on and loops: `step limit: insns=2000000 pc=0x020CAE8C`,
  both sides byte-identical (`2000000/2000000`, registers/cpsr/memory/insns
  PASS), `completion=FAIL` because neither side reached a terminal stop. The
  bound is M2-206's: a wait loop compiled into the bank cannot be bounded from
  outside, so `runtime_should_yield_slow()` enforces the same 2,000,000- step
  limit the reference uses and reports the polling PC.
- **The wait is named: a missing ARM7 registration of command 13.** The bound's
  PC (`0x020CAE8C`) is the `bx lr` that ends `IsIPCCommandHandlerRegistered`
  (`0x020CAE70`), so the loop was in a caller. Counting call sites by return
  address (a temporary histogram in the harness, since removed) put
  **107,720 of the 2,000,000** at `0x020D1640`: that loop sets `r5 = 13`,
  `r4 = 1` and repeats until `IsIPCCommandHandlerRegistered(13, side 1)` — bit
  13 of `0x027FFF8C` — is set, then registers its own handler 13 and unregisters
  it again. Both masks read `0x00001000` at the bound, i.e. the port's seed of
  bit 12 (`dq_ipc_peer_command_mask()`) and nothing else, so this wait cannot
  clear. Seeding bit 13 blindly is not the fix: the next thing that loop does is
  send command 13 to an ARM7 the port has no model of (M2-211).
- Host **274,453 checks, 0 failures**; Python **622 OK (16 skipped)**.

M2-208 (VRAM bank control; the harness runs the port's register model):

- **The reset path reaches 599,595 instructions** (from 598,943), all
  comparisons PASS (599595/599595), 586 dispatch entries, `misses=0`, and the
  stop is now `service boundary: swi=0x0B at=0x020001C0 pc=0x020001C2` — the
  THUMB BIOS-call thunk — instead of `unmapped io: addr=0x04000247`.
- `VRAMCNT_A..H` (`0x04000240..0x04000247`) is one 8-byte, stored/read-back
  region in `ds_mmio.c` (`DQ_DS_REG_VRAMCNT`): no bank mapping, no address
  redirection, no display effect. I/O regions 10 -> 11 (`io=13` with VRAM);
  `DQ_BUS_MAX_IO_REGIONS` 12 -> 16 so the runtime bus can hold 11 + 2 windows.
- **One register implementation, not two.** `ds_mmio` grew
  `dq_ds_io_read/write` (the same handler table `dq_ds_io_attach` gives the
  bus), and the CTR-016 harness now routes every halfword/word *and byte*
  access through it. The harness's own timer/IME/IE/IF/IPC/DMA/EXMEMCNT copies
  are deleted; it keeps only what the port deliberately leaves out (engine A's
  display page above DISPCNT, TIMER1-3). The byte lane was the actual blocker:
  `strb` went straight to `mem_at`/scratch and never reached the model.
- **The speedup verdict was inverted.** `src/ctr/sys.c` accepted "after < 1.5x
  before", i.e. it passed an unchanged rate — exactly what a silently failed
  `osSetSpeedupEnable` produces — and would have passed a slowdown up to 1.5x.
  The predicate is now `dq_timing_speedup_gain_ok` (`src/core/timing.c`,
  host-tested): the same work must finish in two thirds of the ticks or fewer.
- Host **274,412 checks, 0 failures**; Python **622 OK (16 skipped)**;
  `records-artifacts: PASS`; all four tool gates PASS (`io=13`).
- Records: `TASKS.md`'s completed section was 2,480 lines; the 70 entries older
  than the six newest are archived verbatim in `docs/archive/TASKS_COMPLETED.md`.

CTR-195 (the THUMB thunk and its SWI boundary; the bus stops aliasing devices into RAM):

- **The reset path reaches 598,943 instructions**, all comparisons
  PASS (598943/598943), 584 dispatch entries, `misses=0`, gate
  **`CTR-016 exact-size boundary: PASS`**. Stop:
  `unmapped io: addr=0x04000247 pc=0x020C9C04`, a byte write to `VRAMCNT_H`.
- `thunk_020001c0` is a declared 4-byte THUMB code extent (seeds 311 -> 312,
  finder `arm=311 thumb=1`); the reference decodes in the CPU's state and a BIOS
  `swi` is a named service boundary on both sides (`runtime_swi()` filled in),
  recorded as `swi=0x0B at=0x020001C0 pc=0x020001C2` with no SVC frame and no
  fabricated copy result. Targeted run from the caller (`--start 0x020D12E4
  --stop 0x020001C2`): 8/8 instructions, every comparison PASS.
- The harness's bus was wrong and is fixed: every address was masked onto main
  RAM, so the palette clear at `0x05000000` (`str` at `0x02000964`) zeroed the
  cartridge header including the thunk, `DISPCNT_SUB` aliased to `0x02001000`
  and the `VRAMCNT_H` byte to `0x02000247` — the reference ran zeros while the
  bank ran compiled bytes. Palette/OAM now come from the port's `dq_ds_vram`,
  `DISPCNT_SUB` is a 4-byte read-back register (port parity), device state is
  reset per side, and an unmodelled address is recorded and stops the run.
- The 651-instruction difference from CTR-194's 599,594 is the corrupted
  video-init stretch; the older number was measured under the aliasing bus and
  is not comparable.
- Host **274,374 checks, 0 failures**; `records-artifacts: PASS`. No `src/`
  change, so the ELF and both packages are unchanged.

Newest (2026-12-07, CTR-194 — the ARM7 registration is a shared-RAM write; the wait completes):

- **The reset path reaches 599,594 instructions** (from 599,500), all comparisons
  PASS, derived stop `0x020001C1` (the THUMB `swi 0x0B` = BIOS `CPUSet` thunk at
  `0x020001C0`), 585 dispatch entries, `misses=0`.
- Transport settled from both images: no ARM9 instruction references mask offset
  `0x38C`; the ARM7 writes it in shared main RAM (`str r1,[r3,#0x38C]` at
  `0x02386C80`, cleared at `0x02386B80`), and its boot routine `0x023865FC`
  registers command `0x0C` (`mov r0,#0xC` at `0x02386618`, `bl 0x02386C48` at
  `0x02386620`). Modelled as `dq_ipc_peer_command_mask()` (`1u << 0x0C`), written
  by the gate fixture and by `dq_game_runtime_init`/`_reset`; `func_020c983c` is
  seeded again (seeds 310 -> 311).
- The derived THUMB stop exposed a comparison bug: five harness sites masked the
  PC but not `g_stop`, so the reference ran past `0x020001C0`, decoded the THUMB
  halfwords as ARM and wandered to `0x02000408`. They now compare
  `(pc & ~1u) == (g_stop & ~1u)`.
- Host **274,374 checks, 0 failures**; Python **622 OK (16 skipped)**; the ELF
  and both packages are rebuilt (rows above).

Newest (2026-12-07, CTR-193 — the closure tail runs; stop is the IPC registration wait):

- **The reset path reaches 599,500 instructions** (from 599,018), all comparisons
  PASS, derived stop `0x020C983C` (`func_020c983c`), 584 dispatch entries.
- The 14 closure-tail functions are seeded; `func_020c983c` is deliberately
  withheld so the run stops at the wait's entry instead of looping inside
  compiled code. Entering it spins at `0x020C9864` on
  `IsIPCCommandHandlerRegistered(0x0C, side 1)`, which only the ARM7 peer can
  answer; an attempt that included it hung the gate for 13 minutes of CPU.
- Registration bookkeeping measured from the image: the ARM9 setter writes the
  handler table `0x021116A8` and the side-0 mask `0x027FFF88`; the query reads
  the side-1 mask `0x027FFF8C`; the ARM7's twin routine keeps its tables in ARM7
  WRAM (`0x0380918C`). The transport that sets side 1 is the next question.
- Host **274,368 checks, 0 failures**; Python **622 OK (16 skipped)**; artifacts
  unchanged (tooling/seeds only).

Newest (2026-12-07, CTR-192 — DMA block modelled; stop is a function again):

- **The reset path reaches 599,018 instructions** (from 598,960), all comparisons
  PASS, and stops at `0x020C9A54` (`func_020c9a54`, 0x34), called by the init
  root `func_020c8368` at `0x020C8390`.
- The DMA block (`0x040000B0..0x040000DF`, four 12-byte channels) is now stored
  and read back with no transfer effect; `ResetDMAChannel` reads CNT_H, clears
  `0x3A00`/`0x8000`, and zeroes SAD/DAD/CNT_L while idle. I/O regions 9 -> 10
  (`io=12` with VRAM); names `DMA0`..`DMA3`; census and harness mirror updated.
- The closure's remaining 14 degree-1 functions were seeded, measured, and then
  **withheld**: the run continues into `func_020c983c`, which spins at
  `0x020C9864` until IPC command handler 12 is registered by an ARM7 peer that
  does not exist yet. That wait is the next blocker (M2-205), and the harness
  needs a bound so a wait is reported instead of hanging (M2-206).
- Host **274,368 checks, 0 failures**; Python **622 OK (16 skipped)**; artifacts
  rebuilt.

Newest (2026-12-07, CTR-191 — high-degree seeds batch; the stop is a device again):

- **The run reaches 598,960 instructions** (from 598,941), all comparisons PASS,
  and stops on **DMA0CNT_H (`0x040000BA`)** read at `0x020C9F4C` in
  `ResetDMAChannel` (`0x020C9F2C`).
- The batch was chosen by call-graph degree, not by walking one call at a time:
  decode `bl`/`blx` immediates inside every symbol extent, take the closure of
  the init root `func_020c8368` (81 named / 57 unseeded) and seed the 42 with
  degree >= 2. Highest fan-in: `func_020c9be0` (40 callers), `func_020ca408`
  (26), `InvalidateDataCacheRange` (25); biggest orchestrator: `func_020d16b0`
  (11 callees). Seeds 255 -> 297.
- A naive SWI scan flagged two seeded extents; the gate linked and ran them with
  no `runtime_swi` reference, so the flagged words are literal-pool data on this
  path, not executed SVIs. No hook was stubbed.
- Host **274,342 checks, 0 failures**, Python **622 OK (16 skipped)**; artifacts
  unchanged (tooling-only change).

Newest (2026-12-07, CTR-190 — function seeds carry the run into the SDK init tree):

- **The run reaches 598,941 instructions** (from 598,759), all comparisons PASS,
  through three measured seeds, each verified by its own gate run:
  `UnlockGamecardBusLock` (`0x020C6EA4`, +87, stop `func_020c84b4`),
  `func_020c84b4` (`0x020C84B4`, +47, stop `func_020c8a2c`), then the seven
  named init/CP15 helpers (`0x020C8A2C`, `0x020C8A34`,
  `InitializeInterruptContextBlock_020c6ad4`, `0x020C6D48`, `0x020C8A3C`,
  `0x020CAD00`, `0x020C9288`, +48).
- The CP15 pair writes `cr6,cr1`/`cr6,cr2` (DTCM setup) and is served by the
  existing guest CP15 model - the stop was a missing bank entry, not a device.
- **New stop: `func_020c9bfc` (ARM, 0x10) at `0x020C9BFC`**, called from
  `func_020cad00` at `0x020CAD08`; the run is inside the SDK init tree that
  follows gamecard ownership. Next: seed that closure in one batch.
- Seeds: 246 -> 255, every one with its decomp extent and mode. Host
  **274,342 checks, 0 failures**, Python **622 OK (16 skipped)**; artifacts are
  unchanged from CTR-189 (tooling-only change).

Newest (2026-12-07, CTR-189 — EXMEMCNT modelled, the stop reaches a function):

- **The run reaches 598,759 instructions** (from 598,748), all comparisons PASS,
  and the derived stop is **`0x020C6EA4` = `UnlockGamecardBusLock`** (ARM, 0x74,
  `_Z21UnlockGamecardBusLocktP15GamecardBusLockPFvvEb`), entered through the
  0x10 veneer `WeakUnlockGamecardBusLock` at `0x020C6F18` (`bl` at
  `0x020C6E20`). It is a **dispatch miss, not a device**: the veneer arrives
  with `bx ip`, so the bank has no entry for the target.
- **EXMEMCNT (`0x04000204`) is the ninth I/O region**: 16-bit, it stores what
  the ARM9 writes and returns it with GBATEK 2.4.3's always-zero bits (8-10,
  12) dropped, keeps bit 13 (documented "always set ?") as written instead of
  inventing it, and starts at 0 because no firmware runs. The evidence is the
  game's own sequence at `0x020C6E00`/`0x020C6E0C`/`0x020C6E14` (bit 11 then
  bit 7), whose second read must see the first write. The gate harness mirrors
  the register and `device_census.MODELED` mirrors the table.
- **Tests:** `test_ds_io_exmemcnt_stores_slot_rights` (reset 0, the exact
  read-modify-write to `0x0880`, reserved bits dropped by a full halfword
  write, byte-lane composition), region-count assertions 9/11, a 32-bit access
  at `0x04000204` refused because it spans the `0x04000206` gap, and the census
  mirror. Host **274,342 checks, 0 failures**, Python **622 OK (16 skipped)**.
- **Artifacts** are rebuilt for this tree and recorded below; the CIA
  reproduces byte-identically through `scripts/build_cia.sh`.

Newest (2026-12-06, CTR-187/188 — gamecard ownership, executable IRQ vector):

- **The run reaches 598,748 instructions** (from 598,628), all comparisons PASS,
  and stops on **EXMEMCNT `0x04000204`** at `pc=0x020C6E04` — the game handing
  both the cart and GBA slots to the ARM7 (bits 7/11 of EXMEMCNT).
- **The IRQ vector now executes and returns properly**: the guest's own
  `SUBS PC, LR, #4` restores CPSR from SPSR_irq and resumes at the interrupted
  instruction, with banked r13/r14/SPSR; an unbanked vector reports a named
  `vector_unbanked` state instead of silently idling. Proven by a second IRQ
  being delivered after the first return (which requires I to have been restored).
- **Harness gap**: the DS vector at `0x18` is DTCM, which the reset harness does
  not map, so IRQ handling is host-tested only for now.

Older (2026-12-06, CTR-185/186 — IPC handshake completes, the step executes):

- **The IPC handshake now completes and the run reaches 598,628 instructions**
  (from 598,326), all comparisons PASS. The peer was not guessed: the game's own
  ARM7 firmware (`build/tmp/extract-usa/arm7/arm7.bin`, base `0x02380000`) sends
  nibbles 8→1 here and waits for the ARM9's echo at `0x02386BF0`–`0x02386C18`.
- **The stop is now a function, not a refusal**: `0x020C6D7C`, unbanked, with
  `IE = 0x00040000` (the game enabled the IPC interrupt). Next seed to add.
- **The guest step executes code**: a step runs a bounded banked slice, advances
  timers by the cycles the bank actually ticked, then delivers. It still cannot
  run a handler or an exception return, so a delivered IRQ at `PC=0x18` has no
  bank to execute until handlers exist.

Older (2026-12-06, CTR-183/184 — IPC model and a frame-driven step):

- **The guest step has a caller.** The CTR frame loop now advances the runtime
  once per frame-clock step (guest cycles derived from the measured clock rate),
  reports IRQ deliveries, and is covered by a loop-contract test. No frame passes
  with guest time frozen. The step still executes no guest instructions.
- **IPC is modelled but deliberately not routed**: with the model in place the
  reset path hangs at `0x020CADEC` waiting for a *changing IPCSYNC received
  nibble*, which only an ARM7 peer can produce. No value was invented; the gate
  still reports 598,326 instructions with all comparisons PASS.
- Next: establish the ARM7 sync peer's behaviour from NitroSDK/firmware evidence,
  add it as an explicit HLE service, then route IPC.

Older (2026-12-06, CTR-182 — IPC boundary):

- **The reset path reaches 598,326 guest instructions** (from 598,175), all
  comparisons PASS. `0x020CAD24` was a missing banked function
  (`ZeroInitializeIPCCommandHandling`, reached through the `0x020CAD18` veneer),
  now seeded.
- **New stop is IPC**: `unmapped io: addr=0x04000184` (IPCFIFOCNT) at
  `pc=0x020CAD7C` — the ARM7-facing surface CTR-173 anticipated.
- **ITCM is per side now**: `g_itcm_gen` / `g_itcm_ref`, each seeded from the
  module image, so self-modifying ITCM cannot make the two runs agree by
  accident. No ITCM write occurs on this path, so numbers are unchanged.

Older (2026-12-06, CTR-181 — display I/O and CP15 installed):

- **The reset path reaches 598,175 guest instructions** (from 597,960) and every
  comparison passes. The stop was a DISPCNT readback (`0x04000000` at
  `0x020C38A0`), now modelled from GBATEK's documented display block (readback of
  writes, VCOUNT 0, DISPSTAT enable bits with status clear); everything else in
  the I/O page stays refused.
- **Guest CP15 is live**: installed at runtime init and in the harness, which
  exposed missing `extern "C"` guards in the two new headers. One test assertion
  changed because the MRC now executes instead of faulting; the refusal contract
  is still covered by the CP15 model tests.
- **No unmapped I/O remains**; the run now ends on a sentinel dispatch at
  `r15=0x020CAD24` (`sentinel=1`), which is the next boundary to follow.

Older (2026-12-06, CTR-179/180 — ITCM fixed, CP15 split):

- **The reset path reaches 597,960 guest instructions and passes every
  comparison** (from 585,648). The ITCM divergence was not a codegen bug: the
  harness aliased `0x01FF8000` into main RAM and never loaded `itcm.bin`, so the
  generated side ran real ITCM code while the interpreter ran whatever bytes
  happened to sit there. Fixed with a dedicated 32 KiB ITCM region and image.
- **The next blocker is a device, not a divergence**: `unmapped io:
  addr=0x04000000 pc=0x020C38A4` — the first display-I/O read past the boundary.
- **Guest CP15 is now modelled and separated from the physical ARM11**: a guest
  register file (`cp15_guest.c`) with round-trip and TCM semantics, and a
  physical layer (`host_arm11.c`) no guest path can reach. Host suite
  274,209 checks, 0 failures. Not installed at runtime init yet, and the reset
  control/VINITHI plus physical clock/cache geometry still need console data.

Older (2026-12-06, CTR-177/178 — runtime step and reset-path progress):

- **The reset path now executes 585,648 guest instructions** (was 523,055,
  +12.0%) and no longer ends on an I/O read: the harness shares `dq_guest_irq`
  with the runtime instead of keeping its own timer/IE/IF state. Phase-1
  comparison is all PASS at 585,648/585,648; the run now ends on a dispatch
  miss inside ITCM at `0x01FF96D4`.
- **Linking the ITCM bank exposes a real divergence**: `r15 gen=0x020C38A4` vs
  `ref=0x02000408`, `first_mem_diff=0x020F33B0`, harness exit 64. The next
  execution blocker is the ITCM module's generated code or its `0x01FF8000`
  mapping, not a missing device.
- **The fixed step and IRQ entry exist**: `dq_game_runtime_step` advances guest
  time, delivers at most one IRQ per step when unmasked and CPSR.I is clear, and
  performs the G1 entry (`SPSR_irq`, bank switch, `LR_irq`, `CPSR=0x92`,
  `PC=0x18`). Handler execution and the exception return are deferred and named.
  Host suite green (`274,072 checks, 0 failures`; 622 Python tests).

Older (2026-12-06, CTR-174/175/176 — parallel workstreams):

- **Throughput is bounded out for AOT translation, and the question changed.**
  The valid floor is **27.4** (entry 28.0), still **2.28x over the worst-case
  12.0**; the PC-passing variants were faster (22.2) but semantically broken
  (return-check protocol), so even a repair stays over. But 12.0 assumes the
  guest at 1 IPC; the real requirement is `27.4 x guest instructions/s`, and at
  ~0.7 ARM11 IPC that fits below ~20.5 M guest instructions/s. **The next
  throughput step is measuring the game's actual rate**, not cutting further.
- **Interrupts are wired.** `ds_mmio` is a thin router over `dq_guest_irq`,
  `dq_ds_io_step` is the single delivery point, host suite green
  (`274,032 checks, 0 failures`, 622 Python tests, records gate PASS after the
  artifact rows were refreshed). Missing: a caller (no guest fixed-step loop)
  and the G1 exception entry.
- **Battle fast-forward is gated by one address.** All 85 delta-time sites are
  classified; `0x02049964` multiplies the delta into a position vector, so the
  global scale is not presentation-only. ov025 is the battle module (20
  phase-gate sites); the per-object animation lever is the safe route.

Older (2026-12-06, CTR-171/172/173 — parallel workstreams):

- **Throughput.** A mechanical superblock transform of the lean bank measures
  **27.5** ARM instructions per guest instruction (entry 28.3), i.e. **2.29x
  over the 12.0 budget** at 804 MHz. Two corrections to the earlier lean
  numbers: the true lean floor is **45.4**, not 55.3, because the emitter filter
  left `nds_code_numc`/`runtime_mul_cycles` calls in place; and **counter
  localization is the biggest single win** (45.4 -> 27.9). Registers-in-locals
  bought nothing because every C-level call spills the file. The PC publish is
  call ABI (callee entry guard), not bookkeeping. 12.0 needs a native backend.
- **Scheduling/IRQ.** HLE service replacement chosen over an interpreted ARM7
  peer, with the audit evidence to back it. A four-timer/IE/IME/IF module with a
  per-fixed-step delivery entry is implemented and host-verified
  (`273,988 checks, 0 failures`; 622 Python tests), but **not wired**: the
  existing `ds_mmio.c` contract is the opposite and must be replaced.
- **Speed control.** `SetGameSpeed` at `0x02010228` is a signed fix1.12 global
  delta-time scale, not an animation multiplier, and scales world/object motion
  too. So CTR-054's "presentation-only" premise does not hold for it; the
  presentation-only lever is `Object3D::SetAnimationPlaybackSpeed` at
  `0x02037620`, and 52+ of the 81 read sites still need naming.

Newest (2026-12-06, CTR-170): M2-191 tried the three lowering cuts and all
three failed to help. Inline main-RAM access measured 71.1 (worse: `bus_read_*`
is already `static inline` over a registered fast window), inlined NZCV setters
58.0 (no lazy work exists because generated code never reads flags outside the
condition helpers), and a register-resident PC is blocked by the exit contract:
the bank publishes its stop position through `g_cpu.R[15]`, which both the
slice-yield check and the harness completion test read, so spacing the store
out diverges at guest instruction 2. The lean bank therefore stays at 55.3, 4.6x over the 12.0
budget at 804 MHz. The remaining cost is structural — counter, per-instruction
control, and memory-resident guest registers — so the next step is a
superblock code generator with guest registers in host registers, not further
line cuts.

Newest (2026-12-06, CTR-169): the lean-emitter experiment answers the pivot
question. Cutting the per-instruction timing scaffolding at the emitter
(`runtime_tick` + `runtime_mem_cycles`) halves the dynamic cost, 192.8 → 94.1;
yield/hook/unwind checks are worth another 11%; trace events are free. All three
together give **55.3 ARM instructions per guest instruction**, down 71% but
still **4.6x over the 12.0 real-time budget at 804 MHz**. The per-instruction PC
store turned out to be semantic (removing it breaks dispatch), so it cannot be
cut as scaffolding. The remaining gap has to come from the lowering itself:
lazy NZCV, inlined RAM fast path, block dispatch and a coarse timing model to
replace the per-instruction tick.

Newest (2026-12-06, CTR-168): the 174.8 static figure was checked against
executed code and holds — in fact the dynamic ratio is slightly worse. Hitting
every emitted guest instruction in the real harness (46 instructions at the
entry, 482 across the nine switch selectors) and weighting each by its own
compiled ARM cost gives **194.0** and **192.8** ARM instructions per guest
instruction. That excludes the runtime helper bodies, so it is a lower bound.
The lean-backend pivot therefore stands on measured dynamic cost, not on a
static guess.

Newest (2026-12-06, CTR-167): the recompiler's cost is now measured, and it
is the critical blocker. The 27-function wide bank (308 guest instructions)
compiles to 223,674 B of ARMv6K `.text` — 53,845 instructions, **174.8 per
guest instruction**, a 181× expansion — because the default emission inlines a
cycle-accurate emulator into every instruction (PC store, yield check,
instruction counter, hook test, memory-cycle and trace calls, code-cache key,
`runtime_tick`). Stripping that bookkeeping drops it to 39.4 per instruction,
still over the 4.0 (268 MHz) / 12.0 (804 MHz) real-time budget. Host side the
pipeline is sound: the bank matches the IR reference on 64- and 32-bit hosts,
and the gate that proves it now passes on this host after a `TMP` fix. The
shipping path therefore needs a lean backend rather than a 1:1 translation of
every guest instruction; the next objective is to measure one.

Newest (2026-12-06, CTR-164/165/166): M2's scope is decided — **ADR-015**
puts the IPC boundary at M2's edge, because the poll cannot exit on a zero
reading and a fabricated peer would be the one thing M2 does not own — and the
three censuses that prove the interpreter's generality are in. The whole-image
sweep runs every word of `arm9.bin` through the real `dq_interp_step`
(no second decoder): 248,728 words, 239,575 supported, 8,544 refused across
18 named classes, 609 sandbox-window exits counted separately. It is an upper
bound, not a gap list, because a linear sweep includes literal pools and
tables — the tool says so on every run. Triaging by address found real code
the prefix never reached: `mcr 15` at `0x020008D4` (ADR-014's CP15 refusal,
expected) and two forms the interpreter refuses that the game genuinely uses —
`ldrb r5,[r3,#-1]!` at `0x0200099C` and an odd-shift register offset at
`0x0200C204`. The SWI census found no real SWI (950 encoded words, all
plausible sites data: `0xAF000001` at `0x020CA958` is the literal loaded by
`ldr r3,[pc,#16]`) but did find that an SWI would be logged as `coprocessor`,
indistinguishable from CP15 traffic. The IRQ audit (`docs/re/M2_IRQ_AUDIT.md`)
closes the question: there is no exception entry anywhere, IF is hardwired to
0, TIMER0/VCOUNT never advance, and the I/F bits are read by nothing — so the
controller is modelled storage feeding a delivery path that does not exist,
which is M3's under ADR-015. Six named gaps are recorded; G4 (SWI naming) and
G6 (the two refused forms) were M2's own and are closed: SWI now refuses as
`swi` (M2-224), pre-indexed immediate writeback executes (M2-223), and the
odd-shift register offset stays refused by name because its encoding shares
bits with ARMv5TE media multiplies. Whole-image census after both changes:
`words=248728 refused=8502 bus=609 swi=950`, PASS (the sweep includes data, so
its counts are candidates, not a program inventory).

Newest (2026-12-06, CTR-163): the `image="${1:-…}"` bug had three more
instances. `check_m2_reset.sh` documented `--arm9` but used it for half its
work, and — the real find — the gate was wired into nothing and had been
failing on `io=7` since DISPCNT modelling took the probe to `io=9`; it is
fixed and now runs in `make check`. `check_m2_state_consistency.sh` and
`check_interp_coverage.sh` treated a missing flag value as "no image" and
skipped silently; both now exit 2. The census's unused `--itcm` and
`--no-constructors` knobs and the duplicate `device-census` make target were
cut, but not before measuring what they showed: 498 functions / 20 touching
with ITCM and 317 / 18 without constructors, so neither changes the device
answer.

Newest (2026-12-06, CTR-161/CTR-162): the sub-boundary is now readable two
ways. `device_census.py` decodes the 491 post-IPC functions: **20 name a
candidate device address** (17 distinct: 5 modeled, 2 named-refused, **10
unmodeled**), 471 name none — a stated lower bound, since only PC-relative
literals and rotated `mov` immediates are seen. It also fixed two decoder bugs
that had corrupted the answer (a PC-relative `ldr` names a device through the
word it loads, not the pool address; and bit 23 was folded into the mask, so
`ldr r3,[pc,#128]` decoded downward and hid IPCSYNC while inventing an IME
hit). `reset_trace --itcm --resume-ipc` then traces the same continuation:
the **189 instructions are 63 distinct PCs**, with **8 call targets** — a short
interrupt-setup cluster, not game code. `reset_trace` had no `--itcm` at all,
so that premise was unreachable there; both gates (and the census) now run in
`make check`, and `check_m2_reset_trace.sh` had the same `$1`-as-the-flag bug
the walk gate had.

Newest (2026-12-06, CTR-160): the post-IPC closure is now an **executed
sub-boundary**. `reset_walk --resume-ipc` runs the entry to the refused FIFO
store, keeps the state that run reached (`r14=0x020CAD2C`, `cpsr=0x6000009F`),
and continues at `0x020CAD7C` with nothing reset — the one omitted effect is
the store the bus refused, and every line says `handshake=not-crossed
ipc-store=not-performed`. The premise is checked: without the ITCM bank it
refuses with the real end (`0x01FFD364`). Measured: **189 instructions**,
ending on a 2-byte **read** of IPCSYNC at `0x020CADA4`, after
`AcknowledgeSpecificInterrupts`, `0x020C6AEC` and `EnableSpecificInterrupts`
— all served by the modeled IME/IE/IF. So modelling IPCFIFOCNT alone buys 189
instructions and no more, and the 491-function static closure is **not
reachable by execution**: only its prologue runs, because the next access is
the IPCSYNC read that M2-166 refused to fake. Gate exit 0 with
`boundary=post-ipc (executed=189)`; `test_m2_reset_walk` 20 tests OK.

Newest (2026-12-06, CTR-158/CTR-159): the reset-walk gate now covers the IPC
named end, and its `--arm9 PATH` never worked — the script read `$1`, which is
the flag, so the real-image branch failed on an identity refusal while an
exported environment passed. It is parsed now, `--itcm` uses the slice beside
the image (missing slice = named skip), the stop line is asserted exactly, and
`itcm_executed > non-itcm_executed` is read from the runs rather than pinning
598,325. Both this gate and `check_interp_coverage.sh` now run in `make check`
(`tool-gates`, image-free, ~1 s, named skip), because neither was ever invoked
by it. The **class census** (`interp_coverage --arm9`) then answered the next
question by measurement: with the bank placed the prefix executes 598,325
instructions and ends on a bus fault with **every interpreter class at 0
refusals** — the next blocker is a device, not an opcode. Its limit is stated
in its own output (`stops-at-the-first-refusal nothing-allowed
nothing-stepped-over`); without the bank it flags `artifact=missing-itcm` and
fails rather than reporting `undefined` as a class. Host **273,935 checks / 0
failures**, Python **593 OK (10 skipped)**, `make check` exit 0 including both
tool gates.

Newest (2026-12-06, CTR-156): the DS I/O page is now a documented model, not
just two registers — DISPCNT (`0x04000000`) and DISPCNTSUB (`0x04001000`) are
stored and named, `docs/re/NDS_IO_MODEL.md` records each register's evidence
and what is refused, and the walk prints `io refused addr=… register=…
named=…` so a named register's access is never reported as an unmodeled
device. DISPCNT starts at zero because this loader does not run the DS
firmware — a model boundary, not a hardware claim. Two real bugs surfaced:
the name lookup used a fixed four-byte width (so `0x04000008` named VCOUNT)
and `DQ_BUS_MAX_IO_REGIONS` (8) was smaller than the regions the runtime
attaches (9), which made `dq_game_runtime_init` fail. Host **273,924 checks /
0 failures**, Python **589 OK (9 skipped)**, all scripts and the records gate
PASS. With the ITCM bank placed the prefix executes **598,325** instructions
and stops on the **IPCFIFOCNT write** at `0x020CAD78` (`0x04000184`, width 2,
value `0xC408`; the records earlier called this address IPCSYNC, which is
`0x04000180` — corrected 2026-12-06); that device stays unmodeled on purpose
(M2-166 is the
decision), because the IPC peer is a timing wait.

Newest (2026-12-06, CTR-152…CTR-155): dual (extra) load/store transfers
execute, and finding them uncovered a **silent misdecode in the game's own
code** — the halfword path had read an LDRD as a byte store, so the write
report moved from `changed=6327` to **`changed=10748`** with the executed
count unchanged. The ITCM bank's real source is the extracted
`arm9/itcm.bin` (5,952 B, sha1 `d76b5a10…`; the autoload record
`{0x01FF8000, 0x1740, 0x5B40}`), with a contract that only places a
bank whose shape and identity match. The tools now measure the digest, the
write report and the dump over every attached window, and `reset_walk
--itcm PATH` feeds the bank: the reset prefix executes **597,959**
instructions (`+8,435) and stops on a **bus read of width 4 at
`0x04000000`** — the NDS IO register block, which the bus does not map
(M2-165). Host **273,887 checks / 0 failures**, Python **589 OK (9
skipped)**, coverage PASS, walk/trace/state-consistency PASS,
`records-artifacts: PASS`, `make check` exit 0. The FTP server still did
not answer, so the card is unchanged and its state is unknown.

Not verified by this packet: an emulator run, NDSP playback under sustained load, SD card
write on Old models, the `.3dsx` memory mode (CTR-040), Old/2DS hardware, and
any game reproduction (M2). Old/2DS device gates are deferred until after the
first public release; the third packet did confirm upright orientation and the
fixed build's pacing on New 3DS XL.

2026-12-04: the same `5fc3bf5-dirty` packet came back with "installed cia:
 yes" and every field unchanged, so the report reproduces across sends and the
normalized package installs (OA-013 closed, CTR-056 accepted). The owner also
supplied the panel's raw touch range from 3DSident, (005,005)-(314,234):
CTR-061 now maps only that usable area onto the DS 256x192 grid, host-tested
(195,025 checks, 0 failures). Tier 3 now exercises the crosshair: `sh scripts/check_azahar_smoke.sh
--scenario touch` injects three panel points and requires the centre within
1 px of this mapping (0.0 px at all three, build `6f96167-dirty`; TEST_MATRIX
tier 3, `checks=19 failed=0`). The on-device stylus/crosshair check is still
pending (OA-009 closed; TEST_MATRIX tier 4, "Touch").

## What exists

- `src/core/` (16 modules) — host-tested, ARMv6K-clean; includes the bounded
  guest memory bus (`memory.c`), the ARM9 guest CPU state container
  (`guest_cpu.c`), the generated-bank bridge (`generated_runtime.c`) and the
  target-side storage that defines the `g_cpu` symbol, 4 MiB main RAM and one
  bound runtime (`game_runtime.c`).
- `src/m2/` + `include/dqix3ds/smoke.h` — the generated-code ABI glue for the
  optional target smoke build (`make SMOKE_BANK=<gen>`), which runs one
  recompiled ARM9 function on the console and records its digest in the report.
  Normal builds report `not-built` and their document is unchanged.
- `src/ctr/` — boot, display, input, NDSP bootstrap, environment probe, report
  writer; now linked into a `.3dsx`.
- `tools/` — ROM identity, `.dqx3` pack/verify/list, GPC2/NARC/NAT/Script
  readers, local script-string extraction, the tag/parameter inventory, the
  `hondana`/message-entry evidence (`docs/re/MESSAGE_ENTRIES.md`), the save
  container reader and data-block field map (`tools/dqixsave.py`, 85/85 corpus
  CRC sweep and writer round trip, `scripts/check_save_corpus.sh`,
  `docs/re/SAVE_FORMAT.md`), the overlay-table validator (`dqixoverlay.py`) and the ARM ELF-attribute audit
  (`elfattr_audit.py`), validated on the owner's dump where applicable.
- `tools/ctr016/` — host harness, bank configs, pinned finder patch,
  clean-tree exact-boundary gate, reset-path gate and tail audit for the
  bounded recompiler probes; generated
  code stays in `/tmp`, never in the repository.
- `tests/` — 195k assertions, synthetic fixtures only.
- `dist/` — prebuilt `.3dsx` and `.cia` plus the FBI QR code, for the owner.
- `site/` — the preview install page and its static assets
  (`site/public/*.cia`/`*.3dsx` are copied from `dist/` at package time and
  git-ignored; `index.html` is tracked). It was re-deployed and is published
  at `https://dqix-3ds-test-install-80nx6c-preview.freebuff.site` (preview;
  production is not deployed). This network's SafeBrowse filter redirects
  `*.freebuff.site` to `www.safebrowse.io`, so the page could not be fetched
  from here; it needs cellular data or an allow-list entry. It is not
  required by the build, and it can be taken down on request.
- `INSTALL.md` — plain-language install and report-return steps.
- CI definition, toolchain scripts, mandatory records.

## Blockers

1. **Owner ROM and extractions are local** → all three dumps now sit in the
   ignored `roms/` folder and the readers run here directly (2026-12-03).
   Game data still never leaves the machine: only counts, hashes and type
   statistics enter tracked docs. Extracted trees stay outside the repository;
   `roms/` and `savs/` are git-ignored.
2. **No console attached now** → new hardware evidence needs the owner; OA-002
   was resolved once on a New 3DS XL (2026-12-02). Impact: any new build's
   New 3DS gate; Old/2DS gates are deferred until after the first public
   release. Mitigation: prebuilt artifacts plus the report schema the owner can
   return.
3. **libctru is image-provided, not the pinned commit** → artifact reproducible
   only by image digest. Impact: CTR-025/CTR-030.
4. **Reference checkouts are read-only inputs** → `references/` is present
   locally (retrieved 2026-12-02) and git-ignored; commit/licence evidence is
   recorded in REFERENCES.md. The recompiler's exact-size boundary fix is
   carried as
   `tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch`; the
   clean-tree gate extracts and patches a disposable copy, never the checkout.
   Impact: research reuse decisions (CTR-003, CTR-026); the shipping build has
   no dependency on the checkouts, but the CTR-016 gate requires the pinned
   checkout and its toml++ header.
5. **GitHub Actions startup failure on the new repository** → the code is
   pushed to the new private repository `ojsaucer/DQIX-3DS` (2026-12-04,
   `main` at `fbef92d`; `origin` points at it, the old URL is `upstream`).
   Every push, including a throwaway one-job workflow, ends as
   `startup_failure` in 0 s, so the block is account-level rather than the
   workflow file; the billing endpoint needs the `user` scope and cannot be
   read from here. Impact: no CI run yet; local host builds and tests remain
   the gate. **Deferred by owner (2026-12-04):** CI is not pursued for now and
   the local gate is authoritative; OA-003 is parked and one billing action
   would reopen it.

2026-12-03 orchestration batch: the save container is proven host-side.
`tools/dqixsave.py` reads the 64 KiB image as two 32,768-byte slots and
verifies the marker and both CRC-32 windows on all 85 corpus saves (85/85,
both slots); the third window is inferred (its block is zero everywhere),
`--copy`/`--reseal` write a separate image only (byte-identical round trip,
input never modified), and 19 synthetic tests cover it. CTR-052's next step is
the field map. Message-table shapes are measured (`--shapes`): every one of
the 135 `message_bank` files holds one `0x66` count equal to its `0x67` record
count (135/135), the `0x67` signature has no within-family variance (6,585
records), `questmsg` is 13 params (12 strings; index 8 always null, index 9
set in 5, no 14-param record), and the bookshelf is 815 `iiiisss` records
(525 plain + 290 recipe). The queueing call site stays bounded-open: `htana`
has 0 hits in the pinned ARM9 and the matched sources compose the name at
runtime. Local gate: `make -f Makefile.host check` reports 231 tests OK.

2026-12-03 second orchestration batch: the save data block now has a
structural field map (`tools/dqixsave.py --map DIR`, over all 85 images): 53
distinct data blocks, 9,833 varying bytes in 1,560 runs, four fixed
character-name slots (inferred), 68 text-style runs from a 31-symbol alphabet,
and 24,969 bit positions that become set along story order and never clear
(inferred progressive unlock bits). No item, inventory, gold, party-stat or
progress layout is named — that needs a save pair differing in one datum
(OA-014). `scripts/check_save_corpus.sh` proves the writer over the whole
corpus: 85/85 `--verify`, 85/85 `--copy` and `--reseal` byte-identical, input
hash and mtime unchanged, 0 failures, SKIPPED when the corpus is absent.
Local gate: `make -f Makefile.host check` reports 261 tests OK.

2026-12-03 third orchestration batch: OA-014's controlled pairs arrived and
the save data block now has named fields. Three saves were taken from the 016
baseline with one change each (a shop purchase, one item moved into the bag,
a level-up battle), all six images verify, and they stay local in the ignored
`testdata/save-pairs/` tree. The character record of
`references/wiki/Party.md` is confirmed in the save: thirteen `0x23C` records
at the data block, thirteen level bytes at `+0x02`, thirteen experience words
at `+0x1C`, the current vocation at `+0x50` with its held bit at `+0x54`, the
name at `+0x140` — the field map's four fixed text runs are these names. The
level pair moves the level byte by 1 and the experience word by 1,050; the
shop pair lowers the 3-byte gold at `+0x2C30` by 40; the item pair moves a
2-byte entry from `+0x1D14` to the bag's first free slot at `+0x1D70`
(`0xFFFF` empty). Still not decoded: the item numbering, the per-vocation
sub-record, the per-stat and equipment blocks, quest flags and story
progress. Record: `docs/re/SAVE_FORMAT.md`. Local gate:
`make -f Makefile.host check` reports 261 tests OK.

2026-12-03 fourth orchestration batch: the OA-014 analysis is now
repeatable and the item lists are mapped. `tools/dqixsave.py --pair BASE
CHANGE` diffs the data block of two images and prints only the differing
runs (offsets relative to the data block, length, and for 8 B or fewer the
value and signed delta, never a text run's bytes) after both images parse,
carry the marker and pass the two proven CRC windows; 9 tests.
`tools/tests/test_save_pairs.py` locks the decoded offsets (level +1,
experience +1,050, gold −40, the entry moving from `+0x1D14` to the bag's
first free slot `+0x1D70`) and skips with `skipUnless` when the local pairs
are absent, so CI never sees a false pass; 8 tests. The item tables are
fixed-size: a three-`u16` header at `+0x1D0C`, list A of 8 entries at
`+0x1D12..+0x1D21`, zeros to `+0x1D66`, and the bag of 152 entries at
`+0x1D68..+0x1E96` (`0xFFFF` empty; live + tail always fills the size; all
bag values high byte `0x56`). The entry numbering stays undecoded: no
additive offset lands a documented item number on an observed entry, and
those documented numbers are actions, not ids — OA-015 asks for the item
table locally. `woodus_393hrs.sav` has a different layout and is excluded.
Local gate: `make -f Makefile.host check` reports 278 tests OK; the corpus
gate still passes 85/85.

## Exact next commands

The paths below are the earlier hosted-Linux form. Locally, follow
[LOCAL_SETUP.md](LOCAL_SETUP.md) with devkitPro/MSYS2; the Python tooling needs
no toolchain.

```bash
# rebuild the prebuilt app from the container toolchain
scripts/fetch_image_toolchain.sh
export DEVKITPRO=$HOME/devkitpro DEVKITARM=$HOME/devkitpro/devkitARM
export PATH=$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH
make

# regression baseline
make -f Makefile.host check
ARM_GCC=$HOME/toolchains/xpack-arm-none-eabi-gcc-15.2.1-1.1/bin/arm-none-eabi-gcc \
  ./scripts/check_arm.sh
```

## Next action

The owner's dump is identified (`YDQE`, SHA-1 `c7c3014c…278`) and its tree is
measured: 7,481 files, 23 directories, 35/35 compressed overlays, zero
overlapping extents (`docs/re/ROM_INVENTORY.md`). The header's `total_used` is
stale on this dump; `max end 0xf5f7c3c` is the real boundary.

Extraction is available locally (`dqixextract.py`, byte-exact with a SHA-256
manifest). `data/scenario` turned out to be 791 GPC2 archives, 76 NARCs and 33
SB2 files, so `tools/dqixgpc.py` + `tools/l5compress.py` now read GPC2 headers,
entry tables and compression methods. All 791 archives parse and `--verify` decoded 43,510
entries with 0 failures, so LZ10, RLE and Huffman8 are validated on real data.
Two 0x1C-byte archives are legitimately empty. Entries can be extracted locally
(`--extract`) with a SHA-256 manifest. `tools/dqixnarc.py` reads the 76
NARCs, and the decoded entries turn out to be 43,395 Script `.bin` files plus
115 NAT `.nat` string lists — the dialogue/script surface. `tools/dqixnat.py` now
reads the NAT files (3,495 entries, 352 KB — supplementary), and
`tools/dqixscript.py` reads the 43,395 scripts' instructions and string
references. Script reading (CTR-037) and local string extraction (CTR-039) are done:
43,395/43,395 scripts parse, and the extracted strings' 43,395 manifest hashes
re-verified with 0 mismatches. CTR-038 is in progress: tags `0x0001`-`0x0005`
are named from the wiki's USA-code handlers. `0x0064`/`0x0065` are neutral
`metadata.field_64`/`metadata.field_65`: the values are date-like, but both
known loaders ignore them and no fixed version/date role is proven.
The 170 message files split into 135 `message_bank` files, where the single-int
`0x0066` equals the `0x67` record count in every file, and 35
`message_entries` (`htana*`) bookshelf files. `0x67` is named
`message.entry`: `(quest, message_id, text)` in `btl_qmes` (overlay 23's
loader names `data/scenario/btl_qmes.gp2`; its quest-battle end path filters
on the quest and looks up by the message id), `(id, male_text,
female_text)` in
`cmt*` (3,180/3,855 identical, 675 mostly gendered substitutions; the loader
reads the first string for sex 0 and the second for sex 1), `(page, text)` in
`str_ol` (the Story So Far's progress number), and `(quest, name, offer,
progress1..progress7, value10, clear, hint)` in `questmsg` (confirmed by the
quest accessors; the 0-7 log field leaves the `value10` slot unreached).
Bookshelf `0x66` records are `map, bookcase, book_type, recipe_book, text0,
text1, text2` plus recipes;
all 525 seven-word records are plain books, and the 290 longer records are
recipe books. The 33 `SB2` files still have no public bytecode spec; their container is now
read structurally by `tools/dqixsb2.py` (33/33 files, 140 entries, 0 failures).

2026-12-02 orchestration batch: CTR-028 is verified-host (35 overlay entries,
four 0x20-byte units explain the “31” subset); CTR-038 now has two loader
tables showing `0x64`/`0x65` are no-ops, the six-digit/timestamp values swap
order in `questmsg`, no `htana` loader exists, and slot 9 has no second caller;
CTR-030 now has a current-source fix: `src/ctr/sync_armv6k.c` + the Makefile
keep libgcc's v7 `_sync_dmb.o` out, and the same-flags ELF merges as
`v6K`/`Thumb-1` and audits clean (the shipped dist ELF is still absent);
CTR-016's multi-block bank matched the IR interpreter with 7 functions and a
27-entry dispatch table, and the exact-size boundary fix now emits the same
guest code as two whole functions with one runtime dispatch on both 64- and
32-bit hosts. The wide bank is now 27 code-only functions (1,232 entry bytes):
all 20 post-return data-tail extents are excluded and now independently
re-decoded by `tools/ctr016/check_tail_exclusions.py` (20/20 passed), and the
64/32-bit + ARMv6K gate passes with `.text` 223,674 B and dispatch 4,932 B. The
remaining finder diagnostic at
`0x0208DA34` is a bounded `ADDLS PC, PC, R5, LSL #2` switch whose nine targets
are inside `func_0208da18`; all nine selectors now match the IR interpreter at
both host widths, while most other emitted functions still lack per-function
runtime evidence. The M2 foundation now has a host-tested guest bus (one RAM
window, eight MMIO regions, 195,025 checks), an ARM9 register/CPSR state
container (16 core objects), a generated-bank bridge that replays the CTR-016
start and switch selectors on the host, and a measured budget plan. Targeted execution
now covers the switch plus one additional bounded leaf; the SB2 container
parser is tested on synthetic fixtures and 33 local files, while its bytecode
remains unknown. See `docs/re/CTR016_WIDE_BANK.md`,
`docs/architecture/MEMORY_BUDGET.md`, `docs/architecture/M2_RUNTIME.md` and
`docs/re/SB2_PROBE.md`.

2026-12-02 orchestration batch: the target-side storage question is settled —
`src/core/game_runtime.c` defines the `g_cpu` symbol generated code expects
(180 B, ABI-identical), a 4 MiB main-RAM window, one bus and one bound runtime,
with 97 new host checks and 16 core objects on the ARM audit; the replay now
covers all 27 emitted functions (`cases=64 functions=27 full=23 partial=4
executed=37 faultparity=19 skipped=8 failed=0 result=PASS`) and records that
post-fault registers are not fault-point state; the ARM9 reset path is decoded
statically (`docs/re/ARM9_ENTRY.md`) and shows the CTR-016 bank is **not** on
it — the direct closure saturates at 28 functions and the only in-window hit is
an excluded extent; and the SB2 record boundary is now enumerated by a
14-word-prefix fingerprint with 173/173 coverage, 0 false matches and 0
unexplained gaps, while the body encoding stays unknown.

Target smoke build (CTR-047; rebuilt from HEAD 2026-12-05, build
`6f96167-dirty`): `make SMOKE_BANK=<gen>` links one generated bank into the app
and produces `dqix3ds-smoke.3dsx` (216,912 B; `.text` 193,316 B, `.data`
7,608 B, `.bss` 5,274,584 B, elf 1,641,720 B) with a single `g_cpu` and the
emitted dispatch table. The 2026-12-02 build was 407,040 B (`.text` 381,332 B,
`.data` 7,800 B, `.bss` 5,253,960 B). The host twin (`scripts/check_m2_smoke.sh`)
prints the digest the device must reproduce: `state=returned
entry=0x0208D9E8 insns=46 dispatches=1 pushes=1 returns=1 cpsr=0x200000D3
mem_hash=0xB2B50AD4`, and the 46 instructions match the recorded CTR-016 start
case. The linked ELF passes `scripts/check_elf_audit.sh` with 0 instruction
findings. Target execution is **verified-hardware**: on 2026-12-02 the owner
installed `dist/dqix3ds-smoke.cia` on a New 3DS XL and the returned report
reproduced the host digest exactly — `state=returned`, `insns=46`,
`dispatches=1`, `returns=1`, `cpsr=536871123`, `mem_hash=2998209236`, and the
same R0-R3/R13-R15. That is the first recompiled DQ9 ARM9 code to run on
hardware, through the shared `g_cpu` and the 4 MiB bus. It is one function
with a synthetic fixture, not game boot. The same build re-passed the M1 gate:
600/600 frames, 0 missed, 100.00% on time, 804 MHz, 0 audio underruns.

2026-12-02 reset-path bus map (CTR-048, CTR-049): the guest bus gained RAM
aliases, so `0x02400000` are windows onto the one
4 MiB array; `src/core/ds_mmio.c` models just the two registers the entry uses
(VCOUNT reads 0 and ignores writes, IME keeps bit 0), with every other offset in
`0x04000000-0x04000FFF` faulting; and `src/core/ds_vram.c` maps palette RAM
(`0x05000000`) and OAM (`0x07000000`) as 1 KiB stores with their `+0x400`
mirror. `tools/m2/reset_probe.c` drives the decoded crt0 body's accesses through
that bus and reports `ok=10 fault=0 first_unmapped=none state=preflight`: the
stack word written at `0x027E3FFC` reads back at `0x023E3FFC`, both clears land
in storage, and entering `0x02000800` records a dispatch fault at that PC rather
than a bus fault. With `--arm9`, the entry word `0xE3A0C301` decodes to
`mov ip, #0x04000000`. Host suite 193,200 checks / 0 failures; the target ELF
builds and audits clean (v6K/VFPv2, 0 findings) and the smoke twin still prints
`mem_hash=0xB2B50AD4`. No address in the entry body is unmapped; a generated
body for the startup is the remaining step.

The reset-path bank now links and runs. `Entry`'s literal pool is an entry in
the seed manifest's `unsupported` list, so the generator renders the function
at its code-only `0x130` and the emitter stops at `0x02000930` instead of
decoding pool words. The ndsrecomp ABI helpers the bank calls are implemented
in the runtime (bank-switching MSR, CP15 CRn 7 as a documented no-op, any other
CP15 access as a recorded fault, CPSR-from-SPSR exception return), with
`tools/ctr016/runtime_shim.c` for the comparison host. `--start`/`--stop` in
the CTR-016 gate select and bound the bank; the reset bank compares equal to
the interpreter for 18,536 instructions (`insns=PASS (18536/18536)`) and passes
the ARMv6K attribute and mnemonic checks. The wide bank is unchanged: 27
functions, tail audit 20/20, gate PASS.

`func_02000ab0`'s pool is excluded the same way as `Entry`'s: it returns at
`0x02000B64` and its 12-target literal pool (`0x02000B68-0x02000B97`) is now
a data-in-code extent, so the emitted code ends at `0x02000B68` (code size
`0xB8`). `check_tail_exclusions.py` audits both terminator forms: a return,
and a BX whose target register is loaded from a PC-relative load from the tail
and points outside the function. Reset audit 2/2, wide audit 20/20, reset
manifest records 2 pools. The reset gate passes again (`compare: …
insns=PASS (18536/18536)`, ARMv6K PASS), and the emitted bank now has no
`runtime_exception_return` at all.

The reset gate now runs past `0x02000970`. The reset bank grew to 10
functions (`Entry`, `func_02000954`, `func_02000970`, `func_02000a1c`,
`func_02000ab0`, `AutoloadCallback`, `func_02000b98`, `func_02000b9c`,
`func_0200d890`, `func_0200edc8`), and the harness fixture hands the crt0 a
null LZ union input at `0x02000BB4` so the BIOS decompressor takes its null
guard (both sides run the same 2M-step-bounded path instead of decompressing
an arbitrary image word). The run covers the whole crt0 body — clears, CP15
writes, module/region init, stubs — and reaches the constructor walk at
`0x02000EDC8`. The constructor-table question is now settled statically
(2026-12-04): `0x020E5920` **is** the first constructor (decomp `delinks.txt`
`.init start:0x020e5920`, `symbols.txt` `__sinit_020e5920`, `relocs.txt`
`from:0x020eeb18 kind:load to:0x020e5920`), while `0x020CADE0` is
`0x020CAD24 + 0xBC` inside `ZeroInitializeIPCCommandHandling` — the IPC poll
body, not a constructor. So the earlier "generated vs interpreter" note was a
desynchronised stop, not a code disagreement. The gate now re-runs here:
OA-017 re-pinned it to the real image (`c7bd3a50…`, 994,912 B) and this dump
PASSes (236 ARM9 + 38 ITCM functions, stop `0x020C8D74`, 30 dispatch
entries, 523,055 instructions). The recorded 561,027 is not reproduced by
the run and stays unexplained.

CTR-062 (reset-path replay on this machine, 2026-12-04) is **verified-host**
again: `dsd` v0.12.1 extracted the real USA image with no BIOS (CTR-070),
OA-017 re-pinned the gate to it, and the gate PASSes here (236 ARM9 + 38
ITCM functions, stop `0x020C8D74`, 30 dispatch entries, 523,055
instructions). The old "image identity" blocker is withdrawn: the previous
pin's 1,000,984 B is 0x17B8 inside BSS because the size came from
`data_020f4618`, a BSS symbol in the USA map, and the ITCM manifest's BSS
`source_start` was wrong too — the ARM9 image does not embed the ITCM;
`dsd` extracts it separately. The gate script now derives its stop from the
unmapped-IO access when the two banks cover the whole path (no dispatch
miss occurs). The recorded 561,027-instruction count is not reproduced
(523,055 here) and remains unexplained. `tools/dqixarm9.py` is unchanged.

CTR-060 (item table, 2026-12-04) is **verified-host**. `tools/dqixgpc.py`
extracted 163 entries of `data/prm` locally (3,763,971 B, ignored). The USA
`itemname_en.nat` (56,756 B, SHA-1 `edf6ae4d…`) has 1,178 16-byte records
(off, off, grammar word, id) and 1,069 singular / 1,111 plural names; the
66 records with a plural offset below their singular share a plural. There
is no item-id base: a save's slot at data-block `+0x1D68` holds `0xFFFF` or
the id itself, and all 731 live slots of the 91 saves name. Ten category
tables hold 2,601 entries (combined 1,423; tools 234; weapons 268; helms
132; body 183; gloves 78; footwear 101; legwear 85; accessories 52;
shields 45). `tools/dqixitem.py` parses both tables and names a save's bag
(14 tests; suite 308 tests); `docs/re/ITEM_TABLE.md` records the layout.

CTR-064 (scripted differential harness, 2026-12-04) is **verified-host** for
the harness paths, re-run on the real USA image after the re-pin: both scripts
PASS (`agreement.dqs` `faultparity=2 mismatched=0 digest=0x82039C75`;
`basic.dqs` `executed=1 faultparity=1 mismatched=0 digest=0x8E102E63`), and
self-check, skip and malformed-script paths all behave. `basic.dqs`'s old
`FAIL` (`0xC07728C7`) was the byte mismatch against the stored region and is
not reproduced. The M2 gate comparison is still not met: two scripted PASSes
are not whole-game differential evidence, and CTR-050's closure lacks the
constructor-table walk.

CTR-065 (memory workload probe, 2026-12-04) is **verified-host** for the
counts and models: guest high-water 4,194,304 B, MMIO 6 B, VRAM 2,048 B,
one deliberate bounds fault, asset model 19,922,944 B and arena model
6,291,456 B of their caps, two runs byte-identical (digest `0xA1157F2A`).
The numbers are in `docs/architecture/MEMORY_BUDGET.md`; GPU staging,
audio and the real game workload stay unmeasured, so the M2 entry
condition "measured, not estimated" remains partly met.

CTR-063 (bookshelf, 2026-12-04) is **verified-host**: a `htana<L>_<lang>`
file is an ordinary `Script` container (two metadata instructions and one
`0x66` record per shelf entry). 7 archives, 35 entries, 312,656 B; 163
entries per language (525 plain + 290 recipe books) with 100% invariants and
identical ints across the five languages. `tools/dqixshelf.py` (9 tests);
`docs/re/MESSAGE_SHELF.md` records the layout.

CTR-066 (entry-reachable closure, 2026-12-04) is **verified-host** for the
derivation: `tools/ctr016/reach_closure.py` reuses `dqixboot`'s decoder and
matches `dqixboot.explore(..., follow_literals=True)` byte-for-byte at depths
3, 6 and 12 (the stored region's figures 32 / 718; 43 tests) -- with
`clamp_extents=None, pointers=False`, because explore decodes a body whole
where the closure tool clamps it at its decomp symbol end; both tools now
take the same `roots`, and the boot CLI still has no `--roots` flag. It
also
it now follows the initializer table at `0x020EEB18` by default (CTR-069's
extension: 493 / 11,895 at depth 12, max depth 9, `--no-constructors` for
the direct set, 321 / 8,087), clamps each body at its decomp symbol end
(`--symbols`), which resolved `_fadd` (0x21C, the symbol's own size), and
follows a named function pointer passed as a call argument (`--no-pointers`
turns it off), which models `__cxa_vec_ctor`'s constructor and the
runtime-installed callback table: 586 / 12,896. These supersede the
figures this paragraph
first quoted because the decoder used to treat `pop {...,pc}` /
`ldm ...,{...,pc}` as ordinary instructions, so a body decoded through
every function's return into the next one (`blx rN` was also decoded as
unrelated; all fixes are in the same 2026-12-04 change). The cross-checks
before keeping them: 254 of the 586 bodies are exact decomp ARM
symbol+size matches, and all 236 of the gate's executed functions are
inside the closure. `docs/re/ARM9_ENTRY.md` §2 now carries the current rows
(321 / 8,087 direct, 493 / 11,895 with the table, 351 / 8,420 and
586 / 12,896 with the pointer model), which reproduce on the decompressed
image (994,912 B, ending `0x020F2E60`); they do not reproduce on
`build/tmp/arm9/arm9.bin`, the ROM's stored ARM9 region (638,196 B,
`62bf5719…`, ARM code only in its first `0x4000` bytes, ending
`0x0209BCF4`).

CTR-067 (data-in-code audit, 2026-12-04) is **verified-host**:
`tools/ctr016/audit_extents.py` re-derives the reset bank's two exclusions
in `0x02000800-0x02004000` from the image (48 extents, 21 tails, 0 escapes,
90 indirect, 0 contradictions; the 91 earlier recorded is the stored
region's figure) and renders reasons through `gen_wide_bank.TAIL_RE`; it now
matches the 20-extent hand table (`known: recorded=20 matched=20
differences=0`) on OA-016's real image, where it could not be compared
before -- only inside the window the hand rows were measured in
(`0x0208C000-0x0208E800`); with the reset window it reports `matched=0
differences=20`, and `--validate-known` now names its window.

CTR-068 (coverage report, 2026-12-04) is **verified-host**, and the re-run
on the real image withdraws the count-only ratio. The direct closure is
351 functions / 8,420 instructions; following the initializer table
at `0x020EEB18` (CTR-069) and the named pointer arguments makes it 586 /
12,896 at depth 12 (max depth 9), and **all 236** of CTR-050's reset-bank
functions are inside it — `banked=236 reachable=586 ratio=40.3%
banked-not-reachable=0 coverage=100.0%` (with the wide bank: 26 outside). The two sets are
not nested (3 direct-only, 238 table-only, 348 shared). The 19.3% assumed
every banked function is reachable, which is false.
The max depth falls from 10 to 9 because the 42 table targets are roots at
depth 0: 36 of the 348 shared direct bodies change depth (none rises) and
the two direct depth-10 bodies sit at depth 7 in the table set. Depth is
discovery distance, not a code property.
There is **no autoload pointer table**: no 4-byte word in the image equals
any function pointer the closure needed, and the ARM9 build info at
`0x00000BA0` holds the ITCM/DTCM addresses (`0x020F4600`, `0x020F4618`,
`0x020F2E60`, `0x021536E0`). The 10 that were outside are now bodies:
`func_02003C3C`, `func_0201C0E8`, `func_02028CCC`, `func_0203BE64`,
`Model3D::Model3D` and `func_020A1FFC` are `__cxa_vec_ctor`
constructor/destructor pointers loaded from PC-relative literals, and that
edge brings in `SPRSprite::Names::Reset` (`0x02048080`) through
`func_0201C0E8` and `StringList::StringList` (`0x020DFC2C`),
`StringList::Reset` (`0x020DFC40`) and `StringList::StopLoad`
(`0x020DFE88`) through the runtime-installed table; 6 of the 10 are
constructor/destructor pointers loaded into `r3`/`ip` from PC-relative
literals passed to `__cxa_vec_ctor` (`0x0200EE94`), not branch targets.
So 236 of the 236 are in the closure. (Earlier records wrote the three StringList addresses
with one extra hex zero, `0x0200DFC*`; the decomp's real addresses are
`0x020DFC*`.)
The ITCM manifest pins
its own image (`d76b5a10…`) and the tool correctly refuses to validate it
against an ARM9 closure.
`docs/architecture/M2_COVERAGE.md` records all of this. The Python suite
passes and `make -f Makefile.host check` exits 0. CTR-069 (coverage growth)
is **verified-host** for the ARM9 image; the ITCM's static closure is 9 of 38
(CTR-069b), and the remaining gap is its runtime-dispatched methods. The ARM9 closure's one register-indirect transfer is
not unresolved: `bx ip` at `0x020DC1F4` takes pool `0x020DC1F8 = 0x01FF8F00`,
inside the ITCM at `0x01FF8000`, so the closure reports it as a cross-image
transfer (`transfers`). The six ARM9 sites that enter the ITCM
(`0x01FF85B8`, `0x01FF860C`, `0x01FF8810`, `0x01FF8F00`, `0x01FF96FC`,
`0x01FF9718`) seed its closure (`--roots`, now a CLI option) and reach 8 of
its 38 bank functions (70 instructions) at depth 1; with the program's own
first function as the entry the same run reaches 9 / 94, and the other 29 are
`VRAMStagingManager` methods dispatched through runtime vtables. The report
now prints `coverage=23.7%` for the ITCM (reachable/banked) beside
`ratio=100.0%` (banked/reachable = 9/9); on the ARM9 closure
`coverage=100.0%` because every emitted function there is reached. A
report-only table scan (`tools/ctr016/callback_tables.py`) finds the
initializer table at `0x020EEB18` (42 entries) among 52 ARM9 word runs, but
**no run that holds an ITCM address** and none in the ITCM image at all, so
the 29 methods' vtables are runtime data, not a static table.

CTR-070 (dsd extraction, 2026-12-04) is **verified-host** and changes that
blocker: `dsd` v0.10.2/v0.12.1 extract all three dumps here with **no ARM7
BIOS** (`arm9.yaml`: `encrypted: false, compressed: true`), giving
`arm9.bin` 994,912 B (0xF2E60) — USA `c7bd3a50…`, EUR `6ffb5099…`, JPN
`ec468271…` — `itcm.bin` 5,952 B (`d76b5a10…`, the recorded ITCM hash),
`dtcm.bin` 96 B and all 34 overlays. On that image the closure reproduces
351 ARM functions / 8,420 instructions at depth 12 (the table set: 586 /
12,896). Those figures are the `pop {...,pc}` return fix plus the
symbol-end clamp and the pointer model (the earlier ones were inflated by
bodies decoding through returns or past their symbol, or missed the
`__cxa_vec_ctor`/callback arguments), and the tail audit still matches the
hand table 20/20 with 0 differences inside the hand window
`0x0208C000-0x0208E800` (the reset window is a different comparison). The
gate's old pin `cfd42445…`/1,000,984 B was none of these (1,000,984 is
0x17B8 inside BSS, because the size was inferred from `data_020f4618`, a BSS
symbol). OA-017 replaced it with `c7bd3a50…`/994,912 B and the gate PASSed.
CTR-069 (coverage growth) is **verified-host** for the ARM9 image (586 /
12,896, `banked-not-reachable=0`); the ITCM's static closure is 9 of 38 from
the six ARM9 entries (CTR-069b), and the remaining work is its
runtime-dispatched methods.

## Card transfer (2026-12-08, CTR-171)

The console is `3ds.local` = `10.0.0.194`. Its FTP server listens on **5021**
(not the `ftpd` default 5000, which is actively refused), anonymous login, and
the SD card root is the FTP root; `/cias/` is where installable packages go.
A scan of every port on that host found no other listener. Every earlier
"FTP server did not answer" note in this file was made against port 5000 and is
therefore about the probe, not the console.

## Console reports collected (2026-12-08, CTR-172)

The three documents in `sdmc:/3ds/dqix3ds/` were pulled over FTP and archived in
`benchmarks/2026-12-08-dqix3ds-*.json`. The app's own gate calls the current
trace/report pair `consistent` (three digests compared, all equal) and the
previous report `inconsistent` on the CPU digest, which is the older
coprocessor-fault entry path rather than a disagreement about today's build.

None of it is evidence about the sprite work. A first reading of the title's
content size (169,984 B against a 199,616 B package) suggested the old binary
was installed; that reading was wrong and is withdrawn — the CTR-170 package's
own content is 169,984 B and the difference is its meta section. The byte test
fails too: the package content and the installed `.app` are both non-`NCCH`
blobs, and the installed TMD is not the package's, so nothing FTP can read names
the installed binary. The report's `build_id` is a constant
(`m2-2026-12-05.1`) although `benchmarks/PROTOCOL.md` asks for a git short hash,
which is the underlying defect (CTR-172) and outlives this cycle: until the
report carries a stamp that moves with the source, no report can say which
binary wrote it.

The launch after the owner's install reproduced the earlier numbers exactly
(600/600 frames, three digests equal, `p50 = p95 = p99 = 16750 µs`, entry 1000
instructions then a clean budget stop), so the installed build is not a
regression on the pattern path — and that is the whole of what it shows.
