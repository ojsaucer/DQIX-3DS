# Test matrix

Five tiers. A test's tier is part of its result: host success never implies
hardware success.

| Tier | Meaning | Current status |
|---|---|---|
| 1. Host | native build, deterministic fixtures | **passing** (193,244 assertions) |
| 2. ARM compile/link | ARMv6K objects, ABI tags, instruction audit, linked ELF | **passing** (16 core + 5 platform objects + linked `.3dsx`) |
| 3. Emulator | Azahar smoke/behaviour (no timing claims) | not run (no emulator build; the ROM is local only) |
| 4. Hardware | real Old/New 3DS | **pass on New 3DS XL**: 600/600 frames, 0 missed, 100% on time (build `e3626a3`); CTR-047 smoke digest matches the host bit-for-bit (build `5fc3bf5-dirty`). Old/2DS gates deferred until after the first public release |
| 5. Differential | guest state/save/render vs oracle | not started |

## Suites

### Core (tier 1) — `tests/`

| Area | What is checked |
|---|---|
| Arena | alignment, overflow, exhaustion without state change, mark/rewind, high water |
| Frame clock | rate rounding, sub-step remainders, alpha, stall cap and dropped-step accounting |
| JSON | exact document bytes, escaping, nesting, truncation flag, NUL termination |
| Hashes | CRC-32 `123456789` = `0xCBF43926`; SHA-1 empty/`abc`; streaming vs one-shot |
| ROM header | three regions, field decoding, six rejection paths |
| Asset pack | structural validation, bounds, alignment, CRC mismatch, lookup, Python-written fixture |
| Input | touch scaling/clamping, key mapping, analog, 8-way synthesis, hysteresis |
| Timing | percentiles, misses, on-time ratio, empty histogram |
| Diag | ring wrap, oldest/newest order, counters |
| Report | exact keys, p50, truncation failure, summary text; optional `smoke` object present only when a bank ran |
| Framebuffer | derived rotation is a bijection over 400x240 and 320x240 |
| Guest bus | bounded RAM, RAM aliases (shared bytes, offset windows, rejection in both attach orders), overlap/table rejection, MMIO direction/alignment faults, endian/unaligned RAM, counters |
| Guest CPU | reset, register access, mode banks, FIQ extras, SPSR, CPSR, all conditions |
| CPU ABI | 45-word/180-byte layout, field offsets, read/write-through, mode-switch visibility, `dq_cpu_bind` rejection |
| M2 bridge | dispatch + CPSR.T exchange, miss/dispatch fault, return stack and overflow, bus fault, budget, stop, ARM flag helpers, single-bank registration |
| M2 game runtime | single `g_cpu` object identity, 180-byte layout at the definition, reset contract, 4 MiB read-back and out-of-window fault, the main-RAM mirror aliasing the one array, DS I/O plus palette/OAM attach and reset, image-load rejection and exact copy, synthetic bank entry, dispatch miss |
| DS I/O block | VCOUNT read-only 0 with ignored writes, IME bit-0 masking and byte lanes, nine unmapped offsets fault (DISPCNT, IE/IF, timers, DMA), duplicate attach refused |
| Palette RAM / OAM | storage read-back, halfword entries, `+0x400` mirror in both directions, device independence, window bounds, unaligned access faults, duplicate attach refused |
| Python tools | ROM identity JSON, rejection, expected SHA-1, package round-trip, corruption detection, GPC2/NARC/NAT/script parsing, SB2 container tables, SB2 record-boundary and record-enumeration models, ARM9 entry tracing, string extraction, manifest hashes and opcode/tag naming (201 tests) |

### M2 bridge replay — `tools/m2/replay.cpp`

- `scripts/check_m2_replay.sh --bank DIR --arm9 IMAGE` compiles the emitted
  bank and runs 64 cases twice: through `src/core/generated_runtime.c` on the
  shared `ArmCpuState` over a 4 MiB `dq_bus`, and through the reference IR
  interpreter. It requires R0-R15, CPSR, a 4 MiB memory hash and instruction
  count to match, and prints
  `replay: cases=64 functions=27 full=23 partial=4 executed=37 faultparity=19
  bounded=0 skipped=8 failed=0 mismatched=0 result=PASS`.
