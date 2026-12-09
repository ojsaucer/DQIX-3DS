# Tasks

Statuses: queued, in progress, blocked, implemented-unverified, verified-host,
verified-emulator, verified-hardware, accepted, rejected.

## Completed / verified this session

The most recent entries are below, newest first. Everything older than
`CTR-240` — 97 entries, `CTR-239` down to `CTR-012` — is archived verbatim in
`docs/archive/TASKS_COMPLETED.md`; `PROJECT_STATE.md` carries the state that
work left behind. This file holds records, not status: the coverage figure and
the frontier live in the latest entry and in `PROJECT_STATE.md`.

### CTR-264 — A runtime slot that is missing now fails the emit, by name
- Owner: runtime ABI. Status: **verified-host**.
- CTR-260 added `runtime_coproc_cdp` only after the ARM link refused it. The gap
  is that nothing checked the bank against the runtime *before* the link, so the
  same class of hole could sit in a build that was never linked.
- **New `tools/ctr016/runtime_slots.py`:** reads the emitted `.c` files, collects
  every `runtime_*` name they call, compares them with the declarations in this
  project's headers **and** in the recompiler's `runtime_arm.h` (the bank
  includes that one, so its inline helpers count as declared), and exits 1 with
  the missing name and the file that calls it. `scripts/emit_target_bank.sh`
  runs it and fails the emit, so a bank that needs an undeclared slot is refused
  before it reaches the linker.
- **Measured on the current bank:** 29 slots used by 4 emitted files, 71
  declared, none missing. The check is not vacuous: the CDP slot is caught if
  the declaration is removed, and a name that only shares a prefix with a
  declared one (`runtime_tick` against `runtime_tick_slow`) is still reported as
  missing. Four cases in `tools/tests/test_runtime_slots.py`.
- **Unchanged policy:** a slot that exists records
  `DQ_RUNTIME_FAULT_UNIMPLEMENTED` at the current PC; no instruction is dropped
  silently.

### CTR-263 — A second view of the same model, and a digest table a wrong decode cannot pass
- Owner: graphics. Status: **verified-emulator** for the model at two camera
  distances; **verified-host** for the comparison.
- The view read its camera distance from a constant. It now reads
  `sdmc:/3ds/dqix3ds/model-distance.txt` (0.5-50, else the 2.2 default), and the
  note records it (`distance=%.3f`), so the same geometry can be drawn through a
  second path and compared.
- **`benchmarks/model_z077a_e2_digests.json`** is the committed baseline: one
  row per shape with its vertex digest, texture name, size, format, palette and
  texel digest — digests only, no game bytes. `model_frame.py --expect <file>`
  checks the view's own note against it and fails on any difference (a wrong
  palette is invisible in a 32-pixel-tall frame, so the frame alone is not
  enough). Misreading the note is tested too: 8 cases in `test_model_frame.py`,
  including "note and table agree", "wrong palette is reported", "missing mesh
  is reported".
- A later hardware report can be compared against the same table without a new
  build.

### CTR-262 — A batch from new roots: the jump-table arms of the body the console reached
- Owner: bank coverage. Status: **verified-host** (emits and links).
- The reset closure is complete (CTR-260), so the next batch came from a new
  root class: **functions cited as literals inside the banked code but not
  banked themselves**. A scan of the 636 banked bodies found **71** such pointer
  words, 17 of them pointing at a real ARM prologue.
- **Chosen roots:** the seven jump-table arms cited by `func_020ed6c8` — the
  dispatching body the console's closure needed — plus the arms' own callees:
  `_Z47NitroVM_DefaultCommand_GetFileOrDirectoryByNameP7NitroVM`,
  `_Z32NitroVM_LoadDirectoryDataByIndexP7NitroVMj` and the rest of that switch.
  Nine functions, graph mode, depth 4.
- **Coverage after the emit:** **645 ARM9 functions, 62,552 B = 6.287%**, ITCM
  38 / 5,596 B, **together 68,148 B = 6.85%** of 994,912 B.
- **Three seeder defects had to fall first**, each now recorded in code: a body
  reached without an extent raised `KeyError: 'size'`; a banked body was sized
  before it was skipped, which refused the whole batch; and an address with no
  decomp symbol raised on `None.replace`. All three now refuse or skip by name
  (`test_seed_batch.py`, 7 cases).

### CTR-261 — All six shapes of a game model drawn, each with its own frame and its own texture
- Owner: graphics. Status: **verified-emulator** for the six draws.
- `model_view.c` used to decode shape 0 and skip five of `z077a_e2`'s six draw
  commands. It now decodes **every shape the draw list names**, uploads **one
  texture per material** from the model's own `TEX0` set, binds each command's
  own material, and draws with that shape's vertex and index buffers. One shared
  transform keeps the shapes in their real relative places.
- **Per-shape evidence**, all from the same run of `dqix3ds-bank.3dsx` in Azahar;
  `model-mesh.txt` selects one shape so each capture is that shape alone, fitted
  to its own bounds:

  | Mesh | Shape | Verts / indices | Vertex digest | Material | Texture | Palette | Texel digest | Top-screen share | Frame digest |
  |---|---|---|---|---|---|---|---|---|---|
  | 0 | polygon0 | 98 / 174 | `0xB4AE539566532792` | 0 | `z028b_02` 32x64 | 1 | `0x6DAD3A9A36733095` | 4.38% | `fc2ec912918bc35e` |
  | 1 | polygon1 | 70 / 108 | `0x98E2076AA2DB570F` | 1 | `z028b_00` 128x128 | 0 | `0x22D94EF3A4A7DA9C` | 1.07% | `0d1ec8bb4050b971` |
  | 2 | polygon2 | 145 / 243 | `0x1D99FF1050B62643` | 2 | `z028b_00` 128x128 | 0 | `0x22D94EF3A4A7DA9C` | 3.06% | `f2c4215eed702ee1` |
  | 3 | polygon3 | 92 / 150 | `0x0BF87A2A1929A61D` | 3 | `z028b_00` 128x128 | 0 | `0x22D94EF3A4A7DA9C` | 1.82% | `5a881f89d7ab5710` |
  | 4 | polygon4 | 256 / 450 | `0x559FBD8928B6E4C8` | 4 | `z028b_00` 128x128 | 0 | `0x22D94EF3A4A7DA9C` | 3.66% | `547490880508d49b` |
  | 5 | polygon5 | 48 / 84 | `0xEF36ACFDA6BB66A6` | 5 | `z028b_00` 128x128 | 0 | `0x22D94EF3A4A7DA9C` | 1.53% | `0e019979ed93dcc8` |

- **Texture and palette per mesh:** the view reports what each material pairs
  with, and the pairings differ — material 0 takes `z028b_02` with palette 1,
  the other five all take `z028b_00` with palette 0, so their texel digest is
  the same value five times. That is the model's own pairing data, not a
  fallback: every material resolved through its `MAT0` texture list.
- **Captures were made reliable, not lucky.** The first attempt read the text
  console (the view prints before it draws) and the black/white frames that
  precede presentation, and scored them as content. The captured frame must now
  have fewer than half near-black pixels and fewer than 90% near-white ones, and
  the capture is retried until it does. Shape 2 repeated the same frame digest
  on a second run, so the value is stable for that shape.
- **Not claimed:** hardware pixels, a frame per shape on the console, or any
  timing. This is Azahar's GPU, and every frame is local only
  (`build/azahar/mesh*.png`) because it is ROM-derived.

