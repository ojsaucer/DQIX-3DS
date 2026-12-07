# Tasks

Statuses: queued, in progress, blocked, implemented-unverified, verified-host,
verified-emulator, verified-hardware, accepted, rejected.

## Completed / verified this session

### CTR-195 — The THUMB BIOS thunk and its SWI boundary; the bus stops aliasing devices into RAM
- Owner: harness/execution. Status: **verified-host**.
- Seeds 311 -> **312**: `thunk_020001c0` (`0x020001C0`, 4 bytes, mode `thumb`),
  declared as a constant code extent because it has no decomp symbol. The finder
  reports `arm=311 thumb=1`, and the emitted bank has the THUMB entry.
- The reference harness now decodes in the CPU's state: it fetches a halfword and
  uses `ThumbDecoder` when `cpu.thumb` is set. A BIOS `swi` is a **named service
  boundary**, not something to execute: `runtime_swi()` (declared in
  `runtime_arm.h`, previously undefined in the harness) records
  `swi=0x0B at=0x020001C0`, sets R15 to the next PC and stops; the reference loop
  records the same boundary and stops. No SVC frame is built on either side and
  no copy result is invented. `tools/ctr016/check_reset_path.sh` derives `STOP`
  from the `service boundary:` line when the miss run ends there.
- Targeted verification (start at the caller, stop at the boundary):
  `--start 0x020D12E4 --stop 0x020001C2` -> **8/8 instructions**, registers,
  cpsr, memory, dispatch and completion all PASS, and
  `service boundary: swi=0x0B at=0x020001C0 pc=0x020001C2`.
- **A false bus model was found and removed.** The harness mapped every address
  onto a 16 MiB main-RAM array (`(addr - 0x02000000) & 0xFFFFFF`), so device
  writes landed in main RAM. Measured consequences on this path: the crt0's
  1 KiB palette clear (`str` at `0x02000964`) to `0x05000000` aliased to offset
  `0x000` and zeroed the cartridge header — including the thunk at
  `0x020001C0`; the `DISPCNT_SUB` read-modify-write at `0x02000CB8..0x02000CC4`
  aliased to `0x02001000`; and the `VRAMCNT_H` byte write at `0x020C9C04`
  aliased to `0x02000247`. The reference therefore executed zeros while the bank
  ran its compiled bytes.
- Model: palette RAM and OAM come from the port's own `dq_ds_vram`
  (`src/core/ds_vram.c`, 1 KiB each), `DISPCNT_SUB` is a 4-byte read-back
  register (parity with `DQ_DS_REG_DISPCNTSUB` in `ds_mmio.c`), display device
  state is reset before each side, and any address outside main RAM, ITCM,
  palette, OAM and the I/O page is **recorded and stops the run** instead of
  being aliased into main RAM. Palette/OAM also join the compared memory hash.
- **Result: 598,943 guest instructions**, all comparisons
  **PASS (598943/598943)**, 584 dispatch entries, `misses=0`, gate
  **`CTR-016 exact-size boundary: PASS`**. New stop:
  `unmapped io: addr=0x04000247 pc=0x020C9C04` — a byte write to `VRAMCNT_H`
  in the video init, the first address the port does not model either.
- Not comparable with CTR-194's 599,594: that number was measured under the
  aliasing bus, which is now known to be false. The 651-instruction difference
  is the length of the video-init stretch the old model walked through silently
  corrupted memory.
- Scope: `tools/ctr016/harness.cpp`, `tools/ctr016/runtime_shim.c`
  (`dq_bus_attach_io` stub: the harness maps the palette/OAM stores directly and
  never builds the port's region bus), `tools/ctr016/check_exact_size_boundary.sh`
  (links `src/core/ds_vram.c`), `tools/ctr016/check_reset_path.sh`,
  `tools/ctr016/arm9_reset_seeds.json` (312). No `src/` change, so the ELF and
  both packages are unchanged.
- Host: **274,374 checks, 0 failures**; `records-artifacts: PASS`.

### CTR-194 — The ARM7 registration transport is a shared-RAM write; the path leaves the wait
- Owner: harness/execution. Status: **verified-host**.
- Transport established, not assumed: the side-1 command mask the ARM9 polls is
  `0x027FFF8C` = `0x027FFC00 + 0x38C` (`IsIPCCommandHandlerRegistered`,
  `0x020CAE70`, computes `base + side*4 + 0x388` with base from pool
  `0x020CAE90`). A word-at-a-time sweep of the whole ARM9 image finds **no
  instruction with offset `0x38C`**, so the ARM9 never writes it; the ARM7 does,
  in shared main RAM: `str r1,[r3,#0x38C]` at `0x02386C80` (setter
  `0x02386C48`, table `0x0380918C`), cleared at `0x02386B80`,
  and the ARM7's boot routine `0x023865FC` registers command `0x0C` itself
  (`mov r0,#0xC` at `0x02386618`, `bl 0x02386C48` at `0x02386620`). No FIFO
  message is involved for the registration bit.
- Model: `DQ_IPC_SHARED_BLOCK`, `DQ_IPC_SIDE_MASK1_ADDR`,
  `DQ_IPC_PEER_COMMAND` and `dq_ipc_peer_command_mask()` (`1u << 0x0C`); the gate
  fixture writes the word into guest RAM, and `dq_game_runtime_init`/`_reset`
  write it into the runtime window. No handler table is fabricated and the ARM9
  still writes its own side-0 bit.
- Harness fix: the derived stop for a THUMB target is odd (`0x020001C1`) and
  five comparisons masked the PC but not `g_stop`, so the reference ran past it,
  decoded THUMB bytes as ARM and wandered to `0x02000408`. All five now compare
  `(pc & ~1u) == (g_stop & ~1u)`.
- **Result: 599,500 -> 599,594 guest instructions** (+94), all comparisons
  **PASS (599594/599594)**, gate **`CTR-016 exact-size boundary: PASS`**,
  derived stop `0x020001C1` with 585 dispatch entries, `misses=0`.
- New stop: the **THUMB BIOS-call thunk at `0x020001C0`** (`0xDF0B 0x4770` =
  `swi 0x0B; bx lr`, the `CPUSet` wrapper in the module-header tail), reached by
  `blx 0x020001C0` at `0x020D12FC` in the routine at `0x020D12E4`. It has no
  decomp symbol, so it is outside the seeds; banking it and modelling the BIOS
  service also needs THUMB-state decoding in the reference loop (M2-206).
- Scope: `include/dqix3ds/ipc.h`, `src/core/ipc.c`, `src/core/game_runtime.c`,
  `tests/test_ipc.c` (new `test_ipc_peer_registration_is_shared_ram_side1_bit_c`),
  `tools/ctr016/harness.cpp`, `tools/ctr016/arm9_reset_seeds.json` (311 seeds).
- Host: **274,374 checks, 0 failures**; Python **622 OK (16 skipped)**;
  `records-artifacts: PASS`.

### CTR-193 — The closure tail runs; the path stops at the IPC registration wait
- Owner: harness/execution. Status: **verified-host**.
- Seeds 297 -> **310**: the 13 remaining degree-1 closure functions plus
  `func_020c9a54` were added, and `func_020c983c` (`0x020C983C`, 0x54) was
  **withheld**, so the run's first target outside the bank is the wait function
  itself.
- **Result: 599,018 -> 599,500 guest instructions** (+482), all comparisons
  **PASS (599500/599500)**, gate **`CTR-016 exact-size boundary: PASS`**, derived
  stop `0x020C983C` with 584 dispatch entries.
- Why it stops there: entering `func_020c983c` runs a hardware wait. It writes 1
  to the halfword at `0x0211166A`, calls `InitializeInterProcessorCommunication`
  (`0x020CAD18`), then loops at `0x020C9864`..`0x020C9874` calling
  `IsIPCCommandHandlerRegistered(0x0C, IPC side 1)` with constant arguments, so
  nothing inside the loop can ever make it true. Nothing on the ARM9 side
  registers handler 12 for side 1: `SetArm9IPCCommandHandler` (`0x020CAE24`)
  writes the handler table at `0x021116A8` and the side-0 bitmask at
  `0x027FFF88`, while the query reads the side-1 mask at `0x027FFF8C`. The ARM7
  image carries the twin routine (`0x02386B80` / `0x02386C48`, tables in ARM7
  WRAM at `0x0380918C`), so that bit is the ARM7 service's state, and modelling
  the transport is the next objective (M2-205).
- An earlier attempt that *included* `func_020c983c` hung the gate for 13
  minutes of CPU inside compiled code (the wait loop never returns to the
  driver, and only the reference side has a 2M-step bound). A reference-first
  step-limit guard was prototyped and rejected: it destroys the dispatch-miss
  discovery the gate uses to derive its stop. Stopping at the wait function's
  entry keeps the measurement comparable and the run bounded without inventing
  a peer.
- Host: **274,368 checks, 0 failures**; Python **622 OK (16 skipped)**.

### CTR-192 — DMA block modelled; the run returns to a function boundary
- Owner: harness core/harness. Status: **verified-host**.
- Model: the reset path's first device after the init closure is the DMA block.
  `0x040000B0..0x040000DF` is one 48-byte region (four 12-byte channels: SAD +0,
  DAD +4, CNT_L +8, CNT_H +10). Every byte is stored and read back; **no
  transfer runs**, because no path here sets the enable bit. The control bits
  are stored, not interpreted, until a run enables a transfer and supplies the
  evidence for its effect. Named `DMA0`..`DMA3`; regions 9 -> 10, so the reset
  gate's `io` count is 12 with the two VRAM windows.
- Evidence: `ResetDMAChannel` (`0x020C9F2C`) reads CNT_H (`0x020C9F4C`,
  `ldrh r2,[r1,#0xB0]`), clears `0x3A00` (`0x020C9F54`) and `0x8000`
  (`0x020C9F60`), writes the halfword back, then zeroes SAD/DAD/CNT_L while the
  channel is idle (`0x020C9F88`..). All of those accesses are inside
  `0x040000B0..0x040000DF`. GBATEK 2.4.3 "DS DMA Transfers" gives the layout.
- **Result: 598,960 -> 599,018 guest instructions** (+58), all comparisons
  **PASS (599018/599018)**, gate **`CTR-016 exact-size boundary: PASS`**. The new
  stop is a **function**: `0x020C9A54` (`func_020c9a54`, ARM, 0x34), called
  directly by the init root `func_020c8368` at `0x020C8390`; it zeroes the SDK
  state word at `0x0211166C` and the nine halfwords at `0x02111670`, then
  returns.
- Scope: `src/core/ds_mmio.c`, `include/dqix3ds/ds_mmio.h`, `tests/test_ds_mmio.c`
  (new `test_ds_io_dma_block_stores_channels`), `tests/test_game_runtime.c`,
  `scripts/check_m2_reset.sh` (`io=12`), `tools/ctr016/device_census.py`,
  `tools/ctr016/harness.cpp` (fixture mirror), `TEST_MATRIX.md`.
- Host: **274,368 checks, 0 failures** (+26); Python **622 OK (16 skipped)**;
  `records-artifacts: PASS` after the artifact rebuild.

**Finding from the withheld closure tail (no gate round).** Seeding
`func_020c9a54` plus the 13 remaining degree-1 closure functions lets the init
root continue to `func_020c745c` and then `func_020c983c`. That function spins at
`0x020C9864` (`beq 0x020C9864`) until `IsIPCCommandHandlerRegistered(0x0C,
IPCSide 1)` returns non-zero - it is waiting for IPC command handler 12 to be
registered. Nothing in this image registers it at that point: the registration
is what a running ARM7 peer sends. The loop runs inside compiled bank code, so
the harness's 2M-step reference cap cannot end it and the generated run has no
bound at all; the gate run was stopped after 13 minutes of CPU. The 14 tail
seeds were therefore **withheld**, leaving the tree at the measured 599,018
boundary, and the next objectives are the peer registration (M2-205) and a
bounded generated run that reports a wait instead of hanging (M2-206).

### CTR-191 — High-degree seeds in one batch reach the DMA controller
- Owner: harness/execution. Status: **verified-host**.
- Method (owner direction: focus on the functions with the most callers/callees):
  decoded the ARM9 call graph from `symbols.txt` plus every `bl`/`blx` immediate
  inside each symbol extent, took the direct-call closure of the init root
  `func_020c8368` (81 named functions, 57 unseeded) and ranked by
  callers+callees. Seeded the **42 unseeded functions with degree >= 2**, every
  one with its symbol extent and mode, so 297 seeds in total.
- Highest-degree members: `func_020c9be0` (40 callers, 0x10),
  `func_020ca408` (26), `InvalidateDataCacheRange` (25),
  `DMAMemcpySynchronous16Bit` (13), `SendCommandToArm7` (12),
  `SetArm9IPCCommandHandler` (10), `MarkContextReadyAndSwitch` (9),
  `func_020ca458` (9), `IsIPCCommandHandlerRegistered` (8),
  `SwitchContext` (6 in / 4 out), `PopulateContext` (5 / 7) and
  `func_020d16b0` (1 / 11).
- **Result: 598,941 -> 598,960 guest instructions** (+19), all comparisons
  **PASS (598960/598960)**, gate **`CTR-016 exact-size boundary: PASS`**. The
  run leaves the function-veneer chain and stops on a **device**:
  `unmapped io: addr=0x040000BA pc=0x020C9F50`.
- **New stop: DMA0CNT_H (`0x040000BA`)**, read at `0x020C9F4C` inside
  `ResetDMAChannel` (`0x020C9F2C`, 0x7C): it loads the control halfword, clears
  `0x3A00` and `0x8000`, writes it back, then zeroes the channel's SAD/DAD/CNT_L
  while idle. `reset_walk`-style naming does not apply yet: the DMA block is not
  in the I/O model.
- One checked assumption: a naive SWI scan flagged two seeded functions
  (`func_020d16b0`, `GenerateLockOwnerID`) because of `0x0F...` words in their
  extents; the gate emitted and linked them **without a `runtime_swi` reference**,
  so those words are not executed SVIs on this path. No hook was stubbed.
- Coordinator-verified: gate exit 0 with `CTR-016 exact-size boundary: PASS`;
  `make -f Makefile.host check` exit 0, **274,342 checks, 0 failures**, Python
  **622 OK (16 skipped)**, `records-artifacts: PASS`.

### CTR-190 — Three function seeds move the run into the SDK init sequence
- Owner: harness/execution. Status: **verified-host**.
- The stop after EXMEMCNT was a **function**, not a device, so this round
  followed the standing rule (seed the function the stop lands on) three times,
  each time re-running the gate:
  1. `UnlockGamecardBusLock` (`_Z21UnlockGamecardBusLocktP15GamecardBusLockPFvvEb`,
     ARM 0x74, `0x020C6EA4`) - reached through the 0x10 veneer
     `WeakUnlockGamecardBusLock` (`0x020C6F18`) with `bx ip`. Result
     **598,759 -> 598,846** (+87), stop `func_020c84b4`, entries 582.
  2. `func_020c84b4` (ARM 0x6C) - the first call after
     `InitializeGamecardBusOwnership` returns (`0x020C8378`). Result
     **598,846 -> 598,893** (+47), stop `func_020c8a2c`, entries 584.
  3. Seven named helpers in the same init sequence: `func_020c8a2c` (8,
     `mcr p15,0,r0,cr6,cr1` DTCM setup) and `func_020c8a34` (8, `cr6,cr2`) -
     served by the guest CP15 model, not a new device - plus
     `InitializeInterruptContextBlock_020c6ad4` (0x18), `func_020c6d48` (0x34),
     `func_020c8a3c` (0x70), `func_020cad00` (0x18) and `func_020c9288` (0x48),
     the direct calls at `0x020C837C`-`0x020C838C`. Result **598,893 ->
     598,941** (+48), stop `func_020c9bfc`, entries 584.
- Every seed carries its decomp symbol extent and mode in
  `arm9_reset_seeds.json` (246 -> 255 functions); no address was guessed, and
  each new stop was the measured dispatch-miss target.
- **New stop: `func_020c9bfc` (ARM, 0x10) at `0x020C9BFC`**, called from
  `func_020cad00` at `0x020CAD08` with `r0=3`; its sibling call at
  `0x020CAD10` targets `0x020C9F2C`. The run is now inside the SDK init tree
  that follows gamecard ownership, so the next useful step is to seed that
  closure in one batch rather than one function per gate run.
- Coordinator-verified: three gate runs each ending
  `CTR-016 exact-size boundary: PASS` with all comparisons PASS at
  598,846 / 598,893 / 598,941; `make -f Makefile.host check` exit 0,
  **274,342 checks, 0 failures**, Python **622 OK (16 skipped)**,
  `records-artifacts: PASS`.

### CTR-189 — EXMEMCNT modelled; the run stops on `UnlockGamecardBusLock`
- Owner: CTR runtime / harness. Status: **verified-host**; links into the target
  build.
- Model: `0x04000204` EXMEMCNT is the ninth I/O region, 16-bit. It stores what
  the ARM9 writes and returns it with GBATEK 2.4.3's always-zero bits (8-10, 12)
  dropped; bit 13 is documented "not used (always set ?)", so it is stored as
  written rather than invented as 1. It starts at 0 because, like DISPCNT, this
  loader does not run the firmware that would have assigned the GBA slot to the
  ARM7 before hand-over — a model boundary, not a hardware claim.
- Evidence: `InitializeGamecardBusOwnership` (`0x020C6D7C`) reads it at
  `0x020C6E00`, sets bit 11 and writes it (`0x020C6E0C`/`0x020C6E10`), reads it
  again, sets bit 7 and writes it (`0x020C6E14`/`0x020C6E18`/`0x020C6E1C`). The
  second read must see the first write, so a write is read back; the sequence
  hands the NDS and GBA slots to the ARM7.
- Harness: `DsIoFixture` mirrors the register at `0x04000204` (16-bit), and
  `device_census.MODELED` mirrors `DS_REGISTERS` through the new table entry.
- Tests: `test_ds_io_exmemcnt_stores_slot_rights` covers reset 0, the game's
  exact read-modify-write to `0x0880`, a full halfword write replacing the
  register (so reserved bits are dropped and the rest is the write's, not a
  merge over the old value), byte-lane composition and the `0xE8FF` mask. The
  region count is 9 (`test_game_runtime` 11 with VRAM), and a 32-bit access at
  `0x04000204` is refused because it would span the `0x04000206` gap.
- **Result: 598,748 -> 598,759 guest instructions** (+11), all comparisons
  **PASS (598759/598759)**, `dispatch: entries=580 ... misses=0`, gate
  **`CTR-016 exact-size boundary: PASS`**, derived stop `0x020C6EA4`.
- **New stop: `UnlockGamecardBusLock`**
  (`_Z21UnlockGamecardBusLocktP15GamecardBusLockPFvvEb`, ARM, `0x74`) at
  `0x020C6EA4`, reached through the 0x10 veneer `WeakUnlockGamecardBusLock`
  (`0x020C6F18`, `bl` at `0x020C6E20`) after the EXMEMCNT writes. It is a
  **dispatch miss, not a device**: the veneer enters it with `bx ip`, so the
  bank has no entry for the target. Seeding it is M2-202.
- Correction made while writing the test: a full halfword write replaces
  EXMEMCNT; the first draft asserted a merge over the old value and failed on
  it, so the test now pins the replacement behaviour.
- Coordinator-verified: `make -f Makefile.host check` exit 0, **274,342 checks,
  0 failures**; Python **622 OK (16 skipped)**; `records-artifacts` PASS after
  the artifact rows and `dist/SHA256SUMS` were refreshed.

### CTR-188 — The IRQ vector executes and the exception return restores state
- Owner: CTR runtime (workstream: execution). Status: **verified-host**;
  links into the target build.
- What was missing: the G1 entry set `PC=0x18` and `CPSR.I`, but no bank owned the
  vector, so every later step silently executed nothing and `I` stayed set
  forever. The return mechanism (`runtime_exception_return`, `dq_cpu_set_cpsr`
  bank swap, `banked_spsr`) already existed in the emitted-code ABI — nothing
  could reach it.
- Now the vector is executable like any other address: the guest's own
  `SUBS PC, LR, #4` lowers to `runtime_exception_return(lr - 4)`, restoring CPSR
  from `SPSR_irq` and PC from `LR_irq`, with `r13_irq`/`r14_irq`/`SPSR_irq` as
  separate storage. When PC is `0x18` in IRQ mode and no bank covers it, the step
  reports the named `vector_unbanked` state instead of idling silently.
  `enter`/`enter_interpreted` semantics unchanged.
- Test `test_game_runtime_irq_vector_and_return`: handler acknowledges IF and
  returns; asserts CPSR restored **exactly** to the pre-entry Supervisor value
  (mode 0x13, I clear), PC resumed at the interrupted instruction, Supervisor SP
  came back with the bank swap, and a **second** IRQ is delivered afterwards —
  which is the proof that I was really restored. A second phase swaps in a bank
  without the vector and asserts `vector_unbanked` with nothing executed.
- Harness limit, stated plainly: the DS vector at `0x18` lives in DTCM, which the
  reset harness does not map (it maps main RAM, the mirror, ITCM and I/O) and no
  generated bank covers it, so this path is host-tested only until a DTCM window
  and a vector-table seed exist.
- Coordinator-verified: `make` exit 0, `make -f Makefile.host check` exit 0
  after the artifact rows were refreshed, **274,314 checks, 0 failures**, Python
  **OK (16 skipped)**.

### CTR-187 — Gamecard bus ownership seeded; the run stops on EXMEMCNT
- Owner: harness/execution. Status: **verified-host**.
- `0x020C6D7C` is `InitializeGamecardBusOwnership` (ARM, 0xCC; decomp
  `_Z30InitializeGamecardBusOwnershipv`). It is one-time-gated by the word at
  `0x021112DC`, clears `0x027FFFF0` and takes the gamecard bus lock, polls
  `0x027FFFF6` while calling the Thumb `WaitByLoop` thunk (`svc 3`), fills
  `0x027FFFB0..0x027FFFE8`, then **read-modify-writes `0x04000204` twice**
  (`|= 0x800`, `|= 0x80`) and releases/takes the lock again.
- Seeds added (237 -> 246, all ARM): `InitializeGamecardBusOwnership`
  `0x020C6D7C`/0xCC, `LockGamecardBusLock` `0x020C6E48`/0x4C,
  `WeakLockGamecardBusLock` `0x020C6E94`/0x10, `WeakUnlockGamecardBusLock`
  `0x020C6F18`/0x10, `TryLockGamecardBusLock` `0x020C6F28`/0x6C,
  `DisableIRQAndFIQInterrupts` `0x020C9728`/0x14,
  `SetIRQAndFIQInterruptState` `0x020C973C`/0x18, `func_020ca7e0`
  `0x020CA7E0`/0x8, `func_020ca3ec` `0x020CA3EC`/0x1C.
- Two honest corrections: the gate rejected duplicate seeds for
  `DisableIRQInterrupts`/`SetIRQInterruptState` (already present under mangled
  names), so the duplicates were dropped; and seeding `WaitByLoop`
  (`0x02000466`, Thumb, `svc 3`) made the emitter require an undefined
  `runtime_swi` hook — the seed was **withdrawn** rather than stubbing a BIOS SWI
  with no evidence.
- **Result: 598,628 -> 598,748 guest instructions** (+120), all comparisons
  **PASS (598748/598748)**, gate **`CTR-016 exact-size boundary: PASS`**
  (coordinator re-ran it).
- **New stop: `unmapped io: addr=0x04000204 pc=0x020C6E04` — EXMEMCNT**, the
  halfword read at `0x020C6E00`. Per GBATEK §2.4.3 bits 7/11 are the GBA-slot and
  NDS-slot access rights (0 = ARM9, 1 = ARM7), so the game hands **both the cart
  slot and the GBA slot to the ARM7** — consistent with the function's name and
  with the ARM7 peer modelled in CTR-185. Not modelled yet, deliberately.

### CTR-186 — The step executes guest code
- Owner: CTR runtime (workstream: execution). Status: **verified-host**;
  links into the target build.
- `dq_game_runtime_step` now runs three phases: if a registered bank owns the
  current PC (mode from `CPSR.T`), execute one bounded generated slice at that PC
  with an instruction budget of `guest_cycles` (at most one guest instruction per
  requested cycle — an upper bound on work, not a timing claim), letting the
  bank's `runtime_should_yield` end it earlier; then advance timers by the cycles
  the bank actually ticked (`runtime_tick` accounting, falling back to the
  requested cycles when it ticked none); then the existing delivery point, with
  CPSR read after the slice.
- A PC no bank owns executes nothing and records no fault, so frames before the
  guest reaches banked code stay silent instead of filling the fault field.
  `enter`/`enter_interpreted` keep their old semantics; `step_info` gained
  `executed`, `insns`, `cycles`; the signature is unchanged so `src/ctr/main.c`
  needed no edit.
- New `test_game_runtime_step_executes`: synthetic bank retiring one instruction
  and ticking 2 cycles each — `step(10)` reports 10 insns / 20 cycles; a 0xFFFF
  reload timer overflows from the slice's cycles when only 2 were requested; an
  unowned PC reports `executed=false`, 0 insns, 5 cycles, `fault=none`.
- Honest limit: the step cannot run a handler or an exception return, so once an
  IRQ is delivered with `PC=0x18` the next step finds no bank there and executes
  nothing until a handler exists or the guest is banked past the vector.
- Coordinator-verified on the integrated tree: `make -f Makefile.host check`
  exit 0, **274,277 checks, 0 failures**, Python **622 OK (16 skipped)**.

### CTR-185 — The ARM7 sync partner is in the game's own firmware; the handshake completes
- Owner: IPC (workstream: execution boundary). Status: **verified-host**.
- Evidence, from `build/tmp/extract-usa/arm7/arm7.bin` (load base `0x02380000`
  per `arm7.yaml`): the ARM7's IPC init contains the exact counterpart of the
  ARM9's wait —
  `0x02386BF0 lsl r0,r5,#8` / `0x02386BF4 strh r0,[r8]` (send nibble r5, from 8)
  / `0x02386BFC bl delay` / `0x02386C00 ldrh r0,[r8]` / `0x02386C04 and r0,#15` /
  `0x02386C08 cmp r0,r5` / `0x02386C10 sub r5,#1` / `0x02386C18 bge`.
  It writes a nibble unprompted and waits to read its own echo back; not
  interrupt-driven at this point. **Coordinator re-disassembled and confirmed
  this window instruction-for-instruction.**
- Implemented `dq_ipc_enable_peer()` in `ipc.h`/`ipc.c` with those addresses
  cited: the receive nibble reads the partner's current send value (starting at
  8) and an echoed write advances it 8→7→…→0, ending at zero because the
  firmware loop ends there. Disabled by default, so every existing test is
  unchanged. `harness.cpp` now routes IPCSYNC/IPCFIFOCNT/IPCFIFOSEND in both the
  16- and 32-bit paths and enables the peer at both fixtures.
- **Result: 598,326 → 598,628 guest instructions** (+302), all comparisons
  **PASS (598628/598628)**, `sentinel=1`, `misses=0`, gate verdict
  `CTR-016 exact-size boundary: PASS` (coordinator re-ran it).
- **New stop: `0x020C6D7C`, an unbanked function** (579 dispatch entries), not an
  I/O refusal. The game now runs with **IE = `0x00040000`** — it has enabled the
  IPC interrupt, which is exactly the ARM7-facing surface CTR-173 predicted.
- New `tests/test_ipc.c` (5 cases) registered in the suite.
- Known for later: the ARM7 has a second sync routine at `0x023907EC` that waits
  for *received == 1* and then clears the sync register — a later handshake, to
  model when execution reaches it.

### CTR-184 — Guest time is driven from the frame loop (the step now has a caller)
- Owner: CTR runtime (workstream: execution). Status: **verified-host**;
  links into the target build.
- `src/ctr/main.c` consumes the frame clock's step count: each step calls
  `dq_game_runtime_step` with `guest_cycles = 33513982 x step_ticks / tick_hz`
  (the measured clock's rate, not a hard-coded cadence), guarded by
  `dq_game_runtime_is_ready()` so the app still runs with no image. Deliveries
  are counted and printed as `guest   steps N, irq entries M`.
- Contract: **one clock step = one runtime advance**; the runtime owns timers
  and the IRQ entry, the loop owns only how much guest time a step is worth. No
  frame now passes with guest time frozen. No acknowledgement is issued — the
  entry sets CPSR.I, so one IRQ is taken and further delivery stays masked until
  a handler returns, which is the honest model while no guest execution engine
  exists.
- New test `test_game_runtime_step_loop_contract`: 3 clock steps produce 3
  runtime advances and exactly one delivery; with IME clear, four steps deliver
  nothing while IF accumulates; the runtime's entry count agrees.
- Coordinator-verified on the integrated tree: `make` exit 0,
  `dqix3ds.elf` 1,659,684 B, `dqix3ds.3dsx` 211,896 B; `make -f
  Makefile.host check` exit 0, **274,229 checks, 0 failures**, Python **622 OK
  (16 skipped)**; `records-artifacts` PASS after the artifact rows were
  refreshed. (An earlier report of `reg_ipc_read`/`reg_ipc_write` undeclared was
  a mid-flight read of the IPC workstream's file; the integrated build is
  clean.)
- Still missing for a real guest loop: the step advances timers and may take the
  IRQ entry, but executes no guest instructions — there is no execution call
  inside the step yet.

### CTR-183 — IPC block modelled; the workload needs an IPCSYNC peer, which is a real HLE decision
- Owner: runtime core (workstream: IPC). Status: **verified-host** for the model;
  **not routed in the harness**, deliberately.
- Evidence at the stop: `ZeroInitializeIPCCommandHandling` writes `0xC408` to
  `0x04000184` (`0x020CAD78`), then starts a handshake on `0x04000180`
  (`0x020CADA4`): reads the received nibble, echoes it (`lsl #8; strh`), then waits
  at `0x020CADEC` until the received nibble differs from what it echoed, with an
  inner counter that is reset by `movle r5, r1` at `0x020CADD8` and therefore
  never fires.
- Added `include/dqix3ds/ipc.h` + `src/core/ipc.c`: IPCSYNC (send nibble
  write-only, receive nibble 0 with no peer), IPCFIFOCNT (documented status bits,
  IRQ enables, enable, write-1 bit 3 clearing the send FIFO, bit 14 never
  latched), IPCFIFOSEND into a 16-word counted FIFO, receive always empty. Wired
  as the single source of truth in `ds_mmio` (new bus region) and into the host
  build.
- **The finding**: routing the harness to the model makes the reset gate never
  terminate — it sits at `0x020CADEC` until the 3,000,000-step cap. Only a
  *changing received nibble* ends that loop, i.e. an ARM7 sync partner. That is
  not "answer the FIFO", so no value was invented to unblock it; the harness
  keeps the IPC refusal and the gate still reports 598,326 instructions, all
  comparisons PASS, same stop.
- Tests updated to the new contract, none relaxed: `test_ds_mmio` asserts
  IPCFIFOCNT `0xC408` reads back `0x8501`, IPCSYNC reads 0, and the region count
  7->8; `test_game_runtime` region total 9->10; `check_m2_reset.sh` `io=9->10`;
  the device census moves IPC from "named-refused" to "modeled".
- Next step: decide the ARM7 IPCSYNC peer from evidence (NitroSDK `PXI` init or
  an ARM7 firmware trace), add it as an explicit HLE service with a documented
  source, and only then route IPC in the harness.

### CTR-182 — The 0x020CAD24 boundary was a missing function; the run now stops on IPC at 0x04000184
- Owner: harness/execution (workstream: remove blockers). Status:
  **verified-host**.
- What 0x020CAD24 is: not a dead end but the target of a veneer —
  `0x020CAD18` (`ldr ip,[pc]; bx ip`, `InitializeInterProcessorCommunication`,
  size 0xC) loads `0x020CAD24` and branches to it. `0x020CAD24` is
  `ZeroInitializeIPCCommandHandling` (size 0x100, ARM) per the decomp symbols.
  The gate's `sentinel` is simply `g_stop`: the run ended there because the bank
  did not contain the function and pass 1 derived its address as the stop.
- Fix: seeded `ZeroInitializeIPCCommandHandling` at `0x020CAD24` (size 0x100) in
  `tools/ctr016/arm9_reset_seeds.json` (236 -> 237 functions).
- Also done as asked: **per-side ITCM copies**. `g_itcm_gen` and `g_itcm_ref`
  replace the single shared array; `mem_at()` (generated bus and fixtures) maps
  to the generated copy, `RefBus::at()` to the reference copy, and `reset_itcm()`
  seeds both from the module image. A guest write into ITCM is now visible only
  to the side that made it, so self-modifying ITCM code cannot manufacture
  agreement. On this workload no ITCM write occurs, so the measured numbers are
  unchanged by it — it removes a corruption class, it does not buy speed.
- Result: 598,175 -> **598,326 guest instructions** (+151), comparison
  `registers/cpsr/memory/dispatch/completion/insns` all **PASS
  (598326/598326)**, gate verdict `CTR-016 exact-size boundary: PASS`,
  `sentinel=0`, `misses=0`.
- **New stop: IPC.** `unmapped io: addr=0x04000184 pc=0x020CAD7C` — IPCFIFOCNT,
  written inside `ZeroInitializeIPCCommandHandling` (the store at `0x020CAD78`,
  followed by `bl 0x020C6D1C` = `AcknowledgeSpecificInterrupts`). This is the
  ARM7-facing surface CTR-173 predicted would come next.
- Side effect fixed in the same change: installing the guest CP15 model
  (CTR-181) made `tools/m2/interp_coverage` fail to register its own census
  resolver. The tool now releases the runtime resolver before registering its
  own (the same pattern `reset_trace`/`reset_walk` already use) — a tool fix,
  not a test relaxation; `test_interp_coverage` passes unmodified.
- Coordinator-verified: `make -f Makefile.host check` exit 0, **274,208 checks,
  0 failures**, Python **622 OK (16 skipped)**, records gate PASS.

### CTR-181 — Display I/O modelled and guest CP15 installed; reset path reaches 598,175
- Owner: harness/execution (workstream: remove blockers). Status:
  **verified-host**.
- The stop was a plain display readback, not a status poll: `0x020C38A0`
  loads `mov lr,#0x04000000; ldr ip,[lr]` (DISPCNT, 32-bit) and `0x020C38A4`
  extracts bits 16-17 into two RAM fields.
- Modelled in `tools/ctr016/harness.cpp`, from GBATEK's DS display I/O: the
  documented block `0x04000000..0x0400005F` (DISPCNT, BGxCNT, BGxHOFS/VOFS,
  affine parameters, reference points, windows, blend/mosaic) reads back what
  was last written; VCOUNT reads 0 and ignores writes; DISPSTAT keeps its enable
  bits and returns status bits clear, because this run never advances raster
  time. Everything else in the 4 KiB I/O page stays recorded as unmapped rather
  than fabricated.
- `dq_guest_cp15` is now installed at runtime init (`src/core/game_runtime.c`)
  and in the harness fixture, with `cp15_guest.c`/`cp15.c` linked into the host
  comparison. Installing it exposed a real header bug: `cp15_guest.h` and
  `host_arm11.h` lacked `extern "C"` guards, so the C++ harness produced mangled
  undefined symbols; both are guarded now.
- Result: 597,960 -> **598,175 guest instructions**, `insns=PASS
  (598175/598175)` and every other comparison PASS (coordinator read the gate log
  directly). There is **no unmapped I/O left** in the run; it now ends on a
  **sentinel dispatch at `r15=0x020CAD24`** (`entries=578 ... sentinel=1`), which
  is the next boundary.
- Test-assertion change, justified and not a relaxation: `test_game_runtime.c`
  previously expected a `coprocessor` fault at `0x0200081C` after 6 instructions;
  the MRC now executes through the guest model and the run ends on the 64-step
  budget instead. The CP15 refusal contract remains covered by
  `tests/test_cp15_guest.c`. `tools/m2/reset_trace.c` and `reset_walk.c` release
  the runtime's resolver before injecting their own test resolvers.
- Coordinator-verified on the integrated tree: `make -f Makefile.host check`
  exit 0, **274,208 checks, 0 failures**, Python **622 OK (16 skipped)**, records
  gate PASS. An earlier run reported seven `test_m2_reset_walk` failures; that
  was a transient state before the tool fix, and the module is green both
  standalone (20 tests, 8 skipped) and in the full gate.
- Next blocker: the `0x020CAD24` sentinel dispatch — the run now exits on its own
  sentinel rather than an unmodelled device, so the next step is following that
  boundary.

### CTR-180 — Guest ARM946E-S CP15 is modelled, and separated from the physical ARM11 (correction #2)
- Owner: runtime core (workstream: CP15). Status: **verified-host**; the model
  is not installed at runtime yet.
- Audit finding: there was no guest CP15 register file at all. `dq_cp15_*` was
  only a resolver registry, so every access fell through to the named refusal
  (`DQ_CP15_REFUSED`, detail `coprocessor`, which is what stops the reset path
  at `0x02000AB0`). One comment conflated c6 (protection-unit region base+size)
  with the DTCM configuration (c9,c1,0); corrected in place, the recorded
  address/encoding left unchanged.
- Added `include/dqix3ds/cp15_guest.h` + `src/core/cp15_guest.c`: a guest register
  file (c0 identity, c1 control, c2/c3/c5, c6 protection regions, c9 lockdown and
  TCM regions, c13 PID, c15 test) with round-trip semantics, TCM base/area/bytes
  decoders over the documented `[31:12]`/`[5:1]` encoding, c1 field accessors, and
  a resolver that installs into the existing registry. c0 identity reads are
  guest-model constants (`0x41059461`, `0x0F0D2112`, `0x00140180`) explicitly
  labelled as model values, not console readings.
- Added `include/dqix3ds/host_arm11.h` + `src/core/host_arm11.c`: the physical
  side behind an explicit ops table, unreachable from guest code. A test asserts
  guest accesses leave `dq_host_arm11_apply_count()` at zero.
- Still refused, by name: op1 != 0, registers c4/c8/c10-c12/c14 (Unpredictable per
  the TRM), and per-register selector mismatches. Refusals never write `*value`.
- `tests/test_cp15_guest.c` (8 cases): reset state and identity, control
  round-trip including TCM-enable and big-endian bits, identity immutable under a
  write, TCM decode with c6 proven not to move the DTCM, full map round-trip,
  named refusals, registry install/uninstall, and the guest/host separation test.
  Coordinator-verified: `make -f Makefile.host check` exit 0, **274,209 checks,
  0 failures**; Python **622 OK (16 skipped)**; `scripts/check_arm.sh` passes.
- Not done, deliberately: nothing calls `dq_guest_cp15_install()` yet (it lives in
  `game_runtime.c` init, and installing it changes reset-path behaviour, so it is
  the coordinator's call), and `src/ctr` does not implement `dq_host_arm11_ops`.
  Values still needing the console: the reset control value / VINITHI actually
  configured, and the physical ARM11 clock/cache geometry.

### CTR-179 — The ITCM divergence was two harness defects, not codegen; reset path reaches 597,960
- Owner: harness/execution (workstream: remove blockers). Status:
  **verified-host**.
- Root cause, both defects in the harness rather than in the recompiled code:
  1. `mem_at()` and the interpreter's `RefBus::at()` both aliased the ITCM
     range into main RAM (`base + ((addr - 0x02000000) & (kMainSize - 1))` maps
     `0x01FF8000` to main-RAM offset `0xFF8000`), so the generated side executed
     the real ITCM module compiled from `itcm.bin` while the interpreter fetched
     whatever bytes sat in the aliased main RAM. That is exactly the observed
     shape: same ARM9 prefix, immediate disagreement at `0x01FF8000`.
  2. Nothing loaded `itcm.bin` into harness memory at all; the gate passed the
     path only to the recompiler.
- Fix: a dedicated 32 KiB ITCM region at `0x01FF8000` with its own image, loaded
  from a new `--itcm PATH`; `mem_at()` and `RefBus::at()` route that range there;
  `reset_itcm()` seeds it per run; the gate forwards `--itcm` to the harness.
  `check_reset_path.sh` now accepts `--arm9 PATH` and `--itcm PATH` directly,
  because exported environment is stripped for nested bash under this runner
  (the cause of the earlier "must point at the decompressed ARM9 image").
- Result through the official wrapper, coordinator-verified in the log: from
  585,648 to **597,960 guest instructions**, `insns=PASS (597960/597960)` and
  every other comparison PASS. Without `--itcm` the 585,648 result is unchanged
  (no regression).
- The run now ends on an unmodelled **display-I/O read**: `unmapped io:
  addr=0x04000000 pc=0x020C38A4`. That is the next blocker, and it is a device
  boundary rather than a code divergence.
- Caveat recorded, not fixed: the ITCM array is shared by both runs (seeded per
  run), so a guest write into ITCM during a run would not be isolated between the
  generated and reference sides. No such write occurs on this path, but it needs
  its own per-side copy before self-modifying ITCM code is compared.
- Artifacts: `build/tmp/itcm194/{final.log,noitcm.log,run.sh}`,
  `build/tmp/itcm_verify.log`.

### CTR-178 — The reset path now reaches ITCM (585,648 instructions), and linking ITCM exposes a divergence
- Owner: harness/execution (workstream: remove blockers). Status:
  **verified-host**.
- The harness no longer keeps its own TIMER/IE/IME/IF state: `tools/ctr016/
  harness.cpp` routes every one of those registers through `dq_guest_irq`, the
  same module `src/core/ds_mmio.c` uses. Time is deliberately not advanced in
  the harness (the runtime's step owns time), so both sides of the comparison
  see identical write-driven state. `check_exact_size_boundary.sh` gained
  `-I include` and links `src/core/guest_irq.c`.
- Measured through the wrapper (`check_reset_path.sh`): the reset path goes
  from **523,055 to 585,648 guest instructions (+12.0%)**, and the phase-1
  comparison is `registers/cpsr/memory/dispatch/completion/insns` all **PASS
  (585648/585648)**. The run no longer ends on an I/O read at all
  (`unmapped io: 0`); it ends on a dispatch miss at **0x01FF96D4**, which is
  inside ITCM (`0x01FF8000+`). At exit `IE=IF=IME=TIMER0=0`, so the IRQ model
  added no fabricated activity — it only stopped the run from ending on a
  register the game legitimately reads. Nothing was relaxed: the stop and the
  entry count are derived by the gate itself.
- **Linking the ITCM bank turns the stop into a divergence, which is the real
  next blocker.** With `DQIX_ITCM_BIN` set, the two sides disagree immediately:
  `first_register_diff` on every register, `r15 gen=0x020C38A4 ref=0x02000408`,
  `first_mem_diff=0x020F33B0`, and `error: host harness failed (64)`. So the
  ITCM module's generated code (or its 0x01FF8000 mapping) is wrong, not the
  device model. Diagnosing this is the next execution task.
- Tooling note for the next operator: `DQIX_ARM9_BIN` exported in the shell is
  not seen by the script under this host's command runner; setting it inside a
  single `bash -c 'export …; exec bash tools/ctr016/check_reset_path.sh'`
  works. The gate itself is fine.
- Artifacts: `build/tmp/probe/*.log`, `build/tmp/rp3.log` (ITCM divergence),
  `build/tmp/rp4.log` (585,648 PASS).

### CTR-177 — Fixed-step guest loop entry and the ARM946E-S IRQ entry exist and are tested
- Owner: runtime core (workstream: scheduling). Status: **verified-host**;
  not yet called by the CTR main loop.
- `dq_game_runtime_step(guest_cycles, out)` advances guest time through
  `dq_ds_io_step` and, when the request is unmasked and CPSR.I is clear,
  performs the G1 entry: `SPSR_irq = CPSR`, bank switch (interrupted SP/LR
  preserved), `LR_irq = next instruction` (+4 ARM, +2 Thumb), `CPSR = 0x92`,
  `PC = 0x18`, and reports `{delivered, source, vector}`. Companion calls
  `dq_game_runtime_irq_acknowledge(mask)` (write-1-to-clear, done by the
  handler, not by the entry) and `dq_game_runtime_irq_entries()`.
- Deferred and named: the handler body and the exception return
  (`SUBS PC, LR, #4` with SPSR restore) are not executed — there is no guest
  execution engine — so the entry leaves exactly the state a handler prologue
  expects. Nested-IRQ masking, the BIOS trampoline and non-timer sources are
  also deferred.
- Tests cover I-masking, delivery-once, entry state, ack-then-quiet, IME
  gating and the Thumb `+2` return address. Coordinator-verified: `make -f
  Makefile.host check` exit 0, **274,072 checks, 0 failures**; Python suite
  **622 OK (16 skipped)**; `dqix3ds.elf` 1,626,816 B with the new symbols.
- Next blocker: no caller in `src/ctr/main.c` because there is still no guest
  fixed-step loop driving the bank; the step exists but nothing advances a
  frame through it.

### CTR-176 — All 85 delta-time sites classified; one of them is simulation (correction #7)
- Owner: gameplay research (workstream: speed control). Status:
  **verified-host** (static evidence, 85/85 sites).
- Machine-scanned every `BL`/`BLX`/literal reference to `GetEffectiveDeltaTime`
  (`0x02010208`) and `GetAnimationDeltaTime` (`0x02010218`) across `arm9.bin`
  and all 35 overlays: **85 sites in 64 functions across 10 modules** (33 in the
  main image, 52 in overlays) — matching CTR-172's 81+4.
- Module roles identified from embedded strings (new evidence): **ov025 is the
  battle action module** (`tenchi_att`, `counter`, `skill1`, `damage`, `escape`,
  `actspl.nsarc`, `actskl.nsarc`) with 20 sites; **ov017 is character/animation**
  (17 sites); ov003/ov006/ov023 are menus, ov020 a character viewer.
- Verdicts: PRESENTATION 22, BATTLE-PACING 20, UNKNOWN-TIMER 17, UNKNOWN 21,
  RENDER-INTERP 3, SIMULATION-CANDIDATE 1, **SIMULATION 1**.
- **The gating answer: global scaling is not presentation-only.**
  `0x02049964` in `func_0204956c` calls the getter (`bl 0x2010208`), loads an
  object field (`ldrsh r3,[r6,#0x50]`) and feeds `Vector3fixMultiplyScalar` →
  `Vector3fix_Add` into a position vector, so scaling the global delta there
  changes entity movement and collision outcomes. (Coordinator re-derived the
  getter call and the field load from the image.) `0x02033104` is a second
  vector path treated as unsafe because its scalar could not be traced.
- So CTR-172's conclusion is confirmed with a specific address, and battle
  fast-forward must use the per-object lever (`Object3D::SetAnimationPlaybackSpeed`
  @`0x02037620`) or compress the 20 ov025 phase gates with an A/B proving
  action selection and count are unchanged.
- Residue, named: 24 sites (21 UNKNOWN + 3 float) and 17 timer fields need
  runtime tracing of the 3-instruction getter (caller PC, return value,
  destination field per frame at `gameSpeed` 4096 vs 8192) before any
  fast-forward ships enabled.
- Artifacts: `build/tmp/delta-sites/{scan.py,windows.py,classify.py,FINDINGS.md}`
  with `sites.csv`, `windows.txt`, `classification.csv` (85 rows with evidence).

### CTR-175 — Guest timer/IRQ module wired into mmio; delivery point exposed (correction #4)
- Owner: runtime core (workstream: scheduling). Status: **verified-host**.
- `src/core/ds_mmio.c` is now a thin register router over `dq_guest_irq`; the
  duplicate TIMER/IE/IF state is gone. `dq_ds_io_step` is the single delivery
  point — it records source/vector but does not enter the exception (G1 still
  absent, deliberately). `dq_guest_timer_write_counter` was added because a
  counter write sets reload *and* counter (GBATEK).
- Files: `include/dqix3ds/guest_irq.h`, `include/dqix3ds/ds_mmio.h`,
  `src/core/guest_irq.c`, `src/core/ds_mmio.c`, `src/ctr/main.c`,
  `tests/test_guest_irq.c`, `tests/test_ds_mmio.c`, `tests/test_game_runtime.c`,
  `tests/test_generated_runtime.c`, `tools/m2/reset_probe.c`,
  `tools/ctr016/check_bridge_link.sh` (the gate links a fixed source list, so
  the module had to be added there; that adds a source, it does not skip a
  check).
- Assertions changed: **field paths only** (`io.ime` → `io.irq.ime`,
  `io.timer_reload` → `io.irq.timers[0].reload`, `io.ie` → `io.irq.ie`). No
  numeric expectation was relaxed. Two comments describing the old model
  ("counter reads back the reload", "IF always reads 0") were corrected; the
  assertions still hold in those tests because no time passes.
- Verification, re-run by the coordinator after the build: `make -f
  Makefile.host check` **exit 0, 274,032 checks, 0 failures**; Python suite
  **622 OK (16 skipped)**; CTR `make` links, `dqix3ds.elf` 1,623,908 B with the
  module's symbols present. The rebuild made the artifact records stale, and
  `dist/SHA256SUMS` plus the `PROJECT_STATE` rows were refreshed until
  `records-artifacts` reports `issues=0` again.
- Deferred and named: exception entry (G1: vector fetch, SPSR save, mode
  switch, LR_irq), timer cascade, prescaler phase across stop/start,
  VBlank/HBlank/VCOUNT/keypad/IPC/DMA sources, the BIOS trampoline at
  DTCM+3FFC, timer IRQ latency.
- Next blocker: `dq_ds_io_step` has **no caller** — the runtime has no guest
  fixed-step loop, and nothing produces CPSR.I. The loop plus the G1 consumer
  is the next task.

### CTR-174 — A PC-passing backend still floors at 27.4; 12.0 is out of reach for AOT translation (correction #1)
- Owner: coordinator (workstream: throughput). Status: **verified-host**.
- Measured on the same bank, harness and weighting as CTR-171:

  | variant | static | entry | switch | compare |
  | --- | --- | --- | --- | --- |
  | timing residue + local counter | 35.2 | 28.0 | **27.4** | PASS 46/46 |
  | M2-192 t3 (whole-file spill) | 39.2 | 28.3 | 27.5 | PASS 46/46 |
  | PC by argument, file by pointer | 38.5 | 21.7 | 22.2 | **FAIL 42/46** |
  | same, per-instruction PC stores kept | 39.2 | 26.6 | 27.2 | **FAIL 42/46** |

- Valid floor **27.4** = 1.84 G ARM insn/s against 0.804 G at 804 MHz = **2.28x
  over**. The fast-but-invalid variant reaches 22.2 (1.85x over) — so even a
  perfect repair stays over budget. **No transformation of this generated C
  reaches 12.0.**
- The PC-passing convention failed, and not for the reason CTR-171 guessed:
  both variants stop at guest instruction 42/46 at `r15=0x0208D9F0` with
  `sentinel=0`, `return_checks=1` where the valid run has 2 — the bank takes a
  `runtime_call_should_return(...)` true branch one check early. Keeping every
  PC store does not fix it, so the break is in the impl/wrapper split and the
  register-file-by-pointer argument, not in deleting the stores. Repairing it
  needs per-call-site knowledge of which PC the return check must observe — a
  backend decision.
- Residual at 27.4 (coordinator re-ran the ratio): bus lowering ~13 (dominated
  by `bus_read_u32` and sign-extending `bus_read_u8` sites), one per-instruction
  PC store 2.2, registers-in-locals flat.
- **Reframing that matters more than the floor.** 12.0 is the *worst case*
  (guest at 1 IPC = 67.03 M instructions/s). The real requirement is
  `27.4 x guest instructions per second`. At a realistic ARM11 IPC of ~0.7
  (804 MHz), 27.4 only fits if the guest runs below ~20.5 M instructions/s —
  which DS-era game code plausibly does, but this has **not** been measured.
  So the next throughput question is not "cut 27.4 to 12" but "what is the
  game's actual instruction rate per frame", which needs a running scene.
- Limits: two workloads, 27-function bank, mechanical transforms. A
  purpose-built emitter would beat 27.4, but that was not measured.

### CTR-173 — Guest timer/IRQ slice, and HLE replaces the ARM7 peer (corrections #3, #4)
- Owner: runtime core (workstream: scheduling). Status: **verified-host** for
  the module; **not wired in**.
- Decision: **HLE service replacement, not an interpreted ARM7 peer.** The
  audit's evidence decides it: the only ARM7-facing surface the reset path
  touches is IPC (`IPCFIFOCNT` write at `0x020CAD78`, `IPCSYNC` received-nibble
  poll at `0x020CADA4`), while IRQ routing is entirely ARM9-side (`IME`/`IE`/`IF`
  at `0x04000208/210/214`, `AcknowledgeSpecificInterrupts` at `0x020C6D1C`).
  There is no ARM7 image to interpret, G1-G3 are all ARM9-side, and a peer would
  add a second CPU, map and IPC timing before any gameplay benefit. Revisit
  trigger: a run that shows dependence on ARM7-side timing (sound, RTC).
- Added `include/dqix3ds/guest_irq.h`, `src/core/guest_irq.c`,
  `tests/test_guest_irq.c` (+ registration in `tests/test_main.c`). Interface:
  four ARM946E-S timers (reload/prescaler 1/64/256/1024, IRQ on overflow),
  `IE`/`IME`/`IF` with write-1-to-clear, and `dq_guest_irq_step(irq, cycles,
  cpsr_i) -> {pending, source, deliverable}` as the once-per-fixed-step entry,
  plus vector constants `0x18` / CPSR `0x92`.
- Two deliberate deviations from the brief, recorded rather than hidden: `IF`
  acknowledgement is **write-1-to-clear** (GBATEK's documented behavior, and
  what the game's `AcknowledgeSpecificInterrupts` does), not read-clear; and
  delivery order is an explicit deterministic lowest-bit-first choice, because
  GBATEK assigns IE/IF bits but documents no priority rule, so none was
  invented.
- Verification re-run by the coordinator: `make -f Makefile.host check` exit 0,
  **273,988 checks, 0 failures**; `python -m unittest discover -s tools/tests`
  exit 0, **622 tests OK (16 skipped)**; the module compiles `-march=armv6k
  -mfloat-abi=hard -mfpu=vfpv2 -Werror` clean (636 B text) and links into
  `dqix3ds.elf`/`.3dsx`. This is host evidence only.
- Deferred and named: cascade bit 2, prescaler phase across stop/start,
  VBlank/HBlank/VCOUNT/keypad/IPC/DMA sources, the BIOS trampoline at
  DTCM+3FFC, and timer IRQ latency.
- Next blocker: the module is not wired. `src/core/ds_mmio.c` still owns
  TIMER0/IE/IF with the opposite contract (counter reads back the reload, IF
  pinned to zero), and CPSR.I is consulted nowhere because the G1 exception
  entry does not exist yet. Replacing that contract and adding the single
  delivery point is the next task, with the mmio tests updated, not weakened.

### CTR-172 — Speed control is a global time scale; battle acceleration needs a per-object lever (correction #7)
- Owner: gameplay research (workstream: speed control). Status:
  **verified-host** (static evidence from the USA image).
- `GameState::SetGameSpeed` at **0x02010228** is exactly three instructions:
  `add r0,r0,#0x300` / `strh r1,[r0,#0xbc]` / `bx lr`, i.e. a signed 16-bit
  fix1.12 at `GameState+0x3BC`; the getter at **0x02010234** is `ldrsh`. Default
  `4096` (1.0) is written at `0x02010130-0x02010138`. (Coordinator re-derived
  this from `arm9.bin` before recording.)
- What it scales: `CalculateDeltaTime` at **0x02010150** computes
  `effectiveDelta = trueDelta (+0x3B8) * gameSpeed/4096` into `+0x3B4` and
  `animationDelta = 4096 * effective/17.0` into `+0x3C0`. It is a **global
  delta-time scale**, consumed by 81 `GetEffectiveDeltaTime` sites across 62
  functions plus 4 `GetAnimationDeltaTime` sites — including object/world
  movement and lighting transitions, not just animation and messages.
- **This contradicts CTR-054's premise.** Writing the global scale to speed up
  battle would also speed up world/object movement, so it does not satisfy
  "presentation only" without an A/B proof. The engine does tolerate non-1.0
  values (it drives the same field itself), but the clean presentation-only
  lever is `Object3D::SetAnimationPlaybackSpeed` at **0x02037620** (per-object,
  6 call sites). CTR-054 is revised accordingly: per-object animation speed is
  the primary mechanism; the global scale is a fallback only with the A/B.
- Also established: the game has **no user-facing battle-speed writer** — the
  only 4 `SetGameSpeed` call sites (ov000 three, ov025 one) are 1.0 restores
  except one dynamic fix16 ramp inside a timed scripted function.
- Limits, stated plainly: 52+ of the 81 read sites are unnamed overlay code and
  cannot be classified statically. Naming them (per-site disassembly or runtime
  instrumentation) is required before any fast-forward ships enabled.
- Integration point once a guest runs: a port option writing the state at battle
  entry; never a change to `src/core/frame_clock.c` (driven from
  `src/ctr/main.c:348`) and never skipped simulation steps. A/B: same seed and
  inputs, 4096 vs 8192, compare RNG stream, damage/XP, party state, save bytes.

### CTR-171 — A superblock lowering floors at 27.5; 12.0 is not reachable this way (correction #1)
- Owner: coordinator (workstream: throughput). Status: **verified-host**.
- Measured on the same 27-function bank and harness, mechanically transforming
  the lean bank's generated C (no hand-edited semantics):

  | variant | static | entry | switch | compare |
  | --- | --- | --- | --- | --- |
  | lean bank (CTR-170) | 56.9 | 56.7 | 55.3 | PASS |
  | timing residue removed | 45.4 | 45.5 | 45.4 | PASS |
  | + counter in a local | 35.4 | 28.5 | **27.9** | PASS |
  | + register file in locals | 39.2 | 28.3 | **27.5** | PASS |

  27.5 x 67.03 MHz = 1.84 G ARM instructions/s against 0.804 G at 804 MHz:
  **2.29x over the 12.0 budget** (6.9x over the 268 MHz budget).
- Two findings correct earlier work. First, **CTR-169/170's 55.3 understates the
  lean path**: the emitter filter removed `runtime_tick` but left
  `nds_code_numc()` (writes `g_last_code_pc`, so not dead) and the out-of-line
  `runtime_mul_cycles()` in place; the residue-free figure is **45.4**.
  Second, **counter localization is the single biggest remaining win**
  (45.4 -> 27.9): each guest instruction was paying a global index load plus a
  counter load/store.
- Registers-in-locals bought only -0.4 (inside the +-3 noise floor): because
  dispatch and `BL` are real C calls that read `g_cpu.R` at entry, the whole
  file is spilled before and reloaded after every transfer, cancelling the
  per-operand win.
- **The PC publish is call ABI, not bookkeeping.** The constant
  `g_cpu.R[15] = <pc>` before a direct call is what satisfies the callee's entry
  guard (`if (R15 != ENTRY) switch(...)`), so removing it diverges at guest
  instruction 2 — consistent with CTR-170, with a sharper reason. Removing every
  publish still leaves 23.2.
- Remaining 27.5 on the switch workload: operand/address work and bus accesses
  17.5, PC publishes 4.3, control 4.0, dispatch 1.3, counter 0.4.
- Conclusion: 12.0 requires a native-code backend, not a transform of generated
  C — a PC-passing call/entry convention, liveness-based register allocation,
  memory lowering that removes the per-access classifier (CTR-170 showed adding
  a bound check on top is worse), and a block-level timing model this probe
  deliberately excludes.
- Limits: two workloads, 27-function bank, mechanical transform. A purpose-built
  emitter should beat 27.5, but that was not measured.

### CTR-099 — M2 gate accepts a real same-run pair (M2-112 hardware confirmation)
- Owner: coordinator. Status: **verified-hardware** for the run that produced
  the pair (owner console session), **verified-host** for the verdict
  (2026-12-05).
- Result: the owner ran the published build (`0.1.0-m2`, build id
  `m2-2026-12-05.1`) on the New 3DS XL and sent both documents:
  `dqix3ds-report.json` (928 B, `result: pass`, 600 frames) and
  `dqix3ds-trace.json` (359 B, kind `dqix3ds-tracedump`, 600 frames).
  `bash scripts/check_m2_gate.sh --trace … --report …` prints
  `memory: 124MB recorded by the trace; the report has app_mem_kb, not a
  mode name, so it is not compared`, `digests: 1 compared, all equal`,
  `verdict: consistent`, `evidence: host-only scaffolding: this is not a
  hardware or gameplay result` — exit 0.
- Why the pair is real and from one run: the trace's `render` digest
  (`7804042c…964c2e4162`) equals the report's, and it is also CTR-094's
  recorded digest from the install session; `frames` 600 match on both
  sides, and the clock mode (`804MHz`) and memory mode (`124MB`) are
  derived by the gate, not assumed.
- Limits: the verdict compares metadata and digests, not gameplay
  correctness; only `render` exists (CPU/memory need the guest runtime,
  which M1 lacks); this is **not M2 gate acceptance**, which needs
  whole-game differential evidence. The gate's own caveat line is
  printed and recorded here rather than glossed over.
- M2-112 is now hardware-verified for the trace writer; CTR-095's "not
  hardware-verified" limitation is closed.

### CTR-098 — The package is reproducible AND installable: fixed content ID + title key, two-step build
- Owner: packaging. Status: **verified-hardware** (2026-12-05, one owner
  install of the normalized two-step build) and **verified-host** for the
  two-build gate.
- Result: `repro/s1.cia` (161,216 B, sha256 `5e95f7f2…b615fa`) **installed**
  on the console. It was built two-step (NCCH first — already deterministic,
  `92957b36…` twice — then a CIA with `-content app.ncch:0:00000000` and a
  fixed test `-titlekey`), and two such builds normalize to byte-identical
  packages (`5e95f7f2…` both, records `5e3a7a3c…` / `09124ce8…` identical).
- Cause, corrected from CTR-097: makerom generates a **random content ID**
  unless `-content` names one, and a random title key unless `-titlekey` is
  given. The two TMD records are the real content-info hashes over the chunk
  records, so they changed with that random ID; they are not free-standing
  and not random themselves. Pinning or zeroing them was rejected because the
  rest of the container disagreed — the fix had to remove the randomness at
  its source.
- The first explanation in CTR-056 ("makerom is nondeterministic") was right
  to suspect makerom, but wrong about where: it is the content ID/title key
  inputs, not the signing, that must be pinned. makerom's own documentation
  names both options (`-content <path>:<index>:<id>`, `-titlekey <hex>`).
- Change: `scripts/build_cia.sh` now builds NCCH then CIA with
  `CONTENT_ID=00000000` and a fixed test `TITLE_KEY`, normalizes a copy with
  the safe groups (`ticket-sig,ticket-id,tmd-sig,meta`), **fails the build if
  two builds normalize differently** (gate restored, CTR-056), and publishes
  the normalized package. The scratch dir is project-relative because native
  makerom cannot open a `/tmp` path here (MSYS2 conversion is disabled).
- Published: `dist/dqix3ds.cia` 161,216 B `5e95f7f2…b615fa` (the exact file
  the console installed); `dist/update.json` v0.1.0-m2 and the QR/site copies
  regenerated by the script.
- Limit: the title key is a fixed **test** key, so contents are unencrypted
  ("Common Key could not be loaded"); AM installed that. A retail-key build
  is out of scope here (no common key on this PC).

### CTR-097 — Pinning the TMD records fails too: they are keyed, not free-standing
- Owner: coordinator. Status: **verified-hardware** (2026-12-05, one owner
  install of `h-records-pinned.cia`).
- Result: zeroing the two records is refused (CTR-096); replacing them with a
  fixed nonzero pattern (`0x42` × 32) is **also refused**. So AM is not
  merely rejecting zero: it rejects a value that disagrees with the rest of
  the container.
- What the records are: the two 36-byte TMD content-info records
  (`+0x230`/`+0x254`: a 4-byte index offset/count plus a 32-byte hash slot,
  the slot being `+0x234`/`+0x258`). In this makerom build the hash slots
  change on every run and match no SHA-256 of anything in the file (content,
  92-byte content index, TMD slices); the content index tail is 92 bytes of
  repeating `a6 10`, a dummy.
- Why pinning cannot work: a 16-byte per-build field in the ticket (the
  title-key slot, around `+0x1D0`) is regenerated on every run, and the two
  records change with it. The simple explanation consistent with every
  experiment is that the records are derived with that per-build key, so
  replacing them alone breaks the coupling and AM refuses.
- Consequence: **no post-processing can restore reproducibility.** makerom
  0.19 offers no fixed-key/seed option (`makerom` usage has no such flag),
  so byte-identical packages would need patching makerom's clock-seeded key
  generation and rebuilding the tool — a separate, larger piece of work
  that must be verified like any toolchain change. Until then the raw
  package stays the published artifact (CTR-093).
- Evidence: `h-records-pinned.cia` `c92e3844…` (only the two record slots
  `0x42`), refused; two raw builds differ in the ticket's key field
  (`72b94661…` vs `5b444629…`) and in both record slots.
- **Superseded by CTR-098**: the records are real content-info hashes, and
  the varying input was makerom's random content ID/title key, not a
  free-standing random value. With those fixed, pinning is unnecessary and
  the normalized package is reproducible and installs.

### CTR-096 — AM bisect: the TMD records are the field AM checks
- Owner: coordinator. Status: **verified-hardware** (2026-12-05, three owner
  installs of `build/tmp/variants/`).
- Result: `a-ticket-only` (ticket signature + ticket identity zeroed)
  **installed**; `b-tmd-meta-only` (TMD signature + TMD records + meta
  zeroed) was **refused**; `d-tmd-records-only` (only the two 32-byte TMD
  records at `+0x234`/`+0x258` zeroed) was **refused** with the same AM
  error. So the two TMD records are what AM verifies; the ticket groups are
  safe to zero.
- Consequence: reproducibility is **impossible** for an installable package.
  Two raw builds differ in the TMD records too (checked here: `0x234` and
  `0x258` differ between two consecutive makerom runs, and they are the only
  bytes left varying once the safe groups are zeroed), so any package with
  installable records changes per build. CTR-093's trade-off is settled:
  makerom's raw output stays the published artifact, permanently.
- Also settled: CTR-056's two-build reproducibility gate cannot be restored;
  it is superseded, not pending. The normalizer is a diagnostic and the
  bisect driver only (`--groups`), and its default must stay `all`
  (diagnostic) rather than silently claiming the safe groups are enough.
- Evidence: `normalize_cia.py --groups ticket-sig,ticket-id,tmd-sig,meta` on
  two consecutive raw builds gives `5cb065fa…` vs `ab6f5b3d…` (they differ
  only in the records), while `--groups all` gives byte-identical copies.
- **Superseded by CTR-098**: the "records are the field AM checks" facts
  stand, but the consequence ("reproducibility impossible") was wrong — the
  records only changed because makerom's content ID was random. Fixed content
  ID + title key makes them deterministic and the package still installs.

### CTR-095 — App writes the same-run trace (M2-112)
- Owner: runtime. Status: **verified-hardware** for the writer
  (2026-12-05, CTR-099: the owner ran this build and the gate used the
  trace it wrote), **verified-host** for the synthetic tests. Depends:
  CTR-091, CTR-094.
- New `include/dqix3ds/trace.h`, `src/core/trace.c`, `tests/test_trace.c`
  (8 cases, registered in `tests/test_main.c`); `src/ctr/main.c` writes
  `sdmc:/3ds/dqix3ds/dqix3ds-trace.json` for a completed run, from the same
  state the report describes, so the gate can compare two same-run documents.
- Document: schema 1, kind `dqix3ds-tracedump`, tool `dqix3ds`, build_id,
  workload, device{model,launch,memory_mode,clock_mode,display_mode},
  frames, digests{cpu?,memory?,render}. `render` is required (this build
  always has it); `cpu`/`memory` appear only when the guest runtime produced
  them. Deterministic: identical input, identical bytes (the test pins the
  exact document).
- `memory_mode` from `app_mem_kb`: 126976→`124MB`, 81920→`80MB`,
  65536→`64MB`, 32768→`32MB`; anything else refused (`no-memory-mode`),
  never rounded. `clock_mode` uses the gate's own derivation for the
  report: `804MHz` only for a New 3DS with speedup enabled, else `268MHz`.
- Refusals by name, destination left empty: null-input, null-output,
  output-too-small, no-build-id, no-workload, no-model, no-launch,
  no-display-mode, no-memory-mode, no-frames, no-render-digest, bad-digest,
  write-failed, incomplete-run.
- Gate: a synthetic pair carrying the real report's fields gives
  `digests: 1 compared, all equal` / `verdict: consistent`, exit 0; a
  zeroed render digest gives `inconsistent (1 field)`, exit 1. A real
  same-run pair now exists (CTR-099, `verdict: consistent`), so the
  scaffolding limit is closed; what the verdict still does not prove is
  gameplay or timing fidelity (it compares metadata and digests only).
- Evidence: `make -f Makefile.host check` → **194,780 checks, 0 failures**
  (+61); Python suite **504 tests OK (1 skip)**; `make -j2` links (ELF
  1,402,296 B `d3bd39be…`, `.text`/`.data`/`.bss` 166,068/7,600/881,280).
  Package: `dist/dqix3ds.cia` 161,216 B `f632006f…a64a030`,
  `dist/dqix3ds.3dsx` 189,400 B `f5e9dd4f…`.

### CTR-094 — First hardware M1 presentation result (2026-12-05)
- Owner: coordinator. Status: **verified-hardware** (owner console session,
  OA-004). Build `m2-2026-12-05.1` / version `0.1.0-m2`, installed from the
  raw package `711a29de…e7077c068f` (CTR-093) on a New 3DS XL; the owner
  reports it installed, ran and **exited cleanly** (CTR-092 confirmed).
- Report (`sdmc:/3ds/dqix3ds/dqix3ds-report.json`, schema 1): `test_id`
  `m1-presentation`, workload `synthetic-4:3-pattern-600f`, result `pass`;
  frames 600/600, sim_steps 600, dropped 0; budget 16,750 µs; p50/p95/p99
  16,750 µs; min 16,668, max 16,746, mean 16,707; missed 0; on-time
  100.00 %. Device: `new3ds_xl`, launch `cia`, `new3ds` true, stereo false,
  speedup requested and enabled, `app_mem_kb` 126,976, free 0,
  `linear_free_kb` 0, `ticks_per_ms` 268,201, `cpu_mhz_nominal` 804,
  display `top-console/bottom-rgb565`. Audio: available, 1 channel,
  0 underruns, 32,728 Hz. Memory: arena 0 (no asset arena in this
  workload). Events: boot/env_probed/display_ready/audio_ready all 1.
  `digests.render` = `7804042c…964c2e4162` (CTR-091's field, real here).
- The stale report (`0.1.0-m1`, `5fc3bf5-dirty`, with a `smoke` object) that
  arrived first was discarded: it predates this install (OA-018).
- Gate state: `scripts/check_m2_gate.sh --report … --trace missing` →
  `refused (trace-missing)`, exit 2. A differential verdict is still
  impossible, because the app does not write a trace document; the
  report's own `render` digest is real, the other two stay absent (no guest
  CPU/RAM ran).
- Limits: synthetic presentation workload only — this is not a gameplay,
  audio-quality or memory-headroom result; 60 Hz held at the 804 MHz clock
  with the speedup enabled, so it says nothing about the 268 MHz mode.

### CTR-093 — The published package is makerom's raw output (installability)
- Owner: packaging. Status: **verified-host** for the build, **verified-hardware**
  for installability (2026-12-05): the raw package installed on the console.
- Evidence: AM refused the normalized builds with *failed to install CIA file*
  (permanent / invalid argument / AM / *cert signature or hash check failed*)
  from both the NSA network path and the SD card. The same source, built raw
  and installed from the SD card, installed and ran.
- Cause: zeroing makerom's signature and identity fields makes the bytes
  reproducible but leaves the package AM-refused. CTR-056's 2026-12-04 install
  was the **smoke** variant, so the normalized main package had never been
  install-tested; that limitation is now confirmed.
- Change: `scripts/build_cia.sh` publishes the raw first build. The two-build
  comparison still runs, on normalized copies, as a diagnostic that never
  blocks a publish — the published raw bytes are expected to differ per build.
  `dist/SHA256SUMS`, `dist/update.json` and the QR are regenerated each build.
- **Superseded by CTR-098 (2026-12-05)**: this raw policy is replaced.
  `scripts/build_cia.sh` builds two-step with a fixed content ID and title
  key, gates on two builds normalizing identically, and publishes the
  normalized package — byte-reproducible and installed on the console. The
  raw policy below is kept for history only.
- Trade-off (settled by CTR-096, now superseded): reproducible artifact bytes and an
  installable artifact are incompatible — the two TMD records AM checks are
  randomized by makerom on every build, so an installable package can never
  be byte-identical. Installability wins permanently.
- Package after the crash fix (CTR-092): `dist/dqix3ds.cia` 160,192 B sha256
  `711a29de…7077c068f`, `dist/dqix3ds.3dsx` 187,756 B `69671088…`.
- 2026-12-05 hardware confirmation: the owner installed `711a29de…` and it
  ran and exited cleanly, so the raw package is accepted for the install
  path. The report received with that message is stale (see OA-018): it is
  the 2026-12-02 smoke build (`version 0.1.0-m1`, `build_id 5fc3bf5-dirty`,
  with a `smoke` object), not the M2 build that ran.

### CTR-092 — Update watchdog no longer outlives its stack frame
- Owner: runtime. Status: **verified-hardware** (2026-12-05): the owner
  installed the raw package (`711a29de…`) and reported "installs — exits
  cleanly"; the pre-fix build is the one that faulted at `watchdog_main`.
- Crash seen on the console (raw package): pressing START to exit gave a data
  abort (translation - section, write) at PC `0x00105C98`, LR `0x00105C6C`,
  FAR `0x02F5CFB7`. `arm-none-eabi-addr2line` maps PC and LR to `watchdog_main`
  in `src/ctr/update.c`, not to libctru.
- Cause: `open_transfer` created a detached
  `threadCreate(watchdog_main, &t->watch, …)` whose `finished`, `timed_out`,
  `exited` and httpc context pointers all refer to the caller's stack frame
  (`t` is a local in `fetch_manifest`/`dq_update_download`); after
  `finish_transfer` returned and the frame was reused, the thread could still
  wake and write `*watch->timed_out`.
- Fix: the worker sets `*watch->exited` after its last dereference of those
  pointers, and `stop_watchdog` sets `finished` then waits (bounded 250 ms)
  for `exited` before the frame, the httpc context or the httpc session is
  destroyed. It is used in every failure path and in `finish_transfer`.
- Evidence: `make -j2` links; `make -f Makefile.host check` → **194,719
  checks, 0 failures**; the owner's hardware run installed and exited
  cleanly. Not recorded: the report the owner sent back is stale (below), so
  the M2 report for this build is still outstanding.

### CTR-091 — App report state digests (M2-111)
- Owner: runtime. Status: **verified-host** (2026-12-05). Depends:
  CTR-088, CTR-090.
- Added `include/dqix3ds/report_digest.h` + `src/core/report_digest.c`:
  `dq_report_digest_cpu/memory/rgb565`, `dq_report_digest_hex_ok`,
  `dq_digest_result_str`, and `dq_report_digests {cpu, memory, render}`
  (NULL member = not computed). `dq_report` gains an optional
  `digests` pointer; `report.c` writes a `digests` object only for the
  digests present, so a run with none keeps the document
  byte-identical; `src/ctr/main.c` computes them after the timing
  measurement and the report fields.
- Definitions (SHA-256 via the existing `dq_sha256_hex`, 64 lowercase
  hex, every refusal leaves `out[0] = '\0'`): `cpu` over the 45 CPU
  words in ABI field order (`r[16]`, `cpsr`, `banked_sp/lr/spsr[6]`,
  `r8_12_user[5]`, `r8_12_fiq[5]`), each 4 little-endian bytes, so host
  padding is never hashed (refused `no-cpu` when the CPSR mode is not one
  ARM defines); `memory` over every 16th 32-bit word of the guest RAM
  window, each 4 little-endian bytes, a trailing partial word ignored
  (refused `no-memory`); `render` over the presented bottom surface,
  320×240 RGB565 row-major, 2 little-endian bytes per pixel (refused
  `no-pixels`).
- What the app computes: `render` in every completed run; `cpu` and
  `memory` only when a generated bank ran, because the M1 build never
  initialises the guest CPU or RAM (`dq_game_runtime_cpu/bus` return
  NULL) — so a normal build's report carries only `render` and the other
  keys stay absent, never placeholder. That is the named gap: a
  CPU/memory digest needs the guest runtime to exist.
- A digest is state equality, not correctness: matching digests are not a
  gameplay result and are not hardware evidence.
- Evidence: `tests/test_report_digest.c` (8 cases, registered in
  `tests/test_main.c`); `make -f Makefile.host test` → **194,719 checks,
  0 failures** (+59); Python suite **504 tests OK (1 skip)**; known-answer
  fixtures were computed independently with Python `hashlib` (cpu
  `053da317…`, memory `957ab7fc…`, render `15d23586…`), pinning field
  order, little-endian encoding and sampling; one wrong test assumption
  was fixed in the test (`"memory"` is its own object). `make -j2` links
  `dqix3ds.elf` 1,391,624 B (`6804baa3…7a0f8a16ca`), `.text`/`.data`/
  `.bss` 164,444/7,600/881,280 B.
- Package republished so the gate's real report shape can carry digests:
  `dist/dqix3ds.cia` 160,192 B (repackaged after the ticket fix below),
  `dist/dqix3ds.3dsx` 187,756 B `adf7acca…a240c6b544`, `SHA256SUMS` and
  `dist/update.json` refreshed, and the preview was deployed
  (`state succeeded`) after one retried request.
- Install evidence (2026-12-05, OA-018): the console refused the first
  report-digest package in AM (`cert signature or hash check failed`).
  Diffing it against the 2026-12-05 package that installed showed the
  only metadata difference was ticket `+0x1F6` (`0x1B` then, `0x00` in
  the zeroed build; the TMD was byte-identical), so the normalizer now
  pins that byte to `0x1B` and keeps `+0x1F7` zeroed — two builds still
  normalize byte-identically (the gate passes on that combination) and
  the ticket now matches the package the console accepted. The republished
  package was `5717d008…` (160,192 B). That install was then refused by AM
  from both paths, which is what led to CTR-093 (raw packages install) and
  the bisect variants in OA-018; the superseded build is kept here only as
  history.

### CTR-090 — First-town differential gate scaffolding (M2-109)
- Owner: tooling/gate. Status: **verified-host** (2026-12-05). Depends:
  CTR-085, CTR-088.
- Added `scripts/check_m2_gate.sh` (a Python program in a shell heredoc,
  so the gate adds no C unit and no dependency) and
  `tools/tests/test_m2_gate.py` (12 cases); `docs/architecture/M2_GATE.md`
  documents the contract.
- CLI: `bash scripts/check_m2_gate.sh --trace TRACE --report REPORT`.
  Verdicts and exit codes: `consistent` 0 (every compared field agrees
  **and** at least one CPU/memory/render digest was compared),
  `inconsistent` 1 (the first mismatching field is named), `incomplete` 3
  (valid documents, but no digest was comparable), `refused` 2 (a required
  field is missing or malformed). It never prints PASS, and every verdict
  prints `host-only scaffolding: this is not a hardware or gameplay
  result`.
- Trace schema (synthetic fixtures only): schema 1, kind
  `dqix3ds-tracedump`, tool `dqix3ds`, build_id, workload,
  device{model, launch in `3dsx`/`cia`, memory_mode, clock_mode in
  `268MHz`/`804MHz`, display_mode}, frames > 0, and optional
  digests{cpu,memory,render} of 64 hex each. Report: the app's own
  `dqix3ds-report.json` — schema 1, tool, build_id, workload, result
  `pass`, frame.frames, device{model, launch, display_mode, new3ds,
  speedup_enabled}, plus an optional forward-compatible digests object.
- Refusals by name: trace-missing/-unreadable/-schema/-kind/-tool/
  -build-id/-workload/-device/-device-model/-device-launch/
  -memory-mode/-clock-mode/-frames/-digests; report-missing/
  -unreadable/-schema/-tool/-build-id/-workload/-result/-frames/
  -device/-device-model/-device-launch/-display-mode/-clock-mode.
- Clock mode comes from the report's own fields: a New 3DS with
  speedup enabled is `804MHz`, everything else is `268MHz`; a missing
  `new3ds`/`speedup_enabled` is a named refusal, never an assumption.
- Limits: `memory_mode` is recorded but not compared (the report has
  `app_mem_kb`, not a mode name). The app now writes only a `render`
  digest (CTR-091; CPU/memory need the guest runtime, which the M1 build
  lacks), so a real report is `incomplete` until the captured trace also
  carries that digest — never `consistent` on metadata alone. The trace is
  a document this harness validates, not yet a captured console trace, and
  no verdict is hardware or gameplay evidence.
- Evidence: 12 Python cases (both verdicts, each refusal family, the
  determinism case and "never prints PASS"); the demo produced
  `verdict: consistent` with 3 digests compared (exit 0) and
  `verdict: incomplete` for the real report shape (exit 3); the full
  Python suite is **504 tests OK (1 skip)**; no C change, so the package
  is unchanged (`dist/dqix3ds.cia` `c3a056db…`).

### CTR-089 — Interpreter fallback subset, default off (M2-108)
- Owner: runtime. Status: **implemented-unverified** (2026-12-05): host
  tests only, never run on a console, in an emulator or on hardware.
  Depends: CTR-079.
- Added `include/dqix3ds/guest_interp.h` + `src/core/guest_interp.c`: one
  ARM instruction at a time on `dq_guest_cpu` and `dq_bus`, default off
  (`dq_interp_default_enabled()` is false; the app never calls it and there
  is no global switch). `dq_interp_step` executes one instruction and
  `dq_interp_run(it, budget)` runs until the next PC is `stop_pc` (`STOP`),
  the budget ends (`BUDGET`), or a refusal; `executed` counts only
  instructions that actually executed.
- Covered classes (documented in the header): data-processing immediate and
  register forms for AND/EOR/SUB/ADD/ORR/MOV/CMP/TST with an immediate
  operand with rotate, or an immediate LSL/LSR/ASR/ROR shift (RRX is
  refused); B/BL/BX with condition codes; LDR/STR/LDRB/STRB with an
  immediate offset (pre-indexed, no writeback) and PC-relative LDR.
- Everything else is `DQ_INTERP_FAULT_UNIMPLEMENTED` with a static class
  name and leaves the CPU and memory untouched: `multiply`,
  `block-transfer`, `psr`, `swap`, `coprocessor`, `undefined`, `thumb`,
  `media`, `register-shift`, `load-store-register-offset`,
  `load-store-post-index`, `load-store-writeback`, `extra-load-store`,
  `data-processing-opcode`, `pc`. A `cond == 0xF` word is `undefined`.
  A condition that fails is not a refusal: it is skipped as one executed
  instruction, as the architecture does.
- Tests: 8 cases in `tests/test_guest_interp.c` (registered in
  `tests/test_main.c`): exact register/CPSR/memory comparison after MOV/
  ADD/SUBS/CMP/TST (including borrow and shifted-out carry), LSR/ROR/ASR
  shifts, taken/not-taken/conditional branches, BL link value, BX return to
  the stop PC, LDR/STR/LDRB/STRB and literal LDR against RAM, a loop run
  to `stop_pc` (32 executed), budget exhaustion, budget 0, 13 refusal
  encodings with an unchanged-CPU check, Thumb, misaligned PC, a bus with no
  RAM at the fetch address, and the locked names.
- Evidence: `make -f Makefile.host check` → **194,433 checks, 0 failures**
  (+272); Python suite 492 tests OK (1 skip); `make -j2` compiles the new
  core file under the ARM flags.
- Not claimed: cycle-accurate or DS timing behaviour of any kind, and any
  app or emulator use of the fallback. The app's package is unchanged
  (`dist/dqix3ds.cia` `c3a056db…`), because nothing references the
  module.

### CTR-088 — Versioned save-state of CPU, return stack and bank (M2-107)
- Owner: runtime. Status: **verified-host** (2026-12-05). Depends: CTR-084.
- Added `include/dqix3ds/savestate.h` + `src/core/savestate.c`:
  `dq_savestate_size`, `dq_savestate_write`, `dq_savestate_read`,
  `dq_savestate_result_str`. Header (little-endian, 36 bytes): magic
  `"DQSS"` (`0x53535144`), version `DQ_SAVESTATE_VERSION` = 1, flags = 1,
  cpu_bytes = 180, return_depth, bank_id_len (bytes, no NUL; 0 = no
  active bank), payload_bytes, total_bytes, CRC-32 IEEE over
  `[0x00,0x20)` + payload. Payload: the 45 CPU words field by field
  (`r[16]`, `cpsr`, `banked_sp/lr/spsr[6]`, `r8_12_user[5]`,
  `r8_12_fiq[5]`), so host struct padding cannot leak; return PCs from
  the stack bottom; bank id bytes (max 32, longer refused, never cut).
- The active bank is stored **by id, never by pointer**: a restore refuses
  an id the target runtime has not registered (`unknown-bank`), because a
  bank is a link-time object this format cannot carry. Reading validates
  the whole blob — header consistency, size, CRC, reconstructed CPSR
  mode and bank id — before touching the runtime, and any refusal mutates
  nothing.
- Refusals by name: `null-runtime`, `null-output`, `output-too-small`
  (needed size in `written`, destination untouched),
  `uninitialized-cpu`, `bank-id-long`, `bad-size`, `bad-magic`,
  `bad-version`, `bad-flags`, `truncated`, `trailing`, `bad-crc`,
  `bad-cpu-state`, `unknown-bank`.
- Not serialized and not claimed: guest RAM/bus contents, DS I/O,
  palette/OAM, the instruction budget and counters, fault diagnostics,
  and pending events — the runtime has no pending-event representation,
  so none is invented. A blob is deterministic: the same runtime written
  twice gives identical bytes.
- Evidence: `tests/test_savestate.c` (7 cases), registered in
  `tests/test_main.c`; `make -f Makefile.host test` → **194,660 checks, 0
  failures** (+227); Python suite 492 tests OK (1 skip); `make -j2` links
  `savestate.c` into `dqix3ds.elf`; ARM9 replay unchanged
  (`result=PASS`). Three wrong test assumptions were corrected in the
  tests, not in the code: `"DQSS"` has no NUL so it cannot be compared
  with `strcmp`; the `unknown-bank` fixture saved `arm9` (registered)
  instead of an unregistered id; and a bank-count expectation was off by
  one.
- Package unchanged: nothing references the module, so
  `dist/dqix3ds.cia` `c3a056db…`, `.3dsx` `0aa7fb5d…` and ELF
  `86a68edc…` are byte-identical.

### CTR-087 — Cross-image closure with `--load` (M2-105)
- Owner: tooling. Status: **verified-host** (2026-12-05). Depends: CTR-085
  (M2-103).
- Added in `tools/ctr016/reach_closure.py`: a repeatable
  `--load ADDR:PATH` (image name = file stem), `parse_load` and
  `validate_loaded_images` (4-aligned base, at least 16 B and a 4-byte
  multiple, inside the 32-bit space, no overlap, unique names, at most
  `MAX_LOADED_IMAGES` = 8, every refusal by name), with
  `walk`/`build_manifest` taking `extra_images`. A body is decoded from
  **its own** image's bytes; a branch or literal edge into another image is
  a `cross_image_edges` entry queued there; a target in no image is named
  in `unloaded_targets` (address, pointing `from`, depth) and never
  guessed; a target inside a known region is a `transfers` entry. The new
  keys exist only with `--load`, and clamping is to each body's own image
  end.
- Evidence: `tools/tests/test_reach_closure_multi.py` (8 cases); Python
  suite **492 tests OK (1 skip)**. The single-image default output is
  byte-identical: `--arm9 build/tmp/extract-usa/arm9/arm9.bin` gave
  44,686 B, 490 functions / 12,080 instructions before and after the
  change (`cmp` identical). Multi-image run with
  `--load 0x021d8a40:…/arm9_overlays/ov030.bin` → `images 2`, **516
  functions, 13,409 instructions**, max depth 9, **22 cross-image edges**,
  **62 unloaded targets (including `0x0218B5A0`)**, 6 region transfers;
  it reaches 24 ARM9 bodies only through the overlay.
- Limits: loading an overlay at a shared base is a statement about what was
  loaded, not what the game maps, so targets without bytes are named
  rather than assumed resident. Cross-image edges are static
  branch/literal targets; a call through a RAM-filled function table is not
  followed.

### CTR-086 — Overlay table parse, LZ10 decoder, DS-Protect refusal (M2-104)
- Owner: runtime. Status: **verified-host** (2026-12-05). Depends: CTR-081,
  CTR-085.
- Added `include/dqix3ds/lz.h` + `src/core/lz.c`:
  `dq_lz10_decompress(src, src_size, dst, dst_capacity, *written)`, bounded
  by the caller's capacity and by `DQ_LZ10_MAX_OUTPUT` (`0x08000000`,
  `tools/l5compress.py`'s `MAX_BLOCK`), refusing by name: `null`,
  `empty-input`, `empty-output`, `output-too-small`, `truncated-flags`,
  `truncated-literal`, `truncated-reference`, `bad-reference`,
  `unbounded` (`dq_lz_result_name`). `dq_lz_blz_supported()` returns
  false: BLZ is a named gap, never a guessed decoder.
- Added `include/dqix3ds/overlay_table.h` + `src/core/overlay_table.c`:
  `dq_ovl_parse()` reads exactly one 1120-byte table (35 × 32 bytes, LE:
  id, ram address, ram size, bss size, SInit start/end, file id, flags)
  and validates every record, refusing by name: `null`, `size`, `id-order`,
  `reserved-flags`, `empty-ram`, `bad-load` (unaligned / outside main RAM /
  overrunning it), `bad-file`, `stored-size` (compressed ⇒ 0 < stored <
  ram; raw ⇒ stored == ram), `bad-sinit` (half-empty, misaligned,
  reversed, outside the image). `dq_ovl_find`, `dq_ovl_encoding_of` (raw/BLZ
  from bit 24), `dq_ovl_protection_of` (only id **29** is `ds-protect`,
  from dsd's log — the table itself does not say), `dq_ovl_decrypt_supported`
  false, and `dq_ovl_decode` copies a raw entry and returns `unsupported`
  for BLZ or DS-Protect.
- Fixture: synthetic table with ids 0…34 in order, six 4-aligned bases
  (`0x021536e0`…`0x022a2180`), ids 22–30 at `0x021d8a40`, 32/35
  compressed with stored half the image, SInit inside the image, entry 0 raw
  and entry 29 raw-but-protected. No overlay bytes in it.
- Corrected premise: the overlays are **not** LZ10. CTR-081 already found
  the stored streams carry no LZ10/LZ11 header; the table's compression
  field and dsd's backend (which also handles BLZ) still have to be derived,
  so this decoder is LZ10-only and BLZ is a refusal, not implemented.
- Not run: the ov030 stored-vs-decompressed comparison. The tree has only
  dsd's decompressed `build/tmp/extract-usa/arm9_overlays/ov030.bin` (it
  starts `f0 4f 2d e9`), with no raw stored extents, so nothing was
  compared rather than comparing synthetic bytes and calling it dsd evidence.
  DS-Protect is a key-path refusal only (no verified algorithm).
- Evidence: `tests/test_lz.c` (5 cases) and `tests/test_overlay_table.c`
  (4 cases), registered in `tests/test_main.c`; `make -f Makefile.host
  check` → **194,161 checks, 0 failures** (+283); Python suite 484 tests OK
  (1 skip); `make -j2` compiles both new core files under the ARM flags and
  relinks; ARM9 replay unchanged (`result=PASS`); real-bank bridge link
  `bridge_undefined=0 bank_link=pass probe=pass`.
- Package: byte-identical, because the app references neither new module and
  the linker drops them — `dist/dqix3ds.cia` `c3a056db…`, `.3dsx`
  `0aa7fb5d…`, ELF `86a68edc…` with the same `.text`/`.data`/`.bss`;
  preview deploy `9fc1aa26-3318-4f68-be8b-b1beaae23897` succeeded with the
  same request hash.
- Not claimed: BLZ decompression, DS-Protect decryption, or any comparison
  against dsd's decompressed overlay.

### CTR-085 — Overlay class model, no id guessing (M2-103)
- Owner: runtime. Status: **verified-host** (2026-12-05). Depends: CTR-073.
- Added `include/dqix3ds/overlay.h`, `src/core/overlay.c`,
  `tests/test_overlay.c`: a caller-supplied six-base class table plus 35
  id→class entries, validated (4-aligned, inside `0x02000000..0x02400000`,
  distinct bases, class slots <6). `dq_overlay_record_load` mirrors
  `func_020a1940`'s `strb` (one id per class, a later load replaces),
  `dq_overlay_loaded_id` answers only from recorded loads and returns
  `no-load` for an empty class, and no function infers an id from a base.
  Refusals by name: `no-table`, `unknown-id`, `unrecorded-id`,
  `unknown-class`, `no-load`, `bad-table`.
- Fixture: the six recorded bases (`0x021536e0`, `0x021842a0`, `0x0218b5a0`,
  `0x021d8a40`, `0x02200160`, `0x022a2180`), ids 22–30 → class 3 (base
  `0x021d8a40`, shared by overlays 29/30) and ids 15–21 → class 4
  (`0x0218b5a0`); ids whose class is unrecorded are refused as
  `unrecorded-id`. Classes 0/1/2/5's base assignment is fixture data, not a
  recorded load, and is labelled as such.
- Limits: a static table, not a trace. It does not parse the ROM overlay
  table, decompress, DS-Protect-decrypt or run an SInit array (M2-104), and
  it makes no claim about which overlay the game loads.
- Evidence: 6 cases in `tests/test_overlay.c`, registered in
  `tests/test_main.c`; the host gate with M2-102 is **193,878 checks, 0
  failures**, Python suite 484 tests OK (1 skip); ARM9 replay and the
  bridge link are unchanged PASS.

### CTR-084 — Bank registration API (M2-102)
- Owner: runtime. Status: **verified-host** (2026-12-05). Depends: CTR-079.
- Added in `generated_runtime.{h,c}`: `dq_runtime_register_bank_ex` (result
  `accepted`/`null-runtime`/`null-bank`/`missing-id`/`missing-lookup`/
  `empty`/`duplicate-id`/`full`, with `dq_bank_register_result_str`), and
  `dq_runtime_select_bank`, `dq_runtime_active_bank`,
  `dq_runtime_unregister_bank` (promotes the next bank),
  `dq_runtime_bank_count`. The registry is a fixed 8-bank table, each entry
  an id and a lookup; `dq_runtime_dispatch` resolves the active bank first
  and then every other bank in link order, and a miss in all banks stays one
  `DQ_RUNTIME_FAULT_DISPATCH` with the original `fault_pc`/`misses` count.
  A duplicate id is refused by name and `*refused` is the conflicting id, so
  the refusal names it. The id compare is hand-written: adding `strcmp`
  put an unexpected undefined symbol in the ABI gate.
- Emitter: `tools/ctr016/gen_wide_bank.py --bank-name NAME` validates a C
  identifier and emits it as the runtime registration id; it deliberately
  does not rename the recompiler's `g_dispatch_arm9_block`.
- Evidence: two new cases in `tests/test_generated_runtime.c` (two banks in
  one binary dispatching across each other; registry-full refusal) and the
  CLI/emitter cases in `tools/tests/test_ctr016_wide_bank.py`;
  `make -f Makefile.host test` → 193,878 checks, 0 failures; Python suite
  484 tests OK (1 skip); `check_bridge_link.sh --bank
  /tmp/ctr016-exact.yp0dSu/gen` → `bridge_undefined=0 abi_layout=pass
  bank_link=pass probe=pass`; ARM9 replay unchanged (`cases=64
  functions=27 result=PASS`); `make -j2` links the app.
- Republished after the change: `dist/dqix3ds.cia` 159,680 B, sha256
  `c3a056db19f2894c42d4414b4e9ab663daeca1a327aea4bbac259397ed90529b`;
  `dist/dqix3ds.3dsx` 186,660 B, sha256
  `0aa7fb5daafb2796a4de1cb498650644705243e1a124acf92e4e1e02aebc3caa`;
  preview deploy `c6df94e0-bc0c-4ff3-a4a1-a9ff3aac562d` succeeded, and the
  live `update.json` re-read with a cache-busting query now lists both new
  hashes (the first read returned a cached copy of the previous manifest).
- Not claimed: a second recompiler-emitted bank under its own C symbol is
  unproven (the emitter names the runtime id only), and there is no
  emulator or hardware evidence.

### CTR-083 — Test package identity: version and build id bumped without a commit
- Owner: packaging. Status: **in progress** (2026-12-05): the package is
  built and published, the previous build runs under Azahar and refuses
  cleanly, but the download has not been exercised on a console.
  Depends: CTR-056, CTR-082.
- Goal: the installed build must see the published manifest as an update, so
  the in-app download-and-install path can be tested without a commit.
- Added: tracked `build-id.txt` (one line, `m2-2026-12-05.1`), read by the
  Makefile for `DQIX3DS_BUILD_ID` and by `scripts/build_cia.sh` for
  `update.json`, with the old git-hash fallback when it is absent, so the
  app and the manifest can never disagree on the id. `version.h` is
  `0.1.0-m2`, so the installed `0.1.0-m1` build sees a newer version too.
- Fixed (found only by the clean rebuild): `make clean` removed `build/ctr`,
  and the parallel sub-make then compiled before its `tmp` existed ("Cannot
  create temporary file in build/ctr/tmp"). `all` now creates
  `$(BUILD)/tmp` on every run; the sub-make's order-only prerequisite
  cannot order the individual compiles.
- Evidence: `make clean && make -j2` → `dqix3ds.elf` 1,369,916 B, sha256
  `ad959d253e2c545fd9f6aeee044aeffe105a94b794a5e5e60a1f3705f364c23c`,
  `.text`/`.data`/`.bss` 163,356/7,600/880,856 B; the ELF and `.3dsx`
  both carry `m2-2026-12-05.1` and `0.1.0-m2`. `scripts/build_cia.sh` →
  `dist/dqix3ds.cia` 159,680 B, sha256
  `dda01820bb8af89330c0539452c7f4147f78a8a222da2c1a8605efb151e72fef`,
  `dist/dqix3ds.3dsx` 186,660 B, sha256
  `a2de907bc9f25cd02db620b23370ce238d544ea6ee704c5e7de824276469ca20`;
  the two-build gate passed and `sha256sum -c` passes. `dist/update.json`
  equals `site/public/update.json` (`version` `0.1.0-m2`, `build_id`
  `m2-2026-12-05.1`, the hashes above).
- Published: preview deploy `b9ec993e-d398-4c13-8b46-705b5dd38140`
  (`state` `succeeded`); the live `/update.json` was read back and matches
  `dist/update.json` byte for byte.
- Azahar attempt (2026-12-05): `tools/azahar/smoke.py --scenario update`
  boots the previous build (`dist/dqix3ds-smoke.3dsx`, `0.1.0-m1` /
  `6f96167-dirty`) and holds SELECT through its check. The boot, the
  CTR-047 digest and the old report passed (`build` `6f96167-dirty`,
  `checks=18 failed=1`; the one failure is `download`), and the check
  reached the network rather than failing locally. It refused with
  `update  unavailable (http-status)` on the console: a non-200 response,
  before any manifest was parsed or package streamed. Nothing was written
  to `sdmc:/3ds/dqix3ds-new.cia`, which is the intended fail-safe. So
  this is `verified-emulator` evidence for the launch, SELECT input and
  the refusal path only; the download and its SHA-256 verification are
  **not** emulator-verifiable in this environment. This host's own curl
  and Python also failed TLS to the same URL, so the non-200 may be a
  local TLS interception rather than Azahar's stack; a retry on another
  network is untested.
- Not claimed: a package download or install. The live CIA could not be
  re-downloaded from this host (curl and Python both failed TLS locally,
  and Azahar's httpc returned a non-200), so the published bytes rest on
  the manifest hashes the build computed from `dist/`, not on a fetch of
  the served file.

### CTR-082 — Research log vocabulary locked by host tests
- Owner: tooling/observability. Status: **verified-host** (2026-12-04).
  Depends: CTR-080.
- Goal: the logs the owner pastes back from a device run must be
  machine-parsable, so every stable name is a tested contract instead of an
  incidental string.
- Added: `dq_runtime_fault_str()` (`include/dqix3ds/generated_runtime.h`,
  new `src/core/runtime_fault_str.c`) returning exactly `none`, `bus`,
  `dispatch`, `unimplemented`, `return-stack`, `stop` (and `unknown` for a
  value outside the enum), so a captured line can be grepped.
- Added: `tests/test_research_log.c` (5 cases), locking:
  the 11 `dq_diag_code_str` names (unique, lowercase/`_` only, `unknown`
  out of range); the 6 fault names; the report's required top-level keys
  **in their emitted order** (`schema`, `tool`, `version`, `build_id`,
  `test_id`, `workload`, `result`, `frame`, `device`, `audio`,
  `memory`, `events`); `"tool":"dqix3ds"`, `"boot":N` and
  `"shutdown":N` counts; no `smoke` object in a normal build; the
  summary line parsing back with `sscanf`; truncation refusing a 24-byte
  buffer, NULL and a zero capacity; and the four update status names.
- The tests corrected two of my assumptions and now lock the real format:
  the JSON is **compact** (`"key":"value"`, no space), and a timing
  percentile is a bucket's **upper edge** (16.00 ms sample → `p50=16.25ms`),
  so the test compares against `dq_timing_percentile_us()` instead of a
  hard-coded value.
- Evidence: `make -f Makefile.host test` → **193,677 checks, 0 failures**
  (+270); `make -f Makefile.host check` → 193,677 checks, 0 failures,
  Python suite **470 tests OK** (1 skip). `tests/*.c` and `src/core/*.c`
  are wildcarded by `Makefile.host`, so the new files compile without a
  build-file change.
- Not shown: this is format/contract evidence only, not device or hardware
  evidence.

### CTR-079 — Bridge runtime ABI: a real bank links with no shim
- Owner: runtime/tooling. Status: **verified-host** (2026-12-04).
  Depends: CTR-077, CTR-078.
- Implementation: `include/dqix3ds/runtime_abi.h` (the exported contract and
  bridge semantics), `include/dqix3ds/runtime_abi_types.h` (struct layouts with
  ARM32 size asserts, split out so the reference header and ours compile in one
  TU), `src/core/runtime_abi.c` (the **50 symbols** the link was missing: 54
  undefined minus `memcpy` (newlib), `g_cpu` (`game_runtime.c`) and two flag
  updaters `generated_runtime.c` already had), `tools/ctr016/runtime_abi_probe.c`
  (compile-only layout probe), plus 4 tests in `tests/test_generated_runtime.c`.
- Semantics: dispatch routes through the registered bank and records a dispatch
  fault on a miss; the call/return stack is `dq_runtime_call_*`; bus reads and
  writes forward to the real guest bus and record a bus fault instead of
  returning a fabricated value; direct-link slots always take the literal dispatch
  path (the reference's documented `NDS_DIRECT_LINK=0` behaviour) so no slot
  cache is written; cycle helpers are **deterministic one-unit accounting
  counters, not a DS timing model**, and `arm7_refill_cycles`/
  `arm7_cycle_combine` have no model and record
  `DQ_RUNTIME_FAULT_UNIMPLEMENTED`. Compiles to nothing in a `SMOKE_BANK`
  build, so the shim stays the test oracle.
- Defect found and fixed while doing it: `bus_read_u8_slow` returns **`uint8_t`**,
  not `uint32_t`; the first draft had it wrong, and any emitted ARM7/ARM9 caller
  would have read garbage into the flags.
- Evidence: `tools/ctr016/check_bridge_link.sh --bank <ov030 gen>` →
  `bridge_undefined=0 abi_layout=pass` and `bank_link=pass` (with
  `bank_references=10 whole_undefined=__aeabi_uidivmod memcpy memset`); the
  unchanged synthetic section still prints `probe=pass`; `make SMOKE_BANK=<ov030
  gen>` links `dqix3ds.3dsx` with no duplicate or missing definitions (the shim
  still resolves everything). `make -f Makefile.host check` → **193,407 checks,
  0 failures** (+92, the 4 new tests); Python suite **470 tests, OK** (1 skip).
- Limits: the link proves names, types and struct layouts and that nothing is
  undefined — not behaviour. No overlay function was executed, no game boot, no
  hardware; overlay 30 stays `UNPROVEN`.

### CTR-080 — Reset-path MMIO: TIMER0, IE and IF modelled
- Owner: M2 runtime. Status: **verified-host** (2026-12-04).
  Depends: CTR-062.
- Added to `ds_mmio.h`/`ds_mmio.c`: TIMER0 counter (`0x04000100`) and control
  (`0x04000102`) as one 4-byte block, plus **IE** (`0x04000210`) and **IF**
  (`0x04000214`) — regions now **5**, so the reset bus maps **7** regions with
  palette/OAM.
- The model is deliberately partial and documented: no divider/beam/overflow/IRQ
  delivery, so TIMER0's counter reads back its reload instead of advancing and
  its control has no timing effect; IE stores the mask without enabling a
  handler; IF always reads 0 and a write is the hardware's write-1-to-clear
  acknowledge of nothing (counted as `acks`, no fault). Everything else
  (DISPCNT, TIMER1+ at `0x04000104`, IPCSYNC, DMA, sound) still faults.
- Evidence: `scripts/check_m2_reset.sh` → `reset: result=PASS`, `mirrors=1
  io=7`, `access ok=10 fault=0`, **`closure ok=15 fault=0`**,
  `closure_first_unmapped=none`, `io ime=0 timer_control=0x00C1
  ie=0x00000008 acks=1`; with `--arm9` the entry word still decodes
  (`0xE3A0C301` → `mov ip, #0x04000000 ok`). `tests/test_ds_mmio.c` now has
  7 cases (reset values, IME bit, VCOUNT, TIMER0 store/lane/unaligned, IE/IF
  storage-vs-acknowledge, 10 unmapped offsets, duplicate attach);
  `tests/test_game_runtime.c` expectations updated (7 regions; `0x04000104` is
  the still-unmapped next timer). `make -f Makefile.host check` → 193,407
  checks, 0 failures; 470 tests OK (1 skip).
- Open: interrupt/IPC *device* semantics (FIFO pairs, IRQ ordering, timer
  divider/overflow, VBlank edges) remain queued per `docs/re/HLE_CONTRACTS.md`;
  these registers are storage/acknowledge points, not a working interrupt
  controller, and the closure list is representative accesses quoted from
  disassembly, not an execution trace.

### CTR-081 — Overlay compression confirmed; DS-Protect step found
- Owner: RE. Status: **verified-host** (2026-12-04). Depends: CTR-070.
- CTR-070/CTR-038's figures describe dsd's **decompressed outputs** (35/35
  equal `ram_size`, 2,153,664 B; no LZ header in an extracted file). The ROM's
  **stored** extents are compressed: `stored_size < ram_size` for **35/35**,
  `compressed: true` for 35/35, sum **1,309,608 B vs 2,153,664 B (60.8%)**, e.g.
  ov030 `ram_size` 0x1220 vs 3,300 stored B. The ARM9 is compressed too
  (`arm9/arm9.yaml` `compressed: true`; stored 638,196 B → 994,912 B).
- dsd v0.12.1 on the owner's dump logs **35 × "Decompressing arm9 overlay
  N/34"** plus **1 × "Decrypting DS Protect in arm9 overlay 29"**, and its
  decompressed `ov030.bin` is byte-identical to the existing extracted file
  (SHA-1 `73c46cc…`, also matching `extract-usa12`).
- Finding: overlay 29 is protected but neither the table flags nor `signed:`
  reveal it — only dsd's log does. Overlay 30's stored bytes coincidentally
  match the decompressed output's first 16 bytes and diverge at byte 17, and are
  not an LZ10/LZ11 header, so the stored encoding must be derived from dsd's
  behaviour, not assumed from the first word.
- Consequence: M2-104's required step list gains DS-Protect decryption, and its
  acceptance gains the stored-extent check above. Queue updated.

### CTR-078 — Agent dispatch queue
- Owner: coordinator. Status: **verified-host** only in the sense that its
  cited scripts and tests exist; this is a planning record, not evidence
  (2026-12-04). Depends: CTR-077.
- Goal: keep the fleet working without the owner naming each task.
- Implementation: `AGENT_QUEUE.md` is the tracked backlog the coordinator
  reads at the start of every `orchestrate` turn: it picks the lowest open
  `M2-###`, spawns one subagent per task with that brief, verifies the
  evidence, writes the record and updates the queue status.
- Tasks queued: M2-101 bridge runtime symbols (the 54 helpers CTR-077
  found, the blocker for linking a real bank); M2-102 bank registration
  API; M2-103 overlay class model; M2-104 overlay table parse and LZ
  decompression; M2-105 cross-image closure; M2-106 reset-path MMIO
  devices; M2-107 save-state serialization; M2-108 interpreter fallback
  design; M2-109 first-town differential harness; M2-110 promote
  `referenced` tails (**coordinator only**, because it rewrites CTR-067's
  figures).
- Rules the queue repeats: subagents never edit records or docs; host or
  compile evidence only; synthetic fixtures only, never game bytes; never
  weaken a gate to force a pass; two tasks that share a file never run in
  the same dispatch (M2-101 then M2-102 both touch
  `generated_runtime.c`).
- Non-dispatchable (owner/hardware): OA-004 console sessions, the
  whole-game differential gate, the first overlay code-entry trace, OA-003
  CI and Old/2DS hardware.
- Evidence: the queue's cited paths were checked against the tree —
  `tests/test_generated_runtime.c`, `tools/ctr016/check_bridge_link.sh`,
  `tools/ctr016/reach_closure.py`, `src/core/ds_mmio.c`,
  `tools/m2/reset_probe.c`, `src/m2/smoke_bank.c` and
  `include/dqix3ds/generated_runtime.h` all exist. The scout's proposed
  `scripts/check_m2_bridge_link.sh` does not exist, so M2-101 extends the
  existing `tools/ctr016/check_bridge_link.sh` with a `--bank` mode
  instead of adding a second script.
- Open: the queue is a plan; no task in it has run yet, and no figure here
  is new evidence.

### CTR-077 — Multi-image replay, overlay 31 compiled, ARM9 referenced-tail measurement
- Owner: runtime/tooling. Status: **verified-host** for all three
  (2026-12-04); overlay 30 is still `UNPROVEN`. Depends: CTR-076.
- Multi-image replay: `tools/m2/replay.cpp` gained a repeatable
  `--load ADDR:PATH` (validated: 4-aligned non-empty image, 4-aligned
  address, inside the 4 MiB window, no overlap with the primary image or
  another load; refused with `--fixture`); the overlay check forwards and
  pre-validates it before compiling, and its docs state that loading an
  image is not a claim about which overlay the game maps. Effect on
  overlay 30 with ARM9 loaded at `0x02000000` and fallback:
  `cases=22 functions=11 full=0 partial=11 executed=8 faultparity=1
  skipped=13 failed=0 mismatched=0 result=UNPROVEN fallback_cases=21
  fallback_steps=4078 fallback_functions=2020 fallback_resumes=8
  fallback_limit=1 mode=mixed` — 8 cases now execute through the
  interpreter→bridge handoff instead of being skipped. Still unresolved:
  `0x0218B5A0` (a class-4 base shared by overlays 15–21) has no loaded
  bytes, and no candidate was guessed. 5 host tests.
- Overlay 31 compiled (host/compile evidence): emit wrote
  `arm9_block.c` 89,102,576 B, dispatch 4,312,927 B, header 128,000 B
  (`Total functions: 1962`) in 1.56 s; the dispatch holds **74,355 rows**
  for 1,962 functions, of which **12,412 thumb rows**, and
  `g_dispatch_arm9_block_len = 74355u` (re-measured here: 74,355 /
  12,412). Compile with the smoke flags (clang 23.1.4, `-O2`, `-w`):
  dispatch exit 0 in 0.889 s (2,628,837 B); body exit 0 in 3 m 50 s
  (45,196,564 B), no error output, no generated file patched.
  **Bridge gap found at link:** the bank needs **54 runtime symbols**
  (`runtime_dispatch_with_exchange`, `runtime_dispatch`,
  `runtime_link_branch/call/fallthrough`, `runtime_call_push/cancel/
  should_return`, `runtime_{code,mem,mul}_cycles*`, `runtime_slice_yield`,
  the `g_busf_*`/`g_memt_*`/`g_cp15_*`/`g_nds_*` timing globals,
  `arm7/arm9_refill_cycles`, `bus_read/write_*_slow`) that only
  `src/m2/smoke_bank.c` supplies; adding `ds_mmio.c`/`ds_vram.c` resolves
  4. With the smoke shim the link succeeds (25,071,616 B) and prints
  `rows=74355 thumb_rows=12412`. So a real overlay bank cannot link into
  the application yet: those helpers are a test harness, not the bridge.
- ARM9 under `--referenced-tails` (measured, nothing changed):
  `extents=6178 tails=2482 escapes=0 indirect=3503 contradictions=0
  assumed_data=0` (skipped 1) vs `last` `tails=2480 assumed_data=5`.
  The diff is 2,474 identical, 6 widened, 2 new tails; **no tail narrows**,
  total extra declared data is **128 bytes across 8 functions**
  (`0x02007028`, `0x02007A10`, `0x020085CC`, `0x0200DAD4`, `0x020A212C`,
  `0x020C0328`, `0x020C089C`, `0x020C7A74`); every added range was
  disassembled and is constants (SHA-1 IV, `2AAAAAAB`, math constants), so
  the real gain is `assumed_data` 5→0. `--validate-known` is 20 recorded
  / 20 matched / 0 differences in **both** modes; the 27-function wide
  bank and the reset manifest intersect the affected set in zero functions,
  so their recorded reasons stay correct. Recommendation: keep `last` as
  the default and promote `referenced` only with a CTR-067 re-measure
  (it moves the recorded tails 2,480→2,482 and assumed_data 5→0).
- Evidence: `make -f Makefile.host check` 193,315 checks, 0 failures;
  Python suite **470 tests, OK** (1 skip); ARM9 default replay
  `cases=64 functions=27 full=23 partial=4 skipped=8 failed=0
  result=PASS` unchanged; boundary and wide gates PASS.
- Open: overlay 30 has no fully bridge-compared function and needs the
  runtime class/mapping for `0x0218B5A0`; the **54 bridge runtime symbols**
  are the real blocker for linking a bank into the application; promoting
  `referenced` needs a CTR-067 re-measure; no game boot, no target
  execution, no hardware.

### CTR-076 — Overlay data-in-code tails, and the fallback resume path
exercised
- Owner: runtime/tooling. Status: **verified-host** for both (2026-12-04);
  overlay 30's real replay is still `UNPROVEN`. Depends: CTR-075.
- Overlay tails (overlay 31 now banks): two separate bugs made data look
  like code. (1) `audit_extents.py`'s "last control transfer" was a pool
  word: overlay 31's SHA-1 constants (`5a827999 6ed9eba1 8f1bbcdc
  ca62c1d6`) decode as `bpl`/`vfnmsvs`/`svchi`/`bgt`, so the real
  `pop {…,pc}` at `0x0220b88c` never owned the tail and
  `0x0220b890` had to be escapes. (2) Even with a declared tail, the
  generator's escape scan read each function's full size, so it demanded
  escapes for tail words. Fixes: a `tail_mode="last"|"referenced"`
  option (default `"last"`, so the ARM9/CTR-067 figures are untouched —
  re-measured `extents=6178 skipped=1 tails=2480 escapes=0 indirect=3503
  contradictions=0 assumed_data=5`), a `referenced` mode that takes the
  earliest terminator after which every word is a PC-relative load target,
  and a generator escape scan that stops at the declared `code_size`.
  `collect_overlay_symbols.py` now derives overlay tails from the image
  and writes `unsupported` rows with the rendered reason (repeating the
  mapped C name/size). Evidence: ov031 `selected 1962 functions
  (arm=1804 thumb=158)`, `tails 1358 data-in-code literal pool(s)
  excluded`, generator `1962 functions`; batch **30 of 34 overlays /
  7,709 functions**, refusals only 7/18/22/32 (codeless). CTR-016
  boundary gate PASS and wide gate PASS (`--expected-functions 27`)
  after the change.
- Fallback resume (now exercised on a self-fixture): `tools/m2/replay.cpp`
  gained a default-off `--fixture resume|mismatch|gaveup` (a hand-written
  three-function bank plus a 0x30-byte image built in the driver, no game
  bytes) and `fallback_resumes=` in the summary; every fixture summary
  is stamped `fixture=<name>` so it cannot be quoted as evidence.
  `scripts/check_m2_fallback.sh` passes: `pure=PASS mixed=PASS-WITH-FALLBACK
  resumes=2 mismatch=FAIL gaveup=limit`, with the interpreter handing
  back to the bridge at `0x02000008`. Three real bugs in the never-run
  path were found and fixed: `dq_runtime_reset` re-initialised the CPU
  before the copied-back state, a bridge stop after a resume overwrote
  the bridge's final state with stale interpreter state, and the fixture
  image was cached across fixture changes. Pure runs are byte-identical
  (ARM9 `cases=64 functions=27 full=23 partial=4 skipped=8 failed=0
  result=PASS`; ov030 pure `result=UNPROVEN`). Real overlay 30 with
  fallback still resumes **0** times (`fallback_resumes=0`,
  `fallback_limit=1`), so it stays `UNPROVEN`.
- Evidence: `make -f Makefile.host check` 193,315 checks, 0 failures;
  Python suite **465 tests, OK** (1 skip: a no-C-compiler fallback
  test); ARM9 gates and audit figures as above.
- Open: overlay 30 is still not proven (its fixtures' computed targets
  are not valid code, so the fallback never resumes on real data); the
  ARM9 stays on `tail_mode="last"` because promoting `"referenced"`
  would change the recorded CTR-067 figures and needs a re-measure; the
  89 MB ov031 bank is emitted but not compiled or replayed; no game
  boot, no target execution, no hardware.

### CTR-075 — Thumb banking, symbol-name mapping, fallback replay, boot roots
- Owner: runtime/tooling. Status: **verified-host** for the tooling
  (2026-12-04); overlay 30 still replays `UNPROVEN`. Depends: CTR-074.
- Thumb rows: `collect_overlay_symbols.py` now selects thumb rows with their
  real `mode` (mode-aware alignment) instead of refusing them, and
  `gen_wide_bank.py` renders each entry point's mode. Verified through the
  real emitter: a thumb-only diagnostic bank emits `functions=158 (arm=0
  thumb=158)`, dispatch rows `{0x0221C49Cu, 1u, ...}` (thumb bit set) and
  158 `mode = "thumb"` config rows. Overlay 31 now collects 1,962 functions
  (`arm=1804 thumb=158`) but the generator still refuses it for undeclared
  in-body branches (`func_ov031_0220b218 0x0220b890 -> 0x002a9efc`,
  `-> 0x03abbffc`, `func_ov031_0221aae4 0x0221ac64 -> 0x00cc5718`) — those
  words are SHA-1 constants inside the extent, so this needs the overlay
  equivalent of the ARM9 data-in-code tail model, not thumb work.
- Symbol names: non-C names are mapped deterministically
  (`__sinit_Ov33BackgroundLoader.cpp` → `__sinit_Ov33BackgroundLoader_cpp`)
  with `original_name` kept in the manifest and a note in the config; two
  different originals mapping onto one C name are refused. Overlay 33 now
  banks 5 functions.
- Batch re-run: **29 of 34 overlays bank 5,747 functions** (was 28 /
  5,742); with ov000 that is 6,573 across overlays 0–34. Refusals: 7, 18,
  22 and 32 select no rows (codeless), and 31 is the embedded-data case.
- Fallback replay: `tools/m2/replay.cpp` gained a default-off
  `--fallback none|interpreter` with step (2,000) and segment (32) budgets.
  On a dispatch miss it hands off to the reference interpreter over the
  same guest bytes and resumes at the next banked PC; pure runs are
  unchanged byte-for-byte, mixed runs append `fallback_cases`,
  `fallback_steps`, `fallback_functions`, `fallback_segments`,
  `fallback_limit`, `fallback_step_limit` and `mode=mixed`, and
  `PASS-WITH-FALLBACK` requires a fully bridge-compared function. ov030:
  `cases=22 functions=11 full=0 partial=11 skipped=21 failed=0
  mismatched=0 result=UNPROVEN fallback_cases=21 fallback_steps=42000
  fallback_functions=6003 fallback_segments=21 fallback_limit=1
  mode=mixed` — the fallback ran but never resumed into the bank, because
  the fixtures' computed targets are not valid code, so the resume path is
  implemented but unexercised. A mismatch under fallback still FAILs.
- Boot roots: `tools/dqixboot.py` gained `--roots` with the same parsing
  and validation as `reach_closure.py`. On the real ITCM with the six
  recorded roots, entry `0x01FF8000` reaches **9 functions / 94
  instructions** and entry `0x01FF85B8` reaches **8 / 70**; `reach_closure`
  with `--no-constructors` reports the same figures both ways, and the
  no-roots default is unchanged. 5 tests (`test_boot.py` 27).
- Evidence: `make -f Makefile.host check` 193,315 checks, 0 failures;
  Python suite **458 tests, OK**; ARM9 replay `cases=64 functions=27
  full=23 partial=4 skipped=8 failed=0 result=PASS` unchanged.
- Open: overlay 31's embedded-data model is **closed by CTR-076** (30 of
  34 overlays bank, 7,709 functions) and the fallback resume path there is
  now exercised on a self-fixture (still 0 resumes on real overlay 30);
  only overlay 30 has been replayed (and it is `UNPROVEN`); the first
  overlay code entry still needs a runtime trace; no game boot and no
  hardware.

### CTR-074 — Overlay banks 1–34, and the overlay the boot path first enters
- Owner: runtime/RE. Status: **verified-host** for the manifests, the emitted
  bank configs and the overlay-30 analysis (2026-12-04); no overlay
  translation unit has been compiled, replayed or run. Depends: CTR-073,
  CTR-038.
- Goal: bank the remaining 34 overlays and start on the one the boot path
  enters first.
- Batch (collector + generator, aggregate re-run by the coordinator; see
  CTR-075 for the later thumb and name-mapping changes): 28 of
  the 34 overlays banked **5,742 functions**; with ov000's 826 that was
  **6,568 across overlays 0–34**. Counts: 1=515, 2=213, 3=510, 4=532,
  5=89, 6=132, 8=63, 9=43, 10=3, 11=186, 12=71, 13=40, 14=69, 15=103,
  16=85, 17=1,194, 19=5, 20=18, 21=5, 23=827, 24=573, 25=304, 26=24,
  27=87, 28=34, 29=1, 30=11, 34=5 (ov001, ov017 and ov034 were also
  re-run individually and match).
- Refusals, recorded rather than worked around: overlays 7, 18, 22 and 32
  select no row (`no arm functions selected`; each is a 32-byte or
  `.bss`-only image), so they are codeless, not failures. Overlay 31 was
  first refused for thumb rows and overlay 33 for a non-C symbol name; both
  causes are **superseded by CTR-075**: thumb is now selected with its
  mode, the name is mapped, and ov033 banks 5 functions. ov031's remaining
  refusal (embedded data decoded as branches: SHA-1 constants inside the
  extent) is **closed by CTR-076**, so 30 of 34 overlays now bank
  7,709 functions and only the four codeless overlays stay refused.
- Entry contract: `--entry` must name a manifest function start. Overlay 29's
  only ARM function is `0x021D90EC`, not its `ram_address`, so it banks 1
  function only when that address is passed.
- **Loader lookup, decompiled (settles the id question):**
  `func_020a1940` (`0x020A1940`, `0x100` B, `arm-none-eabi-objdump`)
  takes an **overlay-table index** — it bounds it `< 0x23` (35), reads the
  class table at `0x020E8F20` (8-byte entries: `ldr r0,[r4,r6,lsl #3]`),
  keeps one loaded id per class at `0x01FFD364` (6 slots of 6 bytes), and
  indexes 44-byte metadata records at `0x01FFD394` (`mul r7,r6,#0x2C`),
  then calls `LoadCompressedOverlay` (`0x020CD27C`) and
  `DecompressAndStaticInitializeOverlay` (`0x020CD3A0`), finally storing
  the loaded id in its class slot (`strb r6,[r5,r1]`). The class table maps
  ids 22–30 all to slot 3, and the ROM overlay table's entry 29 is
  `{id 0x1D, ram 0x021D8A40, size 0x1EA0 (7840), bss 0x20, sinit
  0x021DA8B4, sinit_end 0x021DA8CC, file_id 0x1D}`, so `file_id ==
  overlay_id` for every entry. The literal `0x1D` in `main`
  (`0x02000CD4` → `0x020014FC`) is therefore **overlay 29**, and the first
  loader request on this path is **29**.
- **Withdrawn: "the boot path first enters overlay 30".** That rested on
  address containment only: `0x021D8E1C` lies in
  `func_ov030_021D8A40`'s symbol range (`0x021D8A40`+`0x810`), but it is
  `cmp sl,r9` / `bcc 0x021D8E10` inside that function's loop, not an entry
  (objdump at offset `0x3DC`), and ov029's bytes there are `.rodata`
  (`3b521519…`). So the call at `0x02000CE8` targets no function entry in
  either overlay, and because ids 22–30 share class-3 memory, containment
  never identifies which overlay is loaded.
- Start on overlay 30 (`0x021D8A40`, 4,640 B, SHA-1 `73c46cce…`) — bank
  and replay: collector `selected 11 functions, 4636 bytes`, generator
  `11 functions`; audit `extents=11 tails=2 escapes=0 indirect=0
  contradictions=0 assumed_data=0` (`--skip-overlaps`); closure from the
  entry with `--no-constructors` (an overlay has no ARM9 constructor table):
  `10 functions, 1126 instructions, max depth 1, function pointers 16`.
  Replay: `tools/m2/replay.cpp` was generalised (`--load-address`,
  `--expected-functions`, `--overlay`; ARM9 defaults unchanged — the
  default run still reports `cases=64 functions=27 full=23 partial=4
  executed=37 faultparity=19 skipped=8 failed=0 result=PASS`), with
  `scripts/check_m2_overlay_replay.sh` and 3 tests. Two flaws in the old
  runner were fixed: the negative control now perturbs the entry
  instruction (a register perturbation was vacuous — all 11 entries
  "passed" it), and `result=PASS` now needs at least one fully compared
  function (`UNPROVEN` otherwise). ov030's result:
  `cases=22 functions=11 full=0 partial=11 executed=0 faultparity=1
  skipped=21 failed=0 mismatched=0 result=UNPROVEN` (exit 2), with the
  skips naming out-of-bank targets (`0x02012DB0` into ARM9, `0x0218B5A0`
  another overlay's load base). So **overlay 30 is compiled and replayed
  but not proven**: its first transfer leaves the 11-function bank, and
  `0x02012DB0` is outside the 27-function ARM9 bank too. A proof needs an
  interpreter fallback (or a much wider ARM9 bank) beside the overlay.
- Open: course of the first overlay **code** entry is still unsettled
  statically (the call is not a function start; a runtime trace at
  `0x02000CD8`/`0x02000CE8` or the class-3 memory image is needed);
  overlay banks are compiled configs, not proven code; the thumb (ov031)
  and symbol-name (ov033) gaps remain; and each overlay's own `.init`
  array (`sinit_start`/`sinit_end`) still has to be modelled.

### CTR-073 — M2 checks pick the pinned bank, and overlays are extractable for banking
- Owner: runtime. Status: **verified-host** (2026-12-04). Depends: CTR-016,
  CTR-067.
- Goal: stop a check silently running against whichever `/tmp` bank is
  newest, and confirm what the first-town boot path needs from overlays.
- Fix: `scripts/check_m2_smoke.sh` now defaults to the newest
  `/tmp/ctr016-exact.*/gen` whose header lists its recorded entry
  (`0x0208D9E8`) and refuses an explicit `--bank` that lacks it;
  `scripts/check_m2_replay.sh` now defaults to the newest bank whose header
  says `Total functions: 27` and refuses any other bank before compiling.
  The old default took the newest directory, which was the ITCM bank, and
  the smoke twin then reported `state=fault-dispatch` (`misses=1 fault=2`
  at `0x0208D9E8`) instead of `returned` — a wrong-bank failure that
  looked like a regression.
- Evidence: `check_m2_smoke.sh` (no `--bank`) `bank: /tmp/ctr016-exact.89bQ9Q/gen`,
  `state=returned ... result=PASS`; `check_m2_replay.sh --arm9 <USA image>`
  (no `--bank`) `cases=64 functions=27 full=23 partial=4 executed=37
  faultparity=19 skipped=8 failed=0 mismatched=0 result=PASS`; a mismatched
  explicit bank exits 2 with the boundary/wide refusal message before any
  compile. 3 tests in `tools/tests/test_m2_bank_select.py`.
- Overlays: the 35 binaries are already extracted and decompressed
  (2,153,664 B, 35/35 lengths equal `ram_size`); see CTR-038's corrected
  paragraph. `tools/ctr016/collect_overlay_symbols.py` adds the missing
  per-overlay seed manifest, reusing the ARM9 row parser read-only: rows
  wholly past the file are skipped and counted (an overlay's symbols run
  into `.bss`, which `ram_size` excludes), a row that starts inside and
  ends past it is refused, and thumb rows, overlapping extents, an empty
  selection, a misaligned load/size and a `references/` output are
  refused. 10 tests in `tools/tests/test_collect_overlay_symbols.py`.
- Proof on overlay 0 (`0x021536E0`, 199,488 B, SHA-1 `50de4007…`):
  `selected 826 functions, 193804 bytes, 0x021536E0-0x021838A4, skipped
  0`, and `gen_wide_bank.py --entry 0x021536e0` writes `826 functions`.
  The emitted translation units were compiled by the sub-agent against the
  bridge headers (exit 0); this record does not re-run that compile, so
  the compile is host evidence at one remove. Overlays 1–34 and the boot
  path's first overlay are in CTR-074.
- Open: this is tooling evidence, not game boot; no overlay function has
  been replayed or compared, the remaining 34 overlays are unbanked, and
  the boot path (loader, DMA/VRAM, interrupts) remains unimplemented.

### CTR-072 — M2 bridge staged acceptance, step 1 (ABI compile/link)
- Owner: runtime. Status: **verified-host** for the synthetic bank, its
  link against the bridge shim and the guest-window scan (2026-12-04); the
  real emitted table is not covered yet. Depends: CTR-016, CTR-044.
- Goal: `docs/architecture/M2_RUNTIME.md` §3 step 1 — a host test compiles
  a synthetic generated bank against the bridge shim, resolves every
  required symbol, and shows no host pointer in a guest-visible table.
- Implementation: `tools/ctr016/synthetic_bank.c` is a hand-written
  generated-shape bank (no game bytes): two bodies through the bridge's
  condition/shift/dispatch/call/coproc entry points and `g_cpu`, a
  `dq_generated_bank` lookup over guest addresses `0x02000000` and
  `0x02000010`, four exposed host addresses, and a
  `DQ_INJECT_UNRESOLVED` negative control. `tools/ctr016/bridge_probe.c`
  runs the bank through `dq_game_runtime_*` (PC `0x02000010`, `r0=1`,
  `r1=4`, two dispatches and exchanges, drained return stack, `fault=0`)
  and scans all 2,097,152 words of the 4 MiB guest window and its mirror
  for host code/object addresses. `tools/ctr016/check_bridge_link.sh`
  compiles bridge + bank for ARMv6K/VFPv2 hard-float, partially links
  them, fails unless every bank reference is bridge-defined, and allows
  only newlib intrinsics (`__aeabi_uidivmod`, `memcpy`, `memset`) in the
  whole link. 3 tests in `tools/tests/test_bridge_link.py`.
- Evidence: `check_bridge_link.sh` exit 0
  `abi=pass bank_references=10 whole_undefined=__aeabi_uidivmod memcpy
  memset`, `host_addresses=4 scanned_words=2097152 hits=0 unreadable=0
  scan=pass probe=pass`; `--inject-unresolved` exits 1 naming
  `dq_never_defined` (the negative control fails as designed);
  `make -f Makefile.host test` 193,315 checks, 0 failures and
  `make -f Makefile.host check` exit 0.
- Open: the probe covers the synthetic table only — the real emitted
  `g_dispatch_arm9_block` still needs the clean-tree
  `check_exact_size_boundary.sh` build; the newlib allowlist is
  documented, not bridge-owned. Host/compile evidence only: no game boot,
  no real generated code, no hardware.

### CTR-071 — In-app update path (makes the OA-004 loop one click)
- Owner: coordinator. Status: **verified-host** for the manifest/SHA-256
  logic and the build wiring; the network fetch is
  **implemented-unverified** (2026-12-04). Depends: CTR-053, CTR-056.
- Goal: stop hand-copying every build during the OA-004 loop: the app
  checks a published manifest and, on request, fetches the new package
  itself.
- Implementation: `include/dqix3ds/sha256.h` + `src/core/sha256.c`
  (independent SHA-256, kept separate from the SHA-1 provenance
  fingerprint); `include/dqix3ds/update.h` + `src/core/update_manifest.c`
  (strict manifest parser for `version`, `build_id`, `files[]` of
  `name`/`sha256`/`size`/`url`: unknown or duplicate keys, wrong types,
  missing fields, escapes, trailing text, empty `files`, non-hex or
  63-character digests and zero or >4 MiB sizes are refused; plus version
  ordering, SHA-256 verification, a same-host URL allowlist and file
  lookup), all libctru-free; `include/dqix3ds/ctr/update.h` +
  `src/ctr/update.c` (httpc fetch of `/update.json` from the fixed
  install-site host, 4 s watchdog, size caps, streams to SD in 16 KiB
  chunks while hashing, requires the manifest size and SHA-256, deletes
  the partial file on failure, and never installs or replaces the running
  binary — destinations are `/3ds/dqix3ds-new.3dsx`/`.cia` only).
  `src/ctr/main.c` runs the check after the report is written and after
  every timing measurement, so frame timing and report fields are
  untouched; holding SELECT on the summary screen downloads, verifies and
  prints the relaunch/install instruction. `scripts/make_update_manifest.py`
  writes `update.json` (version from `version.h`, the Makefile's build id,
  and the packages' sha256/size), and `scripts/build_cia.sh` writes it
  after the existing two-build `cmp` gate and copies it to
  `site/public/update.json`.
- Evidence: `make -f Makefile.host test` 193,315 checks, 0 failures
  (was 193,244; +71); `make -f Makefile.host check` exit 0 with the
  Python suite at 430 tests, 0 failures; 12 host tests in
  `tests/test_update.c` (registered in `tests/test_main.c`): SHA-256 NIST
  vectors (empty, `abc`, 56-byte, 1,000,000×`a`, split updates), valid /
  missing-field / wrong-type / bad-digest / unknown-and-trailing /
  >4 MiB manifests, comparison, status names, verification, URL
  allowlist and file lookup. `scripts/build_cia.sh` was syntax-checked
  only.
- Open: no network path has ever run (no fetch, download or SHA-256
  match over the network or on a console), so `src/ctr/update.c` and its
  `main.c` wiring are `implemented-unverified`; installing the downloaded
  package is still the owner's action; `site/public/update.json` does not
  exist until the next packaging run, so the app honestly prints
  `update  unavailable (...)`; the installed libctru is the image copy,
  not the pinned commit (CTR-025).

### CTR-063 — Bookshelf (`hondana`) container decode
- Owner: RE. Status: **verified-host** (2026-12-04). Depends: CTR-038.
- Goal: settle what the `data/scenario/htana<L>.gp2` shelf files are.
- Answer: a shelf file is an ordinary `Script` container, not a third
  format. `tools/dqixshelf.py` parses it through `tools/dqixscript.py`:
  two metadata instructions (`0x64`, `0x65`) and one `0x66` record per
  shelf entry (four ints — map id, bookcase, book type, recipe book — three
  text strings and, for recipe books, recipe ids).
- Evidence: 7 archives (C, D, H, M, R, S, X; FAT 7003–7009), 35 entries,
  312,656 B, every entry LZ10, extracted locally into ignored
  `build/tmp/htana/`. 163 entries per language (C 21, D 16, H 10, M 51,
  R 43, S 4, X 18): 525 plain + 290 recipe books, 815 records over the 35
  files. Invariants 100%: book type 0 ⇔ no recipe book and no recipe ids
  (525/525), type 1 ⇔ both (290/290); every `(map, bookcase)` pair is
  unique inside a letter; recipe ids span 1..470. The five language files
  of every letter have identical instructions, records, signatures and
  ints (parallel in all 7) and differ only in text bytes.
- Host: 9 tests in `tools/tests/test_shelf.py` (synthetic containers);
  the Python suite is 308 tests. Record: `docs/re/MESSAGE_SHELF.md`.
- Open: text encoding, the 1,090 empty text slots, the bookcase meaning
  and the letter→map mapping.

### CTR-065 — M2 memory workload probe
- Owner: runtime. Status: **verified-host** for the probe's counts and
  models; a game workload is still unmeasured (2026-12-04). Depends:
  CTR-041, CTR-044.
- Goal: replace estimates with measured M2 workload numbers.
- Implementation: `tools/m2/budget_probe.c` drives the real host runtime
  (`dq_game_runtime`/bus/io/vram/cpu) through labelled phases and prints
  `key=value` lines; `scripts/check_m2_budget.sh` runs it twice, requires
  byte-identical output, exactly one deliberate bounds fault and both
  model high-water marks inside their caps, and labels every model line.
- Evidence (host, two runs identical, digest `0xA1157F2A`): guest 4,096 B
  written (one word per 4 KiB page), 1,026 reads, high-water 4,194,304
  (the declared window); MMIO 6 B, 2 reads, 2 writes; VRAM 2,048 B, 256
  palette + 256 OAM word writes; one deliberate bounds fault at
  `0x03000000`; asset model 19,922,944 B of a 25,165,824 cap (6 host
  heap chunks); arena model 6,291,456 B of an 8,388,608 cap (4 chunks);
  totals 6,150 B, 1,285 reads, 1,538 writes; host binary 536,064 B with
  `.data` virtual 4,272,240 B (a link fact, not a 3DS measurement).
- Host: the Python suite is 325 tests and `make -f Makefile.host check`
  193,244 checks, 0 failures.
- Open: GPU-visible/linear staging (no PICA path exists yet), audio
  growth, the real game workload's arena/asset high-water and the
  Old/2DS region. Numbers are in `docs/architecture/MEMORY_BUDGET.md`.

### CTR-064 — Scripted differential harness
- Owner: runtime. Status: **verified-host** for the harness paths; the M2
  gate comparison is not met (2026-12-04). Depends: CTR-043, CTR-045.
- Goal: the scripted differential evidence the M2 gate names, beside the
  per-function replay.
- Implementation: `tools/m2/diff_script.py` validates a `.dqs` script
  (directives, 32-bit values, 4 MiB window, alignment, non-empty steps)
  and prints a stable SHA-256; `tools/m2/diff.cpp` runs every step twice
  (through `src/core/generated_runtime.c` and the reference interpreter)
  and compares R0-R15, CPSR, a 4 MiB memory hash and completion,
  folding every compared value into one FNV-1a digest. A dispatch miss is
  always a FAIL; a skip never counts as a comparison.
- Evidence (re-run 2026-12-04 on the real USA image, `c7bd3a50…`, after
  OA-017): `agreement.dqs` `steps=2 faultparity=2 mismatched=0
  result=PASS digest=0x82039C75`; `basic.dqs` `steps=2 executed=1
  faultparity=1 mismatched=0 result=PASS digest=0x8E102E63`. The earlier
  `basic.dqs` `result=FAIL digest=0xC07728C7` was the byte mismatch
  against the stored region (`62bf5719…`) and is **not reproduced**. The
  digests are image-dependent. The self-check detects a perturbed
  reference on every run; missing ARM9, missing bank and malformed
  scripts exit with their documented skip/failure lines.
- Host: 17 tests in `tools/tests/test_diff_script.py`; the Python suite
  is 325 tests, 0 failures; `make -f Makefile.host check`: 193,244
  checks, 0 failures.
- Open: the M2 gate needs whole-game differential evidence, not two
  scripted PASSes, and CTR-050's closure still lacks the constructor-table
  walk; the `skipped` outcome (guest leaving the bank) is not reached by
  these two scripts; the switch selectors stay covered by
  `tools/m2/replay.cpp`. Record: `docs/architecture/M2_DIFF.md`.

### CTR-066 — Entry-reachable closure derivation
- Owner: RE. Status: **verified-host** for the derivation (2026-12-04).
  Depends: CTR-046.
- Goal: the set of functions the reset path can reach, so coverage can be
  counted instead of guessed.
- Implementation: `tools/ctr016/reach_closure.py` reuses
  `tools/dqixboot.py`'s decoder (`decode`/`scan_body`/`in_image`)
  read-only, follows direct `B`/`BL` targets and register-indirect
  transfers resolved through in-image PC-relative literals (the crt0's
  `ldr r1, [pc, #0x30]` -> pool `0x0200094C` -> `0x02000C9C` case),
  bounds the depth (default 12), clamps extents at the next discovered
  start, and writes its JSON outside the repository (refused inside it).
  It also follows the initializer table at `0x020EEB18` by default
  (CTR-069's extension; the table's targets are roots and a body is
  clamped at the next table target), and `--no-constructors` reproduces
  the direct-branch set.
- Evidence: byte-identical to `dqixboot.explore(...,
  follow_literals=True)` at depths 3, 6 and 12 on the local extract
  (32 functions, 718 instructions, max depth 3, 0 indirect); 43 host
  tests in `tools/tests/test_reach_closure.py`.
- Finding: `docs/re/ARM9_ENTRY.md` §2's table **does not reproduce on
  the stored region**; on the decompressed image its rows reproduce
  (321 / 8,087, 493 / 11,895, 351 / 8,420, 586 / 12,896). The local
  `build/tmp/arm9/arm9.bin` is the ROM's stored ARM9 region (638,196 B,
  `62bf5719…`) and decodes as ARM code only in its first `0x4000`
  bytes; it ends at `0x0209BCF4`, while the recorded table belongs to
  the full decompressed image (994,912 B, ending `0x020F2E60`). 52 branch
  targets lie
  past this extract's end and are recorded as outside, not followed.
- Open: the ITCM copy is a separate program (CTR-069b), not walked as
  ARM9 code; static bounded
  reachability is not execution and an unreached function is not dead.

### CTR-067 — Data-in-code and escape audit
- Owner: runtime. Status: **verified-host** for the decoder
  (2026-12-04). Depends: CTR-016, CTR-050.
- Goal: make the seed manifest's exclusions auditable instead of
  hand-recorded, before the bank grows.
- Implementation: `tools/ctr016/audit_extents.py` finds each extent's
  final control transfer, collects the in-extent words loaded by
  `ldr rX, [pc, #imm]` or `add rD, pc, #imm` (the `adr` form, PC bias 8)
  after it, and records the tail as `[min target, max target + 4 - 1]` with
  the inclusive last byte; it refuses as a
  contradiction a range that a `B`/`BL` targets inside, and renders the
  reason through `gen_wide_bank.TAIL_RE`. Escapes record only a `B`
  leaving the extent that is not inside another supplied extent;
  `BL`/`BLX` are calls and register-indirect transfers are counted,
  never resolved. Words after an extent's last transfer that no PC-relative
  load reaches are counted as `assumed_data` (assumed data, not proven
  code).
- Evidence: `--arm9 build/tmp/arm9/arm9.bin` (the stored region) in the
  window `0x02000800:0x02004000`: `extents=48 tails=21 escapes=0
  indirect=91 contradictions=0 assumed_data=0` (91 is the stored region's
  figure; the real image gives 90), and it re-derives both reset-bank
  exclusions in that window from the image, including
  `func_02000ab0`'s 12-target pool `0x02000B68-0x02000B97`. The
  20-extent hand table is **window-dependent**: it reproduces (`recorded=20
  matched=20 differences=0`) only inside the window it was measured in,
  `0x0208C000-0x0208E800` (its rows are `0x0208C9CC`-`0x0208E520`) on
  OA-016's real image; in the reset window `0x02000800-0x02004000` those
  extents fall outside it and it reports `matched=0 differences=20`, so the
  comparison is window-bound and `--validate-known` now names the window it
  used. The audit's own figures move with the window too (47 extents / 21
  tails / `indirect=24` in the hand window vs 48 / 21 / 90 in the reset
  window), and the stored region's `indirect=91` is not the real image's 90
  (CTR-066). The `adr` form adds no tail here (the reset-window extents
  hold no `add rD, pc, #imm`) and `assumed_data=0` in both windows, so
  every word after each extent's last transfer is referenced by a
  PC-relative load. 23 host tests in `tools/tests/test_audit_extents.py`.
- Whole image (2026-12-04, `--skip-overlaps` on OA-016's real image,
  SHA-1 `c7bd3a50…`): the overlap that made a whole-image audit
  impossible is now explicit. The decomp map holds one overlapping pair:
  `Mat2x2_ApplyScale` (`0x020C1128`, `0x58` B) inside `func_020c0e9c`.
  The audit keeps the earlier extent, records every dropped extent
  (name, address, size and the extent it collided with) under `skipped`
  in the JSON and on stderr, and still refuses an overlap when the flag
  is absent. Result: `extents=6178 skipped=1` — every one of the 6,179
  in-image ARM rows (`extents_from_symbols` measures 6,179) is accounted
  for — with `tails=2480 escapes=0 indirect=3503 contradictions=0
  assumed_data=5`. So over the whole image no audited tail is the target
  of a branch or call, no in-body `B` leaves its function for code
  outside the listed set, and exactly 5 words after a last transfer are
  assumed data. The "no branch target" clause is therefore checked from
  every extent in the image, not just the audited subset.
- Open: `assumed_data=5` names the only words not proven code; the skip
  is a choice the claim must carry (any whole-image figure must say "1
  overlapping decomp extent skipped"), and the skip does not establish
  that the two symbols name one function; an `adr` pool word that no
  extent's terminator reaches stays counted as assumed data.
- Promotion measurement (2026-12-05, M2-110): re-measured on the real
  image at `build/tmp/extract-usa/arm9/arm9.bin` (994,912 B, SHA-1
  `c7bd3a50…`, `--expect-sha1` matches) with `--skip-overlaps
  --referenced-tails --validate-known`: `extents=6178 tails=2482 escapes=0
  indirect=3503 contradictions=0 assumed_data=0`, `known: window=
  0x02000000-0x020F2E60 recorded=20 matched=20 differences=0`. Both
  gates PASS with `DQIX_ARM9_BIN` set to that image (`check_exact_size
  _boundary.sh` PASS; wide config `--expected-functions 27 --switch-check
  --function-check --tail-audit` PASS, `tail audit: extents=20 passed=20
  failures=0`). So the measurement half of M2-110 is done and the
  `last`-mode whole-image figures above stay valid; what is still open
  is the promotion decision itself (making `referenced` the recorded
  mode and moving the 8 widened tails, 128 B, into the seeds), which is
  not a measurement gap.

### CTR-068 — Coverage report
- Owner: coordinator. Status: **verified-host** for the report
  (2026-12-04). Depends: CTR-066, CTR-067.
- Goal: state recompiled-versus-entry-reachable coverage without
  overclaiming.
- Implementation: `tools/ctr016/coverage_report.py` unions the banked
  addresses across repeatable `--bank` manifests (an address banked twice
  counts once), compares them with a closure file or
  `--reachable-count`, prints `banked=… reachable=… ratio=…%
  unbanked=… banked-not-reachable=… coverage=…%` (`ratio` is
  banked/reachable and `coverage` is reachable/banked), requires
  `--expect-image-sha1` to match, supports `--floor`, and always ends by
  stating that banked functions are not gate evidence.
- Evidence (measured 2026-12-04 on the real image): the reset-path
  closure (initializer table and named pointer arguments followed,
  CTR-069) is 586 functions / 12,896 instructions at depth 12 (max
  depth 9), and CTR-050's reset ARM9 bank gives `banked=236 reachable=586
  ratio=40.3% banked-not-reachable=0 coverage=100.0%` (reset + wide bank
  `banked=262`,
  26 outside). The direct closure alone (`--no-constructors`) is 351 /
  8,420; without the pointer model it is 321 / 8,087 (493 / 11,895 with
  the table), and the shared decoder without the decomp symbol clamp is
  316 / 8,119 (8 / 220 with literals off). The count-only `banked=274 ...
  ratio=19.3%` and `banked=300 ... 21.1%` rows are **withdrawn**: they
  assumed every banked function is reachable. 19 host tests in
  `tools/tests/test_coverage_report.py` (the report now prints a separate
  `coverage` field beside `ratio`). Record:
  `docs/architecture/M2_COVERAGE.md`.
- Finding: the figures this record first quoted were inflated by the
  shared decoder not treating `pop {...,pc}` / `ldm ...,{...,pc}` as a
  return: a body decoded through the next function, and the longest body
  reached 699,100 B. With those returns recognised the closure is
  316 / 8,119 (direct) and 490 / 12,080 (table, pre-fix); with each body
  also clamped at its decomp symbol end it is 321 / 8,087 and 493 / 11,895,
  and with the named pointer arguments followed it is 351 / 8,420 and
  586 / 12,896, which puts every reset-bank function inside it.
- Resolved (2026-12-04): the 10 were **not** "no static reference";
  the gap was the data, not the code. `func_02003C3C`, `func_0201C0E8`,
  `func_02028CCC`, `func_0203BE64`, `Model3D::Model3D` and
  `func_020A1FFC` are `__cxa_vec_ctor` constructor/destructor pointers
  loaded from PC-relative literals inside the closure; modelling that
  argument edge brought in `func_0201C0E8`, whose own body calls
  `SPRSprite::Names::Reset` (`0x02048080`), and the same rule reached
  `StringList::StringList` (`0x020DFC2C`), `StringList::Reset`
  (`0x020DFC40`) and `StringList::StopLoad` (`0x020DFE88`) through the
  runtime-installed table. (Earlier records wrote the three StringList
  addresses with one extra hex zero, `0x0200DFC2C`/`C40`/`E88`; with the
  decomp's real addresses the image holds 25 branch references to them.)
  So every one of the 236 reset-bank functions is inside the closure
  (`banked-not-reachable=0`). There is still no autoload pointer table:
  the "autoload" records are the ITCM/DTCM copies (the ARM9 build info
  at `0x00000BA0` holds `0x020F4600`, `0x020F4618`, `0x020F2E60`,
  `0x020F2E60`, `0x021536E0`), not function pointers. The 38 ITCM
  functions are a separate program at `0x01FF8000` whose manifest pins
  `d76b5a10…`; the report refuses to validate them against an ARM9
  closure, so they need their own closure.

### CTR-051 — ARM7 image identification
- Owner: RE. Status: **verified-host**. Depends: CTR-015.
- Goal: decide whether the ARM7 image carries game code, since HLE contracts
  keep it as the oracle.
- Evidence: all three dumps now run locally from ignored `roms/`
  (2026-12-03): USA `YDQE` SHA-1 `c7c3014c…` (the pinned reference), EUR
  `YDQP` `ff761d34…`, JPN `YDQJ` `4b219246…`, each 268,435,456 B. Their ARM7
  images are byte-identical — `a662d5c6…`, 167,876 B (`0x28FC4`), entries all
  `0x02380000`; JPN file offset `0x001D9E00` vs `0x001E2400` follows the
  different ARM9 size. It is the shared SDK runtime; ARM9 sizes differ, so
  this is not a shared build. See `docs/re/ARM7_IMAGE.md`.
- Consequence: nothing in ARM7 is recompiled; HLE targets the documented SDK
  service set. The EUR/JPN overlay-table comparison also completed
  (CTR-057).

### CTR-052 — Save corpus and slot map
- Owner: runtime. Status: **verified-host** for the container, the checksum
  geometry, the structural field map and the named semantic fields
  (2026-12-03); the item numbering and the remaining layouts are not
  decoded. Depends: CTR-015.
- Goal: prove the 64 KiB EEPROM save format against legitimate saves.
- Evidence: 85 saves, all 65,536 B, kept locally in ignored `testdata/`
  (owner-provided, not committed). Coverage spans the whole game.
- Container proven on 85/85, both slots: two 32,768-byte slots; the marker
  `DRAGON QUEST IX` at `+0x00` identifies the current slot (85/85 slot 0;
  0/85 slot 1, whose 16 bytes are `0xFF`); CRC-32 (zlib, little-endian) at
  `+0x10` over `+0x14..+0x24` and at `+0x84` over `+0x88..+0x6FE4`; the
  `+0x24` window matches 85/85 but is **inferred** (its 92-byte block is zero
  everywhere); trailer `0x6FE4..0x6FF4` zero and `0x6FF4..0x8000` `0xFF`
  85/85. Slot 1 verifies by all three CRCs yet carries no marker; 53/85 copy
  slot 0 exactly and 32/85 differ, so previous-vs-next stays unproven.
- `tools/dqixsave.py` prints structure only, `--verify` gates the proven
  windows, `--copy`/`--reseal` write a separate image (byte-identical round
  trip; input untouched; repository paths refused); 58 synthetic tests plus
  an 8-test pair regression (`tools/tests/test_save_pairs.py`, which skips
  without the local pairs); record `docs/re/SAVE_FORMAT.md`.
- Pair diff (2026-12-03, `--pair BASE CHANGE`): the hand analysis of OA-014
  is repeatable — both images must parse, carry the marker and pass the two
  proven CRC windows, and the differing runs print as data-block-relative
  offsets with length and, for 8 B or fewer, the value and signed delta; a
  text-style run shows no value. 9 tests. On the three pairs it reports the
  level byte `+0x06BC +1`, the experience word `+0x06E8 +1,050`, gold
  `+0x2C30 -40` and the item entry at `+0x1D14`/`+0x1D70`.
- Field map (2026-12-03, `--map DIR`): 53 distinct data blocks in 85 images;
  9,833 of the 28,508 data bytes vary in 1,560 runs and 18,675 never vary
  (204 single-value runs of 8 B or more; longest 2,860 B of `0x00` at
  `+0x11E0`, 408 B of `0xFF` at `+0x1FB8`); 68 text-style runs sit inside a
  31-symbol alphabet confined to `0x20..0x3F` (so neither ASCII nor UTF-16),
  and four of them are at fixed offsets in 84/85 images (`+0x013F` 6 B,
  `+0x037B` 9 B, `+0x05B9` 7 B, `+0x07F7` 2 B; 2 distinct values each);
  37,920 of 228,064 bits vary, 26,286 clear-then-set in file-name order and
  24,969 of those never clear again. **Inferred**: the four fixed runs are
  character-name slots of a four-member party, and the monotone bits are
  progressive unlock/seen bits. Text runs print as offsets only, never text.
- Host gate `scripts/check_save_corpus.sh`: `--verify` on 85/85, `--copy` and
  `--copy --reseal` byte-identical to the input on 85/85 (`cmp`), input
  SHA-256 and mtime unchanged, 0 failures; a missing corpus prints SKIPPED and
  exits 0 rather than counting as a pass. It writes only into a temp directory
  outside the repository.
- Header record `+0x14`: `0x0100` in all files; `+0x16` (5 values) and
  `+0x20` (26 float-like values) stay unknown, `+0x18` is one constant tag.
- Named from a controlled pair (2026-12-03, OA-014): three saves taken from
  `016 - Arrival in Coffinwell`, one change each (a shop purchase, an item
  moved into the bag, a level-up battle), all six `--verify`, local only in
  ignored `testdata/save-pairs/`. Thirteen character records of `0x23C` at
  the data block (layout from `references/wiki/Party.md`): thirteen level
  bytes at `+0x02`, thirteen experience words at `+0x1C`, the current
  vocation at `+0x50` and its held bit at `+0x54`, the name at `+0x140` (the
  four fixed text runs are these names, cut at a glyph code outside
  `0x20..0x3F`). Gold: 3 bytes at `+0x2C30` (the shop pair lowers it by 40,
  the other two leave it). Item entry: 2 bytes, `0xFFFF` empty, at `+0x1D14`
  in the character list and `+0x1D68` onward in the bag. Level pair: level
  +1, experience +1,050, the pool spent into two tree points. `+0x16` and
  `+0x20` change between sessions. See `docs/re/SAVE_FORMAT.md`.
- Item-list structure (2026-12-03, 90 images: 84 corpus + the 6 pair files):
  a three-`u16` header at `+0x1D0C`; list A of 8 two-byte entries at
  `+0x1D12..+0x1D21` (live + `0xFFFF` tail = 8 always; 0-6 live); zeros to
  `+0x1D66`; the bag, 152 entries from `+0x1D68..+0x1E96` (tail = 152 in
  every image, 0-12 live; every bag value high byte `0x56`). The pairs move
  an entry between list A and the bag's first free slot. `woodus_393hrs.sav`
  has a different layout (`+0x1C84`) and is excluded.
- Item numbering **not decoded**: an additive offset is plausible from the
  values alone, but no single offset lands a documented item number on an
  observed entry (each candidate fits one and misses another), and the
  documented numbers are actions, not ids. See OA-015.
- Not decoded: the item numbering and list A's owner, the `+0x1D0C` header,
  the records' per-vocation sub-record (and its stats/equipment blocks), and
  the quest-flag and story-progress layouts.
- Next: the item numbering (OA-015 supplies the item table locally), then
  the region overlay-table diff. DLC quest extraction is deferred by the
  owner.

### CTR-053 — Windows toolchain discovery and build fixes
- Owner: coordinator. Status: **verified-host**. Depends: CTR-030.
- Goal: `make`, run plainly from Git Bash, links the application.
- Evidence: devkitARM 16.1.0 + libctru at `C:\devkitPro`; plain `make`
  finds them, compiles 24 sources, links `dqix3ds.elf` (1,219,576 B), and
  writes `dqix3ds.smdh` (14,016 B) and `dqix3ds.3dsx` (170,432 B) at the
  repository root (sizes as of that build; superseded by the 2026-12-04
  relink: 1,227,004 B and 170,672 B). `scripts/check_elf_audit.sh dqix3ds.elf` reports 0
  instruction findings, `verdict: PASS`.
- Causes fixed, all in `Makefile`:
  1. a plain Git Bash window does not export `DEVKITARM`; the makefile now
     falls back to `$(DEVKITPRO)/devkitARM` and to `C:/devkitPro/devkitARM`
     and only errors when none exists.
  2. the compiler's temporaries came from a POSIX TMP (`/tmp`), so the
     devkitARM tools fell back to the read-only `C:\WINDOWS` and the link
     failed with "Cannot create temporary file in C:\WINDOWS".
  3. `INCLUDE` was defined after `CFLAGS`, so the `-I` flags expanded empty
     and `3ds.h`/`dqix3ds/*.h` were not found.
  4. paths were derived from `$(CURDIR)`, whose spelling differs between
     devkitPro's make and the shell that runs the tools, and the sub-make was
     reached with `-C`, which make resolves in its own view only.
- Shape now: the sub-make runs as `cd $(BUILD) && make -f "$(pwd)/../../Makefile"`;
  every path is relative to the invocation (`ROOTDIR` is `.` at the top level
  and `../..` in the sub-make), and nothing uses `$(CURDIR)`.
- Temp directory: **one mechanism** — `TMPDIR := tmp` (inside `build/ctr`),
  placed in front of `CC`/`LD` themselves (`TOOLENV`). The directory is an
  order-only prerequisite of the ELF. No exported variable and no separate
  top-level prefix remain.
- Packaging: `scripts/build_cia.sh` finds devkitPro the same way the
  makefile does (its own `${DEVKITARM}/3ds_rules`, then `/c/devkitPro`), so
  `smdhtool` resolves from a plain Git Bash window where the shell has no
  (or a stale) `DEVKITPRO`. Built through that script alone:
  `dist/dqix3ds.cia` (149,440 B, sha256 `63a495d3…aac48894f3`; superseded
  by the 2026-12-04 rebuild, `e247930e…508670b`),
  `dist/SHA256SUMS` refreshed, preview redeployed (state `succeeded`).
- The script now also owns the QR: it writes `dist/qr-install.png` (QR v5/
  ECC-M, 70 chars) and copies it, the `.cia` and the `.3dsx` into
  `site/public/`; `INSTALL_URL` overrides the base URL if the page moves.
- Reproducible: the `.cia` and the `.3dsx` are byte-identical from run to
  run (`63a495d3…aac48894f3`, `9f155a92…3384cd66`, superseded by the
  2026-12-04 rebuild `e247930e…508670b` and `87638d63…e00676d`); CTR-056
  normalizes makerom's volatile signature fields and the script builds twice
  to prove it.
- Limitation: the smoke build (`SMOKE_BANK=`) was not rebuilt (no generated
  bank here); its path now uses `EXTRA_SOURCES`/`EXTRA_INCLUDE` and is not
  tested by this result.

### CTR-056 — Reproducible CIA packaging
- Owner: coordinator. Status: **accepted** (2026-12-04) for the packaging
  pipeline; the install was of the smoke variant (last bullet).
  Depends: CTR-053.
- Goal: make `dist/dqix3ds.cia` byte-identical from run to run, so
  `dist/SHA256SUMS` and the hashes recorded in `INSTALL.md`,
  `PROJECT_STATE.md` and here stay valid after a rebuild.
- Cause: makerom 0.19 signs the ticket and the TMD with a freshly generated
  RSA key each run and fills the ticket identity fields and two TMD records
  with random values (its generator is seeded from the wall clock). Two
  builds from identical inputs differed in 598 bytes: the ticket signature
  (`+0x24`, 256 B), three ticket identity runs (`+0x1DF`, 16 B; `+0x1F2`,
  4 B; `+0x1F7`, 1 B), the TMD signature (`+0x54`, 256 B), two 32-byte TMD
  records (`+0x234`, `+0x258`) and one 4-byte meta field (`+0x20`), relative
  to each section. Every size, offset, title ID and content byte was
  identical, and two builds started in the same second matched exactly.
- Fix: `scripts/normalize_cia.py` parses the container, verifies the pinned
  section sizes and the printable issuer strings, then zeroes exactly those
  fields. `scripts/build_cia.sh` builds twice one second apart and refuses
  to publish unless both normalize to the same bytes, so a makerom update
  that moves or adds a field fails the build instead of silently producing
  a package that changes between runs.
- **2026-12-05 correction:** the ticket identity run at `+0x1F2` is **5**
  bytes, not 4. Its fifth byte (`+0x1F6`) is the high byte of a counter that
  moves roughly once a minute, so the two-build gate passed only while both
  builds fell in the same minute and failed at a boundary (seen once), and the
  smoke package's hash changed between script runs for the same reason
  (`e495f2fe…` -> `bfb14252…` -> `30e8252b…`). Widening the field fixed both:
  three `scripts/build_cia.sh dqix3ds-smoke` runs now write the same
  `dist/dqix3ds-smoke.cia` (177,088 B, sha256
  `d509fb1ce40b3dab05aee048502daf5f87d9c254bc22b013f7e606502c4f4572`) and
  `+0x1F6` normalizes to zero. The same rebuild took `dist/dqix3ds.cia` from
  `1e3c0a13…` to `c39aa729…ac2072` (159,680 B), so all four packages in `dist/`
  now come from the corrected normalizer. Installation of a package with this
  wider zeroing has not been retested on hardware.
- Why zeroing is safe: the zeroed fields are signature metadata. makerom's
  throwaway-key signatures never verify against the Test certs either
  (Luma3DS signature patches are required to install this package either
  way), and no content hash, title ID, size or offset is touched.
- Evidence: three invocations of `scripts/build_cia.sh` wrote the same
  `dist/dqix3ds.cia` (149,440 B, sha256
  `63a495d3fffa86037a7b3f4aec95defdc7ed1566282be0dde360afaac48894f3`),
  and the `.3dsx` stayed `9f155a92…3384cd66`. The 2026-12-04 rebuild
  after the calibrated touch mapping wrote `dist/dqix3ds.cia` (149,440 B,
  sha256 `e247930e…508670b`) and `dist/dqix3ds.3dsx` (170,672 B, sha256
  `87638d63…e00676d`) through the same two-build gate, so the package is
  still reproducible after a content change. makerom converts the
  normalized package to CCI without complaint (`-ciatocci`, exit 0, the
  same as an unnormalized build).
- Install evidence (2026-12-04), scoped to what it shows: the owner
  installed a package from this pipeline and answered "installed cia:
  yes" (`launch: "cia"`), so zeroing the volatile signature fields does
  not break installation and the normalizer keeps a loadable container
  (OA-013 closed). The returned packet carries a `smoke` object, so the
  file that actually ran was `dist/dqix3ds-smoke.cia`, which
  `scripts/build_cia.sh dqix3ds-smoke` produces through the same makerom +
  `normalize_cia.py` steps. It does **not** show that the tracked
  `dist/dqix3ds.cia` itself was installed: that hash has never been on a
  console. M1 acceptance therefore rests on the reproducibility gate (two
  builds normalize identically) plus the shared pipeline installing; only
  an install of the M1 hash would strengthen it. makerom 0.19 has no fixed
  signing key, so the normalization is tied to its layout; `TOOLCHAIN.lock`
  pins the version and the build-time comparison fails loudly if it changes.

### CTR-001 — Project initialisation and records
- Owner: coordinator. Status: **accepted**. Depends: none.
- Goal: repository, build loop, mandatory records.
- Evidence: this tree; `git log`; `make -f Makefile.host check` (193,244
  assertions, 0 failures); Python tooling suite (current: 197 passed).
- Non-goals: publishing, remote creation, ROM handling.

### CTR-002 — Baseline selection
- Owner: coordinator/RE. Status: **accepted**. Depends: CTR-003.
- Candidates: dqix-enhanced (GPL-3.0, Windows-first, melonDS-derived GPU),
  DQ9Recompiled + ndsrecomp (MIT source, C emission, cross-platform),
  dqix-decomp (public domain, matching decomp), sm64ds-3ds (CTR precedent).
- Decision: ndsrecomp approach + own CTR runtime; dqix-decomp for names;
  sm64ds-3ds for platform patterns. See DECISIONS.md ADR-001.
- Evidence: pinned checkouts, README/architecture inspection, ROM layout
  recorded in `game.toml` (ARM9 entry 0x02000800, 35 overlays, EEPROM 64 KiB).

### CTR-003 — Reference pinning
- Status: **accepted**. 10 checkouts pinned by commit in REFERENCES.md.
- Limitation: `devkitPro/buildtools` could not be fetched (404 on GitHub);
  `devkitPro/libctru` has no top-level LICENSE file at the pinned commit.

### CTR-004 — Host-testable core
- Status: **verified-host**. Files: `src/core/*`, `include/dqix3ds/*`.
- Covers: arena accounting, fixed-step clock with drop accounting, JSON report,
  CRC-32/FNV-1a/SHA-1, DS ROM header, `.dqx3` package reader, input mapping,
  frame-time histogram, diagnostics ring, portrait framebuffer mapping.
- Acceptance: `make -f Makefile.host test` exits 0. Met.

### CTR-005 — ARMv6K verification pipeline
- Status: **verified-host** (compile/audit only). Script: `scripts/check_arm.sh`.
- Evidence: 15 core objects compile `-march=armv6k -mfloat-abi=hard`; ELF tags
  `v6K`, `VFPv2`, `VFP registers`; no NEON/Thumb-2/divide instructions found.

### CTR-006 — libctru compatibility
- Status: **verified-host** (compiled and linked). All five `src/ctr/*.c`
  compile against libctru headers, and the target now links against the
  devkitARM image's `libctru.a`.
- Limitation: the image's libctru is not the pinned commit `0347d0da`; see
  TOOLCHAIN.lock and CTR-030.

### CTR-007 — Device report and owner packet format
- Status: **verified-host** for serialisation; on-device write unverified.
- Output: `sdmc:/3ds/dqix3ds/dqix3ds-report.json`, previous run preserved as
  `.prev.json`. Schema documented in benchmarks/PROTOCOL.md.

### CTR-008 — Asset container `.dqx3`
- Status: **verified-host**. Python writer (`tools/dqx3.py`) and C reader
  (`src/core/assetpack.c`) cross-validated by tests, including corruption,
  bounds, alignment and wrong-magic rejection.
- Limitation: extraction from a real ROM is not implemented (CTR-021).

### CTR-009 — ROM identification tool
- Status: **accepted**. Verified against synthetic fixtures and against the
  owner's USA dump (`YDQE`, SHA-1 `c7c3014c…278`, matching the pinned
  reference).
- Output: title, game code, region, SHA-1, ARM9/ARM7 layout, known-revision
  match. Rejects implausible headers.

### CTR-010 — ROM-free CI definition
- Status: **implemented-unverified**. `.github/workflows/ci.yml` is pushed
  with the project to the new repository `ojsaucer/DQIX-3DS` (`main` at
  `fbef92d`, 2026-12-04). Actions is enabled and the workflow is `active`,
  and the three pinned action commits resolve, but every push ends as
  `startup_failure` in 0 s; a throwaway one-job workflow failed the same
  way, so the block is account-level (OA-003), not this file.
- Deferred by owner (2026-12-04): CI is not pursued for now, so this stays
  `implemented-unverified` while the local gate is the verification path.
- Jobs: host tests, Python tests, ARM audit, devkitARM container build.
- Limitation: devkitARM image digest is not pinned; see CTR-025.

### CTR-011 — Framebuffer rotation derivation
- Status: **verified-host** (mapping is a bijection); hardware orientation
  unverified.
- Derivation: portrait 240-wide framebuffer, scanned rotated 90° CCW; landscape
  (x,y) → index `x*240 + (239-y)`. Tested for 320x240 and 400x240.

### CTR-012 — Linked target build
- Status: **verified-host** (linked and statically audited). Hardware boot is
  CTR-013.
- Evidence: `make` with devkitARM 16.1.0 produces `dqix3ds.elf` (1,211,904 B)
  and `dqix3ds.3dsx` (169,472 B; `3DSX` magic, header `0x2C`). Four undefined
  symbols remain, all weak (`__register_frame_info`,
  `__deregister_frame_info`, `userAppInit`, `userAppExit`).
- Instruction audit of the final ELF: no ARMv7-only mnemonics and no Thumb-2
  `it` blocks (the merged v7 attribute is tracked in CTR-030).
- Method: official `devkitpro/devkitarm:latest` image exported from Docker Hub
  with crane (`scripts/fetch_image_toolchain.sh`); devkitPro package hosts are
  403 here. Digest recorded in TOOLCHAIN.lock.
- Artifact shipped for the owner at `dist/dqix3ds.3dsx`.

## Next (unblocked)

### CTR-054 — Opt-in battle speed
- Owner: gameplay/runtime. Status: queued (owner intent recorded 2026-12-03).
  Depends: CTR-014 (cadence assumption), M10 fixed-step clock.
- Goal: a modernized option that shortens battle pacing without changing the
  simulation result.
- Design: scale battle animation and message pacing through the fixed-step
  clock only; RNG draws, damage/experience arithmetic, turn order, item and
  gold consumption, and the save format stay bit-identical. Never skip
  simulation steps to "fast-forward". Default off; the faithful baseline
  stays the default (DECISIONS ADR-010).
- Acceptance: an A/B scripted battle (same seed, same command inputs)
  reproduces the same party state, RNG stream, damage totals and save bytes
  at 1x and at the faster setting; the faster setting is disabled in
  multiplayer; measured on New 3DS XL with build ID and workload recorded.
- Non-goals: auto-battle AI, changing battle balance or drop rates.

### CTR-055 — 60 fps presentation (opt-in, experimental)
- Owner: runtime/renderer. Status: queued (owner intent recorded
  2026-12-03). Depends: M10, CTR-014, CTR-016.
- Goal: present 60 frames per second while the game keeps its original
  simulation cadence.
- Design: interpolate presented frames between simulation ticks (Q16.16,
  ADR-006); no extra simulation steps, no change to input/touch polling,
  timers, RNG or save data. Default off; the faithful baseline stays the
  default (DECISIONS ADR-010).
- Acceptance: the 60 Hz histogram shows >= 99% on-time frames with the
  simulation step count unchanged versus the 30 fps run; measured on New 3DS
  XL (p50/p95/p99/max, device, launch type, clock mode, build ID); an A/B
  comparison shows identical simulation state. Until then the label is
  `experimental`, never "faithful" or a performance result.
- Risk recorded: the original is capped at 30 fps (PERFORMANCE.md), so 60 fps
  is a presentation choice, not a matching of the original.

### CTR-038 — Script opcode inventory and semantics
- Owner: RE. Status: **verified-host for the static questions**
  (2026-12-03); data-side semantics remain open. Depends: CTR-037.
- Implementation: `tools/dqixscript.py` records every instruction's type
  signature and owns the shared file/directory/ROM loader; `tools/dqixopcodes.py`
  aggregates per (family, tag) and names it from the recorded evidence.
  Unknown tags stay `unknown`.
- Evidence (2026-12-02, full extract): 43,395 scripts, 0 failures; 42,305 talk
  tables, 920 `dbg_quest` tables, 135 `message_bank` files, 35
  `message_entries` files. Named from the wiki's USA-code handlers:
  `0x0001`/`0x0002`/`0x0004`/`0x0005` talk lines. `0x0064`/`0x0065` are
  `metadata.field_64`/`metadata.field_65`: their values are date-like, but the
  known loaders ignore them and no fixed version/date meaning is proven.
- Found on real data: tag `0x0002` carries an extra map-id string in the 920
  `dbg_quest` tables, so parameters are family-scoped; the tool falls back to
  `valueN` when a signature does not match.
- Message tables: in all 135 `message_bank` files the single-int `0x0066`
  equals the `0x67` record count (0 mismatches), so `0x66` is the count and
  `0x67` holds entries: `quest, message_id, text` in `btl_qmes`,
  `id, male_text, female_text` in `cmt*` (3,180/3,855 identical, 675 mostly
  gendered substitutions), `page, text` in `str_ol`, and `quest, name, offer,
  progress1..progress7, value10, clear, hint` in `questmsg`. Overlay 23's
  loader names `btl_qmes` directly (`data/scenario/btl_qmes.gp2` ›
  `btl_qmes_<LG>.bin`); its quest-battle end path (`func_ov023_021f2e6c` →
  `func_020d7870`) confirms the field roles: `func_020d7754` filters on the
  first integer (the accepted quest) and `func_020d794c` looks up by the
  second (the message id). `str_ol`'s page is the story progress passed to
  `FindStringInList` in `func_ov004_0216aaec`. The `cmt*` order is confirmed by
  `func_ov008_02185dc0`, which calls `LoadStringById_02072928(..., sex)` and
  so reads the first string for sex 0 (male) and the second for sex 1
  (female). The `questmsg` slot roles are confirmed by the accessors
  `func_0208d9e8/da00/da18/dac4/dadc`; the 0-7 log field leaves the last
  progress slot unreached. The 35 `message_entries` (`htana*`)
  files carry bookshelf `0x66` records: `map, bookcase, book_type (1 recipe/
  0 plain), recipe_book, text0, text1, text2, recipes...` (wiki Bookshelves).
  All 525 seven-word records are plain books; the 290 longer records are
  recipe books whose tails are recipe ids 1-470.
- Code evidence (2026-12-02): two message-bank loaders install no-op tables:
  `data_020f121c` (installed by `func_0208d860` at `0x0208d8e8`) maps
  `0x64 -> func_0208d540`, `0x65 -> func_0208d548`, and `btl_qmes`'s
  `func_020d7870` installs `0x020f2308` with `0x64 -> func_020d773c`, `0x65 ->
  func_020d7744`. All four handlers are `mov r0,#1; bx lr`. An audit of all 170
  message files found one 6-digit YYMMDD value and one 19-character timestamp
  per file; 165 files use `0x64` for the short date, while the 5 `questmsg`
  files reverse the order. That refutes a fixed version/date role, so the names
  stay neutral. No `htana` loader or `htana` string was identified.
- `questmsg` slot 9: the USA relocation tables have one `func_0208da18`
  call, from `func_0208bf78` at `0x0208c3d4`; its index comes from
  `func_0209618c`, which returns a 3-bit field (0-7), and the argument mapping
  leaves slot 9 unreachable on that path. No other caller or address-load
  reference was found.
- Resolved from the pinned matching source and the image (2026-12-03): the
  numeric tag is a per-table `Script::OpcodeLookupEntry` opcode, so `0x64`/
  `0x65` have **no global meaning** (four banks give those numbers different
  handlers; the two message-bank entries are ordinary opcode tables whose
  entries happen to be stubs). `questmsg` **slot 9 is unreachable**: its only
  accessor switches cases 1-8 with `default: return 0`, and the sole producer
  returns a 3-bit field (0-7). The bookshelf's real name is **`hondana`**, not
  `htana`: the ARM9 holds `bin/hondana/` at `0x020EF896`, the generic builder
  `func_0202F760` formats `"data/" + table[byte+51] + name`, and
  `data/scenario/htana<L>.gp2` holds `htanaC_{de,en,es,fr,it}.bin`. The USA FNT
  has no `data/bin/hondana/` entry, so that category maps to files elsewhere.
- Resolved (2026-12-03): the 0x44-byte record is
  `BackgroundLoader::Task`; `+0x33` is `containerDirectoryIndex_` selecting the
  table entry (`21` = `scenario/`), and `GetFullFilename` (`func_0202F760`)
  builds `"data/" + table[+0x33] + outerFilename_`. A shelf task is therefore
  `outerFilename_ = "htana<L>.gp2"`, `+0x33 = 21`, with
  `"htana<L>_<LG>.bin"` as the inner name. `0x0202FF34`
  (`GetLoadedFileByName`, `0xA4`) is the by-name lookup; `0x0202FFD8` and
  `0x020303D4` are the archive and by-ID forms. The record has no map field
  (`+0x30` is a task ID), and no literal builds the `htana`/`scenario/%s`
  name in the pinned ARM9 (0 hits), so the queueing caller that chooses the
  letter is outside the pinned image (overlay or runtime data). **Bounded,
  not unresolved by omission.**
- Shapes measured (2026-12-03, `--shapes`): every one of the 135
  `message_bank` files holds one `0x66` = a single int, equal to its `0x67`
  count (135/135, values 8..203); the `0x67` shape has no within-family
  variance - `iis` 975 (`btl_qmes`), `iss` 3,855 (`cmt*`), `is` 740
  (`str_ol`), `issssssssssss` 1,015 (`questmsg`), 6,585 records. `questmsg`
  is 13 params (1 int 0..255, 186 distinct; 12 strings; index 8 null in all
  1,015; index 9 set in only 5; no 14-param record), so the extra slot in
  the 0-7 log field does not exist in the data. The bookshelf carries 815
  `iiiisss` records (525 plain, 290 recipe with 3..12 ids, all 1..470).
- Remaining: the queueing call site and which `questmsg` string is which.
  The call site is bounded-open: `htana` has 0 hits in the extracted
  ARM9 image (994,912 B) and in the matched sources, so the name is composed
  at runtime. The 35 overlay binaries **are** in this workspace: extracted and
  decompressed locally into ignored `build/tmp/extract-usa/arm9_overlays/`
  (`ov000.bin`-`ov034.bin`, 2,153,664 B). Each file's length equals its
  `ram_size` in `build/tmp/ovl-usa.json` (35/35, 0 mismatches) and no file
  still carries a compression header, so the earlier "not in this workspace"
  wording was stale.
- Record: `docs/re/MESSAGE_ENTRIES.md`.
- Record: `docs/re/SCRIPT_OPCODES.md`; regression coverage in
  `tools/tests/test_opcodes.py`.
- Non-goals: executing opcodes, dialogue text.

### CTR-039 — Local string extraction from script data sections
- Owner: RE. Status: **verified-host** on the full extracted tree.
  Depends: CTR-037.
- Implementation: `tools/dqixscript.py --strings DIR` resolves every string
  parameter, deduplicates repeated offsets within a script, and writes
  `DIR/<archive>/<script>.json` with each string as lowercase hex plus a
  SHA-256 manifest (`manifest.json`). It refuses an output directory inside
  the project tree, and `--json` excludes payloads.
- No encoding is assumed: 95 strings of this dump are not valid UTF-8 (they
  look like Shift-JIS), so bytes stay hex until a separate evidence-based
  decode step.
- Evidence (2026-12-02): 43,395 scripts; 222,750 non-null references plus
  9,040 nulls; 190,422 strings unique per script, 40,054 distinct; 72,403,374
  string bytes (lengths 4-2,375, median 244); 43,395 JSON files plus the
  manifest (247 MB on disk), and all 43,395 manifest hashes re-verified with
  0 mismatches. The CLI summary prints only counts and lengths.
- Output is temporary/local only, never inside the repository: the string
  text is game data.
- Non-goals: committing text, translation work.
- Remaining: opcode semantics (CTR-038) to give the strings context.

### CTR-040 — Measure the `.3dsx` (Homebrew Launcher) memory mode
- Owner: coordinator/QA. Status: queued. Depends: OA-002 (resolved).
- Goal: record the application memory region for the `.3dsx` launch path; the
  CIA path is measured at 124 MB, the Homebrew Launcher path is not.
- Acceptance: a hardware report with device, launch type, memory mode, clock
  mode, build ID and workload recorded.
- Note: ROADMAP M1 previously mislabelled this item as CTR-014, which is the
  simulation-cadence task.

### CTR-014 — Measure original simulation cadence
- Owner: QA/RE. Status: **accepted as an owner-recorded assumption**
  (2026-12-03; OA-008 closed). Depends: CTR-020 (emulator oracle), owner
  ROM.
- Goal: determine whether DQIX simulates at ~59.83 Hz or a divided rate, from
  observed state boundaries rather than presentation FPS.
- Acceptance: recorded method, frames, tick counts and uncertainty; no
  hard-coded cadence before this exists.
- Owner decision (2026-12-03, OA-008 closed without a capture): the
  original is capped at 30 fps (33.33 ms), and four party members on screen
  in the overworld can drop it into the 20s (about 50 ms). The port adopts
  that cap as its baseline instead of chasing 60 fps. The owner cannot
  record the original, so this is an **owner-accepted assumption** recorded
  in PERFORMANCE.md, not a measurement: no cadence is hard-coded in code
  from it, and the 30 Hz Old 3DS profile in the target table stands.

### CTR-015 — Overlay and NitroFS inventory
- Owner: RE. Status: **in progress**. Depends: OA-001 (resolved).
- Goal: enumerate FAT/FNT and 35 overlays from the owner dump; validate overlay
  identity and invalidation rules.
- Progress: first owner run (2026-12-02) parsed the real dump: 7,481 files in
  23 directories, 35/35 compressed overlays, fingerprint `670ab88c…f614`.
  Recorded in `docs/re/ROM_INVENTORY.md`; the dump stayed local.
- Resolved: second owner run showed `0x0` overlapped, exactly 35 unnamed FAT
  entries and 62 files past a stale `total_used` (max end `0xf5f7c3c` < 256 MiB).
  Extents are disjoint and in-image, so extraction is unblocked.
- Extraction: `tools/dqixextract.py` writes byte-exactly with a SHA-256 manifest
  bound to the dump hash (host-tested; owner-side only).
- Acceptance: generated inventory stays local; only counts/hashes in docs.

### CTR-016 — Recompiler retarget spike
- Owner: recompiler engineer. Status: **verified-host** for one bounded leaf,
  one multi-basic-block bank, one authoritative whole-function bank and a
  27-function exact-size wide bank (2026-12-02). All 20 confirmed data-in-code
  extents are excluded; the remaining finder diagnostic is a bounded PC-relative
  switch, and general-bank acceptance remains open. Depends: ndsrecomp checkout,
  owner ROM, CTR-006.
- Goal: compile bounded ARM9 banks from ndsrecomp C output for ARMv6K and run
  them on host with matching register/memory state against a reference.
- Non-goals: full game boot; PICA rendering.
- Leaf evidence: USA `GameState::SetGameSpeed` at `0x02010228` (3 ARM
  instructions, 12 B) recompiled from ndsrecomp `60f6652e815a`. Generated C ran
  against the IR interpreter on x86-64 and 32-bit hosts with exact R0-R15/CPSR
  match and 16 MiB RAM FNV-1a `0x691A53C9`. ARMv6K object: `.text` 2096 B,
  dispatch table 52 B, `Tag_CPU_arch v6K`, no forbidden instructions. Zero
  guest dispatches for the leaf. Record: `docs/re/CTR016_RECOMPILER_SPIKE.md`.
- Block-bank evidence (2026-12-02): no-size seeds for caller `0x0208d9e8` and
  `0x0208d994` emitted 7 functions (one body shard) and a 27-entry table; the harness resolved
  every runtime entry through that table and matched R0-R15, CPSR, dispatch
  health and 16 MiB RAM on x86-64 and 32-bit hosts (`mem=E28F4B59`). ARMv6K bank `.text`
  22,460 B + dispatch 436 B; `Tag_CPU_arch v6K`; no forbidden instructions.
  Record: `docs/re/CTR016_BLOCK_BANK.md`; the harness now exits nonzero on
  an injected dispatch miss and `tools/ctr016/check_dispatch_regression.sh`
  checks both the normal PASS and the injected FAIL path.
- Exact-boundary evidence (2026-12-02): the tracked
  `tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch` fixes
  `FunctionFinder::discover_one` so an exact-size seed keeps decoding through
  conditional returns and in-body branches. With
  `tools/ctr016/arm9_boundary.toml`, `0x0208d994` and `0x0208d9e8` emit as two
  whole functions and match the IR interpreter on x86-64 and 32-bit hosts
  (`mem=E28F4B59`, `dispatch=PASS`); only the initial entry is dispatched at
  runtime instead of seven entries. ARMv6K bank `.text` 21,784 B + dispatch
  436 B, `Tag_CPU_arch v6K`, no forbidden mnemonic.
- The clean-tree gate is `tools/ctr016/check_exact_size_boundary.sh`: it pins
  the source commits and hashes, extracts committed sources to a temp tree,
  applies the patch there, builds the recompiler, and runs the host, 32-bit
  and ARMv6K checks. `references/` is never modified; `--config` and
  `--expected-functions` select the wider bank.
- Wide-bank evidence (2026-12-02): 27 USA exact-size ARM functions, 1,232
  entry bytes, range `0x0208CF98`-`0x0208E824`; finder emitted 27/27, one body
  shard, no undefined or dispatch misses. 64- and 32-bit comparisons passed;
  ARMv6K `.text` 223,674 B, `.data` 192 B, dispatch 4,932 B, `v6K`, clean
  mnemonic scan. All 20 post-return data-tail extents are excluded and recorded
  in the seed manifest; the gate passes without aborting SWI/coprocessor stubs.
  `tools/ctr016/check_tail_exclusions.py --arm9 …` now independently re-decodes
  each exclusion (return before tail, literal-load targets, no direct branch
  into tail) and reports 20/20 passed; `--tail-audit` runs it after the gate.
  The remaining finder diagnostic at `0x0208DA34` is `ADDLS PC, PC, R5, LSL #2`:
  its nine bounded targets are inside `func_0208da18` and are present in the
  generated dispatch; it is a resolver gap, not a missing runtime target.
  Targeted execution now covers the start function, all nine
  `func_0208da18` switch selectors (0..8), and the bounded `func_0208d540`
  leaf against the IR interpreter, with matching R0-R15, CPSR, RAM, completion
  and step counts at both host widths. Record: `docs/re/CTR016_WIDE_BANK.md`.
- Remaining scale work: add per-function runtime evidence for the other
  emitted functions and widen beyond this window before whole-ARM9 claims. The
  patch is not upstreamed.
- Acceptance met for the bounded probes and the 27-function code-only wide
  bank; general bank acceptance remains open.

### CTR-041 — Guest memory bus foundation
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-004.
- Goal: begin M2 with a bounded guest address space that never aliases host
  memory and keeps MMIO/VRAM accesses explicit.
- Implementation: `include/dqix3ds/memory.h` and `src/core/memory.c` provide
  one caller-owned RAM window, up to eight non-overlapping MMIO regions with
  read/write callbacks, little-endian 8/16/32-bit accesses, fault counters,
  bytewise unaligned RAM access, and aligned-only MMIO access. The first target
  is DS 4 MiB main RAM at `0x02000000`; VRAM/DMA/paged overlays are not yet
  mapped.
- Evidence: `tests/test_memory.c` covers init/bounds, endian and unaligned
  access, overlap/table rejection, MMIO direction faults, counters and
  attach-before-init; `make -f Makefile.host test` reports 192,914 checks, 0
  failures; `scripts/check_arm.sh` compiles 15 core objects with clean
  ARMv6K/VFPv2 tags. Record: `ARCHITECTURE.md` and
  `docs/architecture/MEMORY_BUDGET.md`.
- Non-goals: guest CPU execution, DMA timing, VRAM, overlay paging, thread
  safety. Register/CPSR state is CTR-042.

### CTR-042 — ARM9 guest CPU state container
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-004.
- Goal: model ARM9 architectural state before adding instruction execution.
- Implementation: `include/dqix3ds/guest_cpu.h` and `src/core/guest_cpu.c`
  provide r0-r15, CPSR NZCVQ/T/I/F/mode, User/System shared bank, FIQ/IRQ/
  Supervisor/Abort/Undefined banked SP/LR and FIQ r8-r12, SPSR for exception
  modes, Supervisor/ARM reset, validated mode/CPSR changes, checked register
  access, and ARM condition-code evaluation. No bus access, instruction decode,
  exception entry/return or timing is included.
- ABI decision (2026-12-02): `dq_guest_cpu` is now byte-for-byte the generated
  `ArmCpuState` — 45 contiguous words, 180 bytes, fields at 0x00/0x40/0x44/
  0x5c/0x74/0x8c/0xa0. The leading `initialized` flag was **removed**, not
  moved: generated code writes CPSR directly and never calls `dq_cpu_init`, and
  mode 0 is already an illegal ARM mode, so a zeroed struct is still rejected.
  This is a shared layout rather than an adapter, so there is no
  synchronization boundary and no stale-register window between dispatch
  points. `include/dqix3ds/cpu_abi.h` (`DQ_CPU_ABI_ASSERT`) turns any drift into
  a build error, `dq_cpu_bind()` is the only sanctioned cast point, and
  `scripts/check_cpu_abi.sh` compiles that proof against the real
  `references/ndsrecomp/.../runtime_arm_types.h`.
- Evidence: `tests/test_guest_cpu.c` covers reset, every bank, FIQ extras, SPSR
  isolation, CPSR preservation, invalid modes and all 16 conditions;
  `tests/test_cpu_abi.c` adds 46 checks (compile-time layout, read-through,
  write-through, mode-switch visibility, `dq_cpu_bind` rejection);
  `make -f Makefile.host test` reports 192,914 checks, 0 failures;
  `scripts/check_cpu_abi.sh` passes against the reference header;
  `scripts/check_arm.sh` reports 15 core objects, v6K/VFPv2, clean.
- Next boundary (design only, not accepted): `docs/architecture/M2_RUNTIME.md`
  separates the harness ABI facts from the smallest target bridge and lists the
  remaining registration/reset/stop questions. No generated bank runs inside
  the CTR application yet.

### CTR-043 — M2 generated-bank bridge (host replay)
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-016,
  CTR-041, CTR-042.
- Goal: run one emitted ndsrecomp bank through a libctru-free CTR runtime on
  the shared `ArmCpuState` storage, with no adapter and no register copy.
- Implementation: `include/dqix3ds/generated_runtime.h` and
  `src/core/generated_runtime.c` provide bank registration as a lookup
  callback, dispatch with the reference `runtime_dispatch_with_exchange()`
  semantics (CPSR.T from PC bit 0), a 16,384-entry return stack with visible
  overflow, a 512-frame dispatch-depth guard, bus and dispatch fault records,
  an instruction budget, an explicit stop request, and the ARM flag/shift
  helpers generated code calls. The CPU is caller-supplied and bound with
  `dq_cpu_bind()`, so the runtime operates on the generated `ArmCpuState`
  object itself; the module contains no generated types and no libctru.
- Generated-code surface: audited from the emitted bank with `llvm-nm -u`
  (56 undefined symbols), not assumed from the design table. A dispatch row
  with `validation != NULL` is refused, never trusted.
- Evidence: `tools/m2/replay.cpp` links the emitted 27-function/308-row bank
  and runs the CTR-016 start plus all nine switch selectors twice — through the
  bridge on a 4 MiB `dq_bus`, and through the reference IR interpreter — then
  compares R0-R15, CPSR, a 4 MiB memory hash and the instruction count. All 10
  cases pass (start 46/46 instructions, selectors 51-54 each).
  `scripts/check_m2_replay.sh` rebuilds and runs it; `tests/test_generated_runtime.c`
  adds 119 host checks. Host suite 192,914 checks, 0 failures;
  `scripts/check_arm.sh` compiles 15 core objects, v6K/VFPv2, clean.
- Not claimed: game boot, interrupts/timing, MMIO devices, overlay paging, a
  target-side run of the bank, or any performance figure. The stop sentinel is
  a host-driver convenience, not a runtime contract.

### CTR-044 — Target-side CPU storage and ARM build
- Owner: runtime. Status: **verified-host** for the storage and ARM-compile
  tier (2026-12-02). Depends: CTR-042, CTR-043.
- Goal: settle the remainder of open question 1 — who defines the
  generated-code-visible `ArmCpuState g_cpu` on target.
- Decision: the bridge owns the storage. `src/core/game_runtime.c` defines one
  `dq_guest_cpu g_cpu` (exported symbol `g_cpu`, 180 B, ABI-identical to
  `ArmCpuState`), one 4 MiB static main-RAM array at `0x02000000`, one `dq_bus`
  with no MMIO regions, and one `dq_runtime` bound with `dq_cpu_bind()`. A
  driver that supplies its own `ArmCpuState g_cpu` (as `tools/m2/replay.cpp`
  does) must not also link this module: two definitions are a duplicate-symbol
  error by design, not a weak fallback that could pick the wrong storage.
- API (`include/dqix3ds/game_runtime.h`): `init`, `is_ready`, `reset`,
  `register_bank`, `unregister_bank`, `load_image(bytes, size)` and `enter(pc)`,
  plus borrowed `bus`/`cpu`/`state` getters. Every entry point rejects calls
  before init; `load_image` rejects NULL, zero and oversize input without
  touching the window. No dynamic allocation, no per-frame allocation, no file
  or ROM access, no libctru.
- Evidence: `tests/test_game_runtime.c` adds 97 checks (single-object identity
  `cpu() == &g_cpu == dq_cpu_bind(&g_cpu)`, 180-byte size and all seven ABI
  offsets on the definition, reset to CPSR `0x000000D3`, RAM read-back and
  `0x01FFFFFF`/past-window faults with no fabricated value, image-load
  rejection and exact copy, synthetic two-row bank entry, dispatch miss). Host
  suite 193,244 checks, 0 failures; `scripts/check_arm.sh` now compiles 16 core
  objects, v6K/VFPv2, forbidden scan clean, 224 K.
- Cost, measured not estimated: the module adds 4,060,288 B of `.bss` (4 MiB
  RAM + 180 B CPU + runtime) to any image that links it. `Makefile` globs
  `src/core`, so the current CTR application carries that storage although
  nothing calls it yet; the target link was not rebuilt here.
- Not claimed: target execution, MMIO devices, overlay paging, or a measured
  memory budget for the storage.

### CTR-045 — Per-function bank coverage in the M2 replay
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-043.
- Goal: extend replay evidence from the start plus nine switch selectors to
  every emitted function in the 27-function bank.
- Implementation: `tools/m2/replay.cpp` discovers function entries from the
  emitted dispatch table itself (requiring exactly 27 distinct bodies, so a
  different bank cannot be reported as full coverage), runs two uniform
  fixtures per function (`base`: R0=list, R1=3; `zero`: argument registers
  zero), and compares R0-R15, CPSR, a 4 MiB hash and the instruction count
  against the reference IR interpreter. The reference bus now rejects
  out-of-window addresses instead of mirroring them, so a bridge bus fault is
  compared with a reference stop at the same instruction. A negative control
  perturbs the reference and requires the comparator to reject it, so a PASS
  cannot be vacuous.
- Evidence: `replay: cases=64 functions=27 full=23 partial=4 executed=37
  faultparity=19 bounded=0 skipped=8 failed=0 mismatched=0 result=PASS`. The 10
  recorded cases are unchanged (start 46/46; selectors 51-54). 23 functions are
  fully compared under both fixtures and 4 partially; 19 cases are fault
  parity (same fault PC and state, delta of one instruction) and are labelled
  contract agreement, not body correctness. 8 cases (4 functions) are skipped
  with a named resolved address: `func_0208D854` → `0x0208D82C`,
  `func_0208DF94` → `0x02032544`, `func_0208E4BC` → `0x02001AAC` (all inside the
  image, outside the bank) and `func_0208E4F8` → `0x0218B5B0` (outside the
  image).
- Finding for the runtime contract: after a bus fault a generated body keeps
  running to its next yield point, so a stopped slice's R0-R15 are post-fault
  values. Anything that inspects state after a fault must use `fault_pc` and
  `fault_addr`; the header now says so.
- Not claimed: whole-ARM9 coverage, target execution, or that a fault-parity
  case exercises a function body.

### CTR-046 — ARM9 entry and reset path (static decode)
- Owner: RE. Status: **verified-host, static decode only** (2026-12-02).
  Depends: CTR-021, CTR-016.
- Implementation: `tools/dqixboot.py` — dependency-free ARM decoder and bounded
  direct-branch tracer with optional literal-edge following, `--watch LO:HI`,
  and `--rom` entry/load resolution from header fields `0x24`/`0x28`; it prints
  structural facts only. `tools/tests/test_boot.py` has 18 synthetic tests, and
  the decoder was cross-checked against `arm-none-eabi-objdump` on the image.
- Evidence on the local image (994,912 B = `0xF2E60`, load `0x02000000`,
  entry `0x02000800`): the entry is a NitroSDK crt0 — MMIO write to
  `0x04000208`, VCOUNT wait, `bl` to CP15 setup, SVC/IRQ/System stacks, 16
  KiB/palette/OAM clears, BSS clear `0x020F2E60`-`0x021536E0` with cache
  maintenance by range, constructor walk, then `bx r1`. The direct-branch
  closure saturates at 28 functions / 1,865 instructions and never enters the
  bank window at any depth, because the only exit is the indirect `bx r1` at
  `0x0200092C` (pool `0x0200094C` = `0x02000C9C`). Following literal edges
  reaches the window at depth 6 at `0x0208E0A8`, which is one of the 20 excluded
  data-tail extents, so the bank has no row for it. At depth 12: 0/27 emitted
  functions reached, 1/20 excluded extents, 0 literal values inside the window.
  Stack contract: SVC `0x027E3FC0`, IRQ `0x027E3F7C`, System `0x027E3B7C`, all
  in the uncached main-RAM mirror; tail `lr` is `0xFFFF0000`.
- Consequences recorded: "start at the reset vector and reach the bank" is not
  a valid next step with this bank; the bus must map the `0x02400000` mirror
  before the startup passes its first stack write; MMIO `0x04000208` and
  `0x04000006` must exist before any code runs; a return-based stop cannot be
  used because the tail `lr` is not a RAM address.
- Not claimed: execution, BIOS/loader handoff, exhaustive reachability (17
  targets remain unfollowed at depth 12), other regions/dumps, or a proven
  `main` symbol. Record: `docs/re/ARM9_ENTRY.md`.

### CTR-047 — Target smoke run of a generated bank
- Owner: runtime. Status: **verified-hardware** (New 3DS XL, 2026-12-02);
  host twin **verified-host**. Depends: CTR-043, CTR-044.
- Goal: first execution of recompiled guest code on ARM11, with a digest the
  owner returns. This is a smoke test, not game boot.
- Implementation: `src/m2/smoke_bank.c` supplies exactly the 56 symbols
  `arm-none-eabi-nm -u` reports undefined for the emitted bank, minus `g_cpu`
  (owned by `game_runtime.c`) and the two flag helpers the bridge implements,
  all over `dq_game_runtime` so the run uses the application's real bus, CPU
  storage and dispatch path. It enters `0x0208D9E8` (the CTR-016 start
  function) with a synthetic list/records fixture in the zero-filled 4 MiB
  window and a 200,000-instruction budget, and stops through an explicit
  caller-return request on `0xFFFF0000` (the startup's own non-RAM `lr`, not a
  reserved guest address, and not the harness sentinel).
  `include/dqix3ds/smoke.h` is the libctru-free result type; `src/ctr/smoke.c`
  reports `not-built` in normal builds so the M1 report is byte-identical;
  `tools/m2/smoke_host.c` + `scripts/check_m2_smoke.sh` are the host twin;
  `make SMOKE_BANK=<gen>` links the bank into a separate `dqix3ds-smoke` build
  (BUILD `build/ctr-smoke`) that prints and reports the digest.
  Packaging: `scripts/build_cia.sh dqix3ds-smoke` produces
  `dist/dqix3ds-smoke.cia` (177,088 B after the 2026-12-05 rebuild from HEAD;
  268,736 B for the 2026-12-02 build) for FBI installation from the SD card,
  using makerom 0.19.0 from `scripts/fetch_makerom.sh`. It reuses the M1 title
  ID `0x000400000F093300`, so installing it replaces that Home Menu entry; the
  tracked M1 `dist/dqix3ds.cia` is not touched, and `SHA256SUMS` is refreshed
  to list every package in `dist/`.
  QR install: `scripts/make_qr.py` (segno, error correction M) writes
  `dist/qr-smoke.png` (QR v5, 76 chars) for the preview URL, and the install
  page shows it. Verified over HTTPS: page 200 with both links, package 200
  `application/octet-stream` byte-identical to `dist/dqix3ds-smoke.cia`
  (sha256 `6b214e6d…c552989`), QR PNG byte-identical, M1 package still the
  recorded `d0a26e8d…3139`. The preview is public (anyone with the link); the
  QR encodes only the URL and contains no game data.
- Host evidence: `state=returned entry=0x0208D9E8 budget=200000 insns=46
  dispatches=1 pushes=1 returns=1 misses=0 fault_pc=0xFFFF0000
  cpsr=0x200000D3 mem_hash=0xB2B50AD4`. The 46 instructions match the recorded
  CTR-016 start case, so the glue reproduces the replay's semantics without the
  reference interpreter. The glue compiles standalone under
  `-Wall -Wextra -Werror` for ARMv6K; the linked ELF (`.text` 381,332 B,
  `.data` 7,800 B, `.bss` 5,253,960 B) passes `scripts/check_elf_audit.sh`
  with 0 instruction findings and exports one `g_cpu` plus the emitted table.
- Hardware evidence (2026-12-02, New 3DS XL, launch `cia`, build
  `5fc3bf5-dirty`): the owner installed `dist/dqix3ds-smoke.cia` (sha256
  `6b214e6d…c552989`) and returned the report. Its `smoke` object is
  `state=returned entry=34134504 insns=46 dispatches=1 pushes=1 returns=1
  misses=0 fault=5 fault_pc=4294901760 cpsr=536871123 mem_hash=2998209236`
  with `r0=48 r1=3 r2=3 r3=0 r13=36699904 r14=48 r15=4294901760` — every
  field, including CPSR and the 4 MiB memory hash, matches the host twin
  exactly. That is the first execution of recompiled DQ9 ARM9 code on
  hardware, and it validates the shared `g_cpu` (CTR-044), the bridge
  dispatch/return path (CTR-043) and the 4 MiB bus together.
- The same run re-passed the M1 gate on that binary: 600/600 frames, 0 missed,
  100.00% on time, mean 16.707 ms, budget 16.750 ms, 804 MHz, 0 audio
  underruns, `launch: "cia"`. Build id `5fc3bf5-dirty` is what the ELF
  recorded: it was linked before commit `4cc9351`, so the package identity is
  the artifact hash, not the source hash.
- Not claimed: game boot, a second function, interrupts, MMIO, overlay paging,
  rendering, or any performance figure for guest code. No ROM or SD access
  happened in the smoke run.
- 2026-12-04: the owner re-sent the same packet with "installed cia: yes".
  Every field matches the 2026-12-02 run (`build_id` `5fc3bf5-dirty`, 600
  frames, p50/p95/p99 16.750 ms, min 16.685, max 16.731, mean 16.707, 0
  missed, 100.00% on time, 804 MHz, 0 underruns, `smoke.insns` 46,
  `fault_pc` 4294901760, `mem_hash` 2998209236), so this is reproducibility
  of the report, not a second measurement. The packet carries a `smoke`
  object, so the package that ran is the smoke build
  (`6b214e6d…c552989`), not the tracked M1 `dist/dqix3ds.cia`.

### CTR-048 — Reset-path bus map: main-RAM mirrors and DS I/O
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-041,
  CTR-046.
- Goal: make the addresses the real ARM9 crt0 at `0x02000800` touches before
  its first `bl` real on the bus, and record what is still unmapped instead of
  handing guest code a fabricated zero.
- Implementation: `dq_bus` gained RAM aliases (`dq_bus_attach_ram_alias`: one
  backing store, extra guest windows); the IO table stays at 8 regions, which
  covers 2 I/O + 2 VRAM with room for the next device.
  `src/core/game_runtime.c` attaches `0x02400000`
  `0x02400000` as full 4 MiB aliases of the single main-RAM array, so the
  startup's SVC/IRQ/System stacks at `0x027E3FC0`/`0x027E3F7C`/`0x027E3B7C`
  *are* `0x023E*` and cannot diverge. `src/core/ds_mmio.c` models exactly the
  two registers the entry uses — VCOUNT (reads 0, writes counted as ignored)
  and IME (bit 0 only) — and every other offset in `0x04000000-0x04000FFF`
  faults. `src/core/ds_vram.c` maps palette RAM (`0x05000000`) and OAM
  (`0x07000000`) as 1 KiB stores with their `+0x400` mirror inside a 2 KiB
  region: writes read back, the mirror is the same bytes, and unaligned
  accesses fault like any I/O region.
- Evidence: `tests/test_memory.c` (alias read/write, unaligned and offset
  windows, overlap/table rejection in both attach orders),
  `tests/test_ds_mmio.c` (IME masking, VCOUNT polling, nine unmapped offsets
  faulting, duplicate attach), `tests/test_ds_vram.c` (palette/OAM storage,
  mirror as the same bytes, device independence, window bounds, unaligned
  fault) and `tests/test_game_runtime.c` (mirror aliasing, IME write, VCOUNT
  read, palette/OAM clears landing, DISPCNT/timer/LCDC faults, I/O and VRAM
  reset). Host suite 193,200 checks / 0 failures; the target ELF builds and
  audits clean (v6K/VFPv2, 0 findings) and the smoke twin still prints
  `mem_hash=0xB2B50AD4`, so the device digest stays comparable.
- Preflight: `tools/m2/reset_probe.c` + `scripts/check_m2_reset.sh` drive the
  decoded entry body's accesses through the real bus:
  `ok=10 fault=0 first_unmapped=none state=preflight`, and the word written at
  `0x027E3FFC` reads back at `0x023E3FFC`. With `--arm9` (Windows path — the
  probe is a native binary) it decodes the entry word `0xE3A0C301` as
  `mov ip, #0x04000000`. Entering `0x02000800` records
  `DQ_RUNTIME_FAULT_DISPATCH` at that PC: the dispatch layer is reached, and no
  bank row covers the reset path.
- Remaining: every address the entry body touches before its first `bl` now
  resolves, so the mapping work is done; nothing executed, because the probe is
  an access-sequence preflight and no generated bank covers the startup's call
  tree (CTR-050). Other VRAM banks (`0x06000000`) and the rest of the I/O page
  stay unmapped until a run needs them.

### CTR-049 — Palette RAM and OAM
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-048.
- Goal: map `0x05000000` (palette) and `0x07000000` (OAM) so the crt0's first
  two clears complete into real storage.
- Implementation: `include/dqix3ds/ds_vram.h`, `src/core/ds_vram.c`. Each is a
  1 KiB store inside a 2 KiB region where the second kilobyte mirrors the
  first by address wrap, so `0x05000410` and `0x05000010` are one byte pair and
  a word access that reaches the end of the store continues into the mirror.
  Accesses must be naturally aligned, as for any I/O region.
- Evidence: `tests/test_ds_vram.c` covers storage read-back, halfword entries,
  unaligned access faulting, the mirror in both directions, palette/OAM
  independence, window bounds (including the last mapped byte) and duplicate
  attach. `scripts/check_m2_reset.sh` now reports `ok=10 fault=0`,
  `first_unmapped=none`, so both clears in the entry body land in memory.
- Remaining: the 16-bit access rule is not enforced (byte and word accesses are
  accepted, because the startup uses a word fill), and LCDC VRAM
  (`0x06000000`), bank mapping and display effects are not modeled.

### CTR-050 — Emit a reset-path bank
- Owner: recompilation. Status: **verified-host** for the whole reset path,
  all 42 static initializers, their constructor call-tree closure and the
  ITCM module they call, out to `main` (2026-12-03; re-pinned and re-run
  on the real image 2026-12-04). Depends: CTR-016 tooling, CTR-046.
- Re-run after the shared-decoder `pop {...,pc}` / `blx rN` change
  (2026-12-04): **PASS** — compare registers/cpsr/memory/dispatch/
  completion/insns all PASS (523,055/523,055), stop `0x020C8D74`, 30
  dispatch entries, CTR-016 exact-size boundary PASS, ARMv6K compile
  PASS, `EXIT=0` (log `build/tmp/reset-gate.log`). The gate is the
  host C++ replay and does not use the Python decoder, so the closure
  change cannot move it — this confirms that.
- Goal: give `0x02000800` a generated body so the entry runs instead of
  dispatching to a miss.
- Done: `tools/ctr016/arm9_reset_seeds.json` (4 code-only functions: `Entry`,
  `func_02000954`, `func_02000a1c`, `func_02000ab0`) and `gen_wide_bank.py
  --entry`. Emitter result: `[finder] functions=4 (arm=4 thumb=0) indirect=4`,
  `[emit] bank 'arm9_block': 4 functions (1 body shard)`. Pinned tooling, no
  seed or pointer out of range reported. The `--config` path is now a tool
  input, replacing `HARNESS_START` as the only possible entry.
- **CP15 handling (the question this task asked):** the emitter does not
  refuse coprocessor instructions and does not inline them. It lowers them to
  runtime helpers: **26** `runtime_coproc_write` call sites (`mcr p15` — three
  cache-maintenance ones in `Entry` at `0x020008D4`/`D8`/`DC`, 23 in
  `func_02000ab0` for CR1/CR6/CR7) and **2** `runtime_coproc_read` sites in
  `func_02000ab0`. `msr cpsr` becomes **3** `runtime_msr_cpsr` calls, with a
  same-bank fast path inlined when the target bank is x86-style shared. Because
  the helpers are ndsrecomp runtime symbols, linking the harness fails with
  `undefined symbol: runtime_coproc_write/read`, `runtime_msr_cpsr` — expected,
  the harness supplies none of them.
- **Data-in-code exclusion (done):** the seed manifest records the pool under
  `unsupported`, `gen_wide_bank.py` validates it and renders `Entry` at its
  code-only `0x130` size, and the emitter now stops at `0x02000930`
  (`end = 0x02000930`). `0x02000944` is no longer decoded; the 26
  `runtime_coproc_write` sites are the three real cache writes in `Entry` plus
  23 in `func_02000ab0`, and `msr` still lowers to `runtime_msr_cpsr`.
- **Runtime helpers (done):** `runtime_msr_cpsr` merges the MSR byte mask,
  drops mode bits in User mode and switches banks through the CTR-042 state
  container; `runtime_coproc_write/read` treat CP15 CRn 7 (cache maintenance)
  as a documented no-op, because it cannot change game-visible bytes, and
  record `DQ_RUNTIME_FAULT_UNIMPLEMENTED` for any other CP15 access, which
  would reconfigure a memory map this runtime does not have;
  `runtime_exception_return` restores CPSR from SPSR and sets PC, with the
  User/System form setting PC only. Host tests cover all three.
- **Gate (done):** `tools/ctr016/runtime_shim.c` supplies the ABI on the
  comparison host, `--start`/`--stop` select and bound the bank, and the reset
  bank now links and runs: `compare: registers=PASS cpsr=PASS memory=PASS
  dispatch=PASS completion=PASS insns=PASS (18536/18536)` up to its first
  out-of-bank `bl` (`0x02000970`), ARMv6K attributes included. A `--stop` run
  also needed the DS I/O carve-out (`IME`/`VCOUNT`) in the harness bus.
- **Second pool (done):** `func_02000ab0` ends in `bx lr` at `0x02000B64`
  with a 12-target pool at `0x02000B68-0x02000B97`, so it is excluded the
  same way and emitted through `0x02000B68` (code size `0xB8`). The audit now
  also checks the `post-branch` form: the terminator must be a BX whose
  target register was loaded from the tail and points outside the function.
  Reset audit 2/2; the wide audit is still 20/20.
- **Extended past `0x02000970`:** the reset bank now also
  contains `func_02000970` (BIOS LZ77), `AutoloadCallback`, `func_02000B98`,
  `func_02000B9C`, `func_0200D890` and `func_0200EDC8` (10 functions).
  The harness fixture hands the crt0 a null LZ block (`0x02000BB4` = 0), so
  the decompressor returns through its own null guard, and the reference
  step bound is 2M. **The divergence was not a decoder or fixture bug:**
  the constructor table at `0x020EEB18` holds 42 game static initializers
  (`0x020E5920`…`0x020E68F4`), the bank dispatched to exactly the first
  word, and the earlier no-stop run compared that stop with an interpreter
  that kept running through game init to `0x020CADE0` (its writes were the
  recorded `0x02000181`   memory difference). Gate (2026-12-03):
  `tools/ctr016/check_reset_path.sh` regenerates the bank from the seeds,
  derives the expected count and stops both sides at the first out-of-bank
  call: 59 functions, `compare: registers=PASS cpsr=PASS memory=PASS
  dispatch=PASS completion=PASS insns=PASS (566914/566914)`. The stop
  (`0x020E59C8`) and the `entries=31` dispatch count are both derived from
  the no-stop run, not stored by hand. The reset path
  and the first initializer `__sinit_020e5920` (`0x020E5920`, 0xA8) run with
  its direct callees `_fadd`, `func_02012200`, `__register_global_object`
  and `func_02099898`; `func_0200f3a4` (`0x730`) and `func_020c99c8`
  (`0x84`) are seeded, so the stop advanced past both entries into the
  latter's calls; `func_020ca3b8` (`0x34`), `memset` (`0x14`) and
  `func_02001b2c` (`0xb0`) then advanced it past `0x0208660C` into game
  init. **Extent for the unlabelled `0x0208660C` (2026-12-03):** the pinned
  matching symbols give `func_0208660c size=0x16c addr=0x0208660c`, exactly
  filling the gap between the previous decomp symbol's end (`0x0208660C`) and
  the next (`0x02086778`); the matching source
  (`src/Combat/Main/func_0208660c.cpp`) confirms the body, so the extent is
  not invented. Seeding it and iterating the first out-of-bank call then
  resolved 39 more functions (`memcpy`, `InitPartyMemberData_02082828`,
  `InitModifiableCombatStats_020891cc`, `_Z19GetCurrentTimestampv`,
  `srand`, `_Z11GetBTRandomv`, `ClearSkillTable_0209a338`,
  `ResetGameSpeedAndDeltaTime_02010124`, …), one gate step per seed, until
  the derived stop was the **next initializer** `0x020E59C8`. Gate
  (2026-12-03): 59 functions, `entries=31`, `compare: registers=PASS
  cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS
  (566914/566914)`. Honest follow-ups: the finder reports `undefined=1`
  (one literal-pool word inside a newly seeded extent, not a comparison
  failure) and `emit` reports one body shard; both are open diagnostics, not
  claimed clean (both were closed in the next entry).
- **`undefined=1` was data, not code (found and recorded):** a scratch
  build of the pinned finder (tracked patch + one diagnostic print, then
  discarded) named it `pc=0x0200FAC4 fn=func_0200f3a4 word=0x3C888889`, the
  float `1/60`. The body ends at `0x0200FAB8` with `pop {…, pc}`, and the six
  words at `0x0200FABC`–`0x0200FAD3` are its literal pool
  (`0x00000964`, `0x020F33B4`, `0x3C888889`, `0xFFF801FF`, `0xC007FFFF`,
  `0x00000452`). The pinned `0x730` size includes that pool, so the finder
  walked into it; the audit loop had already stopped at the terminator. The
  range is now a recorded `unsupported` post-return pool, the tail audit is
  5/5, and the gate reports `undefined=0`. **Honest gap
  recorded:** `_fadd`'s pinned size `0x21C` does not contain its own `bmi
  0x0200CAB0`, and no symbol covers that address; the branch is not taken
  on this path, but a state that takes it would dispatch to unlabelled code.
  The generator enforces this: `gen_wide_bank.py --arm9` decodes every
  seed's `B` and refuses an undeclared in-body escape; `_fadd`
  (`0x0200B9C4` -> `0x0200CAB0`) is the only declared escape and is
  verified against the image (SHA-1 and size). BL/BLX are calls, not escapes:
  an earlier version counted them as escapes and recorded
  `func_02012200`'s `bl 0x0200F3A4` by mistake, which is why that record
  was removed when the target was seeded. The gate also derives its stop and
  runtime entry count from the dispatch-miss run.   **The closure is now banked:** a reference-only startup trace (635,917
  instructions to `main`, 4,850 distinct PCs) mapped executed PCs to their
  containing extents and added 112 functions; gate: 213 functions, tail audit
  51/51, derived stop `0x01FF96D4`, `entries=168`, `table=6111`, compare
  **623620/623620**, `undefined=0`. Entries 0–39 compare fully, entry 40
  (`0x020E6790`) up to its first ITCM call, entry 41 unreached.
- **ITCM module banked (done):** `tools/ctr016/itcm_reset_seeds.json` pins
  the 38 ITCM functions from `config/usa/arm9/itcm/symbols.txt`
  (`0x01FF8000`…`0x01FF9740`, `.text` `0x1740`, no in-module escapes)
  against the extracted autoload image (`itcm.bin`, 5,952 B, SHA-1
  `d76b5a10d7768f41072b041efecfd205e5df96e2`, source offset `0x0F2E60` of
  `arm9.bin`). `check_exact_size_boundary.sh --itcm-config/--itcm-bin` emits
  it as a second bank (`arm9_itcm`) with its own dispatch table;
  `harness.cpp` resolves either table (guarded by `-DCTR016_ITCM_BANK`) and
  `runtime_shim.c` gained the four user-bank/SPSR helpers the ITCM body
  calls. Gate (2026-12-03): derived stop `0x020D84F8`, `entries=563`,
  `[finder] functions=38 (arm=38 thumb=0) indirect=71 undefined=0`,
  compare **635597/635597** (+11,977 over 623,620), ARMv6K/hard-float
  attributes on both banks, tail audit 51/51. Entry 40's ITCM constructor
  and its ITCM callees now execute and compare.
- **ITCM closure seeded (done):** the ITCM's first ARM9 call is
  `func_020d84f8` (`0x020D84F8`, `0x2c`; `bl` to
  `_Z25CleanInvalidateCacheRangePKvj` `0x020C82F0` and to the already
  banked `VectorizedMemset` `0x020CA594`, both call-free and pool-free).
  `check_exact_size_boundary.sh`/`check_reset_path.sh` now document
  `--itcm-config/--itcm-bin/--expected-itcm-functions` and
  `DQIX_ITCM_BIN`. Gate (2026-12-03): 215 ARM9 + 38 ITCM functions,
  derived stop `0x020DFC2C`, `entries=565`, `table=6131`, compare
  **635728/635728** (+131), tail audit 51/51.
- **Last module-init constructors (done):** `StringList::StringList`
  (`_ZN10StringListC1Ev`, `0x020DFC2C`, `0x14`) tail-calls
  `StringList::Reset` (`0x020DFC40`, `0x2C`: `memset`, task id `-1`,
  `StringList::StopLoad`) and `StopLoad` (`0x020DFE88`, `0x38`) calls
  `BackgroundLoader::GetInstance` (`0x0202F798`, `0x10`) but skips
  `RemoveTask` (task id `-1`). `func_020d84f8`'s CP15 clean/invalidate
  is documented as a no-op on both sides in `CTR050_RESET_CLOSURE.md`.
  Gate (2026-12-03): 219 ARM9 + 38 ITCM functions, derived stop
  **`main` `0x02000C9C`**, `entries=567`, `table=6165`, compare
  **635917/635917** (+189), tail audit 51/51. The reset path is complete
  to `main`.
- **Game entry closure derived by trace (done):** a reference trace past
  635,960 instructions ran 100,000,000 steps and 5,111 distinct PCs
  without ever leaving the image: it settles in the interrupt/IPC zero-init
  poll at `0x020CADE0` inside `ZeroInitializeIPCCommandHandling`
  (`0x020CAD24`, `0x100`). Mapping the executed PCs to their containing
  extents cut the **14 SDK seeds that never execute** and added the **8
  functions the path does execute** (`SetInterruptHandler`,
  `EnableSpecificInterrupts`, `AcknowledgeSpecificInterrupts`,
  `func_020c8548`, `func_020c862c`, `func_020c86d4`, `func_020c86e8`,
  `ZeroInitializeIPCCommandHandling`) — 236 ARM9 functions. Seeding the
  poll body itself hangs the miss run (no dispatch miss ever returns;
  measured and killed), so it stays the stop. Gate (2026-12-03): derived
  stop `0x020CAD24`, entries=578, table=7203, compare
  **636147/636147** (+187), finder `undefined=2`. The next boundary is
  the interrupt/VBlank status the poll waits on: a device/frame fixture,
  not seedable code. Overlay code (`0x0218B5A0`…`0x022A2180`, first
  transfer `0x021D8E1C`) remains behind it.
- **I/O model + two sub-boundaries (done, documented):** the harness now
  implements the documented bus model (VCOUNT + IME only; every other I/O
  address recorded as unmapped, per `docs/re/ARM9_ENTRY.md` §4) and no
  longer fabricates IPCSYNC/IE/IF/DISPSTAT or delivers IRQs. The IPC init
  is compared as two exact sub-boundaries: A `0x020CAD24 → 0x020CADA4`
  (loop top, in-bank stop) and B through the poll to the first undocumented
  device — `unmapped io: addr=0x04000100 pc=0x020C8D74`, compare
  **561027/561027**, registers/cpsr/memory/dispatch/completion/insns all
  PASS. The poll is a timing wait on the IPC peer (queued), not seedable;
  the gate script now derives the device-boundary stop and the entry count
  from that run (`docs/re/CTR050_IO_FIXTURE.md`).
- **Re-pinned to the real image (2026-12-04):** OA-017 replaced the old
  1,000,984 B pin with the `dsd` extraction of the same dump
  (`c7bd3a50…`, 994,912 B) and the gate PASSes: 236 ARM9 + 38 ITCM
  functions, derived stop `0x020C8D74` (the first undocumented device
  `0x04000100`), `entries=30`, `table=7203`, compare
  **523055/523055**, finder `undefined=2`. The earlier
  636,147-instruction runs above were on the old pin and are not
  reproduced here.
  The one-bank `[[code_copy]]` route was rejected: the finder's cross-section
  validation refuses entry points outside `[program]` (`config.cpp:389`), and
  discovery (`authoritative_entry_points = false`) banks the entire 4,738-body
  static graph instead of the executed closure.
- **Survey of the closure (read-only):** `docs/re/CTR050_CTOR_TABLE.md`
  records all 42 initializer addresses/sizes, their post-return pools, and
  their first calls. The 41 unbanked entries do not call each other: they are
  41 separate closures sharing `_fadd` (42 sites), `__register_global_object`
  (12) and `__cxa_vec_ctor` (`0x0200EE94`, 3), with 26 distinct targets in
  total (24 outside the bank) and 8 tail-call veneers. The cost is breadth,
  not depth; calls were only scanned in each first 12 instructions, so the
  counts are lower bounds.
  Record: `docs/re/CTR050_RESET_CLOSURE.md`.
- **Second initializer seeded, and both diagnostics closed (2026-12-03):**
  `__sinit_020e59c8` (`0x020E59C8`, `size=0xac`) is pinned in both
  references (`symbols.txt` line 6169 decomp, line 6209 matching; matching
  `delinks.txt` `.init start:0x020e59c8 end:0x020e5a74`), so no extent was
  invented. Its in-extent literal pool `0x020E5A60`–`0x020E5A73` is a
  recorded `unsupported` post-return pool (5 distinct PC-relative loads).
  Gate: 60 functions, derived stop `0x0201C014` (its own `bl`),
  `entries=32`, `compare: ... insns=PASS (567131/567131)`.
  **`undefined=1` finds its cause:** a scratch build of the pinned finder
  (tracked patch + one diagnostic print in `/tmp`, then deleted; the
  reference checkout stayed clean) printed
  `_Z10SeedRandomP6Randomy pc=0x02074264 word=0x6C078965`: the pinned
  `0x38` size includes a 3-word pool at `0x02074264`–`0x0207426F` after
  `bx lr` at `0x02074260` (next function `_Z11GetBTRandomv` at
  `0x02074270`). Recorded as a post-return pool (3 loads), so the finder now
  reports `undefined=0` and the tail audit is 7/7. **Correction:** the
  `1 body shard` in the emit line is `emitted_shards`, the number of emitted
  body C files (one because the gate passes no `--shards`), not a defect.
  Next target: the third initializer `0x020E5A74`.
- **Third initializer seeded and the indirect sites classified
  (2026-12-03):** `__sinit_020e5a74` (`0x020E5A74`, `size=0x88`) is pinned
  in both references (`symbols.txt` lines 6170/6210; matching `delinks.txt`
  `.init start:0x020e5a74 end:0x020e5afc`); its pool
  `0x020E5AF4`–`0x020E5AFB` is a recorded post-return exclusion (2 loads).
  Gate: 61 functions, stop `0x0201C014`, `entries=32`,
  `567131/567131`, `undefined=0`.
  The finder's `known-unreachable=2` were literal pools decoded as PC
  writes: `GetMACAddress_020c99ac`'s post-branch pool
  `0x020C99C0`–`0x020C99C7` (`rsbseq pc, pc, #…` → `0xFDF45A34`) and
  `func_020c99c8`'s `0x020C9A48`–`0x020C9A4B` (→ `0xFDF3E5B0`);
  `InitPartyMemberData_02082828`'s pool `0x02082CCC`–`0x02082CDB` was one of
  the unknowns (`and pc, lr, #120`). All three are recorded exclusions now,
  so `known-unreachable=0`, `unknown=14` and the tail audit is 11/11.
  The 14 are genuine dynamic transfers: six in-function computed switches
  (`add{pl,ls} pc, pc, Rn, lsl #2` in `func_02001bdc`, `func_02003418`,
  `_s32_div_f`) whose targets are inline case labels inside the bank,
  seven `blx r9` callbacks in `func_02003418` (`r9 = r0`, the caller's
  function pointer) and one `blx r0` in `func_0200edc8` walking the
  surveyed constructor table `0x020EEB18`.
  Next: the fourth initializer `0x020E5AFC`.
- **Fourth initializer seeded; the compare total is execution-bounded
  (2026-12-03):** `__sinit_020e5afc` (`0x020E5AFC`, `size=0x2c`) is pinned
  in both references (`symbols.txt` lines 6171/6211; matching `delinks.txt`
  `.init start:0x020e5afc end:0x020e5b28`); its pool
  `0x020E5B1C`–`0x020E5B27` is a recorded post-return exclusion (3 loads).
  Gate: 62 functions, stop `0x0201C014`, `entries=32`,
  `567131/567131`, `undefined=0`, tail audit 12/12.
  **Why 60 → 61 grew the total by 217 and 61 → 62 by 0:** `harness.cpp`
  runs the reference until `PC == g_stop` and compares `gen.insn_count`
  with `ref.steps`, so the total is executed instructions, not static
  coverage. The stop `0x0201C014` is the `bl` target inside
  `__sinit_020e59c8`, which therefore never returns to the constructor
  loop; `__sinit_020e5a74` and `__sinit_020e5afc` are never entered.
  **Emitted, not pruned:** pruning only runs behind
  `--prune-preceding-owned` (plus `--validate-live-bytes`), which the gate
  does not pass. The kept generated bank has both bodies and the dispatch
  index grew 3,214 → 3,222 rows, exactly the fourth initializer's
  `0x20 / 4 = 8` emitted instructions. So the new seeds are emitted and
  indexed but uncompared until the stop passes the call that ends the
  current window.
  Next: the fifth initializer `0x020E5B28`.
- **Stop call seeded; window advanced four instructions (2026-12-03):**
  `func_0201c014` is pinned at `0xd4` in both references (matching
  `delinks.txt` `.text 0x0201c014–0x0201c0e8`); its pool
  `0x0201C0D8`–`0x0201C0E7` is a recorded post-return exclusion (4
  loads). Gate: 63 functions, stop `0x0203247C`
  (`SafeAllocator::ResetAllocatorPointer`), `entries=32`,
  `567135/567135` (+4), `undefined=0`, tail audit 13/13. The seed extends
  the window by `push; mov; add; bl` and not to the initializers: the
  constructor has 12 distinct out-of-bank calls and never returns to
  `__sinit_020e59c8`, so entries 2 and 3 stay emitted-but-uncompared.
  **Startup distance:** the 42 initializers total 4,108 bytes (`0x100C`);
  4 are banked (520 bytes) and 38 remain (3,588 bytes, `0xE04`), of which
  only entries 0 and 1 execute in-window. Startup code (crt0, reset path,
  `__do_global_ctors`) is banked and executed; the rest is tree closure
  over the shared constructors (`_fadd` 42 sites,
  `__register_global_object` 12, `__cxa_vec_ctor` 3; 26 distinct targets,
  a lower bound).
- **All 38 remaining initializers banked (2026-12-03):** four read-only
  subagents surveyed rows 4-13, 14-23, 24-33 and 34-41 against both
  reference symbol tables and the matching delinks, then the entries were
  applied in one batch. Gate: **101 functions**, 51 unsupported extents,
  `undefined=0`, exact-size boundary PASS, tail audit **51/51**, stop
  unchanged at `0x0203247C`, compare unchanged at `567135/567135` because
  entries 2+ still aren't reached. Rules and corrections: dotted pinned
  symbols are sanitized by `.` -> `_` (`__sinit_LightingManager_cpp`,
  `__sinit_AtmosphericEffect_cpp`, `__sinit_LightingInfo_cpp`,
  `__sinit_GPC_cpp`); the independent audit caught rows 9 and 11 (0x14
  veneers) as 2 distinct pool loads, not 1; rows 8 and 11 are pinned only
  by the matching delinks (no matching symbol, extents confirmed); rows 34,
  37, 38, 39 and 41 have no matching delinks but both symbols agree on
  the size; row 40 calls below the load base (`0x01FF96FC`,
  `0x01FF9718`), so those stay as stops. All 42 initializers are now
  banked. Still open: comparing them needs the constructor call-tree
  closure past `SafeAllocator::ResetAllocatorPointer`.
- **Constructor call-tree closure banked (2026-12-03):** a reference-only
  startup trace (635,917 instructions to `main`, 4,850 distinct PCs) mapped
  executed PCs to their containing symbol extents and added 112 functions
  (213 total). Gate: **213 functions**, 51 unsupported extents, tail audit
  51/51, derived stop `0x01FF96D4`, `entries=168`, `table=6111`,
  **compare 623620/623620** (from 567,135; entries 0–39 compared fully,
  entry 40 up to its first ITCM constructor call, entry 41 unreached),
  `undefined=0`, indirect `resolved=18 known-unreachable=0 unknown=17
  stored_ptr_seeds=10`, ARMv6K hard-float exact-size boundary PASS.
  Corrections: `BL`/`BLX` are calls, not escapes — 32 mistakenly scanned
  escape rows were removed, leaving `_fadd`'s `bmi 0x0200CAB0` as the only
  real escape. Next: the ITCM module (`config/usa/arm9/itcm`,
  `0x01FF87A4`…`0x01FF9718`) is a separate game image; comparing past
  `0x01FF96D4` needs it banked with a fixture that copies it to its
  execution address.

- **Constructor identity settled (2026-12-04, static):** the pinned
  manifests make the stale "generated `0x020E5920`, interpreter
  `0x020CADE0`" note a desynchronised stop, not a target disagreement:
  `delinks.txt` has `.init start:0x020e5920`, `symbols.txt` has
  `__sinit_020e5920 kind:function(arm,size=0xa8)` and `relocs.txt` has
  `from:0x020eeb18 kind:load to:0x020e5920`, so the table's first word
  resolves to the first constructor; `0x020CADE0` is `0x020CAD24 + 0xBC`
  inside `ZeroInitializeIPCCommandHandling`, the IPC poll body, not a
  constructor. `Entry` reaches the walk at `0x02000910`
  (`bl 0x0200EDC8`) and transfers by `bx r1` to `0x02000C9C` at
  `0x0200092C`. No seed or emitter change is justified by this: the gate is now re-pinned
  to the real image (`c7bd3a50…`, OA-017) and PASSes here (236 ARM9 + 38
  ITCM functions, stop `0x020C8D74`, 30 dispatch entries, 523,055
  instructions). The recorded 561,027 is not reproduced and stays
  unexplained.

### CTR-021 — NitroFS/FNT parser validated on the owner dump
- Status: **verified-host** (2026-12-02). Depends: OA-001
  (resolved).
- Implementation: `tools/dqixfs.py` parses the FNT directory tree, FAT extents
  and ARM9 overlay table per GBATEK, rejecting overlapping/out-of-range file
  ids, unknown directory ids, invalid name bytes, cycles and truncated tables.
  `--summary` is safe to share (no names beyond directory level, no contents);
  `--list`/`--json` stay local.
- Evidence: owner runs on the real USA dump parsed the full tree and overlays
  (fingerprint `670ab88c…f614`) and showed zero overlapping extents, so the
  parser is no longer guessing and the extents are trusted.

### CTR-033 — GPC2 archive reader and block decompression
- Owner: RE. Status: **verified-host**. Depends: CTR-032.
- Goal: read the `data/scenario` `.gp2` containers (791 of 983 files) and the
  compression they use, without moving contents.
- Implementation: `tools/l5compress.py` (raw/LZ10/Huffman/RLE from the GBA BIOS
  formats) and `tools/dqixgpc.py` (header, table, names, entry extents, methods;
  `--rom … --only …` aggregates across a ROM subtree). Host tests cover raw and
  block-wrapped archives, LZ10 back-references, RLE runs, rejection and CLI.
- Evidence (owner runs): 791/791 archives, 43,510 entries, 0.46
  stored/expanded; 34,683 LZ10 / 7,044 RLE / 1,783 `huffman8`. `--verify`
  decoded all 43,510 with 0 failures, validating every method on real data.
  The two 0x1C-byte archives are confirmed empty (zero count, empty blocks) and
  are counted as empty, not failed.
- Extraction: `--extract DIR` writes decoded entries under
  `DIR/<archive stem>/<entry name>` with a SHA-256 manifest, locally only.
- Review: dropped the redundant `empty` field (an archive with no entries is
  already empty), the unused longest-name stat and a needless local.

### CTR-037 — Script bytecode reader
- Owner: RE. Status: **verified-host** on the whole real scenario tree.
  Depends: CTR-036.
- Implementation: `tools/dqixscript.py` walks the instruction stream, requires
  the walk to end at or before `dataOffset` (0-12 bytes of `0xFF` padding to a
  16-byte boundary), validates string offsets and NUL terminators, and reports
  instruction/opcode/parameter/string-reference totals. `--dir`/`--rom`
  aggregate, skipping `.nat` files and the extraction `manifest.json`; no
  string is decoded or printed.
- Evidence (2026-12-02, full local aggregate over the extracted tree):
  43,395/43,395 scripts parse with 0 failures; 206,545 instructions (1-206
  per script, median 2); 8 distinct opcodes; 621,955 int / 231,790 string / 0
  float parameters; 231,790 string references and 9,040 null references;
  72,593,796 data bytes.
- Format details only real data revealed: `dataOffset` is 16-byte aligned and
  the 0-12 bytes before it are `0xFF` (the earlier "ends exactly at
  `dataOffset`" rule rejected 35,036 scripts); `0xFFFFFFFF` is the "no string"
  sentinel (75 `Header_*` scripts).
- Remaining: opcode semantics (CTR-038).

### CTR-036 — NAT string-list reader
- Owner: RE. Status: **verified-host**. Depends: CTR-032.
- Implementation: `tools/dqixnat.py` reads the control bitfield, the 8-byte
  table and the NUL-terminated string section, validates the declared size,
  every offset and terminator, and reports counts, lengths, empty strings,
  index range and trailing bytes. `--dir` scans extracted `.nat` files; string
  contents are never printed. Host tests cover parsing, a bad offset and CLI.
- Evidence (owner run): 115 files, 3,495 entries, 352,310 string bytes
  (lengths 0–808, 150 empty, indices 0–10000). Supplementary text only.

### CTR-034 — NARC archive reader
- Owner: RE. Status: **verified-host**. Depends: CTR-032.
- Implementation: `tools/dqixnarc.py` parses the header and BTAF/BTNF/GMIF
  chunks, walks the FNT tree (numeric fallback), validates extents/ids/cycles/
  names, and offers summary, `--list` and `--json`. Host tests cover a synthetic
  archive with a sub-directory, rejection and the CLI.
- Remaining: the aggregate over the 76 NARCs needs the ROM path, which is not
  set on this machine.

### CTR-035 — SB2 (`.stb`) reader
- Owner: RE. Status: **verified-host — container parser only** (2026-12-02);
  bytecode is still blocked. The documented Level-5 `.stb` is a different
  engine's bytecode and `Script::FileHeader` has no such magic, so the 33 files
  cannot be executed or decoded as Script streams yet.
- Evidence (2026-12-02): `docs/re/SB2_PROBE.md` records 33 files, 1,097,248
  bytes, a fixed 0x40 header, `data_offset = 0x40 + 8 * table_count`, 140/140
  absolute table offsets in range, and the one `title_gyalel.stb` entry-offset
  exception. `tools/dqixsb2.py` validates the header, table bounds/alignment,
  duplicate ids and the separate entry offset without exposing payload bytes;
  22 synthetic tests in `tools/tests/test_sb2.py` pass, and a structural scan
  reports 33/33 files, 140 entries, 0 failures.
- Record-boundary test (2026-12-02): `tools/dqixsb2_records.py` enumerates all
  173 records (140 table targets + 33 entry points) and asks whether one
  uniform inline subheader plus a length or count field predicts every span.
  Best coverage is 2/173, so the record-boundary model is **rejected** and
  CTR-035 stays container-only. The run also pinned the prefix rule
  mechanically: word 0 is a **data-region-relative** pointer
  (`start - data_offset + 56`); treating it as a constant 56 matches only the
  32 records at the data base, while the relative rule verifies 173/173. 8
  synthetic tests in `tools/tests/test_sb2_records.py`.
- Record-enumeration model (2026-12-02): a record's boundary is found by its
  own 14-word prefix, not by a length field. For every declared start `s` the
  next record begins at the smallest 4-byte-aligned `o > s` in the same data
  region with `u32(o) == (o - data_offset) + 56`, `u32(o+4) == 0` and
  `u32(o+12..o+52) == 0` (word 2 left free), or at EOF when none exists.
  Coverage: 173/173 declared starts match, 0 matches outside the declared set
  in 1,094,016 data bytes, 140/140 successor predictions land on the declared
  next start, and 33/33 last records have no successor. Both components are
  load-bearing — dropping the zero words yields 1,152 false matches. Verdict:
  **accepted as a record-boundary/enumeration model**, superseding the rejected
  header-length reading (2/173). It also corrects the earlier "793,152 bytes
  precede the first target" claim: that was the byte count outside table-target
  intervals, not a prelude; the chain starts at the data base in 32/33 files
  and only `title_gyalel.stb` has a 69,468-byte prelude. `--model rescan`
  selects it; 6 new synthetic tests keep the rejected model's behavior
  unchanged.
- Remaining: the body encoding is still unknown. CTR-035 does not claim a
  bytecode reader or execution until an intra-record model (for example whether
  the increasing 4-byte values are data-relative offsets that stay inside their
  own record) is established and has a synthetic regression test.

### CTR-032 — Scenario container structure probe
- Owner: RE. Status: **verified-host**. Depends: CTR-021.
- Goal: learn the `data/scenario` container shape without moving content.
- Implementation: `tools/dqixprobe.py` (directory or ROM subtree) reports
  count, size distribution, alignment, 4-byte magic/trailer counts and u32
  field classes; it prints no contents beyond a 4-byte magic. Host tests cover
  aggregation, field classification, ROM filtering and empty input.
- Remaining: the scenario-slice report (field classes) decides the next parser
  step; it can now be run locally over the extracted tree.

### CTR-025 — Pin CI inputs
- Status: **accepted** for actions; execution deferred with OA-003 (2026-12-04);
  devkitARM image digest still open.
- Done: checkout/devkitpro actions pinned by commit
  (`11d5960a…`, `a26af69b…`, `ea165f8d…`); token permissions `contents: read`;
  xpack archive verified by sha256 in the workflow.
- Remaining: pin the identified image digest in CI and confirm a real Actions
  run. GitHub now binds the workflow, but jobs are stopped before their first
  step by the account billing lock; local checks remain the gate until then.
- Evidence: `.github/workflows/ci.yml`; run `46888529622` created both real
  jobs but zero steps, with the billing-lock annotation (OA-003).

## Record maintenance

### CTR-026 — Resolve libctru license provenance
- Owner: coordinator. Status: **accepted** for the pinned source (2026-12-02).
- Finding: libctru commit `0347d0da689131a650edee476022ebc64c6cebba` is Zlib
  licensed; the notice is in `README.md`, not a standalone LICENSE file. The
  full text, evidence URLs and distribution obligation are in
  `docs/re/LIBCTRU_LICENSE.md`; `REUSE_MATRIX.md` records the dependency.
- Remaining: the image-provided libctru has no local README/LICENSE or Git
  revision, so its exact version is still a traceability gap; no different
  terms were found. Ship the upstream notice in third-party credits.

### CTR-027 — Record primary ARM architecture references
- Owner: RE. Status: **accepted** (2026-12-02).
- Finding: `docs/re/ARM_REFERENCES.md` maps the ARM11 MPCore TRM (DDI 0360F
  r2p0), VFP11 TRM (DDI 0274H r1p5), AAPCS32 2026Q3 and ARM DDI 0406C Appendix
  L to the project claims. `HARDWARE_CONSTRAINTS.md` now cites primary sources
  for the architecture/ABI rows and marks 3DS integration values (clock,
  memory sizes, core policy, tick frequency) as unverified platform inputs.
- Remaining: no standalone public ARMv6K architecture manual was found; the
  MPCore TRM plus Appendix L are the pair used. The no-NEON claim is supported
  by the feature list and the project instruction gate, not one explicit
  sentence.

### CTR-028 — Overlay table parser validated on the owner dump
- Owner: RE/recompiler. Status: **verified-host** (2026-12-02).
  Depends: OA-001 (resolved).
- Implementation: `tools/dqixoverlay.py` parses the 32-byte entries referenced
  by header offset `0x50`, validates header/FAT/bounds, duplicate ids, RAM/BSS
  overflow, reserved flags, stored-vs-FAT size, and SInit containment/overlap;
  `--json` emits structural metadata only. `tools/tests/test_overlay.py` has
  16 synthetic tests.
- Evidence: owner USA dump has 35 entries, ids 0-34, all compressed, table
  SHA-256 `01cfc6e0…8007`, structural fingerprint `d440ec01…1309`. Four
  0x20-byte entries (ids 7, 18, 22, 32) explain the `35 - 4 = 31` large-overlay
  subset; 31 is not a second table count. Record: `docs/re/OVERLAY_TABLE.md`;
  `docs/re/FUNCTION_MAP.md` now links the resolved count.
- Acceptance met: parser tests plus real-dump counts/hashes; no game data
  committed.

### CTR-029 — CIA package and QR install path
- Owner: coordinator. Status: **accepted**. Installed via FBI QR and booted on
  a New 3DS XL (`launch: "cia"` in the report, build `e3626a3`).
- Context: the owner asked whether a QR code can install the app. A 3DS QR
  code is only a URL that FBI fetches for a `.cia` file. It cannot install a
  `.3dsx`, cannot add homebrew to an unmodded console, and cannot host files.
- Prerequisites: (1) owner's console already runs FBI/CFW; (2) a CIA built with
  makerom/bannertool (neither ships in the devkitARM image; fetch, pin and
  record their digests); (3) a public HTTPS URL, i.e. a repository and release
  the owner explicitly authorises.
- Non-goals: publishing anything without explicit owner authorisation; putting
  game data in any package.
- Evidence: `dist/dqix3ds.cia` (148,416 B, build `e3626a3`, sha256
  `d0a26e8d…3139`) built by makerom 0.19.0 from the linked ELF with
  `packaging/dqix3ds.rsf`; SMDH icon
  from `packaging/make_icon.py`; QR (version 5, ECC M) at
  `dist/qr-install.png`; hosted preview at
  `https://dqix-3ds-test-install-80nx6c-preview.freebuff.site/dqix3ds.cia`
  (verified byte-identical to `dist/`). Title ID `0x000400000F093300`.
- Install observed via FBI QR on a New 3DS XL (report `launch: "cia"`, build
  `e3626a3`); uninstall path documented in INSTALL.md. Status accepted for the
  test package.
- Banner: deferred to release polish (ADR-009). No maintained banner tool was
  reachable (`Steveice10/bannertool` is gone; no root to build one). Must be
  solved before a release package, not before M2.

### CTR-030 — Explain and, if possible, remove the v7 ELF attribute
- Owner: toolchain. Status: **verified-host** for the current-source fix
  (2026-12-02); the exact shipped `dist` ELF remains absent and unaudited.
- Finding: our objects, `crt0.o` and every libctru member are tagged `v6K`, but
  a minimal hello-world link and the M1 ELF both merge to
  `Tag_CPU_arch: v7` / `Thumb-2`. devkitARM 16.1's libgcc multilib contains
  v7-tagged members such as `_sync_dmb.o`.
- Reproduction (2026-12-02): the shipped `dist/dqix3ds.elf` and link map are
  absent from this checkout (dist has `.3dsx`/`.cia` only), so an isolated
  same-source/devkitARM-16.1 link was audited instead. It merges to v7/Thumb-2;
  the only v7 input is
  `armv6k/fpu/libgcc.a(_sync_dmb.o)`, pulled for
  `__sync_synchronize_dmb`, and its `dmb` section is discarded. The reproduced
  ELF has four `clrex` (ARMv6K) and zero unsafe instruction findings.
- Tool: `tools/elfattr_audit.py` parses `readelf -A/-h/-S` and scans
  `objdump -d`; it warns on the known v7/Thumb-2 merge and uses a default-deny
  ARMv6K/VFPv2 allowlist, so unknown mnemonics, undecoded `.inst`, `.w`,
  `addw`/`subw`/`pldw`, NEON data-type forms, and   `q0`-`q15`/`d16`-`d31`
  operands fail; non-ELF/non-ARM input and nonzero tool exits also fail closed.
  `tools/tests/test_elfattr_audit.py` has 20 tests, including a synthetic
  compiled ARM object and its real `objdump` output. CI runs
  `scripts/check_elf_audit.sh`: the host job requires the fixture to be rejected
  with exactly two operand findings, and the target job requires the linked
  `dqix3ds.elf` to pass. The current-source local link recorded above also
  passes the same checker.
  Record: `docs/re/ARM_ATTRIBUTES.md`.
- Fix (2026-12-02): `3dsx.specs` includes `sync-dmb.specs`, whose
  `--defsym=__sync_synchronize=__sync_synchronize_dmb` pulls the v7-tagged
  libgcc member even when no code calls it. `src/ctr/sync_armv6k.c` now defines
  `__sync_synchronize_dmb` with the ARMv6K CP15 DMB instruction
  (`mcr p15, 0, r0, c7, c10, 5`), and the Makefile keeps it alive with
  `-Wl,--undefined=__sync_synchronize_dmb`. A clean `make` build in the
  devkitPro MSYS shell produced a 1,212,616-byte ELF (sha256 `668e9e…3f2e`)
  that merges to `Tag_CPU_arch: v6K` / `Thumb-1`, has no `_sync_dmb.o` map
  member, and passes `scripts/check_elf_audit.sh` with 0 instruction findings.
  The local function disassembles to `mov r3,#0; mcr 15,0,r3,cr7,cr10,{5};
  bx lr`. An isolated same-flags link (1,210,412 B, sha256 `c708b454…b5bf`)
  produced the same attributes as a cross-check.
- Historical pre-fix build: 1,212,008 B, sha256 `10be748f…557c`, v7/Thumb-2
  merge from `_sync_dmb.o` whose `.text` section was discarded. The exact
  shipped `dist/dqix3ds.elf` remains absent, so that artifact is still not
  audited; the current-source fix does not retroactively prove it.
- Remaining: preserve/link the exact shipped artifact before claiming its tag;
  pinned libctru/libgcc source rebuild remains blocked by absent local checkouts
  and package-host 403s. The instruction scan remains the execution gate.

## Blocked

### CTR-062 — Replay the reset path on this machine
- Owner: RE. Status: **verified-host** (2026-12-04): `dsd` v0.12.1
  extracted the real USA image with no BIOS (CTR-070), OA-017 re-pinned the
  gate to it (`c7bd3a50…`, 994,912 B), and the gate PASSes here — 236 ARM9
  + 38 ITCM banked functions, derived stop `0x020C8D74`, 30 dispatch
  entries, 523,055 instructions, all checks PASS. Depends: CTR-050 (the
  gate), CTR-061.
- Goal: re-run the CTR-050 reset-path gate here so the banked
  `verified-host` result (236 functions) is reproducible locally, then keep
  extending the closure.
- Finding (2026-12-04): the old pin was not an extraction of these dumps.
  The pins' 1,000,984 B is 0x17B8 inside BSS (`bss_start` 0x020F2E60,
  `bss_end` 0x02154F60), because the size was read from
  `data_020f4618`, a BSS symbol in the USA map. The real image is
  994,912 B (`0xF2E60`), SHA-1 `c7bd3a50…`. The ITCM manifest's
  `source_start 0x20F2E60` was wrong for the same reason: the ARM9 image
  does not embed the ITCM, and `dsd` extracts `itcm.bin` separately.
- The gate script now derives its stop from the unmapped-IO access
  (`0x020C8D74`, the first undocumented device `0x04000100`) when the two
  banks cover the whole path and no dispatch miss occurs. The poll body
  stays unseeded.
- The recorded 561,027-instruction count is not reproduced by the re-pinned
  run (523,055) and stays unexplained. The ITCM bank's own identity
  (`d76b5a10…`) is unchanged and verified.
- Implementation (trimmed 2026-12-04 to the exercised path):
  `tools/dqixarm9.py` reads the ROM header fields and takes the
  uncompressed image region, refuses a BLZ-looking stream (its decoder was
  never exercised, so it is not kept), and writes the ITCM slice only with
  explicit `--itcm-offset/--itcm-size` because the manifest offset is a BSS
  address. The CLI refuses repository paths for `--out`. `tools/tests/
  test_arm9.py` has 7 host tests; the Python suite passes. On this dump
  `--verify-only` reports the image digest and `--itcm` refuses the span
  instead of writing a wrong image.
- Acceptance: `DQIX_ARM9_BIN=<image> DQIX_ITCM_BIN=<itcm.bin>
  tools/ctr016/check_reset_path.sh` PASSes here with the image that
  hashes to `c7bd3a50…`; the generated bank still matches the interpreter
  per function.

### CTR-070 — Reproduce the reset-path ARM9 with `dsd`
- Owner: RE. Status: **verified-host** (2026-12-04). Depends: CTR-062.
- Goal: produce the image the gate wants from the owner's own dump,
  without asking for a BIOS.
- Answer: `dsd` v0.10.2 and v0.12.1 (`AetiasHax/ds-decomp` releases,
  downloaded into ignored `build/tmp/dsd/`) run
  `dsd rom extract --rom <dump> --output-path <dir>` here with no
  `--arm7-bios` argument, because these dumps report `encrypted: false,
  compressed: true` (`arm9/arm9.yaml`). Each region yields
  `arm9/arm9.bin` 994,912 B (0xF2E60) — USA `c7bd3a50…`, EUR
  `6ffb5099…`, JPN `ec468271…` — plus `itcm.bin` 5,952 B (`d76b5a10…`,
  the recorded ITCM hash), `dtcm.bin` 96 B and all 34 overlays. The
  decomp's own README asks for a *decrypted* base ROM and only wants
  `arm7_bios.bin` to rebuild a byte-accurate ROM (its CI hashes that
  file), so extraction never needed one.
- Evidence on the real image: the tail audit still matches the 20
  hand-recorded extents with **0 differences** inside the hand window
  `0x0208C000-0x0208E800` (in the reset window it is `matched=0
  differences=20`), and the closure is
  re-derived under the 2026-12-04 `pop {...,pc}` return fix (current set
  and cross-checks in `docs/architecture/M2_COVERAGE.md`).
- Finding: the gate's old pin (`cfd42445…`, 1,000,984 B) was no
  extraction of these dumps. 1,000,984 is 0x17B8 past the 994,912-byte
  image and lies inside BSS (`bss_start` 0x020F2E60, `bss_end`
  0x02154F60), so the earlier "module end" reading came from
  `data_020f4618`, a BSS symbol.   The record's old closure figure also counted one unaligned Thumb-bit
  literal target (`func_020c1265` at 0x020C1265) as an ARM body;
  `reach_closure.py` now skips an unaligned start and reports the count. OA-017 re-pinned the gate to the real image
  (`c7bd3a50…`, 994,912 B) and it PASSes (236 ARM9 + 38 ITCM
  functions, stop `0x020C8D74`, 30 dispatch entries, 523,055
  instructions), so CTR-062 is verified-host again; CTR-069's closure is
  derived from the real image (below), not from a pin change.

### CTR-069 — Derive recompiled coverage on the real image
- Owner: RE. Status: **verified-host** (2026-12-04): `reach_closure.py`
  follows the zero-terminated initializer table at `0x020EEB18` (42
  targets, `--no-constructors` turns it off), clamps each body at its
  decomp symbol end (`--symbols`; `--no-clamp-symbols` turns it off) and
  follows a named function pointer passed in `r0`-`r3` at a `bl`/`blx`
  (`--no-pointers` turns it off), so the closure is 586 functions /
  12,896 instructions at depth 12 (max depth 9) and **all 236** of
  CTR-050's reset-bank functions are inside it (`ratio=40.3%`,
  `banked-not-reachable=0`). Depends: CTR-062 (verified-host), CTR-066,
  CTR-067.
- Goal: make the reachable set match what the reset path executes, then
  seed what is missing.
- Depth finding (recorded): when the 42 table targets are roots at depth
  0, the maximum depth falls from 10 to 9. Measured with `walk`: 36 of
  the 348 shared direct bodies change depth and none rises; the two
  direct depth-10 bodies (`0x0200CDA0`, `0x0200D158`) are at depth 7 in
  the table set. Depth is a discovery distance from the nearest root,
  not a code property, so a shorter maximum does not mean less code
  (instructions rise from 8,420 to 12,896). The table-plus-pointer set
  is not a superset of the direct set (3 direct-only, 238 table-only,
  348 shared): a body decoded from a table root can run into an
  earlier-started body. Before the return fix and symbol clamp the same
  comparison was much worse (100 direct-only, 278 table-only, 1,337
  shared) because a body that ran past a return also carried the clamp
  target's own edge.
- Pointer-model finding (2026-12-04, recorded): the 10 that remained
  were reached through **data**, not branches. `func_02003C3C`,
  `func_0201C0E8`, `func_02028CCC`, `func_0203BE64`,
  `Model3D::Model3D` and `func_020A1FFC` are the `__cxa_vec_ctor`
  constructor/destructor arguments, loaded into `r3`/a stack slot from
  PC-relative literals inside the closure. Following that argument edge
  adds `func_0201C0E8`, whose body calls `SPRSprite::Names::Reset`
  (`0x02048080`), and the same rule reaches `StringList::StringList`
  (`0x020DFC2C`), `StringList::Reset` (`0x020DFC40`) and
  `StringList::StopLoad` (`0x020DFE88`) through the runtime-installed
  table. The three StringList addresses in earlier records had one extra
  hex zero (`0x0200DFC2C`/`C40`/`E88`); with the decomp's real
  addresses the image holds 25 branch references to them, so they were
  never "no static reference". There is still no autoload pointer
  table: the ARM9 build info at `0x00000BA0` holds ITCM/DTCM addresses,
  not function pointers. With the pointer model, all 236 of the reset
  bank are covered.
- Bugs found and fixed while extending it: the first `__sinit_*` body
  decoded 980 bytes over its 168-byte symbol and swallowed the other 41
  table targets, so a body is now clamped at the next table target; a
  the symbol clamp is global and the table-target clamp is separate, so
  `--no-constructors` still reproduces the direct set (321 / 8,087) with
  the symbol clamp on;
  and `blx rN` was decoded as an unrelated instruction, so every body
  that calls a C function pointer ran over the callee (a regression test
  in `tools/tests/test_reach_closure.py`).
- Done (2026-12-04): `pop {...,pc}` and `ldm ...,{...,pc}` are returns
  in the shared decoder, which recovered 26 of the 37 swallowed functions
  as real bodies (the closure's longest body fell from 699,100 B to
  2,140 B).
- Cross-checked before keeping the figures: of the 586 bodies, **254**
  start at a decomp ARM symbol with its exact size, **328** start at one
  with a smaller size (226 end at `pop {...,pc}` /
  `ldm ...,{...,pc}`, 55 at `bx rN` and 47 elsewhere, before the
  symbol's post-return pool) and **4** are not decomp ARM starts
  (`0x0200CAB0`, `0x0200CDA0`, `0x0200D158`, `0x020ED6C8`); no body is
  longer than its symbol — `_fadd` is 0x21C and `func_02000A1C` is 0x90,
  both the symbol's own size, so the gate's escape `_fadd 0x0200B9C4 ->
  0x0200CAB0` now targets its own body. Against the gate's
  **236-function startup trace bank** (all exact symbol+size):
  **all 236 are inside the closure** (226 before the pointer model), so
  the reset bank is now a subset of the closure. (The trace comparison is
  CTR-050's; this report compares the seed manifest.) The other
  350 closure bodies are not in the executed set because the replay
  stops at its first unmapped I/O access (`0x04000100` at `0x020C8D74`):
  its set is a prefix, not a contradiction.
- ITCM finding (recorded 2026-12-04): the ITCM is a separate program at
  `0x01FF8000` (5,952 B, `d76b5a10…`) and the ARM9 closure enters it at
  six sites (`0x01FF85B8`, `0x01FF860C`, `0x01FF8810`, `0x01FF8F00`,
  `0x01FF96FC`, `0x01FF9718`). `reach_closure.py --roots` (new CLI
  option, CLI test in `test_reach_closure.py`) seeds them: from the six
  alone it is **8 functions / 70 instructions** at depth 1, and with the
  ITCM's own first function as the entry (`--entry 0x01FF8000 --roots ...`)
  it is **9 / 94**, adding `func_01ff8000` itself. So 9 of its 38-function
  bank are inside (23.7%; the report's `ratio=100.0%` is banked/reachable =
  9/9 and its `coverage=23.7%` is reachable/banked); the 29 left are
  `VRAMStagingManager` methods
  reached through runtime vtables (`Stage`, `UpdateBanks`,
  `SendReadyDataToVRAM`, `GetTaskByID`), so no single entry is a closure
  (from `0x01FF8000` it is 1 / 24). `tools/tests/test_itcm_closure.py`
  pins the 9 / 94 with the six entries.
- Next: CTR-069b (below) records the ITCM closure. The ARM9 tail audit
  (CTR-067), the decomp cross-check (254 exact / 328 shorter / 4
  no-symbol) and the growth manifest are done; the report re-run is
  CTR-068's once a runtime-table model exists.
- Not claimed: that a banked function is gate evidence.

### CTR-069b — ITCM closure
- Owner: runtime. Status: **verified-host** for the static closure
  (2026-12-04). Depends: CTR-016, CTR-066, CTR-069.
- Goal: state the ITCM program's own closure without borrowing the ARM9
  image's identity, and without presenting a bank subset as a gate.
- Implementation: `reach_closure.py --roots ADDR[,ADDR...]` seeds extra
  depth-0 roots beside the entry (validated in-image and 4-byte aligned,
  written into the manifest as `roots`). The ITCM image is
  `build/tmp/extract-usa/arm9/itcm.bin`, 5,952 B, SHA-1 `d76b5a10…`,
  loaded at `0x01FF8000`, with its own decomp symbols
  (`references/dqix-decomp/config/usa/arm9/itcm/symbols.txt`) and its own
  reset bank (`tools/ctr016/itcm_reset_seeds.json`, 38 functions);
  `coverage_report.py --expect-image-sha1 d76b5a10…` accepts the ITCM
  identity and refuses an ARM9 closure for it.
- Evidence (2026-12-04): the ARM9 closure enters the ITCM at six sites
  (`0x01FF85B8`, `0x01FF860C`, `0x01FF8810`, `0x01FF8F00` — the
  `bx ip` at `0x020DC1F4`, pool `0x020DC1F8` —, `0x01FF96FC`,
  `0x01FF9718`). Seeded from those six alone the closure is
  **8 functions / 70 instructions** at depth 1; with the program's own
  first function (`func_01ff8000`, the copy stub) as the entry
  (`--entry 0x01FF8000 --roots …`, the CLI example) it is **9 / 94**,
  adding `func_01ff8000` itself. So 9 of the 38-function bank are
  inside (23.7%) and 29 remain out; one entry from `0x01FF8000` alone
  is 1 function / 24 instructions, so no single entry is a closure. The
  report prints `banked=38 reachable=9 ratio=100.0% unbanked=0
  banked-not-reachable=29 coverage=23.7%`: `ratio` is banked/reachable
  (9/9) and `coverage` is bank coverage (9/38). Pinned by
  `tools/tests/test_itcm_closure.py` (9 / 94) and the `--roots` CLI
  tests in `tools/tests/test_reach_closure.py`; 424 host tests pass.
- Open: the 29 are `VRAMStagingManager` methods (`Stage`,
  `UpdateBanks`, `SendReadyDataToVRAM`, `GetTaskByID`, `ZeroInitialize`,
  `CancelTaskByID`, `CommonVRAMRegionTaskSet::Reset`, …) called through
  vtables installed at runtime, so a runtime-table model, not more static
  walking, is what could follow them. A report-only scan
  (`tools/ctr016/callback_tables.py`) finds 52 word runs in the ARM9 image
  (344 words) and the initializer table at `0x020EEB18` with 42 entries,
  but **no run that holds an ITCM address**, and none in the ITCM image at
  all — so those vtables are runtime data, not a static table. The ITCM build-info autoload table
  at `0x00000BA0` holds addresses, not function pointers, so an autoload
  write is not a seed. Everything here is static and depth-bounded: no
  guest execution, no gate evidence, no hardware run.

### CTR-013 — Hardware boot verification
- Status: **verified-hardware (New 3DS XL)**. Old 3DS/2DS gates are deferred
  by the owner until after the first public release; this must be revisited
  then (ADR-009).
- Evidence: `b78f805` booted via CIA/QR (probe, display, audio, SD write all
  worked; 124 MB application region; 0 underruns), then `de3b9c3` fixed the
  30 Hz frame overrun, and **`e3626a3` passed the 60 Hz gate**: 600/600 frames,
  missed 0, on-time 100.00%, mean 16.707 ms, 804 MHz measured, 0 dropped
  steps. Owner confirmed auto-exit to the Home Menu and an upright pattern.
- Budget now comes from the measured VBlank interval, because the panel runs
  at 59.83 Hz rather than 60.00; that was the last remaining "failure".
- Acceptance: boot log + report retrieved from both a New and an Old model;
  report matches the on-screen summary; no crash on exit; on-time >= 99%
  against the model's budget.

### CTR-020 — Emulator oracle harness
- Owner: coordinator. Status: **in progress** (2026-12-05): the pinned
  melonDS 1.1 core is built as the separate `nds_oracle` frontend and
  booted to one event count on the owner's USA ROM (state hashes
  recorded). The native side of the differential still does not exist on
  host, so no differential verdict has run.
- Pinned (ADR-013): melonDS 1.1, Windows x86_64 asset
  `melonDS-1.1-windows-x86_64.zip` 19,484,283 B, SHA-256 `9f3f8a24…53d4f8c8`,
  in the ignored `build/tmp/melonds/`; the owner's lawful ROM only.
- Acceptance: scripted input + deterministic state hash extraction documented;
  emulator results labelled as such, never as hardware performance.
- Gap found by inspecting the binary (not run): savestates are `*.mln`
  (deterministic state capture is available) and a GDB stub exists, but
  there is **no movie or scripted-input support** (no `.dsm`, no Lua), so the
  scripted-input half needs one of: a local unshipped input-injection patch
  to a from-source build (GPL; never linked into ours), driving input
  through the GDB stub, or deSmuME's Lua/movies for input transcripts while
  melonDS supplies the states. That choice is the next step, not a
  measurement.
- Nothing here is hardware evidence and no emulator is left running.
- Toolchain (2026-12-05): no install was needed — MSYS2 UCRT64 already
  had `g++ 16.2.0` (`C:/msys64/ucrt64/bin/g++`), plus SDL2/zstd; there is
  no MSVC and `C:/mingw64`/devkitPro's mingw64 are absent. The Windows
  CMake (`C:/Program Files/CMake/bin/cmake.exe`, 4.4.4) was used with the
  UCRT64 compilers; devkitPro's MSYS2 `cmake`/`make` must stay out of the
  environment (it mapped the workspace to `/home/...` and broke try_compile
  with `/opt/devkitpro/...`).
- melonDS 1.1 source (2026-12-05): `git clone --depth 1 --branch 1.1`
  (`b86390e`) into ignored `build/tmp/melonds-src`; configured
  `-DBUILD_QT_SDL=OFF -DUSE_VCPKG=OFF -DENABLE_OGLRENDERER=OFF
  -DENABLE_JIT=ON` and built the **core static library**:
  `build/tmp/melonds-build/src/libcore.a` 2,791,766 B. That is a real
  build of the pinned emulator core, separate from our binary.
- All nine counters hooked (2026-12-05): `ipcsync_w` in both CPUs'
  0x04000180 write handlers (32-bit delegates to 16-bit), `fifo9to7`/
  `fifo7to9` after the FIFO accepts a word (a refused write is not a
  transfer), `spi_w` in `SPIHost::WriteCnt`/`WriteData` (a 32-bit write
  touches two registers and counts twice), `soundbias_w` in the 16- and
  32-bit SOUNDBIAS paths. Measured on the USA ROM: vblank9:600 →
  `ipcsync_w=7819 fifo9to7=152 fifo7to9=535 spi_w=2850 irq9=5217
  irq7=5560 soundbias_w=0`; vblank9:30000 → `ipcsync_w=7819 fifo9to7=693
  fifo7to9=29397 spi_w=144805 irq9=1458440 irq7=288766 soundbias_w=0`.
  `ipcsync_w` is flat from 10 s (boot handshake only); `soundbias_w` is 0
  at 10 s / 60 s / 500 s with no dropped 8-bit write logged, so this ROM
  makes no SOUNDBIAS write in that window and the hook is **wired but
  unobserved**, not proven by a match of zeros. A 100,000-frame run
  exceeded the command timeout and is not claimed.
- Gate freshness (2026-12-05, CTR-105 / M2-119): every gate binary is now
  linked through `<target>.tmp` and moved into place, with
  `error: link-produced-nothing` on an empty link and a `freshness` target
  that fails on `error: binary-missing` and `error: stale-binary … is older
  than <source>`. `test` prints `binary <path> md5 <hash>`, so a run names
  the code it exercised. Verified: gate unset **195,012 checks, 0 failures**,
  528 Python OK; `touch -d '2020-01-01'` on the binary → freshness exits 1;
  the real-image run prints md5 `e511c779…` and gives **195,024, 0
  failures**. Limit: the guard is timestamp-based, so a same-second tie
  passes in the safe direction, and the probes print no md5.
- The report carries the entry stop (2026-12-05, CTR-115 / M2-128):
  `dqix3ds-report.json` gained an optional `entry` object
  (`pc`, `executed`, `fault`, `detail`, `fault_pc`, `ime`) filled from the
  same measured values `run_reset_entry()` prints, and omitted entirely when
  no image ran (a NULL fault/detail is written as `"unknown"`/`"none"`, never
  a missing key). `pc` is the entry the run started at (`0x02000800`);
  `fault_pc` is where it stopped (`0x02000AB0`). The gate validates it
  (CTR-116): a well-formed object prints `entry: pc=0x02000800 fault=
  unimplemented detail=coprocessor executed=6 ime=0`, a malformed one is
  `gate: refused (report-entry)` with exit 2, and its absence prints
  `entry: not in the report` with an unchanged verdict — it is never
  compared, because the trace has no `entry` field. Verified: host gate
  **195,025 checks, 0 failures**, Python **543 OK**, gate tests 15 OK, an
  end-to-end synthetic report gives `verdict: consistent` (exit 0), build
  gate `ctr-build: PASS` (elf 1,544,504 B, 3dsx 200,488 B), reset gate
  with the image **195,037 checks, 0 failures**. Limit: no `entry` stop has
  been produced on a console yet; the first hardware packet (CTR-117) ran
  with no image on the SD card, so the object was correctly absent.
- The first hardware packet of a `.3dsx` launch (2026-12-05, CTR-117): the
  owner ran the app from the Homebrew Launcher on a New 3DS XL (launch
  `3dsx`, workload `synthetic-4:3-pattern-600f`; report `78db6d49…0f4b52`,
  929 B; trace `103b0996…853cce`, 360 B). Both documents agree: 600/600
  frames, 0 missed, 100.00% on time, mean 16.704 ms (16.690–16.719), budget
  16,750 µs, ticks_per_ms 268,252 (~804 MHz), 0 audio underruns, and the
  gate prints `digests: 1 compared, all equal` / `verdict: consistent`,
  exit 0 (render `7804042c…4162`, the same digest as the previous `.cia`
  packet). The report has no `entry` and no `smoke` object. **Which `.3dsx`
  ran is not established**: the report carries neither its size nor its
  hash, and the card held only `sdmc:/3ds/dqix3ds.3dsx` (189,400 B, built
  before M2-128) at the time — the fresh 200,488 B file was uploaded
  afterwards. So this packet does **not** verify M2-128's omission path; it
  verifies a `.3dsx` launch of a main build (not smoke) with agreeing
  documents. Negative control: the same trace against the previous `.cia`
  report (`e39f97a1…b5be92f7`, launch `cia`) gives `check:
  device-launch: trace '3dsx' report 'cia'` / `verdict: inconsistent
  (1 field)`, exit 1, so the gate compares launch type on real files.
  Also recorded: `memory` is still not compared (the report has
  `app_mem_kb`, not a mode name; M2_GATE.md's limit). Set up afterwards
  (OA-020): `/3ds/dqix3ds/boot/arm9.bin` (994,912 B, SHA-1 `c7bd3a50…`,
  the USA image) and the fresh `dqix3ds.3dsx` (200,488 B, sha256
  `aa0e3857…4de913d`), both verified by round-trip hash over the owner's
  FTP. The next hardware run should carry `entry`.
- The image ran and the entry refused silently (2026-12-05, CTR-118): the
  next `.3dsx` packet came with `boot/arm9.bin` on the card. The report
  (`4e969927…a670b`, 1,167 B) and trace (`41b8a9e8…e6de679`, 509 B) now
  carry cpu/memory/render digests (`a8189135…f500d1fd`,
  `79d41f75…31bfd55a`, `7804042c…c2e4162`), and the gate prints
  `digests: 3 compared, all equal` / `verdict: consistent`, exit 0;
  600/600 frames, 0 missed, 100.00% on time, mean 16.707 ms
  (16.685–16.730), 0 audio underruns. Its `entry` is
  `pc=0x02000800 executed=0 fault=none detail=none fault_pc=0 ime=0`: the
  image loaded and the runtime reset, but the entry executed **no**
  instruction and named **no** refusal. Cause (code-read, fixed in
  CTR-119): `dq_runtime_enter_interpreted()` returned early on
  `!rt->bank`, and this app registers no generated bank. Limit: the report
  carries no hash, so which `.3dsx` produced it is not established.
- The interpreted entry no longer requires a bank (2026-12-05, CTR-119):
  `dq_runtime_enter_interpreted()` now runs with no registered bank,
  because the interpreter is the fallback for a body no bank covers — the
  console's `executed=0 fault=none` was that guard. Verified: host gate
  **195,037 checks, 0 failures** (new test
  `test_runtime_interpreted_without_bank`), Python **543 OK**, build gate
  `ctr-build: PASS` (elf 1,544,664 B, 3dsx 200,552 B); the new app is on
  the card, verified by round-trip hash (`07b80790…f4581396`). The stop on
  hardware is   `verified-hardware` (CTR-122): the fixed CIA printed exactly
  `unimplemented` / `coprocessor` / 6 at `0x02000AB0`.
- The Home-Menu CIA ran instead of the rebuilt `.3dsx` (2026-12-05,
  CTR-120): the next run produced a report (928 B, `98ba9c4a…7b581`) and
  trace (359 B, `bf2c9025…e0781f`) that say launch `cia`, carry only the
  render digest and **no `entry`** — the older installed title, not the
  200,552 B `.3dsx` (sha256 `07b80790…`) sitting on the card. Gate:
  `digests: 1 compared, all equal` / `verdict: consistent`, exit 0 (the
  pair agrees with itself); against the 1,167 B report it is
  `device-launch: trace 'cia' report '3dsx'` / `inconsistent (1 field)`,
  exit 1. So CTR-119's stop was still `implemented-unverified` after that
  packet; installing the rebuilt CIA closed it (CTR-122).
- The CIA carries the fix (2026-12-05, CTR-121): `scripts/build_cia.sh` now
  finds `makerom` without an override — the devkitPro shell drops
  `USERPROFILE`/`USERNAME` and sets `$HOME` to `/home/johnn`, so it probes
  `/c/Users/*/tools/makerom` — and `dist/dqix3ds.cia` was rebuilt from the
  CTR-119 link: 168,384 B, sha256 `5332ed40…75af76e`, title
  `0x000400000F093300`. The script's own two-build gate passes and a third
  run gives the same hash, so the package is reproducible; `dist/SHA256SUMS`
  and the `site/public` copies follow it. The makerom warning ("Common Key
  could not be loaded") is unchanged and matches the package that installed
  before. The package was copied to `sdmc:/cias/dqix3ds.cia` over FTP and
  hash-verified on 2026-12-05 (168,384 B, same sha256), then installed
  with FBI and launched from the Home Menu (CTR-122).
- The interpreted entry stops as predicted (2026-12-05, CTR-122): the owner
  installed the rebuilt CIA from `sdmc:/cias/` with FBI and launched the
  Home-Menu icon; the report (1,189 B, sha256 `32a1c2af…57df21`) and trace
  (508 B, sha256 `304c9cea…d4acf3`) give `entry` `pc=0x02000800`
  (33,556,480), `executed=6`, `fault=unimplemented`,
  `detail=coprocessor`, `fault_pc=0x02000AB0` (33,557,168), `ime=0` —
  exactly CTR-119's predicted stop. `scripts/check_m2_gate.sh` prints
  `digests: 3 compared, all equal` / `verdict: consistent`, exit 0
  (`37511621…`, `79d41f75…`, `7804042c…`); 600/600 frames, 0 missed,
  100.00% on time, mean 16.706 ms (16.678–16.736), 16,750 µs budget,
  0 audio underruns, `ticks_per_ms 268211`, 124MB / 804MHz. The `entry`
  and cpu/memory digests also identify the fixed build, which CTR-120's
  old CIA could not write, so CTR-119 is `verified-hardware` and M2-132 is
  done. Negative controls: this trace against CTR-120's report prints
  `entry: not in the report`; CTR-120's trace against this report prints
  the entry line but `not compared: the trace has no entry field`.
- The CP15 refusal became a registered input (2026-12-05, CTR-123): new
  `include/dqix3ds/cp15.h` and `src/core/cp15.c` hold one resolver
  registration with a context; `dq_cp15_read/write` take the decoded access
  `{kind, cp, op1, crn, crm, op2, reg}` and return a value or a named
  refusal. The interpreter's MRC/MCR route there (`cond 1110`, bit 4); CDP,
  LDC/STC, every other coprocessor form and Rd = 15 keep the `coprocessor`
  refusal, and `runtime_coproc_read/write` keep the CRn 7 no-op when no
  resolver is registered. Host evidence: 7 cases in `tests/test_cp15.c` prove
  the unregistered path is byte-identical (`coprocessor`, same `fault_pc`,
  `executed = 0`, unchanged CPU/RAM) and that a registered resolver with a
  test-configured `0x00054078` executes `mrc p15,0,r0,c1,c0,0`. Gate: host
  **195,147 checks, 0 failures**, Python **543 OK (1 skip)**, `ctr-build:
  PASS` (elf 1,554,004 B, 3dsx 201,256 B, 4 weak / 0 strong undefined,
  `dq_game_runtime_enter_interpreted linked`). `src/core/cp15.c` joined the
  two link-check source lists (`tools/ctr016/check_bridge_link.sh`,
  `scripts/check_m2_fallback.sh`), or those checks correctly reported the
  new undefined symbols. Not verified: no resolver is registered in the app,
  so a console run is unchanged and still stops at `0x02000AB0`; the real 3DS
  values remain OA-019's data.
- Interpreter class coverage is counted (2026-12-05, CTR-125): new
  `tools/m2/interp_coverage.c`, `scripts/check_interp_coverage.sh` and
  `tools/tests/test_interp_coverage.py` run 33 synthetic instruction words
  through `dq_interp_step` and print `covered=3 refused=17 fixtures=33`,
  `uncovered_classes=0`, `unknown_fixtures=0`, `result=PASS`; the test fails
  when a class in the header has no fixture or a case lacks its name, so the
  header's names are now the gate. Named gaps: the tool's per-class coverage
  is a fixture declaration, because `dq_interp_step` reports executed/refused,
  not which class it executed; and the header says `DQ_INTERP_STOP` means
  "nothing was executed", while a measured `bx lr` executes and then stops —
  that wording/behaviour alignment is M2-134's. Gate: host **195,147 / 0**,
  Python **546 tests OK**.
- The interpreter covers PSR transfer, multiply and block transfer
  (2026-12-05, CTR-124): `src/core/guest_interp.c` adds MRS/MSR (CPSR/SPSR,
  bank switch through the CTR-042 container), MUL/MLA/UMULL/UMLAL/SMULL/SMLAL
  and all four LDM/STM addressing modes with writeback, and refuses by name
  the UNPREDICTABLE forms (PC in the mask or list, `^`, writeback into a
  transferred base, an empty list, an illegal mode, a User-mode SPSR read).
  Host gate **195,390 checks, 0 failures** (243 added), Python **552 OK
  (1 skip)**, `ctr-build: PASS`; the CP15 refusal is unchanged.
  `tests/test_generated_runtime.c`'s block-transfer fixture moved to the
  empty-list form because its old form now executes — the only expectation
  that changed, and it still asserts a refusal before any access. Named gap:
  `tools/m2/interp_coverage.c` counts the new forms only through their class
  fixtures.
- The reset prefix walks past the stop on the host (2026-12-05, CTR-126): new
  `tools/m2/reset_walk.c` (`--arm9` / `--fixture`),
  `scripts/check_m2_reset_walk.sh` and `tools/tests/test_m2_reset_walk.py`
  load the pinned image by path, verify its SHA-1, register a
  **test-configured** CP15 resolver (CRn 1 → `0x00054078`, labelled as such,
  not a 3DS value), and run the real reset prefix from `0x02000800`:
  `entry=0x02000800 executed=8 next=data-processing-opcode
  next_pc=0x02000AB8 fault_pc=0x02000AB8 fault=unimplemented cp15_reads=1
  cp15_writes=0 cp15_refusals=0 resolver=test-configured image=c7bd3a50…
  host-only`; two runs hash identically. So the CP15 read is answered and
  the next refusal is `bic r0,r0,r1` at `0x02000AB8` — `BIC` is outside the
  interpreter's data-processing subset (M2-137). The script refuses a
  non-image by identity (exit 2) and prints `real-image skipped` when no
  image is passed.
- All 16 data-processing opcodes execute (2026-12-05, CTR-127): RSB, ADC,
  SBC, RSC, TEQ, CMN, BIC and MVN join the subset in immediate and
  register forms, S and non-S, with the ARMv5 flag rules (logical forms set
  C from the shifter and leave V; arithmetic forms compute C and V, with the
  incoming C for ADC/SBC/RSC; TST/TEQ/CMP/CMN write no register and
  require S; MOV/MVN require Rn = 0000). Host gate **195,522 checks, 0
  failures**, Python **559 OK (2 skipped)**; the reset walk now executes
  **15** instructions and refuses on `mcr p15,0,r0,c6,c0,0` (`cp15-config`)
  at `0x02000AD4` — a CP15 *write* gap (M2-139).
- The executed-address trace holds the sequence (2026-12-05, CTR-128): new
  `tools/m2/reset_trace.c` (`--arm9` / `--fixture`),
  `scripts/check_m2_reset_trace.sh` and `tools/tests/test_m2_reset_trace.py`
  print one `pc=… word=… class=…` line per executed instruction plus the
  refusal at `0x02000AD4`, then `count=15`; two runs hash identically
  (`a250d5e4…`). Named caveat: the trace binds its own `dq_interp` to the
  runtime CPU and bus rather than running the runtime's entered loop, and a
  CP15 transfer that executed is named `cp15-transfer` so it is not
  mislabelled `coprocessor`.
- A registered CP15 write handler (2026-12-05, CTR-129): `cp15.h` gains an
  independent write-handler registry whose handler **records the write and
  changes nothing** (no bus, no TCM layout, no CPU); an unregistered or
  unhandled write still refuses with the same class and PC and executes
  nothing, and the whole 4 KiB bus RAM is byte-identical after a handled
  write (proven in `tests/test_cp15.c`). Host gate **195,619 checks, 0
  failures**, Python **561 OK (3 skipped)**, `ctr-build: PASS`. Named gap:
  the walk registers only a *read* resolver, so it still stops at 15 past
  the DTCM configuration write — registering a test writer in the walk is
  M2-141, not this task.
- The no-resolver walk equals the console stop (2026-12-05, CTR-130): new
  `reset_walk --arm9 <image> --no-resolver` prints `resolver=none
  executed=6 next=coprocessor next_pc=0x02000AB0` and `console-stop=equal`,
  a strict equality with CTR-122's simulated stop; two runs hash identically
  and the resolver-mode numbers are unchanged (`executed=15
  next=cp15-config fault_pc=0x02000AD4`). This task also found and fixed a
  real gate bug: `scripts/check_m2_reset_walk.sh` asserted `next=[a-z-]+`,
  which cannot match a class with digits, so its real-image branch had been
  failing silently since CTR-127 renamed the class to `cp15-config`; the
  pattern is now `[a-z0-9-]+` and the class itself is still the
  interpreter's own name. Host gate **195,522 checks, 0 failures**, Python
  **561 OK (3 skipped)**.
- A registered CP15 write handler (2026-12-05, CTR-129): `cp15.h` gains an
  independent write-handler registry whose handler **records the write and
  changes nothing** (no bus, no TCM layout, no CPU); an unregistered or
  unhandled write still refuses with the same class and PC and executes
  nothing, and the whole 4 KiB bus RAM is byte-identical after a handled
  write. Host gate **195,619 checks, 0 failures**, Python **561 OK (3
  skipped)**. Named gap: the walk registered only a read resolver, so it
  still stopped at 15 — M2-141's.
- A CP15-write fixture in the class-coverage tool (2026-12-05, CTR-132):
  `tools/m2/interp_coverage.c` registers a **test-configured** writer, runs
  the DTCM configuration write, asserts the recorded `crn=6`/value and the
  byte-identical 4 KiB bus, and then runs the same write with no writer,
  asserting today's `coprocessor` refusal with `executed=0`; it prints
  `cp15-write fixture=test-configured result=PASS` and `cp15-write
  unregistered=refused`, and the pinned `covered=3 refused=17 fixtures=33`
  counts are unchanged. Host gate **195,619 / 0**, Python **562 OK (3
  skipped)**.
- A test recorder in the walk and the trace (2026-12-05, CTR-131, one
  clause unmet): both tools register a test-configured recorder, record 15
  writes (`last_write=0x15111011`) and digest the bus equal in both modes,
  so "records only" is measured. It executed 4096 steps and ended on the
  budget, not on a refusal, so the "names the next refusal" clause was NOT
  met (the loop is M2-143). Host **195,619 / 0**, Python **562 OK**.
- The memory-init loop is finite (2026-12-05, CTR-133): raising the bound
  to 65,536 executes **18,546** instructions and refuses by name —
  `next=load-store-post-index next_pc=0x02000A34` on `ldr r5,[r1],#4`
  (`0xE4915004`) — after the loop zeroes ~14.8 KiB. The trace prints all
  18,546 executed lines and the same refusal in 0.095 s. A budget end is a
  strict failure (`budget-before-a-refusal`), never a stop or a refusal.
  Host **195,640 checks, 0 failures**, Python **562 OK (3 skipped)**.
- A named budget verdict (2026-12-05, CTR-134): `dq_interp.run_executed`
  carries the steps a `dq_interp_run` executed, and budget 0 is named
  `DQ_INTERP_BUDGET` with its count; the header documents the budget as a
  caller limit, never hardware behaviour or a 3DS value. Host **195,640 / 0**,
  Python **562 OK (3 skipped)**, `ctr-build: PASS`.
- Coordinator fix (2026-12-05, after CTR-133): the walk reported
  `elapsed_ms` inside the summary line it is compared on, so the
  "two identical runs" gate passed only when two runs rounded the same way
  — a flaky determinism gate, not a deterministic output. The timing now
  goes to stderr as `reset_walk: timing elapsed_ms=… host-only`, the script
  compares every other line and fails if timing leaks into the summary, and
  the Python tests assert the same. Re-verified: two stdout runs hash
  identically (`64751b58…`), host **195,640 / 0**, Python **562 OK (3
  skipped)**, walk/trace scripts PASS, `ctr-build: PASS`.
- Post-indexed load/store (2026-12-05, CTR-135): LDR/STR/LDRB/STRB with an
  immediate post-index offset (positive and negative) write the base back,
  a load into the base keeps the loaded value, and a mid-transfer bus
  refusal leaves the base unwritten; pre-indexed writeback, unprivileged
  LDRT/STRT and a load into the PC keep their named refusals. A decoder
  bug was found and fixed: BLX (register) was decoded as MSR (the MSR
  pattern was too coarse), so the walk named `psr` for a BLX. With the
  post-index class the prefix executes **488,159** instructions and refuses
  at `0x0200EDD4` as `thumb` — a BLX exchange, so the next class is
  Thumb-mode execution. Host **195,722 checks, 0 failures**, Python **562
  OK (3 skipped)**; the CPU's own coverage counts `covered=3 refused=18
  fixtures=35`.
- Coordinator fixes after CTR-135 (2026-12-05): the walk/trace budget was
  raised to 1,048,576 (the prefix needs 488,159, and a budget end is still
  a strict failure); the trace's `word_class` switched from bits 27-25 to
  27-26, which had labelled post-indexed loads `data-processing` (bit 25 is
  the load/store immediate flag) — it now prints `load-store` for
  `0xE4915004` and names a multiply as `multiply`.
- The CP15 writes grouped per register (2026-12-05, CTR-136): both tools
  list every executed CP15 access once per (kind, CRn, CRm, op2) with a
  count and its first/last value (`count=12358 value=0x00000000
  last=0x021536C0 varied=yes`); the reset prefix writes CP15 **37,094**
  times (mostly `crn=7 crm=5/crm=14` cache maintenance and a
  `crn=7 crm=10` invalidate), which is what OA-019 must supply. Refused
  accesses are never listed, truncation fails the gate, and the counts
  total the summary's reads and writes. Host **195,722 / 0**, Python **562
  OK (3 skipped)**.
- Coordinator fixes after CTR-136 (2026-12-05): a per-access list could not
  hold 37,094 writes, so it is grouped per register (a per-access cap hid
  values); the stderr timing was landing inside a buffered stdout line, so
  the scripts capture the streams separately; the native Windows tools did
  not understand MSYS `/tmp` paths, so every temp path is converted with
  `cygpath -m` and made unique per run. Re-verified: both scripts PASS
  twice, the walk prints `executed=488159 next=thumb`, stdout hashes
  identically (`95c79b79…`), host **195,722 / 0**, Python **562 OK (3
  skipped)**, `ctr-build: PASS`.
- BX/BLX state exchange (2026-12-05, CTR-137) and a corrected premise:
  the refusal at `0x0200EDD4` is `0xE12FFF30` (`blx r0`), and the target
  table at `0x020EEB18` is **all even addresses** (128 checked), i.e. ARM
  code at `0x020E5920` (`0xE92D4008` `push {r3,lr}`) — so the reset path
  does not enter Thumb there and building a Thumb engine would have been
  work on a false premise. `bx`/`blx` take the state from target bit 0,
  BLX writes LR first, Rm = R15 / an unaligned ARM target / a Thumb target
  with bit 1 set are refused as `pc` **before** any state change, and the
  Thumb-state refusal is renamed `thumb` → `thumb-mode` (a state, not a
  class; the enum stays 18). The prefix now executes **488,183**
  instructions and refuses at `0x0200BA08` on `0xE1B02211`
  (`MOVS r2,r1,LSL r2`) as `register-shift` — the next class. Host
  **195,729 checks / 0 failures**, Python **562 OK (3 skipped)**, coverage
  PASS, walk/trace scripts PASS, `ctr-build: PASS`.
- A state snapshot at the stop (2026-12-05, CTR-138): both tools print
  r0-r15, CPSR and the bus digest as three deterministic host-only lines
  (`snapshot r0=0xB4000000 … cpsr=0x2000001F`,
  `snapshot bus=79d41f75…`); a budget end prints none, so a caller limit
  can never look like an observed stop, and the no-resolver mode names the
  console's own state (`r15=0x02000AB0`, `cpsr=0x600000D3`). Two runs hash
  identically (`858f265a…`). Host **195,729 / 0**, Python **562 OK**.
  These are the interpreter's own values, never presented as the console's.
- ARM register-specified shifts (2026-12-05, CTR-139): LSL/LSR/ASR/ROR by
  another register's low byte execute with the ARMv5 rules (amount 0 leaves
  the value and C, LSL by 32 gives 0 with C from bit 0, LSR by 32 gives 0
  with C from bit 31, ASR by 32 or more fills with the sign, ROR by a
  multiple of 32 keeps the value and sets C from bit 31); `Rs=R15` and bit
  7 set stay refused. The real blocker after shifts was **RRX**, encoded
  `ROR #0` and refused under the misleading class `register-shift`; it now
  executes as rotate-right-through-carry (C=1, r0=2 → `0x80000001`, C
  cleared). Note the brief's "RRX by register" does not exist on ARMv5.
- A gate invariant was corrected deliberately (CTR-139): past the init
  loops the game writes memory itself, so `bus=equal` fails legitimately;
  the walk now reports `bus=changed` with a digest, and "the CP15 handler
  changed nothing" is proven where it belongs (the CP15 unit test's
  byte-identical bus, and `--no-resolver` still `bus=equal` + the console
  stop). The pinned coverage fixture count moved 35 → 36 with the new
  covered fixture.
- Where it stops now (CTR-139): `executed=488419 next=
  extra-load-store-register-offset next_pc=0x020CA3C8`, CPU in User mode
  with N set (`cpsr=0x8000001F`) — real progress into the game's setup
  code. Host **195,785 checks / 0 failures**, Python **567 OK (5 skipped)**;
  walk stdout hashes identically (`11fb3925…`).
- A cross-tool gate (2026-12-05, CTR-140): new
  `scripts/check_m2_state_consistency.sh` and its Python test fail unless
  the walk and the trace agree exactly on the executed count, next class,
  next PC and all three snapshot lines, each labelled host-only; the
  refusal class and PC are never pinned, and a missing image is a named
  skip, never a pass. Result: `executed=488419 next=
  extra-load-store-register-offset next_pc=0x020CA3C8`,   `snapshots=3 equal`, `determinism=equal`, `result=PASS`.
- Extra load/store with a register offset (2026-12-05, CTR-141):
  LDRH/STRH/LDRSB/LDRSH with a register offset execute (previously
  refused wholesale), pre-indexed writeback writes the base back only
  after a successful transfer, and the UNPREDICTABLE forms are refused
  precisely (`Rm=R15` → `pc`, writeback whose offset register is the base
  → `extra-load-store-register-offset`, writeback into the transferred
  base → `load-store-writeback`); dual transfers (LDRD/STRD) remain a
  named gap. The prefix now executes **488,732** instructions and refuses
  at `0x020C9A44` on `0xE8BD8010` — `LDMIA r13!,{r4,pc}`, i.e. a real
  function return (`POP {r4,pc}`) — as `pc`. Host **195,822 checks / 0
  failures**, Python **567 OK (5 skipped)**; walk stdout hashes identically
  (`45bd7892…`).
- What the guest wrote (2026-12-05, CTR-142): both tools now print a
  fourth snapshot line measured from a byte copy of the bus,
  `snapshot bus-write changed=45 first=0x020F33BA last=0x023E3FFF
  host-only`, so `bus=changed` is quantified instead of read as a
  regression; `--no-resolver` reports `changed=0`, so the app's own path is
  still proven not to write through CP15. Two pre-existing Python failures
  were fixed (a `^…$` assertion without `re.MULTILINE` could never match a
  non-first line). The cross-tool gate now compares four snapshot lines
  (`snapshots=4 equal`), and the trace/walk/consistency scripts PASS.
- LDM with the PC in the list (2026-12-05, CTR-143): `LDMIA r13!,{r4,pc}`
  is now the game's function return — the base writes back **before** the
  branch, the PC is loaded last, and an odd loaded value is UNPREDICTABLE
  on ARMv5, so it stays refused as `pc` with nothing executed. STM with the
  PC in the list, an S-set (`^`) load of the PC and writeback into a base
  that the list loads keep their named refusals. The prefix now executes
  **489,472** instructions and refuses at `0x0207C34C` as
  `load-store-register-offset` (a single word/byte `LDR/STR r,[r,r]`, not a
  dual transfer). Host **195,860 checks / 0 failures**, Python **567 OK (5
  skipped)**; walk stdout hashes identically (`467802f5…`). Observation to
  keep an eye on: `r14=0xFFFFFFFF` at the stop, which suggests the return
  address was never set on this call path — recorded, not explained.
- Write report verified before it was relied on (2026-12-06, CTR-145): a
  temporary dump of the differing bytes (reverted after use) shows the 453
  bytes are real guest writes — word pushes on the stack at `0x023E3AAC`,
  `0x023E3AC0`, `0x023E3AC8`, `0x023E3AE0`, `0x023E3B40`, globals just past
  the image at `0x020F33BA`, `0x020F5DE8` (a 304-byte copied block), and the
  first push at `0x023E3FFD..0x023E3FFF` below the ARM9 stack top
  `0x023E4000` — which is why `last` ends in `FFF` and is not a scan bug.
  `before=0x00` everywhere (main RAM starts zeroed outside the image), and
  the count is deterministic per path. OA-019 now carries the concrete
  request built from the tools' CP15 list (CR1 read and write, CR2, CR3,
  CR5, CR6 c0-c7, CR9 c1; the cache maintenance ops need no data), with a
  console-side CP15 trace named as the preferred source.
- Single load/store with a register offset (2026-12-06, CTR-146):
  LDR/STR/LDRB/STRB `r,[r,r,LSL #n]` (and the unshifted form) execute
  pre- and post-indexed, with base writeback; odd shift amounts are a
  **named refusal, not a guess** — `smulbb r0,r1,r2` shares bits 7-4 with
  `ldr r0,[r1,r2,lsl #1]`, so refusing avoids decoding one as the other;
  `LDRT/STRT`, PC as base/offset and writeback into a transferred base
  keep their names. The prefix now executes **496,558** instructions and
  refuses at `0x02001A4C` on `0xE0D130D1` (`LDRSB r3,[r1],#0xD1`) as
  `load-store-post-index` — the *extra* (halfword/signed) post-indexed
  form, which is the next class. Host **195,918 checks / 0 failures**,
  Python **571 OK (7 skipped)**, `covered=3 refused=18 fixtures=41`; stdout
  hashes identically (`bce3ddde…`). `r14` is now `0x020827D8`, a real
  return address, which explains the earlier `0xFFFFFFFF` observation.
- `--max-steps` for the tools (2026-12-06, CTR-144): a run can be bounded
  per invocation. The default stays 1,048,576 and is byte-identical to
  before; a lowered bound (`--max-steps 1000`) ends in
  `next=budget fault=budget` plus `result=UNEXPECTED …
  reason=budget-before-a-refusal` and prints **no snapshot**; 0, a negative
  value, a malformed value or a missing one are `exit 2` usage errors, and
  a value above `0xFFFFFFFF` is a usage error rather than a wrap. The
  scripts keep the default by construction. Host **195,918 / 0**, Python
  **571 OK (7 skipped)**.
- Post-indexed extra load/store (2026-12-06, CTR-147): LDRH/STRH/LDRSB/
  LDRSH with a post-indexed immediate offset (positive and negative)
  execute, the base writes back after the transfer and a load into the base
  keeps the loaded value; odd halfword addresses stay `unaligned`; the
  unprivileged `LDRHT/STRHT` and `LDRD/STRD` keep their names (and the
  `load-store-post-index` class stays alive through the genuinely
  UNPREDICTABLE case of a base used as its own offset register). The
  prefix now executes **511,603** instructions and refuses at
  `0x02001F68` on `0x908FF100` (`addls pc,pc,r0,lsl #2`) as `pc` — a
  computed switch-table jump, which is the next class. Host **195,948
  checks / 0 failures**, Python **580 OK (7 skipped)**, `fixtures=43`;
  stdout hashes identically (`ee85948d…`). `bus-write changed=6327`, still
  up to the stack top `0x023E3FFF`.
- An artifact-table gate (2026-12-06, CTR-148):
  `scripts/check_records_artifacts.sh` compares every `dist/` package's
  size and sha256 with its table row and with `dist/SHA256SUMS`,
  requires a table row for every `SHA256SUMS` entry unless the row is
  labelled superseded/unknown, and refuses a card claim without a recorded
  upload. It is **demonstrably real**: its first run flagged the stale
  `dqix3ds.elf` row (1,544,664 vs 1,583,036 B) and the missing
  `dqix3ds-smoke.3dsx` row, naming the differing fields. The rows were
  corrected (never the gate), the smoke 3DSX row added as *not* the
  current link, and it now reports `issues=0 result=PASS`. It is wired
  into `make check` as its own `records-artifacts` target, and a tree
  with no `dist/SHA256SUMS` prints a named `result=SKIP` rather than a
  green pass.
- Data-processing with the PC as destination (2026-12-06, CTR-149):
  `ADD pc,pc,r0,LSL #2` is now the game's computed switch jump (at `BASE`
  with `r0=1`, `PC=BASE+12`), `MOV pc,lr` returns, and a failed
  condition simply continues. An S-set write to the PC, a register-
  specified shift of the PC and an odd target keep their named refusals;
  one existing refusal test changed honestly (`MOV pc,#0` now executes, so
  it uses `MOVS pc,#0`). The prefix reaches **584,291** instructions and
  ends on a *bus* refusal at `0x020A18E0`; host **196,003 / 0**, Python
  **588 OK (9 skipped)**, `fixtures=49`.
- The ITCM is its own RAM window (2026-12-06, CTR-151): the brief's alias
  premise was **wrong** - the mirror at `0x02400000` already worked (the
  guest's stack at `0x027E3B2C` is the mirror of `0x023E3B2C`). A
  temporary debug print (reverted) showed the refused byte write at
  `0x01FFD364`, inside the ITCM window `0x01FF8000`. The bus gained
  `dq_bus_attach_ram_window` (its own bytes, byte lanes and unaligned
  included, rejecting overlap/NULL/oversize), the runtime attaches a
  zeroed 32 KiB ITCM on init, and one test assumption was corrected
  (`0x01FFFFFF` is the ITCM's last byte, not a hole). The prefix reaches
  **589,524** instructions and now refuses on a *fetch* at `0x01FFD364`
  (`0xFFFFFFFF`, the guest's own fill). The walk's `inside` criterion now
  covers every attached window, so the walk and trace PASS again; the bus
  digest and write report still cover main RAM only (M2-163). Host
  **196,040 checks / 0 failures**, Python **589 OK (9 skipped)**.
- The records gate had a hole (2026-12-06): a row counted as "marked" if
  a MARKED word appeared anywhere in its prose, so a late "card state
  unknown" excused a whole stale build (the gate passed with
  205,880/171,968 B files against 205,200/171,456 B rows - the reviewer
  found it when `grep` disagreed with the gate). Fixed so the mark must
  sit at the row's lead (48 characters), with a test that late "unknown"
  prose does not excuse a stale row and two fixtures moved their mark to
  the lead; it flagged the drift again immediately and the rows were
  corrected to `dqix3ds.elf` 1,599,504 B `195eb57b…`,
  `dist/dqix3ds.cia` 172,992 B `ebe98287…`, `dist/dqix3ds.3dsx`
  207,092 B `502af318…`. `make check` now runs it and is green.
- Dual (extra) load/store transfers (2026-12-06, CTR-152): LDRD/STRD
  execute pre/post-indexed, up/down, with or without writeback and with a
  PC-relative base; refusals by name: an odd pair, an unaligned access,
  writeback into the pair, `P=0/W=1`, a register offset (no such form on
  ARMv5), a pair ending in the PC, a PC base with writeback. **A silent
  misdecode was found and fixed:** a dual transfer shares bits 7-4 with
  LDRSB/LDRSH, so the halfword path had read an LDRD as a *byte store*
  and written one wrong byte. With the fix the write report goes
  `changed=6327` → **`changed=10748`** while the executed count is
  unchanged (589,524): the reset prefix's own stack prologue was being
  written down wrong. Host **273,887 checks / 0 failures** (the jump is the
  ITCM bank tests below).
- The ITCM bank's source and contract (2026-12-06, CTR-153): the loader's
  `Itcm` autoload record is `{0x01FF8000, 0x1740, 0x5B40}`, and its
  source offset `0x0F2E60` is exactly the pinned image's end, which is why
  the extraction keeps the slice separately: `arm9/itcm.bin`, 5,952 B, sha1
  `d76b5a10…` (verified with a throwaway build, reverted).
  `dq_itcm_bank_place`/`place_verified` place the code and zero the BSS
  only when the shape and identity are right; every refusal is named and
  writes nothing. **A mistake was caught and reverted:** the brief said
  *new* `src/core/reset_entry.c`, but that file is the reset-entry
  fallback — it was overwritten, the link failed, and it was restored with
  `git checkout`. The bank lives in new `itcm_bank.c`/`.h`, not there.
- Window coverage in the tools (2026-12-06, CTR-154): the before-copy, the
  digest, the `bus-write` line and `--dump-writes` now cover main RAM and
  every attached window, with `first`/`last` as true min/max (a window sits
  *below* RAM) and window lines named. The real image now reports the
  previously invisible ITCM write: `first=0x01FFD364 host-only` (48
  window bytes); `--fixture-window` proves a window-only write with
  `main=equal`. **Premise corrected:** no window-less runtime exists any
  more (the ITCM is always attached), so the plain digest legitimately
  covers 4 MiB + 32 KiB and the earlier default hash no longer applies.
- Feeding the bank to the tools (2026-12-06, CTR-155, coordinator):
  `reset_walk --itcm PATH` places the verified slice before the entry,
  and the reset prefix goes **589,524 → 597,959** instructions
  (`+8,435`) then stops on a **bus read of width 4 at `0x04000000`** —
  the NDS IO register block, which the bus does not map. The walk prints
  a `bus-refused addr=… width=… write=…` line only for that class, so
  every other run's text is unchanged; without `--itcm` the walk is
  byte-for-byte the previous PASS. Host **273,887 / 0**, Python **589 OK
  (9 skipped)**, coverage PASS, walk/trace/state-consistency PASS,
  `records-artifacts: PASS`.
- The NDS I/O page is named, not just mapped (2026-12-06, CTR-156): DISPCNT
  (`0x04000000`) and DISPCNTSUB (`0x04001000`) are stored and read back,
  each with disassembly evidence (`func_020c3898` read-modify-writes the
  first; `main` clears bit 16 of the second). The model is documented in
  `docs/re/NDS_IO_MODEL.md` with **why DISPCNT starts at zero**: this loader
  does not run the DS firmware, so no earlier boot code set it — a model
  boundary, not a hardware claim. `dq_ds_io_register_name`/
  `dq_ds_io_named_list` let the walk print `io refused addr=… register=…
  named=…`, so an unmodeled address is never implied to be a device that
  exists and a named register's own access is never reported as one. Two
  real bugs surfaced: a name lookup that answered for the wrong register
  (`0x04000008` named VCOUNT because the lookup used a fixed four-byte
  width instead of the region's), and `DQ_BUS_MAX_IO_REGIONS` (8) being
  smaller than the regions the runtime now attaches (9), which made
  `dq_game_runtime_init` fail — the table is 12 now. Host **273,924 checks /
  0 failures**, Python **589 OK (9 skipped)**, all scripts and the records
  gate PASS. **The walk now stops on IPCFIFOCNT**: `executed=598,325`,
  `bus-refused addr=0x04000184 width=2 write=1` at `0x020CAD78`
  (`strh r2,[r1]` in `ZeroInitializeIPCCommandHandling`). That register is
  deliberately **not** modeled: the IPC peer is a timing wait, so mapping it
  would only move the stop into a poll that never sees an answer.
- The IPC stop was misnamed, and is now named honestly (2026-12-06, CTR-156
  correction): the records called `0x04000184` "IPCSYNC", but the map puts
  **IPCSYNC at `0x04000180`** and **IPCFIFOCNT at `0x04000184`** (GBATEK
  IPC page, read 2026-12-06). The stop is a FIFO-control write — `0xC408` is
  bits 3/10/14/15: send-FIFO clear, receive-FIFO-not-empty IRQ, error
  acknowledge, FIFO enable — and two instructions later the same function
  polls `0x04000180` for the peer's nibble (`0x020CADA4`). The addresses and
  the stop are unchanged; only the name was wrong. `dq_ds_io_refused_name`
  now names the refused IPC block (IPCSYNC, IPCFIFOCNT, IPCFIFOSEND) without
  attaching it, so the walk prints `register=IPCFIFOCNT` instead of
  `unmodeled` for a device the map knows, and its list is labelled
  `modeled=` so a named refusal is never read as a modeled device. Host
  **273,935 checks / 0 failures**, Python **589 OK (9 skipped)**. The run's
  end is still a bus fault, so it prints `result=UNEXPECTED
  reason=no-named-refusal`: whether that end becomes a named stop class is
  **M2-166's decision**, not a gate to weaken here.
- The IPC device is the run's **named end** (2026-12-06, CTR-157, M2-166):
  the decision is recorded rather than a peer modeled. A peer would need a
  documented nibble sequence and its timing, which this project may not
  invent, so IPCSYNC/IPCFIFOCNT/IPCFIFOSEND stay **unmodeled and
  unattached** and the walk now says what it reached:
  `reset_walk: stop=ipc device=IPCFIFOCNT addr=0x04000184 peer=unmodeled`,
  then `result=PASS`. The PASS is not a PASS-by-luck: it requires the end
  address to be one `dq_ds_io_refused_name` names (so TIMER1 `0x04000104`,
  DMA `0x040000B0` and unnamed gaps can never qualify), `executed >=
  MIN_EXECUTED`, a recorded write, and the fault PC inside guest memory. A
  new `--fixture-io` negative control (16 nops, then a store to TIMER1)
  proves the distinction on synthetic words: it still prints
  `result=UNEXPECTED ... reason=no-named-refusal` with no `stop=ipc`.
  `--fixture` and `--fixture-window` are byte-identical to before, and the
  non-ITCM real run is unchanged (`executed=589,524`, `result=PASS`).
  `python -m unittest tools.tests.test_m2_reset_walk` → 17 tests OK.
- Three Python gates had drifted behind real changes and failed only when
  the pinned image was exported (2026-12-06): `snapshots=3` was asserted
  after CTR-154/M2-163 genuinely added a fourth (the write report) — the
  script itself requires exactly 4 and still compares every one, so the
  expectation was corrected, and the module's `WALK`/`TRACE` existence
  check now resolves `.exe` (it had been passing on a stale leftover file);
  `last_pc` was required to be in the image window, but `0x01FFD364` is a
  real stop in the ITCM's zeroed BSS, a separate 32 KiB window since
  CTR-155, so the check now accepts the image **or** the ITCM window and
  names both on failure; and `test_replay_accepts_the_recorded_wide_header`
  inherited an exported `DQIX_ARM9_BIN`, which let the real replay run past
  the missing-image case it describes — the test now passes an explicit
  environment. Root causes fixed; no assertion widened into meaninglessness
  and none dropped.
- The reset-walk gate now covers the IPC named end, and the `--arm9` path it
  was supposed to test had never worked (2026-12-06, CTR-158):
  `scripts/check_m2_reset_walk.sh` read `image="${1:-…}"`, so `--arm9 PATH`
  made the image the literal string `--arm9` and the real-image branch failed
  on an identity refusal nobody could explain — while a shell with the image
  exported passed. It is parsed now (and an unknown argument is a named
  exit 2). The gate additionally runs `--itcm` with the slice taken from
  `$(dirname IMAGE)/itcm.bin` (a missing slice is a named skip of that one
  check), asserts the exact stop
  `stop=ipc device=IPCFIFOCNT addr=0x04000184 peer=unmodeled` and
  `result=PASS`, asserts `itcm_executed > non-itcm_executed` **read from the
  runs** rather than pinning 598,325 (pinning would make every honest
  interpreter fix a gate failure), and keeps the `--fixture-io` negative
  control (TIMER1 must stay `UNEXPECTED`, and must never print `stop=ipc`).
  Mutation-tested: changing the expected device or the control's address
  fails the gate. Both this gate and `check_interp_coverage.sh` are now run
  by `make check` (`tool-gates`), because both were found drifted and neither
  was ever invoked by it; both are image-free, ~1 s, and keep a named skip.
  Wiring them in immediately found a **flaky test**: the fixture determinism
  check compared both runs' whole stderr, which carries the host's
  `elapsed_ms` (observed `0.00` vs `1.00`). It now asserts the timing line's
  shape and compares stderr with that one value normalised out, so every
  other stderr byte still has to match; three consecutive runs OK.
- The interpreter class census says the next blocker is a **device, not a
  class** (2026-12-06, CTR-159): `interp_coverage --arm9 PATH [--itcm PATH]`
  runs the real prefix through the interpreter and tallies the refusal
  classes. With the bank placed it executes 598,325 instructions and ends on
  a **bus** fault at `0x020CAD78` with **every class at `refusals=0`** —
  `census: summary class=none refusals=0 … note=the-run-ended-on-bus-not-a-
  refusal`. Without the bank it runs into zeroed ITCM memory and prints
  `class=undefined artifact=missing-itcm … result=FAIL`, so a missing bank is
  never reported as a real class. The census deliberately does **not** step
  over refusals: re-entering at `fault_pc + 4` would skip an instruction's
  own effects and describe a machine that never existed, so the tool states
  its ceiling (`census: limit=stops-at-the-first-refusal nothing-allowed
  nothing-stepped-over`). Synthetic output is byte-identical
  (`image=none covered=3 refused=18 fixtures=49`, two runs identical).
  Supporting structure, from the image: the IPC init is reached through a
  thunk `InitializeInterProcessorCommunication` at `0x020CAD18`
  (`ldr ip,[pc]` → `0x020CAD24`) with 8 direct `bl` call sites, and the code
  reachable from the stop's continuation `0x020CAD7C` is 491 functions /
  12,115 instructions at depth 12 — a map of what lies beyond, not an
  execution.
- The 491-function post-IPC closure is now an **executed sub-boundary**
  (2026-12-06, CTR-160): `reset_walk --resume-ipc` runs the entry to the
  refused FIFO store, keeps the state that run reached, and continues at
  `0x020CAD7C`. Nothing is reset between the runs, so `r0-r14`, `cpsr` and
  every written byte are the run's own — the one omitted effect is the store
  the bus refused. The premise is checked: without the ITCM bank the walk
  refuses with the real end (`0x01FFD364`) instead of resuming. Every line
  carries `handshake=not-crossed ipc-store=not-performed`, and the gate fails
  if either is ever printed otherwise. Measured: **189 instructions**, ending
  on a 2-byte **read** of IPCSYNC at `0x020CADA4` (`0x04000180`), after
  `AcknowledgeSpecificInterrupts` (`0x020C6D1C`), `0x020C6AEC` and
  `EnableSpecificInterrupts` (`0x020C6CBC`) — all served by the modeled
  IME/IE/IF. So modelling IPCFIFOCNT alone would buy those 189 instructions
  and no more, and the 491-function static closure is **not reachable by
  execution** as things stand: only its prologue runs. Reaching the rest
  needs the IPCSYNC read answered, which is the peer claim M2-166 refused to
  fake. `boundary result=PASS` means "the continuation ran and stopped at a
  named device", nothing more. Three new tests (labelled run, wrong premise,
  usage); `test_m2_reset_walk` 20 tests OK, gate exit 0 with
  `boundary=post-ipc (executed=189)`.
- The `image="${1:-…}"` class was swept across every script (2026-12-06,
  CTR-163), and the walk/trace bug had **three more instances**:
  * `check_m2_reset.sh` documented `[--arm9 PATH]` and forwarded it to
    `reset_probe` (which does understand it) while its interpreted-entry half
    read only `DQIX_ARM9_BIN`, so the documented form ran half the gate. Worse,
    the gate was wired into **nothing** (only `docs/` mentions it) and had
    drifted: it demanded `mirrors=1 io=7` while the probe has printed `io=9`
    since DISPCNT and DISPCNTSUB were modeled, so its first assertion failed on
    the first run in months. All three fixed — the flag is parsed once and
    feeds both halves, the count is corrected, and the gate is in
    `tool-gates`.
  * `check_m2_state_consistency.sh` took `--arm9` with no value as "no image"
    (`shift 2 || shift`) and skipped quietly, and accepted an undocumented bare
    positional as the image. Both are now `exit 2`.
  * `check_interp_coverage.sh` had the same silent missing-value skip;
    `--arm9`/`--itcm` now need a path. The four remaining `FLAG=$2` scripts
    fail loudly under `set -u` and were left alone: noisy is not the same bug
    as silent.
- Two things were cut from the new code as not earning their keep
  (2026-12-06, CTR-163): `device_census.py --itcm` and `--no-constructors`
  (nothing called either; both views are still reachable through
  `reach_closure` plus `--closure`, and they were measured first — 498
  functions with 20 touching, 317 with 18, so neither adds a device and the
  default 491/20 stands), and the `device-census:` make target (a second entry
  point beside the `tool-gates` line, for a script nothing else calls).
- **M2-191: the three named cuts do not move the ratio; 55.3 still stands, 4.6x
  over budget** (2026-12-06, CTR-170). Implemented in the same disposable
  emitter, each measured on the same two workloads on top of the CTR-169 lean
  bank (static / dynamic switch / entry):

  | change | static | dynamic | vs 55.3 |
  | --- | --- | --- | --- |
  | lean baseline (CTR-169) | 56.9 | 55.3 (56.7) | — |
  | inline main-RAM ld/st (`nds_ld32`..`nds_st8`) | 62.3 | **71.1** (71.8) | +29% worse |
  | inline flag setters (`nds_set_nz*`) | 58.9 | **58.0** (59.6) | +5% worse |
  | PC store every 8th instruction | 56.6 | invalid | diverges 2/46 |
  | no PC store at all (CTR-169) | 178.3 | invalid | diverges 2/46 |

  Why each failed, which is the useful part:

  - **Inline RAM path was already there.** `bus_read_u32`/`bus_write_u32` are
    `static inline` in `runtime_arm.h` over `nds_busf_classify`, and the harness
    registers `g_busf_main` over its full 16 MB window (`harness.cpp:573-576`),
    so main-RAM accesses already compile to an inline range check plus a load.
    Replacing the classifier with a hand-rolled `addr - 0x02000000 < size`
    check adds a second bound check at every site and *grows* the bank by ~1,700
    instructions; measured 71.1, worse both statically and dynamically. The
    stock classifier constant-folds better than the hand-rolled version.
  - **Lazy NZCV has nothing to defer.** Generated code reads no NZCV bits at
    all; the only readers are the condition helpers (`arm_cond_passes_i`),
    which test CPSR bits directly at the condition site. Deferring N/Z would
    therefore only move work to readers that already pay two bit tests. The
    remaining cost is the setters themselves, and inlining those (exact
    bodies from `runtime_arm.cpp`, C/V included) measured 58.0 — no gain; they
    are cold enough that the call is not the bottleneck.
  - **PC in a host register is blocked by the exit contract, not the emitter.**
    The bank's exit state *is* `g_cpu.R[15]`: `runtime_should_yield_slow`
    (`harness.cpp:340-345`) and the harness completion check
    (`harness.cpp:607-610`, `R[15] == g_stop`) both read it, so the store is the
    observation point, not decoration. Spacing it out (1 in 8) fails at guest
    instruction 2 exactly like removing it entirely. A register-resident PC
    needs the exit path to publish the PC explicitly at every block exit — an
    interface change, and a different experiment from a line cut.

  Conclusion: the remaining 4.6x is **structural**, not scaffolding. Per guest
  instruction the lean bank still pays a global counter increment (~4), a
  label/goto plus PC store (~5), an inline bus classify plus access (~6 per
  memory op), and memory-resident register traffic (`g_cpu.R[]`). Closing it
  needs a different code generator — block/superblock emission with guest
  registers mapped to host registers, an explicit PC handoff at block exits,
  and a register-resident counter — not more line cuts. Note the attribution
  method's noise floor is about +-3 per guest instruction (coverage 97-99%).
- **The lean-emitter experiment is measured: 55.3 per guest instruction, 4.6x
  over the 804 MHz budget** (2026-12-06, CTR-169). A disposable copy of the
  pinned recompiler (with the tracked exact-size finder patch) was given an
  env-gated line filter at the single per-instruction emission point
  (`main.cpp`: the `ArmCodegen::emit_instr` call), so every variant came from
  the recompiler rather than from hand-edited C. Dynamic ratios, same harness
  and weighting as CTR-168 (switch workload, 482 guest instructions; entry in
  brackets):

  | variant | static | dynamic | vs base |
  | --- | --- | --- | --- |
  | baseline | 174.8 | 192.8 (194.0) | — |
  | no trace events | 171.7 | 193.3 (196.3) | ~0 |
  | no timing (tick + mem cycles) | 87.8 | **94.1** (96.5) | **-51%** |
  | no yield/hook/unwind checks | 154.9 | 171.4 (178.9) | -11% |
  | all three | 56.9 | **55.3** (56.7) | **-71%** |
  | no per-insn PC store | 178.3 | invalid | diverges at 2/46 |

  So the answer to the question is **no**: 55.3 is still 4.6x over the 12.0
  budget at 804 MHz (and ~14x over at 268 MHz). **Timing scaffolding bought
  the most** — removing `runtime_tick` and the per-access `runtime_mem_cycles`
  alone halves the cost, because every instruction was carrying cycle
  accumulation and two code/data cycle counters; the yield/hook/unwind checks
  are worth another 11%; trace events are free in this workload. The combined
  cut is superadditive (55.3 rather than the ~74 the single cuts suggest),
  because dropping the tick also lets the compiler drop the cycle temporaries
  and their register pressure. The **per-instruction PC store is not
  scaffolding**: removing it broke dispatch and return, so a lean backend has
  to keep the PC in a host register and materialise it only on exit — a design
  change, not a line deletion. All valid variants kept the semantic
  comparison PASS; note that the lean bank has **no cycle model at all**, so a
  shipping port still needs a replacement (block- or frame-level) timing
  scheme. Rig lives in the ignored `build/tmp/lean/` (`one.sh`, `instrument.py`,
  `ratio.py`), not yet tracked.
- **The dynamic cost is higher than the static one, so the figure holds** (2026-12-06, CTR-168). The wide bank was instrumented with a
  per-guest-instruction hit counter and run through the real host harness: 46
  guest instructions at the entry and 482 across the nine switch selectors.
  Each instruction's hits were then weighted by that instruction's own ARMv6K
  cost, attributed by debug line (99.4% of the 53,845 instructions attributed
  to 308/308 labels). Dynamic ratio: **194.0** (entry) and **192.8** (switch)
  ARM instructions per guest instruction, against 174.8 static — the static
  number was, if anything, a slight *under*-estimate. The count excludes the
  runtime helper bodies the bank calls (`bus_write_u32`, `runtime_tick`,
  `runtime_mem_cycles`, `arm9_cycle_combine`), so it is a lower bound, and the
  instrumentation itself does not perturb it because the costs came from the
  uninstrumented object. Limits: two small entry points, not a game frame.
- **Code expansion is measured and it is the port's blocker** (2026-12-06,
  CTR-167). The pinned ndsrecomp (`60f6652`) was built in a disposable tree on
  this host and emitted the 27-function wide bank: **308 guest instructions**
  (1,232 B). The bank matches the recompiler's own IR reference on both 64-bit
  and 32-bit hosts (switch selectors 0..8, function check, dispatch
  `bad=0 misses=0`), so the pipeline is trustworthy. The generated C is 384,844
  B; compiled `-O2 -march=armv6k -marm` it is **223,674 B of `.text` and 53,845
  ARM instructions — 174.8 per guest instruction**, a **181×** code expansion.
  The cause is visible in the emission: every guest instruction carries a PC
  store, a yield check, an instruction counter, a hook test,
  `runtime_mem_cycles` per access, `runtime_trace_event` per access, a
  code-cache key and `runtime_tick(arm9_cycle_combine(...))` — a cycle-accurate
  emulator inlined per instruction, not a port. Stripping only that
  timing/trace/hook work (an estimate: the stripped build is not a valid
  runtime) leaves 12,131 instructions, **39.4 per guest instruction**.
  Real-time needs at most `host_clock / guest_clock` host instructions per
  guest instruction at 1 IPC: **4.0 at 268 MHz, 12.0 at 804 MHz**. So the
  default emission is 15-44× over budget and even the stripped semantic
  lowering is 3-10× over. This answers immediate correction #1 in the negative
  for a 1:1 ahead-of-time translation of every guest instruction: the shipping
  path needs a lean backend (lazy flags, no per-instruction PC store, inline
  RAM fast path, block chaining), not this emission. The figures are static
  instruction counts, not measured cycles, and assume 1 IPC on both sides.
- The ARMv6K half of the exact-size gate never ran on this host (2026-12-06,
  CTR-167): `check_exact_size_boundary.sh` left `TMP`/`TEMP` at `C:\WINDOWS`,
  so the compile failed with `Cannot create temporary file` and the gate exited
  3 *after* its host comparisons passed. It now points the ARM compiler's
  temporaries at the OS temp folder like the other host gates, and the gate
  exits 0 with `CTR-016 exact-size boundary: PASS`.
- The M2 scope is decided and recorded as **ADR-015** (2026-12-06, CTR-166):
  M2 exits at the IPC boundary; the ARM7 peer, exception entry, interrupt
  sources and guest timing are M3. The reason is CTR-157's: the boundary poll
  cannot exit on a zero reading (`0x020CADD8 movle r5, r1` resets the retry
  counter), so satisfying it would mean fabricating a value the hardware never
  guaranteed. M2's completion is therefore a proof — every encoding on a
  reachable path implemented or refused by name, every device modelled or
  refused by name, the three stops pinned — not a running game.
- Whole-image opcode census (2026-12-06, CTR-164): `tools/m2/opcode_census.c`
  sweeps every 4-byte word of `arm9.bin` through `dq_interp_step` in a
  throwaway sandbox (one 128 MiB guest window, a fresh CPU per word, condition
  flags set so the word's own condition passes) — there is **no second
  decoder**, which is the point: a separate classifier would drift from the
  interpreter. `arm9.bin`: **words=248,728 supported=239,575 refused=8,544
  bus=609 swi=950**. Refused by class: undefined 2,733; coprocessor 2,391;
  data-processing-opcode 801; pc 507; load-store-unprivileged 387;
  load-store-writeback 386; extra-load-store-register-offset 303;
  load-store-register-offset 289; media 288; block-transfer 269;
  register-shift 56; psr 55; extra-load-store 36; thumb-mode 21; unaligned
  11; swap 7; load-store-post-index 3; multiply 1. The linear count **includes
  data** (literal pools, tables, float constants), so it is an upper bound on
  possible gaps, not a list of them; the tool prints that limit on every run.
  `bus=609` (0.24%) is the sandbox's own window being left by a register
  offset — never a class gap, and a real occurrence would surface as a bus
  fault at execution time. The gate asserts the invariant
  `supported+refused+bus == words` and that every counted refusal names a
  class rather than asserting `bus=0`, which the measurement does not support.
  8 tests; gate in `make check`.
- The census found **real opcode gaps on real code** (2026-12-06, CTR-164). A
  one-off sweep restricted to a closure manifest (586 functions, 13,628 words)
  reported 118 refusals and 12 bus. Three addresses were disassembled by hand:
  `mcr 15,0,r0,cr7,cr10,{4}` at `0x020008D4` (a CP15 cache op — the ADR-014
  refusal, expected), `ldrb r5,[r3,#-1]!` at `0x0200099C`
  (`load-store-writeback`, 16 words) and `ldrb r1,[r0,lr,lsr #15]` at
  `0x0200C204` (`load-store-register-offset`, 9 words). All three are real
  instructions, so M2 has genuine gaps on code the executed prefix never
  reached. The code list behind the 118 was not checked in, so that number is
  context and not a gate. One claim was withdrawn on inspection:
  `0x0200C2A0`, reported as an exception-return `ldm^`, disassembles as
  `0xD8D9D9DA` — a byte table, not code.
- The SWI census (2026-12-06, CTR-165) found **no real SWI** and one
  mis-classification. 950 SWI-encoded words in `arm9.bin` across 737 distinct
  imm24 values, but the only plausible-looking ones are data: `0xAF000001` at
  `0x020CA958` is the literal loaded by `ldr r3,[pc,#16]` at `0x020CA940`, and
  `0x020E7904` sits in a float table (`0x3F800000` = 1.0f). In the restricted
  closure sweep all 4 SWI-encoded words were in in-body literal pools. So SWI
  support is not yet demanded by anything the interpreter reaches — but when
  it is, the log will lie: `0xEF......` has cond `0xE`, passes the `cond==0xF`
  undefined check, takes space `111` and is rejected by `coprocessor()`'s
  first mask, so an SWI stop is named **`coprocessor`**, indistinguishable
  from an MRC/MCR stop, and `undefined` is unreachable for SWI (G4).
- IRQ delivery is audited and absent (2026-12-06, CTR-166), recorded in
  `docs/re/M2_IRQ_AUDIT.md`: no vector fetch, SPSR save, mode switch or LR_irq
  anywhere; IME/IE/IF are modelled storage with **IF hardwired to 0** and no
  setter (`src/core/ds_mmio.c:152-158`); TIMER0 and VCOUNT never advance;
  `DQ_CPSR_I_BIT`/`F_BIT` are defined, settable through MSR and **read by
  nothing**; `runtime_exception_return` restores a mode nothing can enter and
  has no caller. The post-IPC stop `cpsr=0x6000009F` is System mode with I=1,
  so even a working entry would be masked there. Named gaps G1–G6 are in that
  document; G4 and G6 are M2's own, G1–G3 are the M3 delivery layer ADR-015
  places out of scope, and G5 is a recording/assert task.
- The post-IPC closure is censused for device use (2026-12-06, CTR-161):
  `tools/ctr016/device_census.py` decodes each of the 491 functions and finds
  **20 that name a candidate device address** through a PC-relative literal,
  **471 that name none**, across **17 distinct addresses**: 5 modeled, 2
  named-but-refused (IPCSYNC, IPCFIFOCNT), and **10 unmodeled and unnamed**
  (`0x04000004` DISPSTAT twice, `0x04000304`, `0x0400006C`, `0x04000020`,
  `0x04001026`, `0x04000240`, `0x04000247`, `0x04000280`, `0x040002A0`, and an
  unaligned `0x04000033` whose DS meaning is not asserted). The tool states
  its own limit — `limit=pc-relative-literals-only runtime-computed-addresses-
  not-seen` — so `clean=471` means "names no device in the two forms seen",
  never "runs without a device". Building it fixed two decoder bugs that had
  silently corrupted the answer: a PC-relative `ldr` names a device through
  the word it **loads** (the first version compared the pool address), and the
  `ldr` mask folded bit 23 (U) into the pattern, so `ldr r3,[pc,#128]`
  decoded downward and read a code word as a literal — which hid IPCSYNC and
  invented a false IME hit. A test now parses `ds_mmio.c` so the mirrored
  name tables cannot drift silently. `check_device_census.sh` is in
  `tool-gates`; 11 tests OK.
- The sub-boundary is now readable address by address (2026-12-06, CTR-162):
  `reset_trace` gained `--itcm` (it had no ITCM support at all, so the premise
  was unreachable in that tool) and `--resume-ipc`, tracing the continuation
  from `0x020CAD7C`. Result: the **189 instructions are only 63 distinct
  PCs**, with **8 call targets** — `0x020C6D1C`, `0x020C6AEC`, `0x020C6B58`,
  `0x020C6B10`, `0x020C6B34`, `0x020C6B50`, `0x020C6B4C`, `0x020C6CBC` — i.e.
  a short interrupt-setup cluster, not a run of game code. The summary says
  `note=call-targets-not-named-functions`: there is no symbol table in that
  tool, so it reports call targets rather than pretending to know function
  boundaries. Existing modes were diffed byte-for-byte against a binary built
  from the previous source. The same `image="${1:-…}"` bug the walk gate had
  was in `check_m2_reset_trace.sh` too; arguments are parsed there now, and
  both trace and census gates run in `make check`.
- Two platform constraints recorded from a survey (2026-12-06): VRAM is one
  shared 6 MiB pool, so a texture budget is not additive with a render-target
  budget (`docs/architecture/MEMORY_BUDGET.md`); and "buildable" is not
  "launches", an emulator run or desktop screenshot is never hardware
  evidence, and L2/L3/L6 are separate claims (`docs/architecture/M2_GATE.md`).
  Both cite `Alexispher/pocketport-anything` (MIT) as a comparison, not as
  authority.
- The packaging path could package a stale ELF (2026-12-06, CTR-156):
  `scripts/build_cia.sh` ran `make` **only when `dqix3ds.elf` was missing**,
  so it printed "built:" over an ELF from an earlier tree — caught because
  `strings dqix3ds.elf | grep DISPCNTSUB` found nothing in the package the
  script had just "built". It now always builds the main target and refuses
  to package an ELF older than its newest source, the same rule the host
  gate applies. The re-linked package carries the CTR-156 code
  (`dqix3ds.elf` 1,609,968 B `a7fa198a…`, `dist/dqix3ds.cia` 172,992 B
  `70463ee4…`, `dist/dqix3ds.3dsx` 207,924 B `7945d4c1…`).
- A build gate for the CTR app (2026-12-05, CTR-114 / M2-127):
  `scripts/check_ctr_build.sh` is a named skip without devkitARM, and with it
  builds, then asserts: exit 0; `dqix3ds.elf` 1,543,104 B and
  `dqix3ds.3dsx` 200,148 B are newer than the build start (a stale
  artifact fails); ARM with `Tag_CPU_arch v6K`, `Tag_FP_arch VFPv2`,
  `Tag_ABI_VFP_args VFP registers`; `4 weak, 0 strong` undefined symbols
  (`__register_frame_info`, `__deregister_frame_info`, `userAppExit`,
  `userAppInit`); `dq_game_runtime_enter_interpreted linked`; and both
  artifacts git-ignored (`dist/dqix3ds.3dsx` is the tracked release
  artifact and is never touched). Verified green (`ctr-build: PASS`, exit 0);
  proven loud with a syntax error in a temporary source (exit 2, the file
  named), then reverted. Not exercised: the no-toolchain skip branch
  (devkitARM is present here), and nothing is run on hardware.
- The CTR app links (2026-12-05, CTR-113 / A6): **devkitARM 16.1.0 is
  installed at `C:\devkitPro\devkitARM`**, which falsifies A2's premise, and
  `make -j8` now links the app: `dqix3ds.elf` 1,543,104 B with
  `Tag_CPU_arch v6K`, `Tag_FP_arch VFPv2`, `Tag_ABI_VFP_args VFP registers`,
  machine ARM, entry `0x100000`, only weak undefined symbols
  (`__register_frame_info`, `userAppExit`), and `dq_game_runtime_enter_interpreted`
  linked in; `dqix3ds.3dsx` 200,148 B. `implemented-unverified`: the build
  is not hardware evidence and the app was not run. Amendment A6 records it;
  a build gate is queued as M2-127.
- Probe identity (2026-12-05, CTR-111 / M2-125): `reset-probe` and
  `budget-probe` now print `binary <path> md5 <hash> mtime <time>` before
  running, so every gate run names the binary: `reset_probe` md5
  `3cfae224…` still gives `reset state=preflight`, `first_unmapped=none`;
  `budget_probe` md5 `370798aa…` still gives `verdict: PASS`. The subagent
  for this task died without a report, but its file edit had landed; I
  verified it myself.
- CTR scan (2026-12-05, CTR-112 / M2-126): `scripts/check_arm.sh` now
  scans both object sets (`core`, `ctr`) and matches the NEON encoding space
  (first byte `0xF2`/`0xF3`/`0xF4` in ARM state; VFPv2 is `0xEE`/`0xED`).
  The first injection (`vpmax.s8`) had passed the mnemonic list, which is
  why the encoding-space match was added. Measured: both sets `clean`,
  `504K`, `ARMv6K verification passed`; an injected raw NEON word fails
  with its disassembled line; with the refs absent `ctr: skipped (no CTR
  objects…)`.
- Reset gate covers the interpreted entry (2026-12-05, CTR-109 / M2-123):
  `scripts/check_m2_reset.sh` now also builds and runs the host test with
  `DQIX_ARM9_BIN` (via `make -f Makefile.host test DQIX_ARM9_BIN=…`) and
  requires `real-image ran (…)` plus exit 0. Measured: with the image
  `interpreted-entry: result=PASS`, `195,024 checks, 0 failures`,
  `reset: result=PASS`, exit 0; unset `interpreted-entry skipped
  (DQIX_ARM9_BIN unset)` and PASS; `nope.bin` exits 1 with
  `error: interpreted-entry failed (make exited 2)`. So a regression in the
  recorded stop (`0x02000AB0` / `coprocessor` / 6) now fails the reset gate.
- **Harness discovery that explains the earlier silent skip:** in this
  command runner a parent shell's **exported variables do not reach child
  processes** — `export X=abc; sh -c 'echo "[$X]"'` prints `[]`, while
  `env X=abc sh -c …` prints `[abc]`. So `DQIX_ARM9_BIN=… sh script` looks
  like "unset"; every gate invocation with a variable must use the `env
  VAR=…` form or make's `VAR=…` argument form.
- Functional pin-table tests (2026-12-05, CTR-110 / M2-124):
  `tools/tests/test_references_pins.py` now has 12 tests; the six new ones
  run `bootstrap_references.sh` in a temporary root with real local
  `git init`/`commit` clones (no network) and assert the named refusals come
  from that fixture table: `ok good <HEAD> (good/include)` for a valid row,
  `wrong-commit`, `include-missing`, `not-cloned (fake-pin…)`,
  `pins-table-columns` and `pins-table-missing`. Proven to catch a script
  that stops reading the table: with a hardcoded pin list the same assertion
  fails (`not-cloned (olde-pin…)` instead of `fake-pin`). Suite **540 OK**;
  host gate **195,012 checks, 0 failures**; audit exit 0. Limit: `--check`
  only (the fetch path needs network), and the tests skip without bash/git.
- Pin table is gated (2026-12-05, CTR-108 / M2-122): `tools/tests/
  test_references_pins.py` (6 tests) parses `scripts/references.pins.tsv`,
  checks seven columns, well-formed languages/urls/commits/paths, that each
  include dir is inside its own clone, that every pin matches REFERENCES.md
  (the authority), that both scripts name the table, and that no script keeps
  a pin literal. A bad pin edit now fails the gate, not a manual drift
  check. The failures were proven, then reverted: a wrong citro3d commit →
  `table be2001fee08c, REFERENCES.md 9f21cf7b380c`; a commit literal
  appended to `check_arm.sh` → `test_no_script_keeps_its_own_pin`; a five-
  column row → `1 != 6` and `5 != 4`. Restored: 6 tests OK, full Python
  suite **534 OK**, host gate **195,012 checks, 0 failures**, audit exit 0;
  no pin literal remains in either script.
- One shared pin table (2026-12-05, CTR-107 / M2-121): the four reference
  pins now live in `scripts/references.pins.tsv` only (name, language, url,
  commit, checkout path, include dir, header), and both
  `scripts/bootstrap_references.sh` and `scripts/check_arm.sh` read that file
  — the audit's hardcoded include list and header list are gone. Drift was
  proven against the shared table, not assumed: pointing citro3d's include at
  a nonexistent dir made `--check` refuse `include-missing
  (references/citro3d/nope)` and the audit report `citro3d: skipped` then
  fail on citro2d's `#include <citro3d.h>` (exit 1); after restoring, the
  audit is green again (exit 0, three headers parse, 504K). The first
  table layout was wrong and running it said so: the `checkout path` for
  libctru had to be `libctru` (the clone's `.git`) while its include dir
  stays `libctru/libctru/include`, otherwise `--check` refused
  `not-cloned (libctru)`. `--check` prints all four `ok`; host gate
  **195,012 checks, 0 failures**, binary md5 `cabd3afb…`, Python OK.
- CP15 rule settled (2026-12-05, ADR-014, CTR-106): `DECISIONS.md` ADR-014
  fixes the rule from the ARM11 MPCore TRM (DDI 0360 r2p0, Table 3.2 /
  §3.4.7): CRn 7 cache maintenance is a documented no-op; every other CP15
  access is refused on both sides (interpreter and `runtime_coproc_read`/
  `write`); no fabricated value, not even the generic `0x00054078`; extending
  it is a new decision. `docs/architecture/M2_RUNTIME.md` §2.14 now states
  the same rule, the interpreter's measured stop and the OA-019 dependency,
  and its earlier "the next work" paragraph for the bridge helpers was
  corrected (the helpers exist). **OA-019** (open) records the missing
  3DS-specific source: VINITHI level, endian configuration, TCM geometry.
  `scripts/check_arm.sh` now also parses the pinned reference headers:
  citro3d `citro3d.h`, citro2d `citro2d.h`, picasso `picasso.h` — and
  running it found two real dependencies: citro2d needs citro3d's include
  dir, and citro3d's non-`__3DS__` fallback omits `u16`, so the flag is now
  `-D__3DS__`. picasso is C++, so it is parsed with `arm-none-eabi-g++` and
  named as a skip if that driver is absent. Audit exit 0, `504K`.
- CP15 read not implemented (2026-12-05, CTR-106 / M2-120): the reset entry
  still stops at `0x02000AB0` (`0xEE110F10`, `mrc p15,0,r0,c1,c0,0`) as
  `coprocessor` after 6 instructions. A reachable document (ARM11 MPCore TRM
  DDI 0360 r2p0, Table 3.2 and §3.4.7) pins the generic MPCore reset value
  `0x00054078` but the V/U/EE bits come from configuration inputs
  (VINITHI, endian) that no 3DS-specific reachable source documents; our own
  decode of high vectors suggests VINITHI HIGH, which is inference, not a
  source. Also a read alone would not advance the path: `func_02000ab0`
  follows with CR1 writes, CRn 7 maintenance (documented no-op) and CR6
  DTCM setup, and any CP15 access other than CRn 7 is a documented refusal
  in `docs/architecture/M2_RUNTIME.md` §2.14 — and changing only the
  interpreter would desynchronise it from `runtime_coproc_read` in the
  generated-bank side. Extending the rule is a DECISIONS.md change that
  needs the missing 3DS-specific source; nothing was changed.
- Gate visibility and a stale-binary hazard (2026-12-05, CTR-104 / M2-118):
  the real-image block is no longer silent — `real-image skipped
  (DQIX_ARM9_BIN unset)` / `real-image ran (<path>)` / `real-image FAILED
  (cannot open <path>)`, and a bad image fails the gate (195,013 checks, 1
  failure). This host's make does not inherit exported variables, so the
  working form is `make … DQIX_ARM9_BIN=<path>`. Measured baselines are now
  **195,012 checks, 0 failures** without the image and **195,024** with it
  (528 Python OK). Stale tests fixed: a pointer/int compare in
  `test_overlay.c`, an `LDRH r5,[pc,#0]` fixture actually encoded as Rn=0
  in `test_guest_interp.c`, and a pre-M2-115 stop in
  `test_generated_runtime.c`. **Hazard, unfixed:** `build/host/
  dqix3ds_tests` can stay stale while make and gcc both exit 0 (same md5 and
  mtime), so any gate number from this host is suspect unless the binary
  changed — a stale-binary guard is queued, not done.
- Reference pins complete (2026-12-05, CTR-103 / M2-117):
  `scripts/bootstrap_references.sh` pins libctru `0347d0da6891`, citro3d
  `9f21cf7b380c`, citro2d `147b02aae021` and picasso `d522455ea59c`, each
  verified at its commit with its include dir; `--check` exits 0 with all four
  `ok`, and `scripts/check_arm.sh` still passes (504K). Picasso's headers are
  in `source/`, not `include/` — the first pin was refused as
  `include-missing`, so the path is measured, not assumed. Only libctru is
  compiled against today; the other three are pinned for M3.
- Interpreter extra load/store and the reference pin (2026-12-05, CTR-101 /
  M2-115, CTR-102 / M2-116): the interpreter now covers LDRH/STRH/LDRSB/
  LDRSH with an immediate offset (an odd halfword address is refused as
  `unaligned`; LDRD/STRD and register offsets are named refusals), so the real
  reset entry runs **6 instructions** and stops at **`0x02000AB0`** with
  `unimplemented`/`coprocessor` — the CP15 control read `mrc p15,…` (measured
  trajectory in docs/re/ARM9_ENTRY.md §5.1). Not a boot, and CP15 is not
  modelled. `scripts/bootstrap_references.sh` (new, `--check` supported) pins
  `references/libctru` at `0347d0da689131a650edee476022ebc64c6cebba`, so
  `scripts/check_arm.sh` now compiles the CTR sources (`8 objects`, not linked
  without devkitARM) instead of skipping, and the whole ARMv6K audit passes.
  Host gate with the real image: **194,905 checks, 0 failures** (194,892
  without it, on then-current fixtures; superseded by CTR-104's 195,012 /
  195,024). The silent skip of a relative `DQIX_ARM9_BIN` is fixed in
  CTR-104.
- CTR boot wiring and gate toolchain (2026-12-05, CTR-100 / M2-114): the app
  now runs the interpreted reset entry in its boot path
  (`run_reset_entry()` in `src/ctr/main.c`, before the presentation loop):
  it reads `/3ds/dqix3ds/boot/arm9.bin`, loads it into the game runtime and
  calls `dq_game_runtime_enter_interpreted(0x02000800, 1000)`, printing
  `entry <stop|handoff> … insns fault pc ime`; a missing file prints
  `no-image` and the boot continues. The host gate now passes with the
  **default `cc`** (UCRT64 GCC) instead of needing clang: `TMP/TEMP/TMPDIR`
  are set per compiler command to the OS temp dir (never exported, or
  Python's tempfile would write inside the project), and
  `scripts/check_arm.sh` does the same. `make -f Makefile.host check` with
  the default `cc`: **194,892 checks, 0 failures; 528 Python tests OK**.
  `scripts/check_arm.sh`: core ARMv6K audit `passed`; the CTR sources are
  skipped because `references/libctru` is absent, so the new `src/ctr` code
  is **not compile-checked** (no devkitARM/libctru here).
- Reset entry execution (2026-12-05, CTR-100 / M2-114): the opt-in interpreted
  entry (`dq_game_runtime_enter_interpreted`, `src/core/reset_entry.c`,
  default-off) runs the reset entry on the modelled bus. Synthetic fixture: two
  words execute, a `stmdb sp!` and a `b` into a bank-covered PC hand off to the
  bank; refusals are named (budget, Thumb entry, foreign interp, `budget`,
  `stop`). Real image (`DQIX_ARM9_BIN`): **first stop `unimplemented`
  (`extra-load-store`) at `0x02000808`, 2 instructions executed**, IME still
  masked — the next word is the `ldrh` VCOUNT poll. The interp's fault fields
  now name the refused access (`fault_addr`/`fault_width`/`fault_write`). The
  fallback lives in `reset_entry.c` because the bridge link check forbids
  interpreter symbols in the bank+bridge link. Trap fixed: `scripts/
  check_m2_reset.sh` passed the inherited `TMP=C:\WINDOWS` to `cc` (GCC) and
  never built the probe; it now exports an in-tree TMP/TEMP/TMPDIR. Gate: host
  **194,892 checks, 0 failures** (with the real image), Python **528 OK**,
  reset preflight `PASS`. Not hardware or boot evidence; no call site in
  `src/ctr` yet.
- Seeded target (2026-12-05): `vblank9:60000` is the default `--event`
  (`SEEDED_EVENT` in `oracle_compare.py`). Sampled in one run at 30000 /
  45000 / 60000: `ipcsync_w` 7819 flat (boot handshake only), `fifo9to7`
  693 → 1112 → 1383, `fifo7to9` 29397 → 44043 → 58791, `spi_w` 144805 →
  216215 → 288775, `irq9` 1458440 → 2290021 → 3024908, `irq7` 288766 →
  433176 → 577760, `soundbias_w` **0 at every count** (1, 600, 3600,
  30000, 45000, 60000; no dropped 8-bit write logged), so `soundbias_w`
  never becomes non-zero up to 1,000 s and stays unobserved. Live at the
  target: vblank9/7, fifo9to7, fifo7to9, spi_w, irq9, irq7; frozen:
  ipcsync_w and soundbias_w. Rates are not constant (`fifo9to7` +419 → +271,
  `irq9` +831581 → +734887 per 15k frames), so a future run compares
  exact counts at that count, never a rate. main RAM at 60000
  `9c72be77…e406`. Trap found and fixed: `scripts/m2_oracle.sh` linked an
  existing `libcore.a` without rebuilding, so a stale-core binary showed
  `irq9`/`irq7` right and the five newer counters at 0; the script now
  always builds the core first.
- Identity refusal (2026-12-05): the server answers `identity` with
  `backend` + `build` (SHA-256 of the executable; `launcher` for the test
  stub), and `oracle_compare.py` refuses two runs of the same real binary
  by name (`identity-not-a-differential (both ends are melonds/<build>)`,
  exit 2) and prints `provenance:` for every run. A run involving the
  fake backend is labelled `(synthetic fixture, not a differential)`. The
  old two-melonDS cycle now refuses; the former `equal (5 fields)` run is
  superseded and removed from the current claim.
- Frontend written (2026-12-05): `tools/m2/nds_oracle.cpp` implements
  every `Platform::*` hook (files, threads, mutexes, semaphores, clocks,
  saves/firmware no-ops, net/MP/camera/mic/audio refused, dynamic
  libraries null) and a line protocol on stdin/stdout; the loopback JSON
  server is `oracle_server.py --backend melonds`, which spawns it and
  translates, so the C++ side never parses JSON. Local unshipped patch to
  the pinned checkout: `src/oracle_counters.h` plus an increment in
  `NDS::SetIRQ` and VBlank counters in `GPU.cpp`.
- Two silent-wrong-answer traps found and fixed: the frontend must be
  compiled with the core's own definitions (`-DJIT_ENABLED -DNOMINMAX
  -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=_WIN32_WINNT_WIN8`) or `NDSArgs`
  layout differs and the constructor crashes reading garbage; and
  `Running` is set by `NDS::Start()`, not `Reset()`, so without it
  `RunFrame()` never advances the event count.
- Boot evidence (oracle only, 2026-12-05): USA `nds` 268,435,456 B with
  `roms/bios7.bin` (no bios9/firmware dump; FreeBIOS + generated
  firmware). `run_to_event vblank9 1` → `reached 1 terminal 0`; counts
  `vblank9=1 vblank7=1 irq9=0 irq7=0`. main RAM 4 MiB SHA-256
  `ad59c1753e770aeb1d1b2c64091e2928e4c2530886e9c19a406acf8e70141aa4`;
  engine A framebuffer (RGB565 LE) SHA-256
  `1bffa7ef9c11319de313a60f5ae2cbcc486e5e40ebb3e25f31b550ca8aa916b0`;
  two runs byte-identical. Reported events: `vblank9`, `vblank7`, `irq9`,
  `irq7`; `ipcsync_w`, `fifo9to7`, `fifo7to9`, `spi_w`, `soundbias_w` are
  reported (earlier absent) and a comparison no longer skips them.
- Loopback cycle (2026-12-05): before the identity handshake, two servers
  on 19842/19843 gave `equal (5 fields)` three times and a selfcheck hit;
  that result was identity and is now **superseded**. After the handshake
  the same two-server run is refused (`identity-not-a-differential`) with
  `provenance: native=melonds/898576fe6d53 oracle=melonds/898576fe6d53`,
  exit 2, servers stopped, 0 listeners and 0 `nds_oracle` left. The
  compare's equal path is now only host-tested with the fake backend and
  is labelled synthetic.
- Not possible yet, and not substituted: the native side of the
  comparison has no host runtime that speaks the protocol (the runtime is
  the 3DS app), so a **native-vs-oracle differential** cannot run; the
  two identical oracle runs are determinism, not a differential, and are
  not claimed as one.
- Implementation (2026-12-05, M2-113): `tools/m2/oracle_protocol.py` (line
  JSON client, `parse_event`, `first_divergence`, `describe_divergence`),
  `tools/m2/oracle_server.py` (loopback `socketserver`, `fake` synthetic
  backend, `melonds` backend refused by name with `host-cxx-missing`),
  `tools/m2/oracle_compare.py` (reset both, run both to one event count,
  compare all 9 counters plus requested regions/engine framebuffers, report
  the first differing byte with offset and address; `--selfcheck` negative
  control) and `tools/tests/test_m2_oracle.py` (19 cases).
  `scripts/m2_oracle.sh verify` checks the pinned SHA-256
  (`9f3f8a24…` verified), `build` builds `build/tmp/nds_oracle.exe`,
  `selftest` runs the 20 cases (19 plus the JSON-to-line adapter against
  a stub process). `oracle_compare.py` now skips an event either end does
  not report and names it, instead of comparing two zeros. Evidence: 20/20
  OK, full Python suite **524 tests OK (1 skip)**, host gate **194,780
  checks, 0 failures**. The demo printed
  `selfcheck: perturbed mainram detected=YES (offset 0x0 (address
  0x02000000): left 0x0f, right 0xf0)` then `verdict: equal (11 fields,
  event vblank9:50)`.
- Research (2026-12-05, web): the same lineage solved this. `ndsrecomp`
  (`RetroPortingToolKit/ndsrecomp`, the upstream of our baseline) ships
  `oracle/`: melonDS (pinned tag) built as a SEPARATE binary
  `nds_oracle` that embeds the core and serves a line-delimited JSON
  command set on `127.0.0.1:19843` (`regs`, `read_mem`,
  `read_region`, `framebuffer`, `touch`, `keys`, `run_to_event`,
  `event_counts`, `reset`), plus `diff_mem.py`, `diff_frame.py` and
  `find_first_diverge.py`; it syncs on hardware events (VBlank IRQ,
  IPCSYNC/FIFO, DMA/timer), never frame numbers. Its README calls the
  melonDS patch out explicitly (no TCP state server upstream), and that
  repo's license is NOASSERTION: documentation only, our own tool is
  written from the documented behaviour, never copied. Options for the
  scripted-input half: (a) that patched separate binary (most faithful,
  most work); (b) BizHawk's NDS core with the MIT Lua bridge
  (`BizHawk-nds-mcp`: input sequences, touch, memory domains, states);
  (c) `agent-desmume` (GPL-3.0, headless DeSmuME CLI: buttons, touch,
  save/load state, RAM read/poke) for input while melonDS supplies
  states.

### CTR-057 — Overlay table across the three regions
- Owner: RE. Status: **verified-host** (2026-12-03). Depends: CTR-015,
  CTR-051.
- Goal: settle whether the 35-entry overlay table is region-stable before
  trusting one region's offsets.
- Evidence: `tools/dqixoverlay.py` on the local USA/EUR/JPN dumps: 35 entries
  each, same order and file ids; USA/EUR also share RAM size and BSS. EUR
  differs in 28 stored sizes by 20 B (compression padding); JPN shifts every
  RAM address by `+0x1780`, 26 RAM sizes and 4 BSS sizes. Each table is
  1,120 B at `0x09FE00` with a distinct SHA-256. Structural agreement,
  not byte identity. Record: `docs/re/ROM_INVENTORY.md`.
- Consequence: overlay identity can be keyed by entry id, and per-region
  addresses stay data, never constants.

### CTR-058 — DLC quests and guests from the local cartridge
- Owner: gameplay/runtime. Status: queued. Depends: CTR-052 (quest flags),
  CTR-038.
- Goal: activate the 64 DLC quests and 23 special guests in-game without
  Nintendo Wi-Fi Connection.
- Design: the data ships on the cartridge and WFC only enabled it in the
  save, so set the save's quest flags with the verified writer. Never
  download third-party data, never contact Nintendo, and keep a backup and
  restore path. Recorded in DECISIONS ADR-012.
- Acceptance: a real save gains the quests/guests; the unedited save is
  unchanged; the byte diff is only the intended flag bytes; verified on the
  owner's saves.

### CTR-059 — Multiplayer: local wireless and optional online play
- Owner: runtime/network. Status: queued. Depends: CTR-038, M2.
- Goal: preserve the game's local wireless multiplayer (up to four players)
  and offer online play as an optional modern feature.
- Design: local wireless is the faithful path, using the game's own protocol
  between instances. Online is a direct/relay option, off by default, and
  never a claim of Nintendo WFC restoration (ADR-012).
- Acceptance: two instances see each other over LAN; a four-player session
  stays stable; online is labelled modern and never used as evidence of
  faithful WFC behaviour.

### CTR-060 — Item table and item ids from the local dump
- Owner: RE. Status: **verified-host** (2026-12-04). Depends: CTR-021, CTR-052.
- Goal: name a save's item entry as an item, replacing OA-015's owner file.
- Evidence (2026-12-03): the local dump's `data/prm/` holds the item data:
  `itemdt*.gp2` (base plus ten lettered variants), `itemname.gp2`,
  `iteminfo_<de|en|es|fr|it>.gp2`, `item_tmn.gp2`, `itembtlprm.nat`,
  `item_fn_div.nat`, `itemsort.gp2`, `itemexpl.gp2` — 60 files in total.
  No owner-supplied table is needed.
- Extraction (2026-12-04): `tools/dqixgpc.py --rom <dump> --only data/prm
  --extract build/tmp/prm` wrote 163 entries (3,763,971 B) into the ignored
  build tree; 33 GPC2 archives, 150 LZ10 and 12 raw/stored entries. The
  item tables arrive as `itemname/itemname_<lang>.nat`,
  `itemdt*/itemdt*_<lang>.nat`, `itemsort/itemsort_<lang>.bin` and
  `iteminfo_<lang>/iteminfo_<lang>.nat`.
- Name table (2026-12-04, USA `itemname_en.nat`, 56,756 B, SHA-1
  `edf6ae4d99ca554065e704e47b435355ad486b00`): u16 count 1,178, then
  1,178 16-byte records at `0x04`, then the text area at `0x49A4`. A record
  is `(start, end, tag, index)`: the name is the text between `start` and
  `end`, both relative to the smallest start, NUL-terminated; 1,069 decode
  and 109 are empty. 66 records are **special**: `end < start`, `tag` 0 and
  the second word the small constant 801, so they count as unresolved and
  never fail the table. The record `tag` runs `0x41041`, `0x41042`, … and
  `index` climbs by one, so both look like sibling ids rather than names.
- Baseline corrected (2026-12-04): there is **no base** — a bag slot at
  data-block `+0x1D68` (slot `+0x1DF0`, 152 slots) holds `0xFFFF` (empty)
  or the item id itself. The name table's record word 3 is the id (record 0
  is `0x2F8A`, the wiki's first helm record), and the category tables'
  word 1 low 16 bits agree. Across 91 local saves (731 live slots,
  91 distinct ids) **every live slot names**; the two values that failed
  earlier are ids with no name record (the id space is sparse).
- The 66 "special" records are **shared plurals**, not special names:
  their plural offset lies below their singular one (the constant 801), so
  the plural string is shared with another id; their singulars decode
  normally.
- Category tables (2026-12-04): ten English `itemdt_<c>_en.nat` tables,
  **2,601 entries** — combined 1,423 (`0x03E2..0x5712`), gloves 78, body
  183, accessories 52, helms 132, footwear 101, shields 45, tools 234
  (`0x55F0..0x5712`), legwear 85, weapons 268 (`0x4A6A..0x51B6`). A
  32-byte head (count in word 0's low 16 bits), then 32-byte records:
  word 1 low 16 = id, high 16 = selling price, word 2 low 16 = asking-
  price code. Per-table counts, id ranges and SHA-1s in
  `docs/re/ITEM_TABLE.md`.
- Implementation: `tools/dqixitem.py` parses the name table and the ten
  category tables, prints counts, id ranges and digests, and names a save's
  bag slots directly; names print to the terminal only. 14 host tests in
  `tools/tests/test_item.py`; the Python suite is 308 tests. Record:
  `docs/re/ITEM_TABLE.md`.
- Acceptance: **met** — the record table decodes and every live bag slot of
  the 91 saves matches a cartridge name, cross-checked against the wiki's
  order; no name is committed and `tools/dqixsave.py --pair` keeps the
  observed entries honest.
- Open: rarity, the price scale, the stat/used-by words, the name table's
  second u16, the grammar word's meaning and why the id space is sparse.

### CTR-061 — Calibrated touch mapping over the panel inset
- Owner: runtime. Status: **verified-emulator** (tier 3, 2026-12-05); the
  hardware crosshair check is still pending. Depends: CTR-004, OA-009
  (closed 2026-12-04).
- Goal: map the stylus onto DS coordinates using the panel's usable raw
  range instead of assuming the whole 320x240.
- Evidence (owner, 2026-12-04): 3DSident on the New 3DS XL reports raw
  touch from (005,005) to (314,234); the outer border of the panel never
  reports, so 309x229 of the nominal 320x240 is reachable.
- Implementation: `dq_touch_calibration` and `dq_input_touch_to_ds_{x,y}_cal`
  in `include/dqix3ds/input_map.h` / `src/core/input_map.c` scale only the
  usable range onto 0..255 x 0..191, saturating the dead border and a
  degenerate range at the edge. The mapper carries the inset
  (`dq_input_mapper_set_touch_calibration`) and `dq_input_mapper_init`
  installs the full panel, so a caller without calibration keeps the
  documented uniform mapping. `src/ctr/input.c` supplies the measured inset
  and `src/ctr/main.c` applies it before the loop.
- Host: `tests/test_assets.c` pins the corners (raw 5 -> 0, 314 -> 255,
  234 -> 191, 160 -> 128, outside -> edge), the degenerate range and the
  full-panel constructor. `make -f Makefile.host check`: 193,244 checks,
  0 failures.
- Target: `src/ctr/input.c` and `src/ctr/main.c` compile clean under
  devkitARM 16.1.0 with `-O2 -Wall -Wextra -Werror -std=gnu11` for
  `-march=armv6k -mfloat-abi=hard`, and `make` + `scripts/build_cia.sh`
  relinked and repackaged `dist/` on 2026-12-04: `dqix3ds.elf` 1,227,004 B
  (`231d7da2…f635ad6`, build id `a6e4457-dirty`), `.text`/`.data`/`.bss`
  147,468/7,600/862,400 B, `dist/dqix3ds.3dsx` 170,672 B
  (`87638d63…e00676d`) and `dist/dqix3ds.cia` 149,440 B
  (`e247930e…508670b`). `scripts/check_elf_audit.sh` still reports 0
  instruction findings and `verdict: PASS`.
- Tier 3 (2026-12-05): `sh scripts/check_azahar_smoke.sh --scenario touch`
  injects seven panel points — the four DS corners, the centre and two interior
  points — through Azahar's RPC `SetInput` command, captures the bottom screen
  after each, and locates the crosshair from its red pixels (the native image
  from the pattern's white border), requiring every edge of the drawn arms
  within 1 px of this mapping. Result: `checks=22 failed=0 result=PASS`, 0.0 px
  on every edge at all seven points: raw (0,0)/(319,0)/(0,239)/(319,239) clamp
  to DS (0,0)/(255,0)/(0,191)/(255,191), (160,120) is DS (128,96) and
  (80,60)/(240,180) are DS (62,46)/(194,146), with the CTR-047 digest unchanged.
  The corners are the clamp evidence: the arms shift at 0 and 318/238, so the
  drawn crosshair is 6x6 in the far corner instead of 9x9.
  Artifact: a smoke build from HEAD (216,912 B, sha256
  `adfbb3139ee874d10eee7d8d3458680a77b7b87d7a656b4fd36e63b19f8b5365`, build
  `6f96167-dirty`) — `dist/dqix3ds-smoke.3dsx` itself since the 2026-12-05
  rebuild, so the default `--scenario touch` run passes. The pre-CTR-061
  artifact (sha256 `35282118…8ca6f48`) still fails the same check
  (`checks=19 failed=2`), which is how the harness tells the calibrated mapping
  from the uniform one.
- Not claimed: an on-device stylus check. The crosshair must reach all four
  DS corners and the centre on hardware (TEST_MATRIX tier 4) before this is
  `verified-hardware`, and tier 3 synthesises the stylus through the emulator's
  RPC server, so it proves the mapping and crosshair path rather than that a
  panel reports these raw values. libctru already applies the stored NVRAM
  calibration to `touchPosition`, so these values describe the reachable area
  after that correction.