- Observed: the ten originally recorded cases are unchanged (start 46/46,
  selectors 0-8 at 51-54 instructions). 23 of 27 functions are fully compared
  under both uniform fixtures and 4 partially; 19 cases are fault parity (same
  fault PC, registers, CPSR and memory, one instruction delta) and count as
  contract agreement, not body evidence. Four functions are skipped with a
  named resolved target outside the bank, printed per case. A negative control
  perturbs the reference first, so the PASS cannot be vacuous. This is host
  execution of one bank, not game boot or target evidence.

### M2 target smoke — `tools/m2/smoke_host.c`

- `scripts/check_m2_smoke.sh --bank DIR` compiles the same generated-code glue
  the device build uses, with the host compiler, and requires
  `state=returned`. Its printed digest is the value the device report must
  reproduce, so a host pass is a precondition for flashing, not a substitute.
- Observed: `entry=0x0208D9E8 budget=200000 insns=46 dispatches=1 pushes=1
  returns=1 misses=0 fault_pc=0xFFFF0000 cpsr=0x200000D3 mem_hash=0xB2B50AD4`.
- Tier 2: `make SMOKE_BANK=...` links `dqix3ds-smoke.3dsx` (407,040 B;
  `.text` 381,332 B, `.data` 7,800 B, `.bss` 5,253,960 B) and the linked ELF
  passes `scripts/check_elf_audit.sh` (0 findings).
  `scripts/build_cia.sh dqix3ds-smoke` packages it as
  `dist/dqix3ds-smoke.cia` (268,736 B) with the SMDH description
  "M2 target smoke"; install paths are FBI-over-QR (public preview URL), FBI
  from the SD card, or the Homebrew Launcher.
- Hosted preview (`site/`): the page and `qr-smoke.png` were fetched back over
  HTTPS. The served package is byte-identical to `dist/dqix3ds-smoke.cia`
  (sha256 `6b214e6d…c552989`), the QR PNG to `dist/qr-smoke.png`, and the M1
  package to the recorded `d0a26e8d…3139`. This verifies delivery, not
  installation. The glue itself compiles
  under `-Wall -Wextra -Werror` for ARMv6K; the generated bank does not, so it
  is compiled with warnings off and that exception is scoped to it.
- Tier 4: **pass** on New 3DS XL (launch `cia`, build `5fc3bf5-dirty`). The
  returned `smoke` object reproduces the host twin exactly, including
  `insns=46`, `cpsr=536871123` (0x200000D3), `mem_hash=2998209236`
  (0xB2B50AD4) and `state=returned`. The same run passed the M1 gate:
  600/600 frames, 0 missed, 100.00% on time, 0 audio underruns.

### Recompiler probe (tier 1/2) — `tools/ctr016/`

- `tools/ctr016/check_dispatch_regression.sh` runs the generated bank against
  the IR interpreter and requires exact R0-R15/CPSR/RAM state plus
  `dispatch=PASS`; its injected-miss run must exit nonzero with `misses=1`.
- The no-size five-body bank and the authoritative exact-size whole-function
  bank both pass on x86-64 and 32-bit hosts (`mem=E28F4B59`); the exact bank
  is reproducible through `tools/ctr016/check_exact_size_boundary.sh`.
- Exact boundaries require
  `tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch`; without
  it the finder truncates at the first conditional return or in-body branch.
- `tools/ctr016/check_exact_size_boundary.sh` is the clean-tree gate: pinned
  commits and hashes, disposable archive, patch application, recompiler build,
  64/32-bit comparisons, optional `--switch-check`, optional `--tail-audit`,
  injected-miss gate and ARMv6K audit. It requires the owner’s decompressed
  ARM9 (SHA-1 pinned) and never edits `references/`.