### CTR-260 — The reset closure is now complete: the last unbanked body is in
- Owner: bank coverage. Status: **verified-host** (emits, links, coverage
  reproduces from the manifest at `HEAD`).
- A depth-14 `--reachable` walk from `0x020CD5D4` now finds **one** candidate,
  `0x020ED6C8+0x28`: everything else the reset entry can reach is already
  banked. Seeded it, so the closure has no hole left.
- **Coverage after the emit:** **636 ARM9 functions, 60,216 B = 6.052%** of the
  994,912 B window, ITCM 38 functions / 5,596 B, **together 65,812 B = 6.615%**
  — the figure `emitted_coverage.py` prints and the one carried in
  `PROJECT_STATE.md`.
- **The function needed a runtime slot.** Its body contains a `CDP`, which the
  recompiler lowers to `runtime_coproc_cdp`; the CTR runtime never defined that
  ABI entry, so the bank compiled and then failed to link
  (`undefined reference to 'runtime_coproc_cdp'`). `src/core/generated_runtime.c`
  now defines it with the file's own policy: no coprocessor with CDP side
  effects is modelled, so it records `DQ_RUNTIME_FAULT_UNIMPLEMENTED` at the
  current PC rather than dropping the instruction. Host tests grew by 4 checks
  for it (276,854 → 276,858, 0 failures).
- **What this changes:** growth can no longer come from walking the reset
  closure deeper. The next batch needs a new root — a runtime frontier the
  console reports, or a subsystem entry proven reachable from the guest — and
  the records now say so instead of implying the old loop still has slack.

### CTR-259 — The console ran `dcc36de`: the bank stops at `0x020CD5D4`, and that leaf is banked
- Owner: bank coverage / hardware. Status: **verified-hardware** (the report),
  **verified-host** for the new bank.
- **The report is new.** `build_id: dcc36de-dirty` is the package uploaded last
  turn, `test_id: m1-presentation`, `result: pass`, `device.new3ds_xl`,
  `launch: cia`. `guest`: `bank: itcm-reset`, `pc 0x020CD5D4`, `mode arm`,
  `fault: dispatch`, `fault_pc 0x020CD5D4`, `executed 25`, `insns 403,189`,
  `dispatches 652`, `slice_us 494,483`, `irq 0`.
- **That address is the frontier, and it was not banked.** The 634-function
  manifest grows *out of* a frontier, so the function at `0x020CD5D4` itself was
  never a seed. The bytes there are a real ARM prologue (`E92D0010 push {r4}`,
  `E59F102C ldr r1,[pc,#0x2C]`, `E890101C ldmia r0,{r2-r4}` …) and the graph
  walk from it names exactly one body: itself, `0x3C` long, no branches — a
  leaf struct-copy, reached only through an indirect call, which is why the
  static reset closure never saw it.
- **Seeded** with `seed_batch.py --from 0x020CD5D4 --depth 6` (graph mode, so
  the frontier itself is a candidate) → 1 function, 60 B. Re-emitted:
  **635 ARM9 functions**, ITCM 38, `emitted_coverage.py` reads
  **arm9 60,176 B = 6.048%**, **itcm 5,596 B**, **together 65,772 B = 6.611%**
  of the 994,912 B window.
- **Measurement discrepancy, recorded rather than papered over:** the previous
  turn's `65,712 B = 6.605%` for 634 functions does not reproduce. The manifest
  at `HEAD` declares 60,916 B of extents and the emitted TOML links 60,176 B
  (the 800 B trim of CTR-251); adding today's 60 B gives the figures above. The
  `65,712 / 7.167%` pair is therefore retired and the tool's own output is the
  number carried forward.

### CTR-258 — The first textured NSBMD drawn by PICA200, with the host's own digests
- Owner: graphics. Status: **verified-emulator**, `implemented-unverified` is off.
- **What is drawn:** `data/enemy/z077a_e2.chr` → NARC member 3 (`BMD0`, 32,020 B)
  staged as `sdmc:/3ds/dqix3ds/model.nsbmd`; shape `polygon0`, 98 vertices, 174
  indices, one draw command for mesh 0 (5 for other meshes are counted and
  skipped), textured from the model's own `TEX0` chunk with material 0's paired
  palette.
- **The device and the host agree digit for digit.** The view writes its own
  numbers to `sdmc:/3ds/dqix3ds/model-view.txt`, so they are readable off a
  console whose stdout is not:
  `shape=polygon0 verts=98 indices=174 vertex_digest=0xB4AE539566532792
  texture=z028b_02 32x64 format=3 palette=1 texel_digest=0x6DAD3A9A36733095` —
  exactly what `tools/measure/nsbmd_textured.c` prints for the same file. Same
  decoder, same palette choice, same bytes handed to the GPU.
- **Two defects fixed on the way:** (1) `model_view.c` only used a separately
  staged `model.nsbtx`; it now falls back to the BMD0's own `TEX0` chunk, which
  is where the game keeps it (CTR-257). (2) `BufInfo_Add(..., 2, 0x21)` named
  buffers 1 and 2 for attributes 0 and 1 after registering a single interleaved
  buffer, so both loaders read an unset descriptor and the draw emitted no
  pixels at all — the first capture was the clear colour and nothing else. With
  the permutation `0x10` the same run draws 4.4% of the top screen in textured
  triangles.
