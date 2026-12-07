# Test matrix

Five tiers. A test's tier is part of its result: host success never implies
hardware success.

| Tier | Meaning | Current status |
|---|---|---|
| 1. Host | native build, deterministic fixtures | **passing** (194,780 checks, 0 failures; 527 Python tests, 1 skip) |
| 2. ARM compile/link | ARMv6K objects, ABI tags, instruction audit, linked ELF | **passing** (16 core + 5 platform objects + linked `.3dsx`) |
| 3. Emulator | Azahar smoke/behaviour (no timing claims) | **pass on Azahar 2127.1** (Windows, portable profile): CTR-047 digest from build `6f96167-dirty` reproduced exactly, `checks=15 failed=0`, plus the CTR-061 touch run (`checks=22 failed=0`, 0.0 px at four corners, centre and two interior points); timings refused by the harness, not merely unused. Limits: no headless mode, one RPC instance per machine, composited screenshots, `launch` reads `cia`, memory/audio probes unusable; the CTR-083 update run boots the previous build and reaches the network, but its check is refused `http-status` (`checks=18 failed=1`) and writes nothing, so the download path is not emulator-verifiable here |
| 4. Hardware | real Old/New 3DS | **pass on New 3DS XL**: 600/600 frames, 0 missed, 100% on time (build `e3626a3`); CTR-047 smoke digest matches the host bit-for-bit (build `5fc3bf5-dirty`). Old/2DS gates deferred until after the first public release |
| 5. Differential | guest state/save/render vs oracle | **not started** (no native side); the oracle exists: all nine counters, boots the USA ROM to `vblank9:1`, and `oracle_compare.py` refuses two runs of one binary (`identity-not-a-differential`) |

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
| DS I/O block | DISPCNT and DISPCNTSUB stored and named (`func_020c3898`, `main`), VCOUNT read-only 0 with ignored writes, IME bit-0 masking and byte lanes, IE/IF stored without delivery, eleven unmapped offsets fault (sub-engine registers, the IPC block, DMA, TIMER1+, gaps), duplicate attach refused, register names honest, the refused IPC block is named (IPCSYNC `0x04000180`, IPCFIFOCNT `0x04000184`, IPCFIFOSEND `0x04000188`) without being attached |
| Reset walk end classes | `stop=ipc` for a refused IPC access (gated on the name, `executed`, a recorded write and an in-window PC), `UNEXPECTED` for TIMER1/DMA/unnamed I/O ends via `--fixture-io`, `--fixture`/`--fixture-window` unchanged, two runs identical |
| Reset-walk gate | `--arm9 PATH` parsed (unknown arg → exit 2), `--itcm` slice from the image's own directory (missing = named skip), exact IPC stop line, `itcm_executed > non-itcm_executed` from the runs, negative control must not print `stop=ipc`; mutation-tested |
| Post-IPC sub-boundary | `--resume-ipc` continues at `0x020CAD7C` with the run's own registers (`r14=0x020CAD2C r15=0x020CAD78 cpsr=0x6000009F` shown), runs 189 instructions, ends on the IPCSYNC read `0x04000180`, prints `handshake=not-crossed ipc-store=not-performed`, refuses a wrong premise and requires `--arm9` without `--no-resolver`; the gate fails if the wording flips |
| Reset preflight | `check_m2_reset.sh` now runs in `tool-gates`: crt0 access map (`mirrors=1 io=12`), closure, dispatch fault at 0x02000800, and with `--arm9` the interpreted entry too — one flag, both halves |
| Opcode census | Every 4-byte word of `arm9.bin` through the real `dq_interp_step` in a throwaway sandbox: 248,728 words, 8,544 refused across 18 named classes, `bus=609` counted separately; invariant `supported+refused+bus == words` asserted; the tool prints that a linear sweep includes data, so refusals are an upper bound; no instruction word is ever printed |
| Device census | 491-function post-IPC closure: 20 functions name a candidate device, 471 none, 17 distinct addresses; `limit=pc-relative-literals-only` printed; mirrored name tables parsed from `ds_mmio.c` so they cannot drift; synthetic fixtures only for the gate |
| Boundary trace | `reset_trace --itcm --resume-ipc` traces `0x020CAD7C` onward: 189 instructions, 63 distinct PCs, 8 call targets, ends on the IPCSYNC read; premise refusal without the slice; existing modes byte-identical to the previous binary |
| Interpreter class census | `--arm9 [--itcm]` on the real prefix: per-class refusal tally, `class=none` when the run ends on a bus fault, `artifact=missing-itcm` + `result=FAIL` without the bank, a stated `limit=` ceiling, and a byte-identical synthetic run |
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
- Tier 2: `make SMOKE_BANK=...` links `dqix3ds-smoke.3dsx` (216,912 B;
  `.text` 193,316 B, `.data` 7,608 B, `.bss` 5,274,584 B, elf 1,641,720 B;
  rebuilt from HEAD on 2026-12-05, build `6f96167-dirty`; the 2026-12-02 build
  was 407,040 B) and the linked ELF
  passes `scripts/check_elf_audit.sh` (0 findings).
  `scripts/build_cia.sh dqix3ds-smoke` packages it as
  `dist/dqix3ds-smoke.cia` (177,088 B; 268,736 B before the 2026-12-05 rebuild)
  with the SMDH description
  "M2 target smoke"; install paths are FBI-over-QR (public preview URL), FBI
  from the SD card, or the Homebrew Launcher.
  `dist/SHA256SUMS` lists every package in `dist/` — the M1 `.3dsx`/`.cia` and
  the smoke `.3dsx`/`.cia` — and `scripts/build_cia.sh` refreshes it for
  whichever target it packaged; `sha256sum -c` passes on all four.