- The 27-function wide bank (`arm9_wide.toml`) emits 27/27 ARM functions and
  passes both host widths plus ARMv6K (`.text` 223,674 B, `.data` 192 B,
  dispatch 4,932 B) without SWI/coprocessor stubs. All 20 confirmed post-return
  data-tail extents are excluded and recorded in the seed manifest; the tail
  audit reports zero candidates. The remaining finder diagnostic at
  `0x0208DA34` is a bounded nine-target `ADDLS PC, PC, R5, LSL #2` switch inside
  `func_0208da18`, not a missing dispatch target. The optional
  `--switch-check` executes all nine selectors against the IR interpreter at
  both host widths and requires sentinel completion plus matching step counts;
  optional `--function-check` covers the 8-byte `func_0208d540` leaf, while the
  other emitted functions have no per-function execution yet. The optional
  `--tail-audit` independently re-decodes all 20 exclusions. See
  `docs/re/CTR016_WIDE_BANK.md`.
- ARMv6K whole-function bank: 21,784 B `.text` + 436 B dispatch table,
  `Tag_CPU_arch v6K`, no forbidden mnemonic. This is host/compile evidence,
  not hardware or cycle evidence.

### Reset-path preflight (tier 1) — `scripts/check_m2_reset.sh`

- Drives the decoded crt0 entry body's accesses (`docs/re/ARM9_ENTRY.md` §1)
  through the same `dq_bus` generated code uses, with the DS mirrors, I/O block
  and palette/OAM attached. Prints
  `reset bus ram=0x02000000+0x400000 mirrors=3 io=4`,
  `reset entry pc=0x02000800 result=dispatch-fault fault_pc=0x02000800`,
  `reset first_unmapped=none`, `reset ok=10 fault=0`,
  `reset state=preflight`.
- Requires the stack word written at `0x027E3FFC` to read back at `0x023E3FFC`
  (the mirror is one array, not a copy) and every entry-body access to resolve,
  so a missing store cannot regress into a silently discarded clear.
- `--arm9 PATH` additionally loads the image and decodes the first word at the
  entry as `mov ip, #0x04000000` (the local dump holds `0xE3A0C301`, the
  `{imm8=1, rotate=3}` encoding; the check decodes the immediate so either
  valid encoding passes). Pass a Windows path: the probe is a native binary.
- **Not execution:** there is no instruction decoder in this project, so the
  entry attempt stops at the dispatch layer because no bank has a reset-path
  row.

### Reset path (tier 1) — `tools/ctr016/check_reset_path.sh`

- Regenerates the reset bank from `tools/ctr016/arm9_reset_seeds.json`
  (213 ARM9 functions: the reset path, `func_0201c014`, all 42 constructor
  table initializers `0x020E5920`…`0x020E68F4`, the constructor
  call-tree closure they execute, plus `func_0200f3a4`, `func_020c99c8`,
  `memset`, `memcpy` and the rest are seeded), and with `DQIX_ITCM_BIN` set
  it also banks the ITCM module as a second program (`arm9_itcm`: 38 pinned
  functions `0x01FF8000`…`0x01FF9740` from `itcm_reset_seeds.json`) with its
  own dispatch table. The ITCM's ARM9 calls — `func_020d84f8` (`0x2c`,
  whose CP15 clean/invalidate is a documented no-op on both sides) and the
  `StringList` constructor closure (`0x020DFC2C`/`0x020DFC40`/`0x020DFE88`
  plus `BackgroundLoader::GetInstance` `0x0202F798`), `main`, and the
  trace-derived closure past `main` (236 ARM9 functions: the 14 SDK seeds
  that never execute were cut, and `SetInterruptHandler`,
  `Enable/AcknowledgeSpecificInterrupts`, `func_020c8548`, `func_020c862c`,
  `func_020c86d4`, `func_020c86e8` added), so both sides stop at
  `ZeroInitializeIPCCommandHandling` `0x020CAD24` — the interrupt/IPC
  zero-init poll body, deliberately left unseeded because seeding it hangs
  the miss run: `compare: registers=PASS cpsr=PASS memory=PASS
  dispatch=PASS completion=PASS insns=PASS (636147/636147)`,
  `entries=578`, `table=7203`; finder `undefined=2`.