- **Evidence:** `tools/azahar/model_frame.py` (new) stages a container, launches
  the `.3dsx` in Azahar, waits for a frame that differs from the clear colour,
  writes it, prints its digest, and reads the note file back. Frame at
  `build/azahar/model-frame3.png` (SHA-256 prefix `fc2ec912918bc35e` of the top
  screen's RGB, 4.38% non-background). Local only: the frame is ROM-derived.
- **Not claimed:** any hardware draw — this run is Azahar's GPU; any timing;
  the other five meshes of this model; texture filtering, tinting or alpha as
  the console would show them.

### CTR-253 — One rebuild now buys a subsystem: a 120-function batch, and coverage from the emitted code
- Owner: bank coverage / records. Status: **verified-host** (bank emits and
  links; no console run of this package yet).
- **Why:** CTR-245..250 each spent a full build-and-install cycle to move the
  guest one function. The branch graph already names the neighbours, so the
  batch is derived from it instead of from the next console miss.
- **`tools/ctr016/seed_batch.py`** (new): from a frontier PC it either walks the
  code's direct/literal branch graph (`--depth`) or takes the nearest members of
  the depth-12 reset closure (`--reachable`), keeps what the manifest does not
  bank, and inserts the batch sorted with a per-function reason. Extents come
  from the decomp's `symbols.txt` size, never a guess; an overlapping candidate
  is skipped and an overlapping batch is refused whole.
- **Applied batch, 120 functions, 10,908 B declared:** the NitroSDK boot-services
  cluster nearest the `0x020CD5D4` frontier — touch-screen init and calibration
  (`_Z21InitializeTouchSystemv`, `_Z25GetTouchScreenCalibrationP22…`,
  `_Z30ComputeCalibrationCoefficients…`), NitroVM file access
  (`NitroVM_SearchFileOrDirectory`, `NitroVM_QueueCommand`,
  `NitroVM_ExecuteCommand`), `CardReadManager`
  (`SendTaskToReadContext`..`SetReadContextPriority`), overlay metadata
  (`LoadOverlayMetadata*`, `ChangeROMLoadDMAChannel`) and the resource mutex
  (`InitializeResourceMutex`..`UnlockResourceMutex`). Each seed carries its
  reason and the frontier it came from.
- **Emitted and measured:** 438 ARM9 functions, **46,260 B = 4.650%** (seeds
  declare 47,060 B; the 800 B difference is the pool trim CTR-251 documented —
  the same constant, now on a second, independent emission), ITCM 38 fn /
  5,596 B = 0.562%, together **51,856 B = 5.212%** of 994,912. Config
  `441029452aa31846…`; one branch-escape warning (`_fadd`, unchanged since the
  318-function bank).
- **`tools/ctr016/emitted_coverage.py`** (new): sums the emitted
  `[[entry_point]]` extents out of `arm9_reset.toml` / `arm9_itcm.toml` and
  prints function counts, bytes and percentages, so the figure is regenerated
  from the build instead of quoted from a record. It reproduces the previous
  bank exactly (318 fn / 35,352 B / 5,596 B / 40,948 B), which is how the tool
  itself was checked.
- **Package:** stamp `01cc3e1`; `dist/dqix3ds-bank.cia` **4,330,432 B**, sha256
  `883cde201a6fe147e115090bf59f8083b53fff4ca3e66676aabb862e5498cb73`, and
  `dist/dqix3ds-bank.3dsx` 8,972,972 B (`caecb660…`). Both stay local-only
  (CTR-167). **Not uploaded yet:** the console's FTP server refused connections
  twice this turn (it only listens while the app runs), so the card still holds
  the 3,361,728 B `7e0f3f2` package.
- **Gates:** host suite **276,810 checks, 0 failures**; `python-test` **622 tests
  OK** (17 skipped); `records-artifacts` PASS. That gate was failing before this
  entry for a real reason: `check_bridge_link.sh` still linked the pre-CTR-248
  bridge unit list, so the emitted bank's `dq_nds_math_*` and
  `dq_rom_window_attach_bus` reads were undefined. Fixed by adding
  `nds_math.c`/`rom_window.c` to both bridge lists and documenting the stdio
  calls as Newlib dependencies; `test_records_artifacts.py` now resolves
  `SHA256SUMS` names inside `dist/` (where `build_cia.sh` writes them) instead of
  preferring a same-named root file.
- **Build cost measured:** the 438-function bank takes ~20 minutes and `cc1`
  peaked near 2 GB on `arm9_block.c`; that, not the emitter, is the ceiling on
  batch size, so the next batches stay around this size.
- **Records consolidated:** `TASKS.md` now keeps only `CTR-240`..`CTR-253`
  (13 entries); 97 older entries moved verbatim to
  `docs/archive/TASKS_COMPLETED.md` (168 entries total), the misplaced
  completed entries were moved out of the `Next` section, and the current
  coverage/frontier now lives once, in `PROJECT_STATE.md`.

### CTR-252 — Hardware: the guest passed 0x020CD594 and stops one function later
- Owner: bank coverage. Status: **measured-hardware**.
- Collected report `build_id 7e0f3f2`: `runtime` all ok (`init`, `register_bank`,
  `reset`, `ready true`, `banks 2`); `card`/`bios9` both `attached true`
  (reads 2 and 0); 600 frames / 603 sim steps, `missed 2`, `on_time_bp 9966`,
  `min 16691 us`, `max 50128 us`, `mean 16790 us`.
- **The seed worked.** Guest `pc`/`fault_pc` moved from 0x020CD594 (CTR-249) to
  **34,395,604 = 0x020CD5D4** — exactly +0x40, the end of `func_020cd594` — with
  `insns 403,189` (+46) and `dispatches 652` (arm9 254, itcm 397). So the guest
  dispatched into the seeded function, executed its divider reads (which is why
  the block had to be on the bus, CTR-250) and returned into
  `func_020cd5d4` (symbols.txt size 0x3C), which the bank does not contain.
- Next frontier: seed `func_020cd5d4` (0x020CD5D4, 0x3C) and then
  `_Z32TouchScreenIPCCommandReceiveProcjjj` (0x020CD610, 0x280) if the path
  keeps walking the IPC chain.

### CTR-251 — Coverage reconciled: 36,240 B was the boot4 manifest, never the shipped bank
- Owner: records. Status: **measured** (both banks regenerated through the same
  generator and summed by the same parser).
- **Method.** `git show 97e94da:tools/ctr016/arm9_reset_seeds.json` (the manifest
  the last two shipped banks were emitted from) → 317 functions, 36,088 B
  declared. Both that manifest and today's 318-function one were run through
  `tools/ctr016/gen_wide_bank.py --entry 0x02000800 --arm9
  build/tmp/extract-usa/arm9/arm9.bin`, and the `[[entry_point]]` `size` fields
  were summed by one script:

  | measurement | functions | bytes | % of 994,912 |
  |---|---|---|---|
  | boot4 manifest, declared sizes (`arm9_boot4_seeds.json`) | 321 | 36,240 | 3.643% |
  | reset manifest, declared sizes, pre-seed (`97e94da`) | 317 | 36,088 | 3.627% |
  | reset manifest, declared sizes, current | 318 | 36,152 | 3.634% |
  | **shipped reset bank, emitted extents, pre-seed** | 317 | **35,288** | **3.547%** |
  | **shipped reset bank, emitted extents, current** | 318 | **35,352** | **3.553%** |

- **Where 36,240 B came from:** it is exactly the declared sum of
  `tools/ctr016/arm9_boot4_seeds.json` (321 seeds). Summing every manifest
  confirms the ladder: boot 36,112 (318), boot2 36,116 (319), boot3 36,180 (320),
  **boot4 36,240 (321)**, reset 36,152 (318). The figure was quoted into TASKS as
  if it described the shipped reset bank, which it never did.
- **Why declared sizes and emitted extents differ by 800 B:** the generator trims
  data-in-code pools out of a function's extent (`Entry` is 0x154 in the seeds and
  0x130 in the emitted TOML, with the pool called out in a comment). Coverage is
  therefore quoted from the emitted TOML from now on, and both banks above were
  measured the same way: **317 → 318 functions and 35,288 → 35,352 B, exactly
  +0x40 for the one added function, with no other entry changing size.**
- **One more disagreement, recorded rather than smoothed:** the previously shipped
  `manifest.txt` claimed 315 functions while the seeds file at that commit holds
  317 entries, so that bank lagged its own manifest by two seeds. Function counts
  are now taken from the emitted TOML; the bank on the card is the 318-entry
  emission recorded in CTR-250.
- **Corrected shipped-bank coverage:** ARM9 **35,352 B = 3.553%**, ITCM
  5,596 B = 0.562%, together **40,948 B = 4.116%** of 994,912. Every earlier
  figure in this file (36,240 B / 3.643%, together 41,836 B / 4.205%) is labelled
  with its real accounting below.

### CTR-250 — func_020cd594 seeded (leaf, no callees) and the divider block put on the guest bus
- Owner: bank coverage / memory. Status: **implemented-unverified** on hardware
  (built, uploaded, read back); **verified-host** for the bus mapping.
- **Collected report `97e94da`** (the build from CTR-248): `runtime` `init ok` /
  `register_bank ok` / `reset ok` / `ready true` / `banks 2`; `card`
  `{present true, reads 2, refused 0, attached true}` and `bios9`
  `{present true, reads 0, refused 0, attached true}` — the new `attached` field
  reads correctly on hardware. 600 frames / 603 sim steps, `missed 2`,
  `on_time_bp 9966`, `min 16659 us`, `max 50102 us`, `mean 16786 us`. Guest
  unchanged from CTR-249: `fault dispatch` at **0x020CD594**, `insns 403,143`,
  `dispatches 651` (itcm 397, arm9 253).
