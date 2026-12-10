# Project state

Updated: 2026-12-09. Active status record. History is in
`docs/archive/PROJECT_STATE_2026-12-08_history.md`; the task queue is
`TASKS.md`. Authority: `OBJECTIVES.md`, `AGENTS.md`, and Jay's
2026-12-09 critical-path handoff.

## Position

- Branch `main`; remote `https://github.com/ojsaucer/DQIX-3DS.git` (public).
- Canonical headless boot: entry `0x02000800`, redirected bank
  `build/bank/ctr370`, `itcm.bin` preloaded, script
  `tools/m2/scripts/entry-walk.dqs` (limit 3,000,000).
- Frontier run (CTR-387): `tools/ctr016/seed_closure.py` seeds a whole
  reachability closure in one emit. The closure from `0x020C8154` is 587
  functions / 12,901 instructions and added **0** new seeds, so that closure was
  already covered; the block itself was missing because a shard and a dispatch
  table were out of step. Seeding `0x020C8154` and emitting clean reaches
  603,272 instructions; the next miss `0x020C734C` is **not** in that closure,
  so a closure must be rooted at the caller/frontier set, not at one target.
  Straddle: `0x020C8154` symbol `0x3C`, decode `0x14`. Details:
  `docs/workbench/BANK_EMIT_LOOP.md`.
- Prior run (CTR-386): `scripts/close_walk_gaps.sh` closes bank gaps in one
  run (absorb with symbol extents, re-emit, re-run, cap and per-pass report).
  Four passes absorbed four real symbols; with them in one clean bank the walk
  reaches 603,262 instructions
  (`0x020C76B0`, `0x020C76D0`, `0x020C772C`, `0x020C7764`) and the next miss is
  `0x020C8154` from `0x020C7780`. The frontier moves 8-32 instructions per pass because each target is the end of the previous
  symbol: the guest's call graph does not match the decomp's boundaries. The
  next fix is a reachability pass from the frontier, not one seed per miss.
  Details: `docs/workbench/BANK_EMIT_LOOP.md`.
- Prior run (CTR-385): the slot-1 ROM window `0x08000000` is a read-only
  view of the owner's image on both engines (`--rom`/`DQIX_ROM`); the header
  probe at `0x080000B2` returns the image's own byte and the boot moves on to
  instruction 603,203. The next stop is a missing bank entry at `0x020C76B0`,
  one block past the end of `_Z15PopulateContextP16ProcessorContextjjjjj`.
  Details: `docs/workbench/BANK_EMIT_LOOP.md`.
- Prior run (CTR-384): the mask wait is over. `g_service_ram` is deleted;
  the service stores through the guest's own memory path, the readback agrees,
  and `scripts/check_mask_one_memory.sh` passes both directions. The firmware's
  second store (`0x00003000`, same PC in the oracle trace) is replayed, the
  loop at `0x020D1638` ends, and the boot advances to instruction 601,288,
  where it stops on a read at `0x080000B2` — the slot-1 ROM window we do not
  map. Both engines fault at the same instruction with equal state
  (`fault-parity PASS`). The install at `0x020C8A88` is behind that probe
  (`entry_3fdc=0`). Details: `docs/workbench/BANK_EMIT_LOOP.md`.
- Graphics: **hardware-verified textured synthetic stage only**, frozen this
  batch. No claim beyond that.

## Implementation inventory (owner of each piece)

| Area | Owner | Notes |
|---|---|---|
| RAM, mirrors, TCM | `src/core/memory.c`, `cp15_guest.c` | production; harness mirrors in `tools/m2/diff.cpp` |
| MMIO page | `src/core/ds_mmio.c` | production; harness shadow `g_io` remains for blocks not yet bound. **IME/IE/IF are bound** (CTR-378): both engines read and write them through `dq_ds_io_read/write` |
| DMA | `tools/m2/diff.cpp` (`g_dma`) | harness only; production DMA not yet shared |
| IPC | `src/core/ipc.c` (`dq_ipc_*`) | production; harness has `IpcState` (duplicate, see below) |
| IRQ registers | `src/core/guest_irq.c`, `ds_mmio.c` | production, **single owner**: the harness `GuestIrq` copy is deleted |
| IRQ entry/leave | `src/core/guest_irq.c` | production, `dq_guest_irq_enter/leave`; proved by the CTR-378 round trip |
| Event timing | `src/core/frame_clock.c`, `ds_mmio.c` (VBlank) | production; harness timeline added CTR-377 |
| Card / BIOS | `src/core/guest_bios.c`, `rom_window.c` | production |
| Bank binding | `src/core/generated_runtime.c`, `src/m2/smoke_bank.c` | production |
| Bounded comparison | `tools/m2/diff.cpp` | keep for comparisons, do not grow into a runtime |

