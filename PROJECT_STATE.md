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
- Frontier run (CTR-378, after the I/O binding): `insns=3000000/3000000`,
  `pc=0x020CAE70`, `regs=PASS cpsr=PASS memory=PASS`, diff **PASS**
  (`digest=0xD66F7D59`, unchanged by the binding). Stops on the
  **instruction bound**, not a fault.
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

**Missing, named:** the per-instruction IRQ hook. The bank polls
`dq_runtime_should_yield` between blocks and cannot abandon a block, so an IRQ
cannot be raised between two guest instructions yet. This blocks delivery on
the canonical path, not the registers: `dq_guest_irq_enter/leave` are proved by
the synthetic round trip below.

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

None in the compared state: both engines agree at the bound. The frontier limit
is the **instruction budget**, and the next discriminating question is what
`0x020CAE70` is doing at `0x020C9870` (a table walk over interrupt sources),
not a missing service.

## Next action per lane

- A: add the per-instruction poll the emitted bank needs (a `dq_runtime_irq_poll`
  the bank calls at each instruction, or a bank change), then deliver one VBlank
  to the guest's own handler once it installs one. Blocker is named above.
- B: baseline frozen (`docs/workbench/PERFORMANCE_BASELINE.md`); next is to
  re-run it only when the bank or the flags change.
- C: `cover` stage built and hashed, **not uploaded** (card offline at
  `10.0.0.194:5021`); Jay's single test is `docs/workbench/GPU_LAB_PHOTO_TEST.md`.
- D: keep this file current; archive on each batch.

Owner action: none this batch.