- **Callees: none, from disassembly.** `arm-none-eabi-objdump -D -b binary -m arm
  --adjust-vma=0x020CD594` over the owner's image (`build/tmp/extract-usa/arm9/arm9.bin`,
  sha1 `c7bd3a50…`, the identity the bank pins) shows 0x020CD594..0x020CD5D3 is a
  leaf: no `b`/`bl`/`blx`, `bx lr` at 0x020CD5CC, and the literal at 0x020CD5D0 is
  `0x04000290` (DIV_NUMER), so the pool belongs to this function. Extent 0x40 is
  symbols.txt's own size and the pool word sits inside it.
- **Seed:** `tools/ctr016/arm9_reset_seeds.json` gains `func_020cd594`
  (0x020CD594, 0x40, arm) via `tools/ctr016/add_seed.py`, with that evidence in
  its `reason`. Regenerated with `scripts/emit_target_bank.sh --arm9 …
  --itcm … --profile reset --out build/bank/reset-both --force`: **318 ARM9
  functions** (was 315), config sha256 `b8a31f25…`.
- **The function needed its registers.** Its first real instructions are
  `ldm r1,{r2,r3,r4,ip}` at 0x04000290 and `ldrh ip,[r1,#-16]` at 0x04000280, so
  the modeled divider (`src/core/nds_math.c`, already tested) is now attached to
  the game bus as region `0x04000280`+0x40 with read/write wrappers, reset in both
  `dq_game_runtime_init` and `dq_game_runtime_reset`, and a refused attach names
  itself as init step `math`. Without this the seed would turn the dispatch miss
  into a bus fault on its second instruction.
- **Tests:** new `test_game_runtime_math_block_is_on_the_bus` divides 100/7
  through the bus (quotient 14 at 0x040002A0, remainder 2 at 0x040002A8) and
  refuses 0x040002C0; the bus-map test now expects 16 regions (13 ds_io + 2 VRAM
  + 1 divider). **276,810 checks, 0 failures.**
- **Package:** stamp `7e0f3f2` (clean tree); `dist/dqix3ds-bank.cia`
  **3,361,728 B**, sha256
  `1e18126ba45802a60f511f93a780ef799395348333f2f523ab8cd5ec4e3847ea`; uploaded to
  `/cias/dqix3ds-bank.cia` (FTP `226`), read-back hash identical. The ELF carries
  `020cd594` (bank symbol and dispatch entry), so the seed is linked.
- **Coverage, measured from this emission's TOML entry extents:** ARM9 318 fn
  **35,352 B = 3.553%** (the pre-seed manifest re-emitted through the same
  generator is 317 fn / 35,288 B, so +0x40 exactly; CTR-251 reconciles the
  counts), ITCM 38 fn 5,596 B = 0.562%, together **40,948 B = 4.116%** of
  994,912. The earlier 36,240 B / 3.643% figure is explained in CTR-251: it is
  `arm9_boot4_seeds.json`'s declared sum for 321 seeds, not the shipped reset
  bank, and declared sizes run 800 B above emitted extents because the emitter
  trims data-in-code pools (`Entry` 0x154 in the seeds, 0x130 in the TOML).
- **Next run answers it:** the guest should pass 0x020CD594 and stop somewhere
  new; `runtime.init` would say `math` if that attach ever refuses.

### CTR-248 — Both ROM window outcomes are recorded, named and reported
- Owner: runtime/reporting. Status: **implemented-unverified** on hardware
  (package uploaded, read back); **verified-host** for the refusal path and the
  document shape.
- **Why:** `dq_game_runtime_set_card` / `set_bios9` / `attach_registered_windows`
  all called `(void)dq_rom_window_attach_bus(...)`, so a present image the bus
  refused was indistinguishable from a window that was never opened — the same
  silence that hid the `vram` refusal until CTR-246 made the report name it.
- **Change:** `attach_window()` records each outcome (`s_card_attached`,
  `s_bios9_attached`), and a refusal of a present window sets the init reason to
  `card-window` / `bios9-window`; `dq_game_runtime_init` now fails on that, both
  windows are attempted so one refusal cannot hide the other, and
  `dq_game_runtime_card_attached()` / `_bios9_attached()` expose the result.
  `dq_report_rom` gains `attached`, serialized inside the `card` / `bios9`
  objects, and main.c prints `windows card=… bios9=…` (`attached` / `refused` /
  `none`) and fills the fields from the live getters.
- **Tests:** `test_game_runtime_card_window` now asserts the recorded attach;
  new `test_game_runtime_names_a_refused_window` fills the bus I/O table and
  requires `attached == false` **and** `dq_game_runtime_init_reason() ==
  "card-window"`; new `test_report_rom_attach_outcome` pins the serialized
  `"attached":false` / `"attached":true` forms. **276,800 checks, 0 failures.**
- **Package:** stamp `97e94da` (clean tree); `dist/dqix3ds-bank.cia`
  **3,323,840 B**, sha256
  `843a362c82d016c3e6f33e69abc05c0bafb4f70c3760698aa94dc5b9d94816ee`, uploaded
  to `/cias/dqix3ds-bank.cia` (FTP `226`), read-back hash identical. `dist/SHA256SUMS`
  carries the same values.

### CTR-249 — Hardware: the guest now runs; it stops in `func_020cd594`, outside the bank
- Owner: bank coverage. Status: **measured-hardware**, next frontier.
- **The vram fix worked on the console.** Report `build_id 1e1ef7b` (1894 B):
  `"runtime":{"init":"ok","register_bank":"ok","reset":"ok","ready":true,
  "banks":2}`, so init, bank registration and reset all succeed; device
  `new3ds_xl`, cia, speedup on, 126,976 KB, `ticks_per_ms 268204`, 804 MHz,
  600 frames / 603 sim steps, `missed 3`, `on_time_bp 9949`.
- **New stop:** `guest` = bank `itcm-reset`, `pc`/`fault_pc` **34,395,540 =
  0x020CD594**, `mode arm`, `fault dispatch`, `insns 403,143`, `dispatches 651`
  (`itcm-reset` 397, `arm9-reset` 253), `irq 0`. The smoke step separately
  reports `fault-dispatch` at its entry `0x0208D9E8` with `dispatches 0`.
- **Why that address:** it is the entry of `func_020cd594` (size 0x40) in the
  owner's `symbols.txt`, and the bank's `arm9_reset.toml` has no entry between
  `_Z17SendCommandToArm7iib` (ends `0x020CAF1C`) and `func_020ce270`
  (`0x020CE270`) — a dispatch miss, not a stall: the guest left covered code and
  asked for a function the bank does not contain. `card` reads 2, `bios9` reads
  0, both present.

### CTR-247 — `runtime.init:"vram"` on hardware: the I/O table, not the peer
- Owner: memory/runtime. Status: **root cause measured, fix host-verified**, package
  uploaded; **not yet confirmed on hardware** (needs the reinstall + relaunch).