Duplicated semantics, named. **Removed in CTR-378:** IRQ registers — the
harness had `GuestIrq` beside production `guest_irq`/`ds_mmio`; it now calls
`dq_ds_io_read/write` and `dq_guest_irq_raise` for IME/IE/IF, so there is one
implementation. `scripts/check_m2_diff.sh` links `ds_mmio.o`, `guest_irq.o`
and `ipc.o`.

Still duplicated, not hidden: (1) **IPC** — production `dq_ipc_*` vs harness
`IpcState`, kept because the harness replay is the `0x037FE9E0` firmware shape
and the production model is the `0x02386BDC` game shape; the swap needs a run
where the production service and the trace agree. (2) **MMIO shadow** —
`ds_mmio` vs harness `g_io` for registers other than IME/IE/IF.

- **The per-instruction hook exists (CTR-379).** The emitted bank polls
  `runtime_should_yield()` before every instruction, and with the cycle
  deadline at 0 that reaches `runtime_should_yield_slow()` out of line every
  time. `irq_boundary()` there raises, takes and returns from an interrupt at
  that boundary; a delivery returns from the block with every register
  committed, and `run_bridge` re-enters at the handler. Rule: eligibility is
  read at one boundary, the instruction there commits, delivery is at the next,
  so `LR_irq = P + 4` and the handler returns to an instruction that has not run.

## The sync routines (reconciled)

Three routines touch IPCSYNC on this boot path, and they are not the same code:

| Routine | Image | Behaviour |
|---|---|---|
| `0x02386BDC` / `0x02386C08` | game ARM7 image (`arm7.bin`, base 0x02380000) | `mov r5,#8`, `sub r5,#1`, advances when the ARM9 echoes the current value |
| `0x023907CC` | game ARM7 image | writes `0x0100`, then `0x0000`, waits for the ARM9's nibble 1, then jumps to the boot pointer at `0x027FFE34` |
| `0x037FE9E0` | **boot firmware** (BIOS 0x037F8000) | writes `0x0800`, `0x0700`, then 6,5,4,3,2,1,0, one step per ARM9 echo |

The **oracle trace** (CTR-376) shows the game's ARM9 meets `0x037FE9E0`: the
boot firmware, not the game image. The production `ipc.c` models the
`0x02386BDC` shape (start at 8, step down on the echo). The harness service
replays the `0x037FE9E0` values (first value the ARM9 reads is 7, then 6..0).
Both are evidence-backed; neither is a guess. The production path uses
`dq_ipc_enable_peer`/`dq_ipc_write_sync`; the harness keeps its own copy until
the de-duplication above lands. A reconciliation run must show the production
service and the trace agreeing before the harness copy is removed.

## Evidence this batch

- **Oracle verified**: melonDS 1.1 + trace patch, USA ROM, 60 vblanks;
  IPCSYNC sequence 7,6,5,4,3,2,1,0 with eight ARM9 echoes. Raw trace
  `build/tmp/ipc-trace.txt`; counts `ipcsync_w=7536 insns9=21584384`.
- **CPU differential verified**: entry run above, both engines 3,000,000
  instructions, registers/CPSR/memory equal.
- **Synthetic verified (bank)**: `scripts/check_irq_boundary.sh` takes one
  VBlank through the generated bank at an instruction boundary: delivered at
  index 101 (raised at 100), interrupted `pc=0x020009D8`, `LR_irq` and resume
  `0x020009DC`, `SPSR_irq` and restored CPSR `0x20000010`, IRQ bank SP
  `0x027C3F7C` unchanged. `irq-test: result=PASS failures=0`.
- **Synthetic verified**: IRQ round trip through production modules
  (`scripts/check_irq_roundtrip.sh`, `tools/m2/irq_roundtrip.c`): one VBlank
  raised on a VBL bit, IME written 1, IE written bit 0, entry `0x00000000`,
  CPSR `0x00000013` -> `0x00000092` (IRQ mode, I set) -> `0x00000013`,
  `LR_irq=0x02001004`, `SPSR_irq=0x00000013`, SP bank kept, return PC
  `0x02001004`. `result=PASS failures=0`. Synthetic, not hardware.