- Hosted preview (`site/`): the page and `qr-smoke.png` were fetched back over
  HTTPS. The served package was byte-identical to the then-current
  `dist/dqix3ds-smoke.cia` (sha256 `6b214e6d…c552989`, the 2026-12-02 build), the
  QR PNG to `dist/qr-smoke.png`, and the M1 package to the recorded
  `d0a26e8d…3139`. The 2026-12-05 rebuild moved `dist/` to `d509fb1c…4f4572`
  (smoke) and `c39aa729…ac2072` (M1); the M1 packaging run refreshed
  `site/public/`, but the preview has not been redeployed, so the published page
  still serves the earlier packages. This verifies delivery, not
  installation. The glue itself compiles
  under `-Wall -Wextra -Werror` for ARMv6K; the generated bank does not, so it
  is compiled with warnings off and that exception is scoped to it.
- Tier 4: **pass** on New 3DS XL (launch `cia`, build `5fc3bf5-dirty`). The
  returned `smoke` object reproduces the host twin exactly, including
  `insns=46`, `cpsr=536871123` (0x200000D3), `mem_hash=2998209236`
  (0xB2B50AD4) and `state=returned`. The same run passed the M1 gate:
  600/600 frames, 0 missed, 100.00% on time, 0 audio underruns.

### Emulator smoke (tier 3) — `scripts/check_azahar_smoke.sh`

- `sh scripts/check_azahar_smoke.sh` boots `dist/dqix3ds-smoke.3dsx` in Azahar,
  waits for the app's own `sdmc:/3ds/dqix3ds/dqix3ds-report.json`, and asserts the
  CTR-047 digest that `scripts/check_m2_smoke.sh` prints on the host. It crops
  the DS bottom screen out of the composited frame into
  `build/azahar/<artifact>/bottom-400x240.png` and archives the report with the
  `frame` block replaced by `"suppressed: emulator-paced, not a gate"`.
  `--timings` exits 2 instead of printing a number: emulator frame timing is not
  a performance gate (PERFORMANCE.md).
- Observed 2026-12-05, Azahar 2127.1 on Windows, portable profile at
  `%LOCALAPPDATA%\Programs\Azahar\azahar-windows-msvc-2127.1`, RPC server on:
  `checks=15 failed=0 result=PASS`, exit 0. The report came from
  `.3dsx` sha256 `adfbb3139ee874d10eee7d8d3458680a77b7b87d7a656b4fd36e63b19f8b5365`
  (build `6f96167-dirty`)
  and reproduced `state=returned`, `entry=0x0208D9E8`, `insns=46`,
  `dispatches/pushes/returns=1`, `misses=0`, `cpsr=0x200000D3`,
  `mem_hash=0xB2B50AD4`, `fault_pc=0xFFFF0000` — the host twin, field for field.