- **Measurement.** Collected `/3ds/dqix3ds/dqix3ds-report.json` from the console
  (`1136 B`, stamp `22e50d2`):
  `"runtime":{"init":"vram","register_bank":"skipped","reset":"skipped",
  "ready":false,"banks":0}`. So `dq_game_runtime_init` reached step 6 and
  `dq_ds_vram_attach()` returned fewer than `DQ_DS_VRAM_REGION_COUNT` (2); the
  bank was never registered and the reset never attempted — the ARM7 peer change
  of CTR-244 was **never reached**, so CTR-245's "peer regression" reading was
  wrong and is corrected here.
- **Cause, from code and git:** `src/core/ds_vram.c:55` attaches palette then OAM
  and stops at the first `dq_bus_attach_io` refusal; `src/core/memory.c:199`
  refuses once `io_count >= DQ_BUS_MAX_IO_REGIONS`. Before init the device already
  holds ds_io's regions (`src/core/ds_mmio.c:602`, 13 slots) plus the card and
  BIOS9 windows (`src/core/rom_window.c:168`, 1 each) = 15, so palette took the
  16th slot and OAM had none. `git log -S"DQ_DS_IO_REGION_COUNT 13"` shows the
  13th region arrived in `d987e40` (IPCFIFORECV); `32e3bbe` — whose guest did run
  — is an ancestor of it, at 12 regions + 2 + 2 = exactly 16. The build that lost
  the guest is the first one carrying the 13th region, which is why the failure
  appeared between those two runs.
- **Fix.** `DQ_BUS_MAX_IO_REGIONS` 16 → **24** (room for the 17 known regions plus
  later DS-slot windows), with a comment carrying that arithmetic; a
  `_Static_assert` in `src/core/game_runtime.c` now fails the build if the table
  ever drops below `DQ_DS_IO_REGION_COUNT + DQ_DS_VRAM_REGION_COUNT + 2`.
- **Test.** `tests/test_ds_vram.c:test_ds_vram_attach_fits_the_device_budget`
  fills the bus with the 15 regions the device attaches first and then requires
  both VRAM blocks to attach (the old table attached 0 and had to be caught here).
  **276,782 checks, 0 failures.**
- **Package:** `make BANK=build/bank/reset-both` + `scripts/build_cia.sh
  dqix3ds-bank`, stamp `1e1ef7b` (clean tree); `dist/dqix3ds-bank.cia`
  **3,323,328 B**, sha256
  `bceb1af92ac625a7f42aeb34c7491980d975aaefcf04db9db0b553fd824d39ad`. Uploaded
  to `/cias/dqix3ds-bank.cia` (FTP `226`); read-back sha256 equals the local file.
- Coverage (corrected in CTR-251): ARM9 36,240 B = 3.643% is the 321-seed
  boot4 manifest's declared sum, not the shipped bank; the shipped reset bank
  measures ARM9 35,352 B = 3.553%, ITCM 5,596 B = 0.562%, together 40,948 B
  = 4.116%.
- **Next run answers it:** `runtime.init` should be `ok`, `register_bank` `ok`,
  and `guest`/`smoke`/`entry` should reappear; if init stops at another step, the
  report names it the same way.

### CTR-246 — The report now names the refusing start-up step, and the package carries it
- Owner: runtime/reporting. Status: **implemented-unverified** on hardware
  (built, uploaded, read back); **verified-host** for the document shape.
- **Change 1 — init names its own failure.** `src/core/game_runtime.c` records
  the init step that refused (`bus`, `ram-alias`, `itcm`, `ds-io`, `vram`,
  `ipc-mask`, `cpu`, `bind`, `runtime`) in `g_game_init_refused` and exposes it
  as `dq_game_runtime_init_reason()` (`"ok"` on success). Each of the nine
  init failure returns sets its own name, so the next console document does not
  need the section-absence inference CTR-245 had to make.
- **Change 2 — the document carries the outcome.** New
  `dq_report_runtime {init, register_bank, reset, ready, banks}` in
  `include/dqix3ds/report.h`, serialized by `src/core/report.c` as
  `"runtime":{"init":…,"register_bank":…,"reset":…,"ready":…,"banks":…}`.
  `src/ctr/main.c` captures `dq_game_runtime_init()`, its reason, readiness and
  a reset **before** the smoke/entry steps, prints them as
  `runtime init=… reset=… ready=…`, and fills the object after the frame loop;
  `register_bank`/`reset` read `skipped` when init never succeeded, which is
  the distinction the 08bf2e0 document could not make.
- **Tests:** `tests/test_assets.c` gains
  `test_report_runtime_names_the_refusing_step`, pinning the exact serialized
  form and that a document without the object keeps its earlier bytes.
  **276,755 checks, 0 failures.**
- **Package:** `make BANK=build/bank/reset-both` + `scripts/build_cia.sh
  dqix3ds-bank`, stamp `22e50d2` (clean tree); `dist/dqix3ds-bank.cia`
  **3,323,840 B**, sha256
  `9d51d4ddcb943c3ff6b00e03a88192e683049cb98804c65e936bef074a625e61`.
  Uploaded to `/cias/dqix3ds-bank.cia` (FTP `226`); the read-back sha256 equals
  the local file. The linked ELF carries the new strings (`register_bank` and
  `ipc-mask` both present), so this is not a repackaged older binary.
- Coverage (corrected in CTR-251): ARM9 36,240 B = 3.643% is the 321-seed
  boot4 manifest's declared sum, not the shipped bank; the shipped reset bank
  measures ARM9 35,352 B = 3.553%, ITCM 5,596 B = 0.562%, together 40,948 B
  = 4.116%.
- **Next run answers CTR-245 by measurement:** `runtime.init` names the step (or
  `ok`), and `register_bank`/`reset` say whether they were attempted.

### CTR-245 — The peer build runs, but its guest runtime never initialised
- Owner: hardware. Status: **verified-hardware** for what the report contains;
  the cause is **not yet proven**, and is not guessed below.
- **Build `08bf2e0` ran** (`/3ds/dqix3ds/dqix3ds-report.json`, 1,042 B; the
  32e3bbe report rotated to `.prev.json`). Frame block is now
  `frames=600 sim_steps=600 dropped_steps=0 missed=0 on_time_bp=10000
  min=16670 max=16745 mean=16707 p50/p95/p99=16750`, audio `underruns=0`,
  `ticks_per_ms=268202`; card `{present:true,size:268435456,reads:0}`,
  bios9 `{present:true,size:4096,reads:0}`.
- **The report lost four sections at once: `guest`, `smoke`, `entry`, and the
  `cpu`/`memory` digests** — only `render` remains. In `src/ctr/main.c` each of
  those is conditional on its own success (`report.guest` on a non-NULL
  `bank_id`, `report.smoke` on `smoke_ran`, `report.entry` on `entry_ran`, the
  digests on `dq_game_runtime_cpu()`/`bus()`), and
  `src/m2/smoke_bank.c:151` returns `register-failed` when
  `dq_game_runtime_init()` fails. Entry's own path (`run_reset_entry`) needs
  `dq_game_runtime_init()` and `dq_game_runtime_reset()` and touches no bank, so
  the one step common to all three failures is **`dq_game_runtime_init()`, which
  never reached `g_game_ready = true`** (src/core/game_runtime.c:192). The
  frame loop then only presented: `sim_steps == frames == 600` and no 50 ms
  slice, which is why this run is the cleanest frames yet.