- ITCM finder result: `[finder] functions=38 (arm=38 thumb=0) indirect=71
  undefined=0 auto_jump_tables=0 landing_pads=2`; no in-module branch
  escapes (the 38 pinned extents cover `.text` `0x1740` exactly). The four
  user-bank/SPSR helpers the ITCM body calls (`runtime_mrs_spsr`,
  `runtime_msr_spsr`, `runtime_read_user_reg`, `runtime_write_user_reg`)
  live in `tools/ctr016/runtime_shim.c`. Indirect
  outcomes: `resolved=18 known-unreachable=0 unknown=17
  stored_ptr_seeds=10`; `undefined=0`.
- **The insns total is executed instructions, not coverage:**
  `harness.cpp` runs the reference until `PC == g_stop` and compares
  `gen.insn_count` with `ref.steps`. Because the stop is the   ITCM target, the comparison can only run to that target. Constructor-table
  entries 0–39 execute and compare fully; entry 40 (`__sinit_020e6790`)
  compares up to its first ITCM constructor call; entry 41
  (`__sinit_020e68f4`) is emitted but unreached. The closure added 112
  functions from a reference-only startup trace (635,917 instructions to
  `main`; every executed PC mapped to its containing symbol extent), and
  the compare total moved 567,135 → 623,620. Comparing past `0x01FF96D4`
  needs the ITCM module (`config/usa/arm9/itcm`) as a second game image;
  it is not in the ARM9 image. Dotted pinned symbols are sanitized
  by `.` -> `_` (`__sinit_LightingManager_cpp` and three more).
- The stop and the `entries=2` runtime dispatch count are both derived from
  the no-stop dispatch-miss run, not hand-edited.
- `gen_wide_bank.py --arm9` decodes every seed's `B` and refuses an
  undeclared in-body escape. `_fadd`'s `0x0200B9C4 -> 0x0200CAB0` is
  declared and verified against the image SHA-1/size; a stale escape is
  refused, and the wide bank's config is byte-identical without escapes.
  `BL`/`BLX` are calls, not escapes (a regression test covers it); the
  earlier record of `func_02012200`'s `bl` was removed once its target was
  seeded.
- Covers the whole reset path: IME write, VCOUNT wait, both clears, the
  LZ77 null guard, region init, BSS clear, cache maintenance by range, the
  mapper writes, both stubs and `__do_global_ctors` to its first `blx`.
- It now executes `__sinit_020e5920` with `_fadd`, `func_02012200`,
  `__register_global_object` and `func_02099898`, enters `func_0200f3a4`
  and `func_020c99c8`, and executes `__sinit_020e59c8` (`0xac` pinned in
  both references) to its own `bl 0x0201C014`. The remaining constructor
  closure is the other 40 initializers at `0x020EEB18` (`0x020E5A74`…
  `0x020E68F4`), their game constructors and `0x020CA3B8` with everything
  it calls.
- The finder's earlier `undefined=1` was traced twice, both to literal
  pools: the float `1/60` (`0x3C888889`) in `func_0200f3a4`'s post-return
  pool (`0x0200FABC`–`0x0200FAD3`), and `0x6C078965` in
  `_Z10SeedRandomP6Randomy` (`0x02074264`–`0x0207426F`, after `bx lr` at
  `0x02074260`), plus three found through the indirect report:
  `InitPartyMemberData_02082828` (`0x02082CCC`–`0x02082CDB`),
  `GetMACAddress_020c99ac` (`0x020C99C0`–`0x020C99C7`, a post-branch pool
  behind `bx ip`) and `func_020c99c8` (`0x020C9A48`–`0x020C9A4B`). All are
  recorded exclusions; the gate reports `undefined=0`,
  `known-unreachable=0`, `unknown=14`, and the tail audit 11/11.