- Negative control: `--artifact dist/dqix3ds.3dsx` (M1 build, stub smoke) gives
  `FAIL smoke absent` plus ten digest mismatches, `checks=15 failed=11`, exit 1.
  The PASS above is therefore not vacuous.
- START abort (`--scenario start-abort`): the harness injects START through the
  RPC `SetInput` command at 5 s into the loop, then releases it. Observed
  2026-12-05: `checks=18 failed=0 result=PASS`, exit 0, with `result="incomplete"`,
  `frames=71 of 600` (so the loop was running when START arrived) and the CTR-047
  digest still exact (the bank executes before the loop). The frame *count* is
  read here as progress evidence; durations are still never read, and
  `--timings` still exits 2.
  The earlier run asserted a wall-clock bound between the press and the report's
  mtime; that was removed in the 2026-12-05 review. It measured the desktop's
  clock rather than the app, and `result="incomplete"` with `frames < 600`
  already proves the abort came from the press rather than the 20 s self-exit.
- Touch crosshair (`--scenario touch`, CTR-061): injects three panel points
  through the same `SetInput` command (`touch=(x,y)`), captures the bottom screen
  after each, and reads two things out of the pixels — the native image's box
  from the pattern's white border and the crosshair's centre from its red pixels
  (the only near-white and only red elements on that screen). It injects seven
  points — the four DS corners, the centre and two interior points — and
  requires every edge of the drawn crosshair within 1 px of what
  `draw_crosshair` must produce for that DS pixel: the calibrated inset
  (`(raw-5)*256/309` x, `(raw-5)*192/229` y — `src/core/input_map.c`), then
  `ds*320/256` / `ds*240/192`, then the 9 px arms as `fill_rect` clips or
  shifts them at the surface edge. No frame timing or report field is involved. Observed 2026-12-05 against the
  default `dist/dqix3ds-smoke.3dsx` (216,912 B, sha256
  `adfbb3139ee874d10eee7d8d3458680a77b7b87d7a656b4fd36e63b19f8b5365`, build
  `6f96167-dirty`): `checks=22 failed=0 result=PASS`, exit 0, 0.0 px on every
  edge at all seven points — raw (0,0)/(319,0)/(0,239)/(319,239) clamp to DS
  (0,0)/(255,0)/(0,191)/(255,191), raw (160,120) is DS (128,96), and raw
  (80,60)/(240,180) are DS (62,46)/(194,146). The corners are the clamp
  evidence: the drawn crosshair is 9x9 at the centre, 9x6 or 6x9 on an edge and
  6x6 in the far corner, exactly as clipping and shifting the arms predicts.
- The pre-CTR-061 artifact (build `5fc3bf5-dirty`, sha256 `35282118…8ca6f48`)
  still maps the whole panel: the same scenario lands at DS
  (64,48)/(128,96)/(192,144), i.e. `raw*256/320`, and fails `touch-left`
  (3.0 px) and `touch-right` (2.0 px) — `checks=22 failed=2`, exit 1 — while
  its digest and all five corner/centre points pass, because both mappings
  agree exactly at the panel edges. That is this
  row's negative control — the 1 px bound can tell the calibrated mapping from
  the uniform one — and it is why `dist/dqix3ds-smoke.3dsx` was rebuilt from HEAD
  on 2026-12-05: the default `--scenario touch` run now passes, with the three
  points at 0.0 px and the CTR-047 digest unchanged. To rebuild it, clear
  `build/ctr-smoke/*.o` first, because stale objects there were compiled without
  `-DDQ_SMOKE_BANK` and the link then fails on duplicate generated-code globals,
  and delete a stale `dqix3ds-smoke.elf` for the same reason (make otherwise
  packages the old link).
- Limits: the input is synthesised by Azahar's RPC server, so this is
  `verified-emulator` evidence for the mapping and crosshair path, not proof
  that a real panel reports at those raw values. The tier-4 stylus row (four
  corners and the centre on a console) stays pending.