- **What is not established:** which init check failed. Init's failure returns
  are the bus/alias/ITCM attach, `dq_ds_io_attach`, `dq_ds_vram_attach`, the
  IPC mask write and `dq_runtime_init` — none of which changed in this build,
  so the new `dq_ipc_enable_peer()` call is the only difference in executed code
  but the causal link is **unproven**. The console prints the discriminator at
  launch: `smoke   register-failed|reset-failed`, `entry   refused (runtime)`,
  `bank    none` versus an id; those three lines name the failing call without
  a guess.
- Coverage (corrected in CTR-251): ARM9 36,240 B = 3.643% is the 321-seed
  boot4 manifest's declared sum, not the shipped bank; the shipped reset bank
  measures ARM9 35,352 B = 3.553%, ITCM 5,596 B = 0.562%, together 40,948 B
  = 4.116%.
- Next: make the report carry the reason (one build) instead of inferring it —
  record init/register/reset outcomes as a `runtime` object beside `entry`, so
  the next run answers this by measurement. `32e3bbe`'s source is in git if the
  peer call turns out to be the trigger.

### CTR-244 — The IPC peer is armed on the device path, and the package is on the card
- Owner: runtime / criterion 1. Status: **implemented-unverified** on hardware
  (built and uploaded; the console has not run it yet), **verified-host** for
  the wiring (`tests/test_ipc.c` unchanged and passing).
- **Change:** `src/core/game_runtime.c` calls the existing
  `dq_ipc_enable_peer(&g_game_io.ipc)` after `dq_ds_io_init` in both the init
  and reset paths (the reset path re-arms it because `dq_ds_io_init` clears the
  block, the same reason the registration word is re-written there). No new
  device and no new constants: the peer model is `src/core/ipc.c`, whose first
  send is the ARM7 firmware's own `mov r5,#8` at `0x02386bdc`, and whose
  registration mask is the two ids the ARM9 polls (`0x0C`/`0x0D`). This
  **overturns CTR-173's "no ARM7 peer in this port"** because CTR-243 measured
  that the reset path waits at `0x020CADD8` for exactly that nibble.
- **Build:** `make BANK=build/bank/reset-both` (315 ARM9 + 38 ITCM functions,
  `config_sha256 1af8f45c…`, recompiler `60f6652e…`) then
  `scripts/build_cia.sh dqix3ds-bank`; stamp `08bf2e0` (clean tree).
  `dist/dqix3ds-bank.cia` **3,322,816 B**, sha256
  `49762e3472c576364480f669a32482acb4b88c6ff7d55e890e7dd1431e3fcab2`
  (the two-build reproducibility gate inside the script passed).
- **Uploaded** to `/cias/dqix3ds-bank.cia` (FTP `226`) and read back over FTP:
  read-back sha256 equals the local file byte for byte, so the console holds
  this build and not a partial transfer. The previous upload path for the bank
  only (`build/bank/reset`) produced a 1,859,008 B package with 312 functions;
  it was rebuilt from `reset-both` before shipping so the console's bank
  coverage is not reduced.
- **Expected on the next console run:** `guest.pc` leaves `0x020CADD8`, and
  `card.reads` becomes nonzero for the first time — the guest's card-header DMA
  at `0x08000080` (CTR-205) is the next thing after that wait.

### CTR-243 — Third console run: both ROM windows are live, and the guest still waits for the ARM7
- Owner: hardware evidence (criteria 1, 4). Status: **verified-hardware** for
  the report fields; read over the console's FTP
  (`/3ds/dqix3ds/dqix3ds-report.json`, 1,806 B, build `32e3bbe`).
- **Both windows are now open on the console:**
  `card {"present":true,"size":268435456,"reads":0,"refused":0}` and
  `bios9 {"present":true,"size":4096,"reads":0,"refused":0}`. The rename to
  `/3ds/dqix3ds/rom.nds` and the BIOS upload are both confirmed by the app's
  own report, not by a directory listing.
- **The guest did not move:** `bank=itcm-reset`, `pc=0x020CADD8`, `steps=604`,
  `executed=604`, `insns=9895936`, `dispatches=1214`, `irq=0`,
  `slice_us=4019709`, `banks={itcm-reset:397, arm9-reset:816}`, and **both
  `reads` counts are 0**: the guest never issues a card or BIOS access at all,
  so this stop is upstream of the DMA window CTR-205 measured. `0x020CADD8` is
  the IPC sync wait in the reset path (`0x020CADA4..0x020CADEC` in the corpus
  notes) — the same PC every console build has reported since `046dd16`.
- **Measured cause:** the port registers no IPC peer. `dq_ipc_enable_peer()`
  is never called outside the tests, and `include/dqix3ds/ipc.h` records the
  decision (CTR-173: "there is no ARM7 peer in this port"), so the nibble the
  ARM9 echoes can never change. The window files were necessary but not
  sufficient; the wait is now the only thing between the console and the
  cartridge read.
- Frame: `result=pass`, 600 frames, `sim_steps=604`, `dropped_steps=0`,
  `budget_us=16750`, `p50=p95=p99=16750`, `min=16662`, `max=50124`,
  `mean=16818`, `missed=4`, `on_time_bp=9933`, `ticks_per_ms=268209`; audio 1
  ch, 32728 Hz, 1 underrun; `entry.pc=0x02000800 executed=0 fault=none`; smoke
  `fault-dispatch` at `0x0208D9E8`, `mem_hash=0xB2B50AD4`. Coverage (corrected
  in CTR-251): ARM9 36,240 B = 3.643% is the 321-seed boot4 manifest's declared
  sum, not the shipped bank; the shipped reset bank measures ARM9 35,352 B
  = 3.553%, ITCM 5,596 B = 0.562%, together 40,948 B = 4.116%.
- Next: the peer is already modelled and host-tested (`tests/test_ipc.c` pins
  the ARM7 firmware's own sending sites, e.g. `mov r5,#8` at `0x02386bdc`), so
  the scoped change is to enable that existing model on the device path — not
  to invent a new device — and then re-read this same report field.

### CTR-242 — Second console run: BIOS9 window is live, the ROM was there under the wrong name
- Owner: hardware evidence. Status: **verified-hardware** for the report;
  read from `10.0.0.194:5021/3ds/dqix3ds/` (new `dqix3ds-report.json`, 1,799 B;
  the previous one rotated to `.prev.json`).
- **`bios9` is now open:** `{"present":true,"size":4096,"reads":0,"refused:0}` —
  the agent's upload is what the app reads (`reads:0` because the guest never
  reaches a BIOS read; it parks earlier).
- **`card` is still `present:false`, and the reason is the file name, not the
  file:** the SD listing showed `Dragon Quest IX - Sentinels of the Starry
  Skies (USA) (En,Fr,Es).nds` (268,435,456 B) in `/3ds/dqix3ds/`, while the
  build reads exactly `/3ds/dqix3ds/rom.nds` (`src/ctr/main.c`
  `DQ_CARD_ROM_PATH`). Renamed it in place over FTP (`RNFR`/`RNTO`, 226); the
  directory now lists `rom.nds` at the same size. No bytes were copied or
  changed — only the name.
- **This run's numbers (build `32e3bbe`):** `result=pass`, `frames=600`,
  `sim_steps=604`, `dropped_steps=0`, `budget_us=16750`, `p50=p95=p99=16750`,
  `min=16667`, `max=50119`, `mean=16817`, `missed=3`, `on_time_bp=9949`;
  `ticks_per_ms=268221`; guest `bank=itcm-reset pc=0x020CADD8 steps=604
  insns=9895936 dispatches=1214 irq=0 slice_us=3998353`;
  `entry.pc=0x02000800 executed=0 fault=none`; smoke `fault-dispatch` at
  `0x0208D9E8`, `mem_hash=0xB2B50AD4`. Same guest stop as CTR-241, so nothing in
  the guest path changed between the two runs — only the windows did.