- `0x0208660C`'s extent comes from the pinned matching symbols
  (`size=0x16c`, exactly the gap to the next decomp symbol; the matching
  source confirms it). The growth reached the next initializer `0x020E59C8`;
  `docs/re/CTR050_CTOR_TABLE.md` surveys the 42 initializers: 41 are
  unbanked but independent (shared `_fadd`, `__register_global_object`,
  `__cxa_vec_ctor`), 26 distinct targets, 8 tail-call veneers; the counts are
  lower bounds (first 12 instructions only). Both earlier diagnostics are
  closed: `undefined=0` (see the literal-pool records above) and the emit
  line's `1 body shard` is `emitted_shards`, the number of emitted body C
  files (one by default), not a defect.
  `_fadd`'s out-of-symbol `bmi 0x0200CAB0` is not taken on this path but is
  recorded as a decoded gap.

### ARM compile (tier 2) — `scripts/check_arm.sh`

- `bash scripts/check_elf_audit.sh` rejects the compiled VFP fixture with
  exactly two `q0`/`d16` operand findings in the host CI job.
- The target CI job runs `bash scripts/check_elf_audit.sh dqix3ds.elf`; the
  linked ELF must pass. Locally, pass the reproduced ELF path instead.
- Every core module compiles `-march=armv6k -mfloat-abi=hard -mfpu=vfp`
  freestanding with `-Werror`.
- ELF attributes: `Tag_CPU_arch v6K`, `Tag_FP_arch VFPv2`,
  `Tag_ABI_VFP_args VFP registers`.
- Disassembly scan rejects NEON, Thumb-2-only, and ARMv7-only divide mnemonics.
- Platform sources compile against libctru headers with `-D__3DS__`.
- The **linked ELF** is scanned after linking: zero `movw`, `movt`, `sdiv`,
  `udiv`, `dmb`, `dsb`, `isb`, `clrex`, `ubfx`, `sbfx`, `bfi`, `bfc`, `rbit`,
  and zero Thumb-2 `it` blocks.
- CTR-030 current-source fix: `src/ctr/sync_armv6k.c` supplies the ARMv6K
  CP15 DMB symbol and the Makefile keeps it against `--gc-sections`; the
  same-flags linked ELF now merges as `v6K`/`Thumb-1`, has no `_sync_dmb.o`
  map member, and audits clean. The exact shipped `dist` ELF is still absent,
  so its tag is not proven. The instruction scan remains the execution gate.

**Not covered:** runtime behavior of crt0/libctru, and anything that needs a
console or emulator. Linking itself is now covered (CTR-012).

### On-device (tier 4) — M1 packet

| Check | Expected |
|---|---|
| Boot | title, model, memory, clock, storage, audio lines visible on top — **confirmed** (`new3ds_xl`, 124 MB, 268204 ticks/ms, 804 MHz, audio ok, SD written) |
| Bottom screen | upright 4:3 pattern, frame progress bar advancing — **confirmed** (owner: pattern and bar visible, upright); tearing not assessed |
| Touch | crosshair follows the stylus and stays inside the DS coordinate range — **mapping implemented** (calibrated raw 005..314 x 005..234 -> DS 0..255 x 0..191, host-tested in CTR-061); the stylus check itself is **pending** (not exercised) |
| START | aborts the benchmark and still writes a report — **pending** (not exercised) |
| Exit | returns to the launcher/Home Menu without a crash (20 s auto-exit) — **confirmed** (CIA returns to the Home Menu) |
| Report | JSON on SD matches the on-screen summary; `.prev.json` preserved — **confirmed** across three builds (`b78f805`, `de3b9c3`, `e3626a3`), schema 1, no personal data |
| Audio | "ok" when `dspfirm.cdc` exists, "unavailable" otherwise, never a crash — **confirmed** (available, 32728 Hz, 0 underruns) |

## Missing test infrastructure

- No emulator build in this environment (tier 3); the lawful ROM is local only.
- No console attached (tier 4 evidence comes from the owner's returned packets).
- No oracle harness yet (tier 5); protocol sketched in benchmarks/PROTOCOL.md.
