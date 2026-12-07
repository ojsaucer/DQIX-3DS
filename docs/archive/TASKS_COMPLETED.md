# Completed task records (archived 2026-12-07)

Closed entries moved out of `TASKS.md` when its completed section grew to
2,480 lines. Nothing here is active work: it is the history behind the
state recorded in `PROJECT_STATE.md`. The six most recent entries stay in
`TASKS.md` so the handoff reads without a second file.

Archived: **70 entries**, `CTR-189` down to `CTR-012` and older.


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