- Next run answers the question: with `rom.nds` and `bios9.bin` both in place,
  `card.present` should turn true and `guest.pc` should leave `0x020CAD…`.

### CTR-241 — Console reports collected: build 32e3bbe runs the 600-frame gate, the ROM window is absent
- Owner: hardware evidence (criteria 1 and 5). Status: **verified-hardware** for
  what the report states; read from the owner's console over FTP
  (`10.0.0.194:5021/3ds/dqix3ds/`), raw JSON kept out of the repository.
- **Installed build is `32e3bbe`** (`version 0.1.0-m2`) — the OA-030 package, so
  the earlier `upload 226` did land and the stale `dce1904c…` CIA is gone.
  The previous run in `dqix3ds-report.prev.json` is `37d54f4`.
- **Frame result, build 32e3bbe:** `result=pass`, `workload
  synthetic-4:3-pattern-600f`, `frames=600`, `sim_steps=604`,
  `dropped_steps=0`, `budget_us=16750`, `p50=p95=p99=16750`, `min=16660`,
  `max=50122`, `mean=16818`, `missed=4`, `on_time_bp=9933`. Caveat stated as
  measured: a p50 equal to p95 equal to p99 and equal to the budget means the
  frame is paced to the 60 Hz tick, so this is a **pacing** result with 4 late
  frames (max 50.1 ms), not a rendering-cost number. Previous build `37d54f4`:
  `missed=3`, `on_time_bp=9949`, `min=16667`.
- **Device:** `new3ds_xl`, `launch=cia`, `new3ds=true`, speedup requested and
  enabled, `app_mem_kb=126976` (124 MB mode), `ticks_per_ms=268217`
  (`268209` on the previous run), `cpu_mhz_nominal=804`,
  `display_mode=top-console/bottom-rgb565`.
- **Guest:** `bank=itcm-reset`, `pc=0x020CADD8`, `steps=604`, `executed=604`,
  `insns=9895936` (604 × 16,384 — the M2-197 step budget), `dispatches=1214`,
  `irq=0`, `slice_us=4037211`, `banks={itcm-reset:397, arm9-reset:816}`. So the
  console retires ~9.9 M guest instructions and still parks in the IPC echo
  helper at `0x020CADD8`: it cannot reach the game, because
  `card.present=false` and `bios9.present=false` with zero reads and zero
  refusals — the windows are absent, not refused.
- **Entry/smoke:** `entry.pc=0x02000800`, `executed=0`, `fault=none`;
  `smoke=state fault-dispatch`, `fault_pc=0x0208D9E8` (the harness's own entry,
  which the `itcm-reset` bank does not contain), `misses=1`, `r0=0x02100000`,
  `r13=0x022FFF00`, `r14=0xFFFF0000`, `mem_hash=0xB2B50AD4`. That is the
  expected verdict for a bank without the harness entry, not a new fault.
- **Action taken from the report:** uploaded `roms/bios9.bin` (4,096 B) to
  `/3ds/dqix3ds/bios9.bin` on the SD; the directory now lists it. The ROM is
  **not** uploaded by this agent — a ROM copy stays the owner's action
  (OA-030) — so `/3ds/dqix3ds/rom.nds` is still missing and `card.present` will
  stay false until it is there.

### CTR-240 — The ARM9 math unit, modelled from the map: the boot leaves its device gap
- Owner: device fidelity (criterion 1/4). Status: **verified-host** module + gate
  run; not hardware.
- The stop at `0x04000290` was not a result read. Disassembling
  `func_020cd594` (`0x020CD594..0x020CD5D4`, from the image, read-only) shows it
  copies the block out: `ldr r1,[pc,#52]` -> `0x04000290`, `ldm r1,{r2,r3,r4,ip}`
  (DIV_NUMER + DIV_DENOM), `ldrh ip,[r1,#-16]` (DIVCNT), `add r1,r1,#40` ->
  `0x040002B8` then `ldm r1,{r2,r3}` (SQRT_PARAM) and `ldrh r2,[r1,#-8]`
  (SQRTCNT). So `0x04000290` is **DIV_NUMER**, exactly as GBATEK "DS Maths" and
  libnds `nds/arm9/math.h` put it; nothing is a result register there.
- New device model `include/dqix3ds/nds_math.h` + `src/core/nds_math.c`, whole
  block `0x04000280..0x040002BF` read/write, semantics from melonDS
  `NDS::DivDone`/`NDS::SqrtDone`: division starts on any write to
  DIVCNT/DIV_NUMER/DIV_DENOM, result/remainder sign-extended per mode (0 =
  32/32, 1 and 3 = 64/32, 2 = 64/64), divide-by-zero gives quotient = ±1 with
  the sign opposite the numerator and remainder = numerator, `-MAX/-1` gives
  `-MAX` (mode 0: `0x80000000`, remainder untouched), DIV0 comes from the full
  64-bit denominator in every mode, and SQRT is the emulator's 16/32-step loop
  over the 32/64-bit parameter. Busy reads 0 because this model completes
  immediately — stated as a property of the model, not of the hardware timing.
- Host tests `tests/test_nds_math.c` (11 cases) pin those rules: **276,751
  checks, 0 failures** (was 276,644). Wired into the harness on all four access
  widths and into the gate's build list.
- **Measured after modelling:** the boot passes 604,713 and continues to
  **604,782** instructions, `irq: … gen_at=601327 ref_at=601327 irqs=1`, then
  `dispatch miss: pc=0x020C76AC` — the next missing function, not a device gap.
- **Coverage (corrected in CTR-251):** ARM9 36,240 bytes = 3.643% is the
  321-function boot4 manifest's declared sum, ITCM 5,596 bytes, together
  41,836 bytes = 4.205% under that accounting; the shipped reset bank measures
  **ARM9 35,352 B = 3.553%, together 40,948 B = 4.116%** of 994,912.
- Next batch named by that address:
  `_Z15PopulateContextP16ProcessorContextjjjjj`
  (`0x020C75B4..0x020C76B0`, 252 B; `0x020C76AC` is its last instructions).

## CTR-254 — One interrupt entry for production and the harness (2026-12-08)

- `take_irq()` in `src/core/game_runtime.c` now enters through
  `dq_guest_irq_enter`, the same function the host harness uses: the IRQ lands
  on the guest-installed handler at `DTCM+0x3FFC`, not on the vector-table stub
  at `0x18`. The old vector-based entry is gone from the production path.
- The DTCM is modelled as real 16 KiB at `0x027E0000` and the `0x02400000` RAM
  mirror is split around it (`DQ_GAME_RAM_MIRROR_ALIASES 2`), so a handler
  installed at the DTCM top reads back where the game wrote it.
- Thumb interruptions now return `LR_irq = interrupted + 2` (a hard-coded +4
  before); ARM keeps +4.
- Every outcome is named rather than inferred: `g_irq_verdict` plus
  `dq_game_runtime_irq_refusal_reason()`, `out->vector` is the entered handler,
  `vector_unbanked` is an IRQ-mode PC outside the bank, and `src/ctr/main.c`
  prints `irq_last=<verdict>` on the guest line.