- **Original-code host verified**: loop fixture `memcpy-loop`
  `insns=1041/1041 digest=0x8A1F12B8`; new 1 MiB fixture `memcpy-1m`
  `insns=262161/262161 digest=0x44382AB0`; 256 KiB fixture `memcpy-64k`
  `20000/20000 digest=0x90876F3E`.
- **Performance verified (host only)**: `docs/workbench/PERFORMANCE_BASELINE.md`.
  35.08 M instructions/s median of four measurable sections (34.49-36.59) for
  the 262,161-instruction copy; the 1,041-instruction section is below the
  noise gate and no rate is claimed for it. Not ARM11 performance.

## Interrupt state at the frontier (CTR-377)

`walk[0] timeline cycles=199070 vblanks=5 fired=5 ime=0 ie=0x00040000
if=0x00000001 pending=0x00000000 handler=0x00000000 cpsr=0x60000010 irq=none`.

Unchanged after the CTR-378 binding: same line, same digest.

So: guest time moved 199,070 cycles and five VBlanks fired on guest time (one
instruction = one guest cycle, frame 560,186). IE is enabled for bit 18, IME is
**0**, the handler word at `0x027E3FFC` is **0**, and CPSR.I is clear. No
delivery is possible or attempted. The earlier label "interrupt wait" was not
established: the repeated IME reads are the guest programming the controller in
a loop, not a wait on a pending request.

## First real divergence

None in the compared state: both engines agree at the bound. `0x020CAE70` is
`IsInterruptEnabled(channel, mask)`: it tests a bit in the word at
`0x027FFF8C`. The caller at `0x020C9864` spins until channel 12 is enabled.
The setter in the image (`0x020CAE5C`) writes the neighbouring word
`0x027FFF88`, and no instruction in `arm9.bin` mentions `0x027FFF8C`. So the
spin cannot end from any ARM9 write in this image, and the next thing to
establish is what sets it: the ARM7 image, the boot firmware, or a store through
a computed base. Named blocker, not a guess.

## Handler install and the interrupt mask (CTR-379/380)

- The ARM9 installs its IRQ entry at **`0x027E3FDC`, value `0x020C8AAC`**, from
  `0x020C8A88` (`0x020C8A3C` <- `0x020C8384` <- init-all `0x020C8368` <-
  `0x02012C38`). `DQ_GUEST_IRQ_HANDLER_PTR` is now that word;
  `0x027E3FFC` survives only as `DQ_GUEST_IRQ_HANDLER_PTR_LEGACY` and a printed
  diagnostic (`handler_3ffc=`), because no image we hold writes it.
- **The mask bit:** the boot firmware on the ARM7 writes bit 12 of
  `0x027FFF8C` at `0x037FEA6C` (value `0x00001000`), after its IPCSYNC
  handshake; it clears the word at `0x037FE96C`. The ARM9 mirrors the value into
  its own word `0x027FFF88` at `0x020CAE5C`. Evidence: melonDS word trace,
  `docs/workbench/IRQ_MASK_WORD.md`. Our service now performs that same store at
  that point in the handshake, into the running engine's memory, so the
  reference sees the same event.
- **Open:** the ITCM IRQ dispatcher at `0x01FF8000` takes the handler from a
  table at `0x027E0000` indexed by the IF bit, not from a single word. What
  fills that table is not established.

## Next action per lane

- A: root the closure at the whole frontier set (every caller on the stack
  that contributed the miss), not at one target: `0x020C734C` is missing and is
  absent from the closure of `0x020C8154`. Then re-emit and re-run.
- Prior: give the absorb step the real function extent. The walk stops at
  `0x020C76B0`, one block past `_Z15PopulateContextP16ProcessorContextjjjjj`
  (0x020C75B4, 248 bytes), because the new seed covers four bytes and falls
  through. Seed from the target to the next symbol start in
  `references/dqix-decomp/config/usa/arm9/symbols.txt`.
- A (side): the install at `0x020C8A88` and the VBlank delivery are behind
  that fix.
- A (side): the table the ITCM dispatcher indexes is **DTCM+0**
  (`0x027E0000`, 16 KiB); the install at `0x020C8A60` clears its first word and
  stores the handler at `0x027E3FDC` and `0x027FFD9C`. Which subsystem fills
  each bit's slot is still open.
- B: baseline frozen (`docs/workbench/PERFORMANCE_BASELINE.md`); next is to
  re-run it only when the bank or the flags change.
- C: `cover` stage built and hashed, **not uploaded** (card offline at
  `10.0.0.194:5021`); Jay's single test is `docs/workbench/GPU_LAB_PHOTO_TEST.md`.
- D: keep this file current; archive on each batch.

Owner action: none this batch.