- Host tests `tools/tests/test_azahar_smoke.py` (11 tests, no emulator or ROM,
  so it runs in public CI): PNG filters 0-4 on RGB and RGBA, indexed (colour
  type 3) expansion, refusal of unsupported/corrupt input, the bottom-screen
  crop, the touch geometry (calibration corners pinned to `tests/test_assets.c`,
  the border/crosshair read-out over a synthetic frame, and DS -> native ->
  screen placement), and the screenshot fallback branch driven by a client whose
  `screenshot_raw` fails on purpose. That last one matters: Azahar's `screenshot()` emits an
  **indexed** PNG, which the first version of the decoder rejected — the real
  capture is cross-checked against .NET `System.Drawing` (10 sampled pixels
  identical, coloured pattern included), not only against synthetic fixtures.
- Status: **verified-emulator**. Never `verified-hardware`; no frame number from
  this path may be cited as a result, and the report's own M1 `result:"pass"`
  under Azahar is an emulator artifact, not the OA-004 gate.

**Windows limits measured on 2127.1** (they fix what tier 3 may claim):

| Limit | Consequence |
|---|---|
| No headless mode (`--help` lists only `-w/-f/-d/-g/-r/-i/-c/-x`) | a desktop window must be open, and the RPC server answers only while a game is loaded; no batch CI job |
| RPC port 45987 hard-coded and bound to `0.0.0.0` (upstream issue #2829) | one instance per machine, so two-client multiplayer tests cannot run here; memory read/write is LAN-exposed while a game is loaded |
| Screenshots are the composited 400x480 surface; `secondary_window` is a no-op under `singleWindowMode=true` | per-screen comparison needs a crop (the harness crops the lower half) |
| `device.launch` reports `cia` for a `.3dsx` boot (`envIsHomebrew()` false) | the launch field is not evidence, and the `.3dsx`/`.cia` distinction is untestable here |
| Memory probes are not faithful: `app_mem_kb=98304` (96 MiB) with `model=new3ds_xl`, `app_mem_free_kb=4165632` (4 GiB), `linear_free_kb=0` | CTR-040 and every memory-budget gate stay hardware-only |
| `audio.available=false` without `dspfirm.cdc`, and HLE DSP timing is an approximation | NDSP and underrun gates stay hardware-only |
| VBlank pacing is Azahar's own 60 Hz limiter (`p50=p95=p99=16750 us`, `emulation_speed≈0.994`) | timing columns in an emulator report measure the emulator |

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

**Not covered:** runtime behavior of crt0/libctru beyond the tier-3 smoke
digest, and anything that needs a console. Linking itself is now covered
(CTR-012).

### On-device (tier 4) — M1 packet

| Check | Expected |
|---|---|
| Boot | title, model, memory, clock, storage, audio lines visible on top — **confirmed** (`new3ds_xl`, 124 MB, 268204 ticks/ms, 804 MHz, audio ok, SD written) |
| Bottom screen | upright 4:3 pattern, frame progress bar advancing — **confirmed** (owner: pattern and bar visible, upright); tearing not assessed |
| Touch | crosshair follows the stylus and stays inside the DS coordinate range — **mapping implemented** (calibrated raw 005..314 x 005..234 -> DS 0..255 x 0..191, host-tested in CTR-061); the crosshair path is now exercised at tier 3 (`--scenario touch`, 0.0 px error at three points); the on-device four-corner and centre check is **pending** |
| START | aborts the benchmark and still writes a report — **pending on hardware**; exercised at tier 3 (`--scenario start-abort`, build `6f96167-dirty`): `result="incomplete"`, `frames=71 of 600`, digest intact |
| Exit | returns to the launcher/Home Menu without a crash (20 s auto-exit) — **confirmed** (CIA returns to the Home Menu) |
| Report | JSON on SD matches the on-screen summary; `.prev.json` preserved — **confirmed** across three builds (`b78f805`, `de3b9c3`, `e3626a3`), schema 1, no personal data |
| Audio | "ok" when `dspfirm.cdc` exists, "unavailable" otherwise, never a crash — **confirmed** (available, 32728 Hz, 0 underruns) |

## Missing test infrastructure

- Tier 3 runs only on a desktop with a window: the smoke build is game-derived,
  so it cannot enter public CI (PROVENANCE.md), and Azahar has no headless mode.
- No console attached (tier 4 evidence comes from the owner's returned packets).
- Tier 5's oracle harness exists (`tools/m2/nds_oracle.cpp` + `oracle_server.py
  --backend melonds`, `docs/architecture/M2_ORACLE.md`), but the native side
  does not, so no differential can run; `oracle_compare.py` refuses two runs
  of one binary as identity.