- Host tests: **276,836 checks, 0 failures** (was 276,751). New assertions pin
  the no-handler refusal, the DTCM not being a RAM alias, and
  `alias_count == DQ_GAME_RAM_MIRROR_ALIASES`.

## CTR-255 — Textured NSBMD: decode widened, container found, list base open (2026-12-08)

- `tools/measure/nsbmd_textured.c` now finds `BMD0`/`BTX0` inside NARC members
  and LZ10 streams, and prints the member it came from. Measured in the owner's
  dump: 2,605 containers under `data/` carry a BMD0 stamp.
- The display list gained the reference's remaining geometry commands: `0x28`
  `VTX_DIFF` (signed 10-bit deltas added to the current position), `MTX_RESTORE`
  (drops the scale) and `MTX_SCALE`, whose up-scale is folded into the positions
  that follow. `dq_nsbmd_decode_shape_ex` reports the refused opcode and its
  offset, so a refusal is a byte rather than the word `command`.
- **Two layout bugs found and fixed by measurement.** A sweep of 60 BMD0
  containers decoded none: every refusal was `command` at the list's first word.
  Reading `data/enemy/z077a_e2.chr` by hand showed why:
  1. the shape dictionary's data entries are relative to the **dictionary**, not
     the model (`model+0x7B4+entry`), and
  2. a shape's display list is behind the record's own `+0x08` offset / `+0x0C`
     size, not at the record itself.
  With both, the six shapes of that model decode to 98+70+145+92+256+48 = **709
  vertices** and 403 triangles — exactly the counts in the model's own header.
- `MTX_SCALE` (`0x1B`) is **three** parameters, not one: over 51 shapes in six
  `z077a_*` models, one or two parameters leave 10 of 51 lists short of their
  declared size; three walk every list to exactly its end.
- **Measured on the cartridge after the fix:** of 150 BMD0-bearing containers,
  **113 decode** (100% of those whose model has a shape) for **4,055 triangles**;
  the other 37 are models with no shapes at all. `data/enemy/z077a_e2.chr`
  polygon0: 98 vertices, 174 indices, vertex digest `0xB4AE539566532792`; its
  material 0 pairs to texture `z028b_02` and palette `z028b_01_pl`.
- Texel decode on ROM data is **not** demonstrated yet: no container under
  `data/` in this dump carries a `BTX0` member (0 found), so the texture set has
  to be located elsewhere first. The NSBTX reader itself is host-tested.
- The tool is host-only: it prints counts and FNV-1a digests of the decoded
  vertices/texels and writes nothing. The PICA200 draw stays
  `implemented-unverified` until a device run shows it.

## CTR-256 — The frontier batch, and a manifest the emitter accepts (2026-12-08)

- `tools/ctr016/seed_batch.py --from 0x020CD5D4 --depth 8 --reachable
  --limit 200 --apply` inserted **197 functions / 14,808 B**, ordered by distance
  from the hardware report's dispatch miss, none overlapping an existing seed.
- Two manifest conflicts surfaced only at emit time, so the rule now lives in
  the seeder instead of in a cleanup pass:
  - an escape `_fadd -> 0x0200CAB0` stopped being an escape once the batch banked
    `func_0200cab0`; the emitter refuses the manifest as an inter-function
    branch. Escapes whose target a batch has just banked are now pruned.
  - `_fdiv` (`0x0200C1C0`, `0x3B8` B) has in-body branches that leave its own
    extent (`-> 0x01B07644`, `0x00EFB5C8`, `0x002AED80`) when its literal pool
    decodes as code. A batch is now only written when the emitter's own
    `decode_escapes` accepts it (`keep_branch_safe`, re-checked until stable),
    and `_fdiv` was dropped.
- **Measured after emit:** **634 ARM9 functions, 65,712 B = 6.605%** of the
  994,912 B window (was 51,856 B / 5.212%), 38 ITCM functions unchanged. The
  figure is printed by `scripts/emit_target_bank.sh` from the manifest and TOML
  it has just written.
- New python tests `tools/tests/test_seed_batch.py` (7 cases) pin the overlap
  rule, the escape prune and the branch guard against synthetic images.

## CTR-257 — Texel digest on real ROM data (2026-12-08)

- The texture set is the **BMD0's own second chunk, `TEX0`** (measured on every
  `data/enemy/z077a_*` container). No `BTX0` exists anywhere under `data/` in
  the dump, which is why the earlier BTX0-only search found none.
- `tools/measure/nsbmd_textured.c` now scans the container's `TEX0` stamps,
  walks the model's own draw commands, and follows the first draw whose bound
  material's pairing resolves in some set; the palette comes from the pairing,
  with the set's first palette as fallback. `dq_nsbtx_parse` already accepted a
  bare `TEX0` at offset 0, so this reuses the Asset Explorer's reading rather
  than adding a second one.
- **Measured over 150 BMD0 containers:** 113 decode a mesh; **51 decode a
  material's texture to RGBA8** — format 3 (16-colour) 40, format 6 (A5I3) 6,
  format 4 (256-colour) 5. The other 62 containers' drawn material has **no
  texture pairing at all** (flat-colour materials; `data/bin/icon.nsarc` is one).
- Example: `data/enemy/z077a_e2.chr` polygon0 98 vertices / 174 indices, vertex
  digest `0xB4AE539566532792`, texture `z028b_02` 32x64 format 3 palette 1,
  texel digest `0x6DAD3A9A36733095`.
- The PICA200 draw of this data is still `implemented-unverified`: the host
  path proves the bytes, not the GPU.

## Next (unblocked)

- Batch bank expansion is now the loop: `tools/ctr016/seed_batch.py
  --reachable --from <frontier>` seeds the nearest reachable functions in one
  batch, `scripts/emit_target_bank.sh` re-emits, and
  `tools/ctr016/emitted_coverage.py` prints the coverage that build carries.
  The next batch starts from the frontier in the newest report entry.
- Graphics: six shapes of one model draw (CTR-261) and their digests are a
  committed baseline (CTR-263). Next is the same figures over the whole `data/`
  tree (51 of 113 decoded models resolve a texture; the other 62 draw
  flat-colour materials with no pairing), and a second view (distance) of a
  second model rather than only `z077a_e2`.
- Coverage roots: 54 unbanked pointer words cited inside the banked code still
  point at real prologues (CTR-262 banked 9 of the 17 it started with). The next
  batch takes the next group of those, one validated step each, and the emit now
  refuses a bank whose runtime slots are undeclared (CTR-264).
- A device run of the **645-function** package: `dist/dqix3ds-bank.cia`
  (5,648,832 B, sha256 `d2faf54a…`) **is on the card** — uploaded at 16:58 and
  read back over FTP with the same sha256. It is not installed or launched yet:
  the report on the card is still `dcc36de` (the 634-function run), so the next
  console run is the one that tells whether the seeded roots let the guest past
  `0x020CD5D4` and the closure entirely.
- The `65,712 B / 7.167%` coverage pair does not reproduce (CTR-259); the figures
  the tool prints now are the ones to quote.

## Record maintenance

- Coverage: `py -3 tools/ctr016/emitted_coverage.py --bank build/bank/reset-both`.
- Seeds: one batch per subsystem via `tools/ctr016/seed_batch.py`; never by hand.
- Archive policy: completed entries older than the last 12 move verbatim to
  `docs/archive/TASKS_COMPLETED.md`.

## Blocked

Nothing external. A hardware run needs the owner to install the current CIA.
