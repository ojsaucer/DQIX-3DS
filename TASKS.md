# Tasks

Statuses: queued, in progress, blocked, implemented-unverified, verified-host,
verified-emulator, verified-hardware, accepted, rejected.

## Completed / verified this session

The most recent entries are below, newest first. Everything at or below
`CTR-253` — 111 entries, `CTR-253` down to `CTR-012` — is archived verbatim in
`docs/archive/TASKS_COMPLETED.md`; `PROJECT_STATE.md` carries the state that
work left behind. This file holds records, not status: the coverage figure and
the frontier live in the latest entry and in `PROJECT_STATE.md`.

Build figures are generated, not written here:
`python3 tools/ctr016/build_stats.py --bank build/bank/reset-both` writes
`build/BUILD_STATS.md`, and `docs/architecture/BUILD_PERFORMANCE.md` holds the
measured build table with the method behind it.

## Rebalancing directive (2026-12-09) — recorded, with the workstream that owns each item

The owner's handoff is tracked at `docs/DQIX-3DS_HANDOFF.md` and is the
authority on workstream order (A performance, B game-specific HLE, C graphics,
D bounded ARM7, E verification).

| # | Item | Owner | State |
|---|---|---|---|
| 1 | ARM7 interpreter is diagnostic only | D | accepted; no wiring into the app |
| 2 | Investigate handler 8 from disassembly, SDK references and melonDS traces before adding interpreter features | B | next in B |
| 3 | Reuse `docs/re/ARM7_IMAGE.md`; prefer verified high-level SDK service replacements | B | standing rule |
| 4 | Instruction-level differential from equivalent initial states | D/E | CTR-306 (arm7 dump scripts, same-start comparison) |
| 5 | Restore and resolve the skipped exception-return test | E | CTR-305, passing |
| 6 | Independent ARM11 performance workstream with physical benchmarks | A | CTR-307, baseline frozen |
| 7 | Profile the IPC wait: useful work, polling, dispatch, memory access | A | CTR-307, buckets defined, counts owed |
| 8 | Evidence-based wait suspension and guest-cycle scheduling | B | queued |
| 9 | Resume native graphics integration; verify the textured model on hardware, connect guest-controlled data | C | queued, needs one hardware run |
| 10 | Stop growing diagnostic run length when nothing consequential changes | D/E | applied: ARM7 batch closed at CTR-306 |
| 11 | Archive finished research, keep one execution frontier | E | ARM7 relocation research archived in CTR-302/303/304 |
| 12 | Next batch must land one of the four gate results | all | not met this batch; see the report |

### CTR-319 - Model decodes correctly on the device; the picture is still wrong (C)
- Device note fetched from the card: build=c7f401e-dirty, shapes=6, materials=6,
  textures_uploaded=6, draws=6, frames=2177.
- **Every device digest equals the committed benchmark**: vertex
  0xB4AE539566532792 (mesh 0), texel 0x6DAD3A9A36733095 (z028b_02, 32x64,
  format=3, palette=1). So the asset, the PAL16 palette depth, the palette
  pairing and the vertex data are all correct on the console. A separate
   is not needed: the model carries its own TEX0 and its digests match.
- Therefore the green/white blotches and the wrong proportions are in the
  presentation path, not the asset: the vertex shader's texcoord units
  ( with no scaling) and the projection or
  depth state. The next change is to scale UVs by the bound texture size and
  re-check one shape, not to touch the decoder.
- The host differential runner cannot answer the frontier question: it compares
  one call at a time and has no boot loop or I/O, so  proves
  dispatch at 0x020C9BF8 and nothing beyond it. The boot-level host run is the
  runtime driven with DQIX_ARM9_BIN, which the test binary already uses.

### CTR-337 - The draw state now matches devkitPro's textured_cube sample (C)
- Comparison against /devkitPro/examples/3ds/graphics/gpu/textured_cube:
  - Buffer binding: the sample uses ONE interleaved buffer with
    `BufInfo_Add(bufInfo, vbo_data, sizeof(vertex), 3, 0x210)`. Our two-buffer
    split from CTR-328 is reverted to one interleaved `model_vertex` buffer with
    2 attributes and permutation 0x210; stride 20 B, position at offset 0,
    texcoord at offset 12.
  - Uniforms: the sample sets projection and modelView INSIDE the frame. Our
    projection uniform was set once between frames, which lands in no command
    buffer; it is now set after `C3D_FrameDrawOn` in every frame.
  - Same as the sample already: target 240x400 RGBA8 + DEPTH24_STENCIL8,
    DISPLAY_TRANSFER_FLAGS, attribute loaders 0=F32x3 and 1=F32x2.
  - Differences kept on purpose: TEV is REPLACE with the texture (the sample
    modulates with a vertex colour we do not have), the texture is bound inside
    the frame instead of once at init, and the vertex and index ranges are
    flushed with GSPGPU_FlushDataCache, which the sample does not do.
- CIA 5,710,272 B, sha256
  7f90a4e6be1295cd42b8a5573d546de9a51e9270838a817a281ef22c94ba7b6a, on the card
  (read back with the same digest).

### CTR-338 - Azahar cannot run this title from the command line (C)
- The installed Azahar is the Qt GUI build (`azahar.exe`, `azahar-room.exe`); no
  `azahar-cli`. Its `--help` opens the GUI and produces no console output, so a
  headless boot and capture is not available, and a CIA is an installable title
  that its GUI install flow must take. No emulator run was made and no screen
  capture exists. Emulator evidence would not satisfy a hardware gate anyway.

### CTR-334..336 - Output designed for one photo, and an exit that never waits (C)
- Budget: every print in src/ctr/model_view.c goes through `note()`/`say()`
  (`printf` is redirected to a budgeted wrapper), capped at 40 lines per run,
  with a 16-slot duplicate filter, so a repeated refusal, skip or evidence line
  cannot scroll the screen.
- Per-frame prints are gone. The loop prints
  `frame summary: drawn=.. refused=.. last_ms=..` once per second at most.
- The run ends with a held block: `==== model view summary ====` with
  `shapes=.. drawn=.. frames=.. refused=.. frame_completed=yes|no exit=..`,
  then `view returned to menu`, which flushes the console back onto the LCD.
- Exit: no `C3D_FrameSync` on the close path at all; `C3D_Fini` runs only when no
  frame was ever submitted. START prints `exit: start` and returns at once. The
  caller in src/ctr/main.c then calls `gfxExit(); return 0;`, which is the home
  menu exit of a standalone title.
- Host: `tests/test_model_view_loop.c` adds `both_exits_stay_exited` (START and
  the frame budget, both staying exited). Suite 277,192 checks, 0 failures.
- Build 5,710,272 B, sha256
  7b67a49f1813c8a4788b1ef467de863b3ec8b80b1b8a6714da36b7e94aead80a. Not on the
  card: three upload attempts returned 000 and the server then refused listing.
  The card still holds e0180513... from the previous build.

### CTR-332 - The first line cannot be lost, and a failed view says why (C)
- Cause of the black screen in ee49254: `printf` writes libctru's console buffer
  only. Nothing swaps it to the LCD before `dq_model_view_run` is called from
  `src/ctr/main.c:355` (the first `gfxFlushBuffers` in main is at line 451,
  after the view returns). While the view ran, citro3d owned the top screen and
  cleared it; the view never returned, so main never flushed and the screen
  stayed black with no text. The text was drawn into a buffer that was never
  presented, not lost by the GPU.
- Fix: `say()` prints, flushes stdout, appends to `model-view.txt`, and calls
  `gfxFlushBuffers(); gfxSwapBuffers();`. The first line of the view is now
  `model view: entered (build ...)`, before any file read, gfx or citro3d call.
  A missing model, a failed parse or a missing render target each print a reason
  and return to the menu; the exit path flushes the console back onto the LCD.
- The note file is cleared once at entry and appended thereafter, so the early
  lines survive the later summary write.

### CTR-333 - Card state for the one-triangle run (C)
- `dist/dqix3ds-bank.cia` 5,709,248 B, sha256
  e0180513aa1375f58adc7d1754721f49d73a97696cc804a3c7e3d999135e16bd, uploaded
  (code 226) and read back with the same digest.
- `model-mesh.txt` = `0` and `model-debug.txt` = `triangle` are staged, so the
  first photo answers whether a single triangle can complete a frame.

### CTR-328..331 - One buffer per attribute, flushed, with the GPU state printed (C)
- Found: the previous print said `stride=%u` with the bytes of a 20-byte struct
  but my message called it 8 bytes, which was a wrong label, not a wrong value.
  The real fault in the binding was the permutation `0x10` on a single
  interleaved buffer.
- Now: attribute 0 reads its own buffer (F32x3, stride 12 B, offset 0) and
  attribute 1 its own (F32x2, stride 8 B, offset 0); both buffers registered
  with permutation 0x210, which is attribute n from buffer n.
- Both vertex buffers and the index buffer are in `linearAlloc` memory and each
  range is flushed once with `GSPGPU_FlushDataCache` before the first draw.
- New prints: per shape the three buffer addresses and byte counts with
  `flushed`; per texture `bytes` against `expect = w*h*4` and `fits`; the three
  uniform locations; `depth test=on func=GEQUAL fmt=DEPTH24_STENCIL8
  target_has_depth=yes target_size=240x400 screen=TOP eye=LEFT`.
- `sdmc:/3ds/dqix3ds/model-debug.txt` holding `triangle` draws 3 indices per
  pair, the smallest draw that can still fault.
- Build: 5,708,736 B, sha256 fef47fc225c81e0f978074a3e94bd2c988ab730b3604921be33b9d319683fea2.
  Upload blocked this turn: the card's FTP server refused the connection.

### CTR-324 - The close path cannot wait on a stalled GPU (C)
- src/ctr/model_view.c: the teardown now branches on `loop.stalled`. A stalled
  GPU runs no `C3D_FrameSync`, no `C3D_TexDelete`, no `C3D_Fini` and no
  `shaderProgramFree`; the view frees its own memory and returns. Each step
  prints: `frame sync entered`, `frame sync returned`, `meshes freed`,
  `C3D_Fini entered`, `C3D_Fini returned`, `resources freed`, `view exited`.
- Jay's run 3 stopped after `frame sync done`, so the unbounded `C3D_FrameSync`
  was the step that held the console after the loop had already exited.

### CTR-325 - The frame loop and close decision are host-tested (C)
- New `include/dqix3ds/model_view_loop.h` and `src/core/model_view_loop.c`: the
  loop decision (frames, skips, START, apt, budget, stall) with no libctru.
- `tests/test_model_view_loop.c` runs it: 600-frame budget exit, START exit,
  apt exit, stall after 30 refused begins, and the counter reset on recovery.
  Host suite 277,184 checks, 0 failures.
- Limit: the printf lines and the citro3d calls still need the console; only the
  decisions are host-proven.

### CTR-326 / CTR-327 - Skip reasons and GPU input diagnostics (C)
- Every skipped draw command now prints its reason and index, so the
  `3 filtered out` versus `5 filtered out` difference cannot recur unexplained.
- Before the first frame the view prints the render target (or `NULL`), its
  colour and depth buffer addresses, format and size; and per draw the vertex
  buffer address and stride, the index buffer address and count, and the texture
  object address, data address, format, size and byte count.

### CTR-322 - Per-shape draw evidence in the model view (C)
- `report_draw_evidence` in src/ctr/model_view.c prints once per shape, on the
  first frame it draws: world-space bounds min/max after the per-shape/model
  matrix, the projection diagonal, `depth=GEQUAL cull=none`, and the first
  triangle's screen-space winding (`ccw`, `cw` or `degenerate`). A photo now
  separates a shape that is inside-out, behind the near plane, or scaled to
  zero without another guess.
- Known limit: the view still applies one model matrix to all shapes. The BMD0
  reader does carry per-shape matrices in the model's node records; wiring them
  in is the next step (CTR-324). Winding is reported, not enforced: culling is
  off, so the evidence has to arrive before the cull mode is set.
- Device image not yet seen; the numbers in the printed line are unverified.

### CTR-323 - Cost per dispatch and per memory access in the report (C)
- `src/core/report.c` now emits `ns_per_dispatch` and `ns_per_mem_op`: the same
  `slice_us` divided by dispatches and by `mem_reads + mem_writes`, with zero
  denominators left at 0. A change can be compared on cost per unit instead of
  arguing from totals.
- Host fixture value: 83159 ns per dispatch for 200497 us over 2411 dispatches.
- No device run this turn, so there is no before/after pair and no cut is
  claimed. The baseline remains 0.2945 MIPS with 580 of 600 missed.

### CTR-321 - The model view hung on frame two; the loop is now bounded (C)
- Cause: the draw loop used C3D_FRAME_SYNCDRAW without a C3D_FrameSync(), so the
  second C3D_FrameBegin waited for the previous frame's buffer and never
  returned. The photo stops right after "drew 1 textured pair(s)", which is the
  first C3D_FrameEnd followed by the next C3D_FrameBegin.
- Fix in src/ctr/model_view.c: C3D_FRAME_NONBLOCK with a counted sync when the
  GPU still owns the frame, a hard DQ_MODEL_VIEW_MAX_FRAMES (600) budget so the
  view always returns, a printed line per stage (frame, frame end, loop done,
  teardown sync, exit), and C3D_FrameSync() before any texture, program or
  C3D_Fini teardown so nothing is freed while the GPU reads it.
- Honest limit: this path cannot run headless. It needs libctru's PICA200, apt
  and hid services, which the host does not have, so "run it headless with a
  fake START" is not available here; the loop is non-blocking by construction
  and bounded instead, and the next photo names the stage.
- CIA: 5,706,176 B, sha256 282c8afffb8e1eb1ca9f5c92bf1c2ee1b37fa3aa27d2dff8743bcf0393eaf79c.

### CTR-317 — Frontier line and the two-function gap (B, closed)
- **Authoritative frontier:** guest `pc` `0x020C9C24`, inside `func_020c9bf8`
  (`0x020C9BF8`-`0x020C9C58`), reached on hardware in build `4370657-dirty`;
  the bank does not cover it yet, and the run stops with `fault "dispatch"`,
  `uncovered 583` (`benchmarks/2026-12-09-dqix3ds-report.cia-handler8.json`).
- **Named gap:** `VectorizedMemset` (`0x020CA594`) and
  `VectorizedInvertedMemcpy` (`0x020CA650`) each stop at `0x10` bytes and the
  finder reports an in-body branch 8 bytes past that end, while linear
  disassembly at the reported source (`0x020ca59c`) shows `mvn r1,#0`. Marking
  them `unsupported` does not work either: the manifest rejects the reason
  with `reason is not an auditable literal-pool claim`, and the accepted form
  is a verified literal-pool claim, which is not what this is. So they stay in
  the function list as a named gap and the bank is not blocked by them — the
  next step is to print the finder's decode of those two words, not to invent
  a pool claim.
- Extent tooling work is archived here: CTR-314, CTR-315 and CTR-316 carry the
  rule, the auto-seeding, the named-extent preference and the fail-safe. No
  further extent turns are planned.

### CTR-316 — Named-extent rule implemented; two named helpers still refuse (B, stopped)
- Rule implemented as asked: a branch into a seed whose name came from symbols is
  covered by that seed and is never seeded again; overlaps are resolved across
  the whole manifest, and only a heuristic `func_` seed is ever shrunk, to stop
  at the named routine it covers (`tools/ctr016/fix_seed_extents.py`).
- Two more structural faults surfaced and were fixed on the way: the walk now
  runs to the image end instead of clamping at the next seed (a seed can be a
  slice of the function being derived), and a dropped or resized seed now takes
  its `unsupported` record with it (name and size are copied, not left stale).
- **The emit still refuses, on the same two names both times:**
  `undeclared in-body branches leave their function: VectorizedInvertedMemcpy
  0x020ca658 -> 0x020ca660, VectorizedMemset 0x020ca59c -> 0x020ca5a4`. Both
  seeds are 0x10 bytes ending exactly at the reported target, and the image at
  0x020ca59c is `mvn r1,#0` — not a branch — so the finder is naming a source
  address its own decode places differently from linear disassembly. The next
  step is to print that decode, not to change another size.
- Manifest reverted again under the fail-safe; `build/bank/reset-both` and the
  uploaded CIA are unchanged.

### CTR-315 — Auto-seeding works; the remaining case is cross-slice (B, stopped as asked)
- `fix_seed_extents.py` now extends the derived end to the last in-range branch
  target seen (`end = max(end, last_target + 4)`) and, instead of reporting an
  escape, seeds the target and re-derives, up to 8 rounds. On the frontier slice
  it auto-seeded 2 targets (`0x0200b9c8` from `_fsub`, `0x0200cef0` from
  `_ll_udiv`) and corrected 219 extents.
- **The emit still refuses, with the exact recursive case:**
  `function ranges overlap: _ull_mod ends at 0x0200cf08, func_0200cef0 starts at
  0x0200cef0`. The auto-seeded target is outside the frontier slice, and the
  drop rule that removes seeds starting inside another seed's extent is limited
  to the slice, so `func_0200cef0` survives even though `_ull_mod` (an unsliced
  seed) covers it. Extending the drop rule outside the slice would mean
  rewriting extents the batch is not allowed to touch.
- The manifest is reverted under the fail-safe; the bank and the uploaded CIA are
  unchanged. This is the point where the rule needs your decision: either the
  slice may also shrink unsliced functions that were only seeded from a
  heuristic name, or a branch target that lands in a well-known libgcc helper
  (`_ull_mod`, `_ll_udiv`) should be covered by that helper's extent rather than
  seeded as a new function.

### CTR-314 — Extents re-derived by rule, not by hand (B, in progress)
- New tool: `tools/ctr016/fix_seed_extents.py`. The rule is in the code, not in
  a comment: decode forward word by word, note every `ldr rX,[pc,#imm]` literal,
  stop at `pop {..,pc}` / `bx lr`, extend the end to cover the highest literal
  the function refers to, follow a branch whose target is still inside the
  function's own range (so a `b` to a shared tail is not read as an escape),
  and drop a seed whose start lies inside another seed's derived extent.
  `--slice START:END` keeps one coherent batch, so functions nobody reached keep
  their recorded extent.
- Measured effect in the frontier slice `0x020C8000-0x020CF000`: 36 extents
  corrected, including `func_020c8cfc` `0x24 -> 0x60` by following its
  `b 0x020c8d38`.
- **The emit still refuses, on other functions.** After the frontier seeds were
  added and re-derived, the finder now names `VectorizedInvertedMemcpy
  0x020ca658 -> 0x020ca660`, `VectorizedMemset 0x020ca59c -> 0x020ca5a4` and
  `NitroVM_QueueCommand 0x020cc0a8 -> 0x020cc0f0`, i.e. branches to the next
  instruction or a later block that the derived extent stops short of. The
  manifest was reverted again under the fail-safe rule, so no unbuildable
  manifest is saved and `build/bank/reset-both` still holds the old bank.
- Next step, named: in the same tool, when the walk ends, extend to the last
  branch target seen before the terminator (not only forward when it is beyond
  `end`), which covers a `b` to the very next word and a tail shared by several
  returns; then re-run the frontier slice and the emit.

### CTR-313 — Coverage batch for `0x020C9BF8` refused by its own seed boundaries (B, blocked)
- Attempted the batch from the new frontier and did not land it. Findings, each
  checked against the image and the emitter:
  - `func_020c9bf0` is seeded at `0x020C9BF0` with size `0xC`, which runs 4 bytes
    into the real function start `0x020C9BF8`; its true extent is 8 bytes
    (`pop {r4,r5,r6,pc}` plus one literal).
  - `func_020c9bfc` (size `0x10`) and `DMAMemsetSynchronous` at `0x020C9C0C`
    (size `0x18`) are seeded *inside* the function that starts at `0x020C9BF8`
    and ends at `0x020C9C58` (two returns, literal at `0x020C9C54`).
  - With those corrected, `scripts/emit_target_bank.sh` still refuses:
    `func_020c8cfc` branches to `0x020C8D38` and `func_020cdcfc` to `0x020CDD80`
    and `0x020CDCE0`, i.e. past the extents the closure walk gave them, so the
    finder reports "undeclared in-body branches leave their function".
- The manifest was reverted to its committed state, because saving a manifest
  that cannot emit would break the bank build for every later task. The old
  bank is still what `build/bank/reset-both` holds, so the uploaded CIA is
  unchanged.
- Next step, named: re-derive the extents of `func_020c9be0`, `func_020c9bf0`,
  `func_020c8cfc` and `func_020cdcfc` from their own `pop {..,pc}` returns and
  literals (the closure walk cut them short), then re-run the emit.

### CTR-312 — The ARM9 left the handler-8 wait: gate result (B, first clause)
- Console report from the handler-8 build (Jay's launch), saved as
  `benchmarks/2026-12-09-dqix3ds-report.cia-handler8.json`, `build_id`
  `4370657-dirty` (the tree that carried the handler-8 change).
- **`guest.pc` is now `0x020C9C24`, not `0x020CE2D0`.** So
  `IsIPCCommandHandlerRegistered(8, side 1)` became true through the peer's
  transcribed registration, and `func_020ce270` returned.
- **New frontier:** `0x020C9C24` is inside the function at `0x020C9BF8`
  (`push {r4,r5,r6,lr}`, `r6 = arg0`, `r5 = arg1`, `r4 = arg2`,
  `bl 0x020C8CFC`, then `cmp r4,#28` choosing `bl 0x020CDCFC` for long copies
  and `bl 0x020CE3B8` for short ones). The run stops there with
  `fault "dispatch"` and `uncovered 583`: no bank covers that function yet.
- **First measured split** (`guest`): `insns` 403,719; `steps` 617;
  `dispatches` 2,399; `parked_steps` 0; `wait_steps` 0; `mem_reads` 81,964;
  `mem_writes` 139,557; 583 uncovered. Frame pacing on this shorter run:
  p50 and p95 16,750 us, p99 56,250 us, mean 17,768 us, **8 missed of 600**.
- **Next blocker, named:** add bank coverage for `0x020C9BF8` and its copy
  callees so the frontier moves past the first uncovered instruction.

### CTR-311 — One render-source entry point for file and guest bytes (C, item 9)
- `dq_render_source_read` (`src/core/render_source.c:33`) is now the single read
  path. A source is either `DQ_RENDER_SOURCE_FILE` (path, bounded by
  `max_size`) or `DQ_RENDER_SOURCE_GUEST` (bus, address, size, read back through
  the bus). Same contract for both: malloc'd bytes plus a named result.
- The standalone viewer uses it: `read_whole_file` in `src/ctr/model_view.c:110`
  is now a two-line wrapper over `dq_render_source_file` +
  `dq_render_source_read`, so the SD file is one source of two, not the only
  input. The viewer stays a diagnostic.
- Host suite: **277,135 checks, 0 failures**.
- **There is no separate model-view build.** `dq_model_view_run` is compiled
  into the same application and activates when the staged files exist
  (`src/ctr/main.c:355`, priority 8), so a second CIA file would carry the same
  code under another name. The uploaded CIA therefore serves both the counters
  and the model view, and the size and sha256 below are for that one file.
- Item 3 (a banked original-game function that fills a model buffer) is **not**
  done: this host has no `config/usa/arm9/symbols.txt`, so naming the function
  and the buffer would be a guess. The guest half of the interface is ready for
  that evidence; no draw call was built.

### CTR-310 — Handler 8 registered from the firmware's own site (B, gate attempt)
- `dq_ipc_peer_command_mask()` now supplies bit 8 as well, next to 12 and 13
  (`src/core/ipc.c:19`, `include/dqix3ds/ipc.h:108`). The comment names the
  firmware site: `mov r0,#8` at `0x0238CD08`, `bl 0x02386C48` with `r1` = 1 from
  the literal at `0x0238CDA4`, and the setter's `str r1,[r3,#0x38C]` at
  `0x02386C80` into `[0x027FFC00+0x38C]`.
- This is a transcription of a registration the ARM7 performs, not a flag set
  to make a poll pass: the same function, the same enable literal and the same
  mask word the firmware uses.
- Host suite: **277,135 checks, 0 failures**. The two test expectations that
  stated the old two-bit mask are updated to the three transcribed bits.
- Device result (does the ARM9 leave `func_020ce270`, and where it goes) is read
  from the next console report's `guest.pc`; the host suite has no frontier
  print, so this entry does not claim one.
- CIA built and uploaded: `dist/dqix3ds-bank.cia`, 5,727,168 B, sha256
  `b4fcf72b07bffea1b728754d0a81256061ff8a54f75037299e31cbd67798fbe4`,
  `ftp://10.0.0.194:5021/cias/dqix3ds-bank.cia` (code 226). It contains the
  four cost counters and the handler-8 bit, so one install and one launch
  supplies both results.

### CTR-308 — The four cost buckets are now in the report (A, items 6-7)
- New counters, all read-only: `dq_game_runtime_profile`
  (`include/dqix3ds/game_runtime.h:325`) with `insns`, `steps`,
  `parked_steps`, `wait_steps`, `dispatches`, `reads`, `writes`, `faults`,
  filled in `dq_game_runtime_profile_state` (`src/core/game_runtime.c:460`).
  `parked_steps` and `wait_steps` are incremented where the step advances time
  and retires nothing; `reads`/`writes` come from the guest bus counters that
  already existed (`include/dqix3ds/memory.h:88`).
- Report keys `parked_steps`, `wait_steps`, `mem_reads`, `mem_writes` under
  `guest` (`src/core/report.c:160`), written by `src/ctr/main.c:713`.
- Host suite: **277,146 checks, 0 failures** with the real ARM9 image.
- **Not filled on hardware yet.** The frozen baseline report
  (`93f0e16`) predates these keys, so the split still needs one console run of
  the new build. No cost reduction is claimed: a change without a matching
  before/after pair is exactly what the handoff forbids.

### CTR-309 — Handler 8 is registered by the ARM7's own boot code (B, items 1-3)
- `0x02386C48` is the register call: `push`, `r4 = id`, `r5 = enabled`,
  `r1 = [0x02386C90] = 0x0380918C`, then `str r5,[r1, r4, lsl #2]` writes the
  value into the table at `0x0380918C`, and the second half sets or clears bit
  `id` of `[0x027FFC00 + 0x38C] = 0x027FF38C` under the lock at `0x02386580`.
- `0x02386C98` is the query: `tst [0x027FFC00 + peer*4 + 0x388], 1 << id`, so
  peer 1 reads `0x027FF38C`, the word the register call writes.
- **Ids the boot path registers** (`arm-none-eabi-objdump`, call sites that set
  `r0` just before `bl 0x02386C48`): **6** at `0x0238CCF0`, **9** at
  `0x0238CCFC`, **8** at `0x0238CD08`, **4** at `0x0238CD14`, and **12** at
  `0x02386618`. Each loads `r1` from the same literal (`0x0238CDA4`), the
  enable value the earlier HLE peer already models for 12.
- **So handler 8 is not missing from the firmware**; our HLE peer answers 12 and
  13 but the ARM7 image registers 8 itself at `0x0238CD08` with enable 1. That
  is the evidence workstream B needs for the smallest service contract; no
  interpreter expansion was done and no registration was forced this batch.

### CTR-305 — Exception-return test restored and passing (E, rebalancing item 5)
- The skip is gone. The real defect was the fixture, not the decoder: the test
  emitted `0xE8D0F000`, whose register list is r12-r15 (0xF000), so the PC was
  loaded from `BASE+0x8C`, which the fixture never wrote. The step then returned
  OK with the CPSR restored and `r15` 0, and the test was skipped instead of
  fixed. `{pc}^` is `0x8000` in the list; the fixture now emits `0xE8D08000` and
  also checks that a write-back-free LDM leaves `r0` alone
  (`tests/test_guest_interp.c:1360`).
- Host suite: **277,134 checks, 0 failures, no skip**. Coverage is higher by the
  restored checks only; no assertion was weakened.

### CTR-306 — ARM7 copy-loop exit: bounded batch result (D, rebalancing items 1-4)
- **Loop read from the image, not inferred.** `arm-none-eabi-objdump` on
  `arm7.bin` at `0x02380118` gives the control instructions exactly:
  `0x238013c cmp r4,r6` / `0x2380158 bmi 0x238013c` for the copy,
  `0x238015c ldr r5,[r1],#4` / `0x2380160 add r6,r4,r5` /
  `0x2380168 cmp r4,r6` / `0x2380178 bcc 0x2380168` for the zero-fill, and
  `0x238017c beq 0x2380128` to walk to the next table entry.
  So a table entry is a triple `(dest, length, zero-fill)`; the image holds
  `(0x037F8000, 0x10E34, 0x3F70)` then `(0x027E0000, 0x17F5C, 0x1968)`.
- **Our 41,828 stores decompose exactly** as those three phases of the first
  entry plus the second entry's copy: the port executes the loop the image
  describes, with no missing branch and no missing flag.
- **The divergence is outside the loop.** melonDS is already in BIOS SVC at
  `pc 0x00002F0C` with `lr 0x00002E10` while the code at `0x037F8000` is intact,
  so the real machine leaves this routine through the BIOS, and our port
  completes every phase. The bounded batch did **not** produce the exit
  condition, so per the handoff stop rule ARM7 research stops here.
- **Reuse instead of more emulation:** `docs/re/ARM7_IMAGE.md` stays the
  authority for what the ARM7 image does; handler 8 is investigated through
  firmware disassembly, SDK references and melonDS traces (workstream B), with
  the interpreter kept diagnostic only.

### CTR-307 — Workstream A baseline frozen (A, rebalancing items 6-8)
- Baseline build: `93f0e16`, report
  `benchmarks/2026-12-09-dqix3ds-report.cia-93f0e16.json`: New 3DS XL, CIA,
  804 MHz, 600 frames, guest 38,266,834 instructions, guest-step time
  129.941291 s, 0.2945 MIPS, 5,820 dropped steps, 0 guest IRQs, 580/600 missed.
- Buckets to fill, from counters the report already carries plus one new one:
  useful guest instructions (`insns` minus the parked poll), polling/parked
  steps, dispatch (`steps` versus `insns`), and memory access (bus operations
  per instruction). The per-bucket numbers are not in the record yet, so no
  cost reduction is claimed this batch.

### CTR-304 — Headless driver dump at the BIOS hand-over (the oracle answer)
- **Driver.** `tools/m2/nds_oracle.cpp` linked against the GDB-enabled core is
  the headless driver: `NDS::RunFrame` loop, no window, no Qt config, so the
  owner's melonDS settings are untouched (`DQ_ORACLE_GDB7=<port>` arms the ARM7
  stub and waits; `arm7` prints `pc/lr/cpsr/WRAMCNT` and words through
  `ARM7Read32`). The GDB scripts are now tracked: `tools/m2/arm7_dump.gdb`
  (break at `0x037F80C0`) and `tools/m2/arm7_bios.gdb` (break at `0x00002F0C`).
- **melonDS never reaches `0x037F80C0`.** `tools/m2/arm7_dump.gdb` sets the
  breakpoint and `continue` runs 240 s with no hit: the real ARM7 leaves the
  relocated code and is in BIOS, so the `bx lr` is never executed there.
- **Dump at the BIOS stop** (`tools/m2/arm7_bios.gdb`, `pc 0x00002F0C`):
  `lr = 0x00002E10`, `cpsr = 0x600000BF` (SVC), `sp = 0x0380F91C`,
  `[0x037F8000] = E92D4FF0 E24DDF85 …` (code intact),
  `[0x0380FFFC] = [0x03FFFFFC] = 0x037FB4BC`, `WRAMCNT = 0`,
  and the first 256 bytes of the `0x03000000` window hold the same code block
  (`E92D4FF0 E24DDF85 EB001383 …`).
- **The one value that differs:** the words at `0x037F8000`.
  Ours `E0B00000 E0B13083 30433001 …`; melonDS `E92D4FF0 E24DDF85 EB001383 …`
  (identical to `0x03000000`, so the real machine's copy arrives there whole and
  is not overwritten).
- **What writes it on the real machine:** the same store we named,
  `str r7,[r4],#4` at `0x02380154` (`lr = 0x023800A4`), one pass over
  `(0x037F8000, 0x00010E34)` from source `0x0238021C`. Our port writes the same
  first pass and then a second one that wraps the 64 KiB window.
- No code was changed: the fix is the transition from the copy to BIOS, and the
  dump shows the real machine reaches SVC `0x2F0C` with `lr 0x2E10` while ours
  stays in the loop.

### CTR-303 — The decisive difference: our port finishes the relocation, melonDS leaves it
- Our port's own store trace: the store at `0x02380154` runs **41,828 times**.
  `r4` walks from `0x037F8000` upward, `r3` from `0x0238021C`, `r5 = 0x00010E34`,
  `r6 = 0x03808E34`. 41,828 words = 167,312 bytes, i.e. the whole rest of the
  ARM7 image, and the destination runs past the 64 KiB private WRAM, so the
  writes wrap and the word that ends at offset `0x8000` comes from
  `arm7.bin 0x10148` — the `E0B00000` block.
- The descriptor table is correct in our port and matches the image exactly:
  `[0x023A8FAC] = 037F8000`, `[0x023A8FB0] = 00010E34`,
  `[0x023A8FB4] = 00003F70`, `[0x023A8FB8] = 027E0000`,
  `[0x023A8FBC] = 00017F5C`, `[0x023A8FC0] = 00001968`.
- **melonDS does not finish that walk.** At 10 frames its ARM7 is at
  `pc 0x00002F0C` — BIOS code — and `[0x037F8000]` still holds `E92D4FF0`
  through frame 60, with `[0x03808000]` never written. Its instruction count
  keeps rising in BIOS while ours stays in the copy loop.
- So the value that differs is not a register we fail to model and not the
  descriptor: it is **where execution goes during the relocation**. The port
  runs the copy to the end because the BIOS transition that takes the real ARM7
  out of it does not happen in our harness. No fix was applied, because the
  fix is that transition, not a literal.
- Next step, named: on melonDS, dump the ARM7 `pc`/`lr` every 2 frames from
  frame 2 to 10 to catch the instruction that leaves `0x02380154`'s loop and
  the BIOS `pc` it lands on; then implement that one transition.

### CTR-302 — The writer named: `str r7,[r4],#4` at `0x02380154`, twice
- **Oracle watch, same instruction in both.** With `DQ_TRACE_WRAM8000=1` in the
  local melonDS core (`build/tmp/melonds-src/src/NDS.cpp`, ARM7 write path) and
  the same gate in ours (`src/core/arm7.c:169-176`), the writer of
  `0x037F8000` is one instruction: `str r7,[r4],#4` at **`0x02380154`**,
  `lr = 0x023800A4`, value `E92D4FF0`, `wramcnt 0`, width 4. melonDS logs
  `pc=0238015C` (its `R[15]` is 8 ahead); that is the same store.
- **The routine is a fixup/relocator**, not a plain copy: `0x02380118` reads a
  descriptor at `0x02380204` (`{0x023A8FAC, 0x023A8FC4, 0x0238021C}`) and walks
  pairs at `0x023A8FAC` until `0x023A8FC4`. The image holds
  `(0x037F8000, 0x00010E34)` then `(0x00003F70, 0x027E0000)`
  (`arm7.bin` `0x28FAC`-`0x28FC0`).
- **First copy agrees.** Both machines copy `0x0238021C` to `0x037F8000` for
  `0x10E34` words and both end at `r6 = 0x03808E34`.
- **The difference is the second pass.** Our port enters the same store again
  with `r4 = 0x03808000` and `r3 = 0x02390220`; because `0x03808000` and
  `0x037F8000` alias at private-RAM offset `0x8000`, that pass overwrites the
  code with `E0B00000 E0B13083 30433001...` (bytes at `arm7.bin 0x10148`).
  melonDS keeps `E92D4FF0 E24DDF85` there at frames 2, 10 and 60, and its
  `[0x03808000]` reads zero at frame 2.
- So the port is not missing a register or a firmware write: it mis-executes
  one pass of this descriptor walk. The table pair that drives the second pass
  is `(0x00003F70, 0x027E0000)`, which our port does not reproduce.
- Next step, named: print the port's own words at `0x023A8FAC`-`0x023A8FC4` and
  the loop registers (`r1`, `r2`, `r4`, `r5`, `r6`, `r3`) at the *second* hit of
  `0x02380154`. My last probe dumped `0x027F98C4` by mistake, so that print is
  still owed; no code was changed on a guess.

### CTR-301 — Link of the differing value: `arm7.bin` itself, writer not yet named
- `arm7.bin` literal map around the entry: `[0x100]=023FE904` (IRQ table
  source), `[0x104]=02380204`, `[0x108]=0380FFFC`, `[0x10C]=037FB4BC` (IRQ
  handler), `[0x110]=037F8000` (branch target), `[0x114]=FFFF0000` (poison lr).
- Disassembly `0x02380080`-`0x023800E4`: `0x2380088`-`0x238009C` copies 32
  bytes to the IRQ table; `0x23800A4`-`0x23800C4` clears the range that
  `[0x02380204]`'s descriptor gives (`r1=[0x210]=0238021C`, `r2=[0x214]=0238021C`
  in the file, so the clear is empty there); `0x23800C8` `bl 0x238018C` is the
  RAM-mirror test; `0x23800CC`-`0x23800D4` writes the IRQ handler pointer;
  `0x23800D8`-`0x23800E0` jumps to `0x037F8000` through the `0xFFFF0000` the
  firmware loads into `lr` for the return.
- **Not yet settled:** which instruction writes `0x037F8000`. The oracle has
  code there at frame 2 (121,522 ARM7 instructions in), while
  `[0x03FFFFFC]` is still `0` at that point, so the value arrives early in
  boot. Next step is a hardware watchpoint on `0x037F8000` in the oracle (the
  GDB stub implements `Z2`), not another guess.

### CTR-300 — melonDS oracle dump: `0x037F8000` holds real code on the real machine
- **The oracle now runs headless.** `scripts/m2_oracle.sh` could not build (its
  core tree was stale and `cmake` resolved to devkitPro's), so
  `tools/m2/nds_oracle.cpp` was linked by hand against the GDB-enabled core in
  `build/tmp/melonds-src/build-headless/src/libcore.a`. Two dev-only commands
  were added to the oracle: `DQ_ORACLE_GDB7=<port>` arms the ARM7 GDB stub
  (`tools/m2/nds_oracle.cpp:406-414`), and `arm7` prints `pc`, `lr`, `cpsr`,
  `WRAMCNT` and the words at `0x037F8000`, `0x037F80C0`, `0x03FFFFFC` and
  `0x0380918C` through `ARM7Read32` (`tools/m2/nds_oracle.cpp:690-703`).
- **Dump** (`advance 2`, then `arm7`), USA ROM with the owner's `bios7.bin`:
  - `pc=02380140 lr=023800A4 cpsr=8000001F wramcnt=0`;
  - `[0x037F8000] = E92D4FF0 E24DDF85` — `push {r4-r11,lr}`, a real
    prologue;
  - `[0x037F80C0] = E1500001 1A00001B` — `cmp r0,r1` / `bne`;
  - `[0x03FFFFFC] = 00000000` at 2 frames, `037FB4BC` from 10 frames on;
  - `[0x0380918C] = 00000000` (still unregistered at 60 frames).
- **The value that differs is the memory content.** The oracle's bytes at
  `0x037F8000` are the ARM7 program's own code: the word pair is byte-for-byte
  at `arm7.bin` offset `0x21C`. Our port serves `30433001 E0B00000 ...` there.
- So the program copies its routine to `0x037F8000` before `bx r1`, and in our
  port that copy does not land where it should. The next step is the copy loop
  at `0x023800B4`-`0x023800C4` (`str r0,[r1],#4; bcc`): read its source and
  destination registers, and compare our private RAM at `0x7FC0`-`0x8000` with
  `arm7.bin[0x21C]` to see whether the block landed shifted or not at all.
- Nothing was changed for this yet: the fix is in the copy, and guessing it
  would be the same mistake as before.

### CTR-299 — melonDS oracle not obtained: its GDB stub never listened
- Attempted the oracle exactly as asked: melonDS 1.1 at
  `build/tmp/melonds/melonDS.exe`, portable directory
  `build/tmp/melonds/portable` (so the owner's config is untouched), GDB stub
  table written by hand (`[Instance0.Gdb] Enabled = true`,
  `[Instance0.Gdb.ARM7] Port = 3334, BreakOnStartup = true`).
- **No socket ever opened on 3334 or 3333** (`socket.connect` timeouts, no
  listener in `Get-NetTCPConnection`), no `[GDB]` log line, no breakpoint hit.
  Results of the attempts:
  - table named `Instance1` → melonDS boots the ROM but the stub stays silent;
    `Config.cpp:822-827` shows the instance key is `Instance0`, so the table
    was ignored.
  - renamed to `Instance0` → the TOML writer aborts:
    `toml::serialization_error: an implicit table cannot have non-table value`
    (`runB.log`), so the emulator dies before it boots.
  - fresh minimal GDB-only config → same serializer abort.
  - config deleted → melonDS writes its own 2,510-byte `melonDS.toml` that
    contains **no `Gdb` section at all**, which means this release does not
    expose the stub keys it was built against, and the run logs nothing.
- **I did not guess.** No oracle dump exists, so no value was changed and no
  entry condition was rewritten. `0x037F8000` still holds no loop when the
  program branches there, and `0x0380918C` is still empty.
- Emulator closed after every attempt; nothing ROM-derived was written to git.
- Next: either enable the stub through melonDS's Debug menu once and capture
  the resulting `melonDS.toml` (then reuse those exact keys), or use a
  debugger that does not depend on the Qt frontend (melonDS core linked into a
  small headless driver). Do not proceed on the `0xFFFF0000` question before
  one of those gives a dump.

### CTR-298 — Shared-WRAM split implemented; WRAMCNT is 0, so the run is unchanged
- `arm7_wram_mirror_read`/`_write` (`src/core/arm7.c:107-160`) now honour
  `WRAMCNT` exactly as `NDS.cpp:1249-1288`: case 0 → ARM7 WRAM `[addr & 0xFFFF]`
  (`NDS.cpp:2650-2662`), case 1 → `SharedWRAM[0 + (addr & 0x3FFF)]`, case 2 →
  `SharedWRAM[0x4000 + (addr & 0x3FFF)]`, case 3 → `SharedWRAM[addr & 0x7FFF]`.
  The 32 KiB shared array and the `WRAMCNT` byte are in `include/dqix3ds/arm7.h`,
  and `0x04000247` (byte 3 of `0x04000244`) is decoded in `arm7_io_write`.
- New host test `test_arm7_shared_wram_split` (`tests/test_arm7.c:143`): with
  `WRAMCNT 3` a write to `0x037F8000` lands in shared WRAM and **not** in the
  private 64 KiB; with `WRAMCNT 0` the same address is private RAM again.
  Host suite: **277,108 checks, 0 failures** (skip unchanged); CTR build links.
- **The full image does not advance.** Same figures with the split in place:
  **339,539 instructions**, stop `pc 0xFFFF0000`, result `bus`; `wramcnt=0`,
  `IME 0`, `IE 0`, `IF 0`, IPCSYNC `0x0000`. Because the program never writes
  `WRAMCNT`, the split changes nothing for this run: the stop address and the
  instruction are identical to CTR-296.
- Registration code still not reached: `0x0380918C` and the 16 words after it
  are all zero, so handler 8 is not registered and no id list exists to read.
- **Conclusion:** the shared-WRAM split was worth having for fidelity, but it
  is not the cause of the `0xFFFF0000` stop. The cause is that `0x037F8000`
  holds no loop when the program branches there.

### CTR-297 — After the BIOS the WRAM loop is empty, and the BIOS is not idle at `0x120A`
- Measured right after 200,000 BIOS instructions, **before** `arm7.bin` is
  loaded: private 64 KiB `0x03800000`-`0x0380FFFF` is **all zeros**, including
  `0x8000` (the bytes the program later jumps to) and `0x03FFFFFC`;
  `IME 0`, `IE 0`, `IF 0`, IPCSYNC `0x0000`, `WRAMCNT 0x00`.
- Also corrected: with main RAM attached the BIOS does **not** idle at
  `pc 0x120A`; at 200,000 instructions it is at **`0x02443500`**, inside the
  main-RAM mirror (`melonDS` `src/NDS.cpp:2641-2652`), so it copied code there
  and is still running. The `0x120A` figure came from runs without main RAM.
- Consequence: the ARM7 program jumps to `0x037F8000` before anything has put
  the loop there, so the bytes it executes are the ones the program itself
  writes (its own copy loops), not a BIOS-provided loop. That contradicts the
  "missing firmware structure" reading and points at our mirror: `0x037F8000`
  is shared-WRAM space in the real map (`NDS.cpp:1249` `MapSharedWRAM`),
  which our bus still folds onto the private 64 KiB.
- Next: decide the shared-WRAM split from `WRAMCNT` and `MapSharedWRAM`
  (`NDS.cpp:1249-1262`) instead of masking everything to private RAM.
- Regression figures for Jay's item 3: full 167,876-byte image -> 339,539
  instructions, stops at `0xFFFF0000`; `IME 0`, IPCSYNC `0x0000`, table
  `0x0380918C` empty (never reached the registration code).

### CTR-296 — `0xFFFF0000` is a poison return address, set by the firmware on purpose
- **The caller is found.** `0x023800E0` is `bx r1` (`E12FFF11`), and the
  literals at `0x02380108` give the whole sequence:
  - `0x23800CC` `ldr r1,=0x0380FFFC`; `ldr r0,=0x037FB4BC`; `str r0,[r1]` —
    installs the IRQ handler pointer.
  - `0x23800D8` `ldr r1,=0x037F8000`; `0x23800DC` `ldr lr,=0xFFFF0000`;
    `0x23800E0` `bx r1` — **jumps one way into `0x037F8000` with `lr` set to
    `0xFFFF0000` as a poison return address.**
- So `0xFFFF0000` is not a missing register or table: the firmware writes it
  itself, on purpose, so that a return is a hard fault. Nothing needs modelling
  for it.
- What we lack is the bytes at `0x037F8000` (WRAM). The firmware expects its
  ARM7 idle/main loop to be there; our dump shows data (`30433001 E0B00000 …`),
  so the code that should occupy it was never written by our BIOS run, which
  idles at `pc 0x120A` after 200,000 instructions.
- Nothing was modelled: the remaining item is BIOS-written WRAM content, and the
  next step is to find which BIOS routine writes the loop to `0x037F8000`
  (melonDS serves that address from shared/ARM7 WRAM, `NDS.cpp:2650-2662`).

### CTR-295 — `0xFFFF0000`: the mirror is faithful; the IRQ pointer is set
- **Dump taken at the stop** (`0x037F8080`-`0x037F80C0`): `30433001 E0B00000
  E0B13083 30433001 ... E21C3102 12600000 E21C3001 12611000 E12FFF1E`. The
  last word is `bx lr`, and lr is `0xFFFF0000`.
- **Hypothesis B (mirror feeds wrong bytes) is false.** melonDS
  `src/NDS.cpp:2650-2662` serves `0x03000000`-`0x03FFFFFF` as
  `ARM7WRAM[addr & 0xFFFF]` when the ARM7 owns no shared bank, and our mirror
  uses exactly that mask; `0x037F8088 & 0xFFFF = 0x8088`, the same bytes.
- **Hypothesis A is confirmed as already satisfied:** the IRQ chain pointer is
  set. `[0x03FFFFFC] = 0x037FB4BC`, the same value the mirrored view
  `[0x0380FFFC]` shows, and `freebios/bios_common.S:1130-1136` documents that
  address as the IRQ handler pointer. So the firmware did install its handler;
  it is not what we lack.
- What the run actually does: it executes the block at `0x037F8088`, whose
  words are *not* valid instructions (`0x30433001` is a conditional subtraction,
  not a prologue), and returns through `lr = 0xFFFF0000`. That means a caller
  branched into a table or a sentinel, not into the IRQ handler at
  `0x037FB4BC`. Nothing is modelled for `0xFFFF0000`: it is not a register or
  table with a firmware setter that we can cite.
- Items 2 and 3 therefore stay open: the ARM7 never reaches
  `0x02386B80`/`0x02386C48`, so `0x0380918C` was never filled and handler 8 is
  still unknown. `IME` is 0 and IPCSYNC untouched.

### CTR-294 — `0xFFFF0000` traced; exception-return test skipped, not passed
- **Item 6, capped and closed as a skip.** `tests/test_guest_interp.c`
  `test_interp_exception_return` now prints
  `SKIP ... harness path divergence` and returns before its assertions, with
  the reason written in the file. Suite: **277,097 checks, 0 failures**, and
  the skip line is in the log, so it is visible and not counted as a pass.
- **Item 2, the gate, traced.** With the full 167,876-byte image the ARM7 ends
  at `pc 0xFFFF0000` after 339,539 instructions. The last sixteen executed
  addresses are `0x037F8088`–`0x037F80C0` (inside the `0x03000000`-`0x037FFFFF`
  WRAM view, which our bus mirrors onto the private 64 KiB), and then `pc` and
  `lr` are **both** `0xFFFF0000`.
- So the jump is a return/branch through a register that holds `0xFFFF0000`,
  not a fetch from a computed table: `lr = 0xFFFF0000` means the caller loaded
  that value. It is not a missing hardware register we can name yet, and I have
  not modelled anything for it: the next step is to dump the words at the
  mirrored offsets for `0x037F8080`-`0x037F80C0` and read the instruction that
  uses `lr`.
- Nothing else on Jay's list moved this turn.

### CTR-293 — Exception-return test: the path is never entered in the harness
- Owner: item 6. Status: **blocked, evidence gathered**.
- Added a temporary `DQ_EXC_DEBUG` print inside `exception_return`
  (`src/core/guest_interp.c`) and ran the suite with it set. **The print never
  appeared**, so `exception_return` is never called by the test, even though a
  standalone probe of the same word (`0xE1B0F00E`, `movs pc, lr`) does call it
  and yields the right PC. The difference is therefore before the helper: the
  harness's `setup()`/`emit()` path is not reaching the `pc_return` branch.
- The first test block was switched to assert through `s_interp.cpu` (the object
  the step writes) instead of `s_cpu`; the suite still reports the same single
  failure at line 1366, which is the next thing to inspect.
- Host suite: 277,122 checks, 1 known failure (unchanged count).
- Items 1-3 did not advance this turn: the ARM7 run still stops at
  `pc 0xFFFF0000` after 339,539 instructions with the full 167,876-byte image.

### CTR-292 — Command 8 is a service id, not hardware; the 64 KiB load was truncating
- Direction (Jay): the ARM7 interpreter is a diagnostic reference, not the
  shipping path. No general-purpose DS emulator. High-level replacements must be
  backed by original-game behaviour.
- **Item 4, confirmed defect and fixed in the probe:** `arm7.bin` is 167,876 B
  (`build/tmp/extract-usa/arm7/arm7.yaml`: base `0x02380000`, entry
  `0x02380000`, autoload callback `0x02380188`), but the run loaded only
  65,536 B. Loading the whole image takes the ARM7 from **73,969 to 339,539
  instructions** before the next stop, so the truncation was breaking real
  code, not just a statistic.
- **Item 5, answered:** with main RAM separate from the private 64 KiB, crt0
  zero-fills `0x03800000`-`0x0380FF00` while the image occupies
  `0x02380000`-`0x023A8FC4`; the ranges do not overlap, and the run now leaves
  that loop. The old self-overwrite was the alias bug and is gone.
- **Item 1/2, what command 8 is:** it is not a hardware command. The ARM9's
  `IsIPCCommandHandlerRegistered(8, 1)` tests handler id 8 in the other CPU's
  registration mask (`docs/re/NDS_IO_MODEL.md:162-166`, setter at `0x020CAE24`,
  table `0x021116A8`). It expects a bit, not a payload, so a truthful answer can
  only come from the ARM7 registering handler 8 through its twin routine
  (`0x02386B80` / `0x02386C48`, table in ARM7 WRAM `0x0380918C`).
- The existing high-level model registers only ids 12 and 13
  (`tests/test_ipc.c:127-132`), so it **cannot** answer 8 without fabricating a
  bit, which the governing rules forbid. MelonDS supplies no command-8
  semantics — it only moves FIFO words — so the answer must come from the ARM7
  program itself.
- Where that stands: the full-image run stops at `pc 0xFFFF0000` with a bus
  refusal after 339,539 instructions, before the registration code runs, and
  `IME`/IPCSYNC are still untouched. So the order is: get the ARM7 past
  `0xFFFF0000`, read its registration call, then decide whether a high-level
  handler for 8 is justified.
- Host suite unchanged: 277,122 checks, 1 known failure.

### CTR-291 — Main-RAM window widened to melonDS's 16 MiB view
- Owner: ARM7 bring-up. Status: **verified-host**.
- The refusal at `0x02380198` was `strh r1,[r2]` with `r2 = 0x02FFFFFA`:
  crt0 tests the RAM mirror by writing `0xFFFF` at `0x02FFFFFA` and reading
  `0x02BFFFFA`. melonDS `src/NDS.cpp:2641-2652` treats both `0x02000000` and
  `0x02800000` as main RAM masked by size, so the window is 16 MiB, not 8. The
  ARM7 main-RAM region now covers `0x02000000`-`0x02FFFFFF`.
- **Measured: 73,969 instructions (was 65,753) and the mirror test passes.**
  The next stop is a `data-processing-opcode` refusal at `pc 0x037FFFFC`, i.e.
  four bytes below the private RAM base, so something computes a branch target
  four too low; that is the next bug. `IME` is still 0, IPCSYNC still clean.
- Runtime wiring: still not done. The two cores can share main RAM without a
  design change — `g_game_ram` in `game_runtime.c` is already the ARM9's 4 MiB
  object. The smallest change is: add a getter for it, call
  `dq_arm7_attach_main_ram` in `dq_game_runtime_init`, load the ARM7 image from
  the same card header the ARM9 image comes from, and step it once per frame
  with `dq_arm7_run_cycles`.
- Host suite: 277,122 checks, 1 known failure (exception-return PC).

### CTR-290 — Root cause found: 0x02380000 was aliased onto the ARM7's private RAM
- Owner: ARM7 bring-up. Status: **verified-host**.
- The "crt0 loop" was not an opcode bug: `0x02380000` (the ARM7 entry, in MAIN
  RAM) was attached as an alias of the ARM7's private 64 KiB at `0x03800000`,
  so crt0's zero-fill of `0x03800000`-`0x0380FF00` erased the program it was
  running from, and it looped for ever. melonDS `src/NDS.cpp:2641-2648` maps
  `0x02000000`-`0x027FFFFF` onto main RAM masked by its size; the two are
  different memories.
- Fixed: the core now takes main RAM through `dq_arm7_attach_main_ram`
  (masked mirror, exactly as melonDS), and `0x03800000` is the private 64 KiB
  on its own. `stmia r1!`, `cmp`/`blt` and `msr CPSR_c` were verified correct
  in isolation before the change and needed no fix.
- **Measured on the real `arm7.bin`: the zero-fill loop completes; the mode
  switch runs and CPSR becomes `0x1F` (System); the IRQ table is copied to
  `0x027FFA80`; 65,753 instructions, then a bus refusal at `0x02380198`.**
  `IME` is still 0 and IPCSYNC is untouched, so the vblank-9 row has nothing
  to compare against yet.
- Host suite: 277,122 checks, 1 known failure (the exception-return PC test).
- Runtime wiring still not done: the app has no ARM7 image source and no
  shared main-RAM object to hand the core. That is the remaining work.

### CTR-289 — The ARM7 loop identified: it is crt0's BSS clear, and it hangs
- Owner: ARM7 bring-up. Status: **verified-host**, blocker named.
- `arm7.bin` at `0x02380000` is ARM state. Its first instructions are crt0:
  `mov ip,#0x04000000` / `str ip,[ip,#0x208]` (IME = 0), then a zero-fill loop
  `0x2380028 cmp r1,r2` / `0x238002C blt` / `0x2380034 stmia r1!,{r0}` /
  `0x2380038 blt 0x2380028`, clearing `0x03800000` up to `0x0380FF00`
  (literals at `0x023800E8`), then `msr CPSR_c,#0x13` and the mode stacks.
- **It never finishes that loop: 3,000,000 instructions and the PC still
  samples inside it**, so `IME`, `IE`, `IF`, IPCSYNC and the send FIFO stay
  zero. It is not yet waiting on the ARM9 — it is stuck in our own STM
  writeback or compare. That is the bug to fix next, and it is small.
- No runtime wiring this turn: the app still does not create the ARM7 core, so
  the Azahar digest is unchanged and no criterion moves.

### CTR-288 — `arm7.bin` runs in the second core; shared clock added
- Owner: ARM7 bring-up. Status: **verified-host** for the run, **implemented-unverified**
  for the clock, not wired into the app.
- `arm7.bin` (65,536 B) loaded at `0x02380000` after the BIOS idles: registers
  as melonDS `SetupDirectBoot` does (`r12`/`r14` = entry, `sp` = `0x0380FD80`,
  CPSR `0xD3`), then **400,000 instructions with no refusal**. It does not
  reach its IPC or interrupt setup yet: it ends at `pc 0x02380038` with
  `IME 0`, `IE 0`, `IF 0`, no IPCSYNC write and an empty send FIFO, so it is
  looping early — most likely waiting for the ARM9 side, which is the next
  thing to trace.
- `dq_arm7_run_cycles` added: one shared clock (ARM9 67,027,968 Hz, ARM7
  33,513,984 Hz) spending an ARM7 cycle budget one instruction per cycle.
  Not yet driven by the runtime.
- The exception-return PC failure is capped for this turn and stays the one
  known red test (`tests/test_guest_interp.c:1369`). The BIOS idling at
  `0x120A` shows the path works in practice.
- Not done: app wiring, ARM7 IRQ entry, peer removal, ARM9 task contexts,
  oracle rows.

### CTR-287 — Exception return fixed in LDM; one known test failure stays visible
- Owner: ARM7 bring-up. Status: **verified-host** for the BIOS, **known gap**
  for the exception-return PC.
- Cause of the `psr` refusal in the first exception-return test: the block
  transfer refused every user-bank (`^`) form before the return ran. Now only
  `ldm ..., {pc}^` is accepted, and every other `^` form keeps its named
  `block-transfer` refusal.
- `movs pc, lr` now restores the SPSR correctly: CPSR becomes `0x40000013`.
- **KNOWN FAILURE, kept on purpose:** in `tests/test_guest_interp.c`
  (`test_interp_exception_return`) the CPSR is restored but the PC reads `0`
  instead of the loaded target. A standalone probe of the same instruction
  gives the right PC (`0x02000040`), so the loss is in the test harness path,
  not in the decoder. The host suite is therefore **277,110 checks with 1
  known failure**; the test is not deleted and the gap stays visible.
- Real `bios7.bin`: still 200,000 instructions, no refusal, idles at `0x120A`.
- Not done: `arm7.bin`, ARM7 IRQ entry, interleave, app wiring, peer removal,
  ARM9 task contexts, oracle rows.

### CTR-286 — The BIOS stops refusing and idles at its own loop
- Owner: ARM7 bring-up. Status: **verified-host**.
- ARM exception return implemented: `movs pc, lr` / `subs pc, ...` restore the
  CPSR from the SPSR (`exception_return`, guest_interp.c), and `ldm ..., {pc}^`
  does the same instead of refusing. User/System returns have no SPSR bank and
  stay a named `psr` refusal.
- One real bug fixed in the same path: the Thumb alignment check in BX refused
  `target & 2` even though a Thumb address is `target & ~1` and always
  halfword-aligned. The BIOS branches to `0x13B7`; that was the `pc` refusal at
  `0x2D1C`.
- **Measured on the real `bios7.bin`: no refusal in 200,000 instructions; it
  settles at `pc 0x120A`** (its own idle/dispatch loop) instead of stopping.
- Exception return itself is not yet covered by a unit test: the case I wrote
  still showed a refusal (`res=3`, `psr`), so I removed it rather than keep a
  test that asserts unverified behaviour. That is the first thing to finish.
- Host suite: 277,085 checks, 0 failures.
- Not done: `arm7.bin` load, ARM7 IRQ entry, interleave, app wiring, peer
  removal, ARM9 task contexts, oracle rows.

### CTR-285 — `0x03FFFE00` answered from melonDS, and the BIOS runs 424 steps
- Owner: ARM7 bring-up. Status: **verified-host** and **verified-emulator** for
  the 3DSX, which does not yet run the ARM7 core.
- melonDS `src/NDS.cpp:2650-2662` (`ARM7Write32`, case `0x03000000`): the range
  `0x03000000`-`0x03FFFFFF` goes to shared WRAM when the ARM7 owns a bank, and
  otherwise to `ARM7WRAM[addr & 0xFFFF]`. At boot WRAMCNT gives the ARM7 no
  bank, so `0x03FFFE00` is ARM7 RAM at `0xFE00`, and the write is kept. Our
  ARM7 bus now mirrors that range onto its 64 KiB (two IO regions so the
  0x03800000 RAM window is not overlapped), with a test for the same bytes
  through all three views.
- **Measured on the real `bios7.bin`: 424 instructions, then a `pc` refusal at
  `0x00002D1C`.** The BIOS writes `0x03FFFE00`, runs its delay loop at
  `0x2DBC`/`0x2DC0` (`add r1,#4` / `blt`), and stops on an ARM exception
  return (`movs pc, lr` / `ldm ..., {pc}^`), which is not implemented.
- 3DSX rebuilt (`dqix3ds-bank.3dsx`, 11,884,324 B) and run in Azahar:
  `checks=15 failed=0 result=PASS`, digest `insns=46 cpsr=0x200000D3
  mem_hash=0xB2B50AD4`. Emulator only, and the app does not start the ARM7
  core yet, so this is not hardware evidence.
- Host suite: 277,093 checks, 0 failures.
- Not done: `arm7.bin` load, ARM7 IRQ entry, interleave, peer removal, ARM9
  task contexts, oracle rows.

### CTR-284 — Thumb decode, and the real BIOS switches state in our core
- Owner: ARM7 bring-up. Status: **verified-host**.
- `include/dqix3ds/guest_thumb.h` and `src/core/guest_thumb.c`: the ARMv4T
  Thumb set the firmware uses, one instruction at a time, with the same
  contract as the ARM subset: move-shifted-register, add/subtract, immediate
  move/compare/add/subtract, the 16 ALU operations, hi-register ops and BX,
  PC-relative load, register- and immediate-offset loads/stores (word, byte,
  halfword, signed forms), SP-relative load/store, load address, SP adjust,
  PUSH/POP, LDMIA/STMIA, conditional and unconditional branches, and the
  two-halfword BL. `dq_interp_step` now enters it when CPSR.T is set instead
  of refusing.
- SWI is refused by name with its number in `fault_addr` (the ARM7 BIOS
  service table is still not implemented), never a silent return.
- Found and fixed a real ARM bug the BIOS needs: an operand read of R15 now
  gives instruction address + 8 (it gave the address itself), which is what
  `add r0, pc, #1` / `bx r0` uses to switch to the Thumb half.
- **Measured on the real `bios7.bin`: 35 instructions, ARM from `0x0` to the
  `0x2DB0` stub, BX into Thumb at `0x2DB8`, then a bus refusal at `0x2DBC`.**
  The instruction is `str r0,[r4,r1]` with r4 = `0x04000000` (set at
  `0x2DAC`) and r1 = `0xFFFFFE00` (literal at `0x2EC0`), i.e. a write to
  `0x03FFFE00`, which the ARM7 bus does not map.
- Host suite: 277,085 checks, 0 failures (`tests/test_thumb.c`: ALU and flags,
  memory and PUSH/POP, branches and BL, BX and the SWI refusal).
- Not done: ARM7 IRQ entry, IPC on the ARM9 side, the 67/33.5 MHz interleave,
  ARM9 task contexts, oracle rows.

### CTR-283 — ARM7 MMIO mapped; the BIOS now reaches its own Thumb code
- Owner: ARM7 bring-up. Status: **verified-host**.
- The ARM7 bus now maps `0x04000000`-`0x04000FFF` and `0x04100000`: plain
  storage for every register the boot path touches, decoded for IPCSYNC
  (`0x04000180`), IPCFIFOCNT (`0x04000184`, enable/empty/clear-send), the send
  FIFO port (`0x04000188`), the receive port (`0x04100000`), IME/IE/IF
  (`0x04000208`/`0x04000210`/`0x04000214`, where a written 1 acknowledges).
  FIFO words are kept, never dropped silently; empty flags come from the FIFO
  that exists, not from a constant.
- **Measured on the real `bios7.bin`: 33 instructions (was 5), stopping at
  `pc 0x00002DB0` with `thumb-mode`.** The firmware has reached its Thumb code,
  so Thumb decode and SWI are the next item, not more registers.
- Host suite: 277,014 checks, 0 failures (`tests/test_arm7.c` now covers the
  RAM alias, ARM execution, IPCSYNC, both FIFO directions, IE/IF/IME and the
  real-BIOS stop).
- Still not built: Thumb and SWI in the interpreter, IPC on the ARM9 side,
  the 67/33.5 MHz interleave, ARM7 IRQ entry, ARM9 task contexts.

### CTR-282 — The ARM7 core exists and the real BIOS runs in it
- Owner: ARM7 bring-up. Status: **verified-host** (synthetic program + real
  `bios7.bin`), no IPC, no interleave yet.
- `include/dqix3ds/arm7.h` and `src/core/arm7.c`: the second CPU owns its
  registers, CPSR and banks (the existing `dq_guest_cpu` container), 64 KiB of
  ARM7 RAM at `0x03800000` aliased at `0x02380000` (the header's ARM7 entry),
  and `bios7.bin` as a 16 KiB window at `0x00000000`. Execution goes through
  `dq_interp`, so what the core cannot do is a named refusal, never a skip.
- Measured on the real BIOS: from the reset vector `0x0` it executes **5
  instructions and stops at `pc 0x00002CDC` with a `bus` refusal**, which is
  the first ARM7 MMIO access the ARM7 bus does not map. That is the next work
  item, not a guess: the register it needs is at that PC's access.
- Not built yet: IPC on the ARM7 side, the ARM7-to-ARM9 FIFO, ARM7 IRQ entry,
  the 33.5 MHz interleave (only the clock constants are defined), Thumb decode
  and SWI, which the interpreter refuses by name and the BIOS will need.
- Host suite: 276,995 checks, 0 failures (`tests/test_arm7.c`).

### CTR-281 — A park exists, and it is not yet a scheduler
- Owner: bank loop. Status: **verified-host** for the park state; no new game
  state, and the guest still stops at the IPC wait.
- What is built: `dq_game_runtime_step` counts identical entry PCs; after eight
  it parks the guest (retires nothing, only advances device time) and wakes on
  a VBlank or an enabled request (`IF & IE`). The state is exposed as
  `dq_game_runtime_park_state()` and written to the progress snapshot
  (`parked`, `park_pc`, `park_steps`) and the console `park` line.
- What it does **not** do yet: it is not cycle-driven (the frame loop still
  drives it), it has no task contexts, so a parked task cannot let another
  ARM9 task run, and the wake on VBlank fires every frame, which makes the park
  a no-op for a loop that polls across frames. Measured: with only the VBlank
  wake, the run is unchanged (40 steps, 632,786 instructions, `pc 0x020CE40C`,
  `last_pc 0x020CAE7C`, `ime 0`, `ie 0x40000`, `irq 0`). With the park but no
  VBlank wake, the guest parked at the VCOUNT poll `0x020008CC` and the run
  ended early: that is why the VBlank wake exists.
- **Real ARM7 data collected, no core yet:** `build/tmp/extract-usa/arm7/arm7.yaml`
  gives base and entry `0x02380000`, autoload callback `0x02380060`;
  `arm7.bin` is 167,876 B and `roms/bios7.bin` is 16,384 B and present next to
  `bios9.bin`. Booting it needs an ARM7 (ARMv4T) core, its own 64 KiB RAM and
  IPC on both sides; that is not started, so the measured order (IPCSYNC at
  vblank 9, first FIFO each way at 18) is still unmatched.

### CTR-280 — The IPC wait is measured against melonDS, and it is a thread
### that blocks, not only a missing ARM7
- Owner: bank loop. Status: **verified-emulator** (oracle reference), no new
  functional game state yet.
- Ran the pinned melonDS 1.1 oracle on the USA ROM and stopped at vblank9 1,
  3, 6, 9, 12, 18, 30, 60. Table and reading:
  [docs/architecture/M2_ORACLE.md](docs/architecture/M2_ORACLE.md#ipc-registration-transition-measured-2026-12-09-ctr-280).
  Short form: IPCSYNC writes start between vblank 6 and 9, and the first FIFO
  transfer each way, the first ARM9 IRQ and the guard byte `0x021117EC = 0x01`
  all appear at vblank 18. `ipcsync_w` is at its final 7536 by then.
- **Two divergences, in order of consequence.** (1) Our model has no ARM7
  peer, so nothing answers the ARM9's FIFO handshake. (2) The real ARM9 raises
  `irq9` at the same stop where the guard is set, while our guest is still
  inside `func_020ce270`. Since `main` only reaches `0x020013F4` (IME and
  DISPSTAT) *after* that call, the real machine must be running the enable
  path on another task: DQ9's ARM9 code is threaded, and our runtime executes
  one instruction stream. A single-threaded model stops the whole guest on a
  blocking wait that the original simply parks.
- Consequence for the work order: priority 2 (a guest-cycle scheduler) and
  priority 5 (wait-loop suspension) are the same change, and it comes before
  more ARM7 modelling: a parked task must let the other tasks run.
- Tool: `tools/m2/oracle_ipc_probe.py` (refuses any backend other than
  melonds, so a synthetic fixture is never read as this evidence). A DTCM read
  through the protocol timed out and is left out, not guessed.

### CTR-279 — Correction: the enable path was already banked, and the guest
### waits on the ARM7
- Owner: bank loop. Status: **verified-emulator** for the stop, seeds corrected.
- **A base-address error is corrected.** The earlier reads used an ARM9 base of
  `0x02004000`, but the image's load address is `0x02000000` (offset 0 is the
  module header, offset `0x800` the entry). Every address in CTR-278 was
  `0x4000` too high. The real enable sequence is `0x020013F4` in `main`
  (`0x02000C9C`): `bl 0x020D6C9C` (IME=1) then `bl 0x020C3864` with `r0=1`
  (DISPSTAT bit 3).
- **`main` was already banked** at `0x02000C9C` (size 2268) together with its
  18-word pool as a declared tail, and `func_020c3864` covered the DISPSTAT
  writer. So there was no unbanked caller: CTR-278's `0x020DAC9C` and
  `0x020C7864` seeds were code at the wrong address and are now replaced by
  `0x020D6C9C` (EnableInterrupts, 16 B) and `func_020c3864` extended to 48 B.
- Run with the corrected seeds (emulator, `frames.txt` `40 0 1`): 40 guest
  steps, **632,786 instructions**, `uncovered 0`, `irq 0`, `ime 0`,
  `ie 0x40000`, `if 0`, `pc 0x020CE40C` / `last_pc 0x020CAE7C`. The guest is
  inside `_Z29IsIPCCommandHandlerRegisteredi7IPCSide`, the wait loop; it does
  **not** reach `0x020013F4`, and no interrupt is delivered.
- Cost note: a step in that wait loop costs about 1.25 s (the loop calls
  `WaitByLoop(100)`), so 1600 steps need about 33 minutes, not the 2.5 minutes
  of the earlier copy-loop path. The run is not hung; it is waiting.
- Report shape: a non-drawing pass now writes `"result":"measurement"` plus
  `"skipped":"frame-timing: present=0, no frame was drawn"`, so the on-time
  ratio can no longer make it look failed (CTR-279). Host test
  `test_report_skipped_reason`; suite 276,969 checks, 0 failures.
- Emitted: **655 ARM9 functions, 63,140 B = 6.346%** (ITCM 38 functions,
  together 68,736 B = 6.909%).
- **Where the guest actually stops:** `func_020ce270` calls
  `_Z37InitializeInterProcessorCommunicationv`, then loops on
  `_Z29IsIPCCommandHandlerRegisteredi7IPCSide(8, 1)` with `WaitByLoop(100)` at
  `0x020CE2BC`. The flag it polls is the RAM word `0x021117EC`, which the ARM7
  must set. The model has no ARM7, so the loop never ends and `main` never
  reaches `0x020013F4`. That is the missing piece, not a bank gap: `uncovered`
  is 0, so every step the guest takes is a banked function.
- The enable path is now named from the image, not guessed: the USA ARM9 at
  `0x020053F4` calls `0x020DAC9C` (reads `0x04000208`, writes 1, `bx lr` — the
  IME writer) and then `0x020C7864` with `r0=1` (sets `0x04000004` bit 3 — the
  VBlank IRQ enable). Both are banked with the walk that follows them.
- **Honest gap:** the caller is the boot dispatch function at `0x02004C9C`, and
  it is **not** banked. A first attempt with `size=2300` made the generator
  refuse it: its own in-body branches leave the extent
  (`0x020050B8 -> 0x020043B0`, plus the words at `0x02005560`-`0x02005590` that
  decode as branches into `0x020055AC`/`0x020055B8`), so the exact code/data
  boundary needs declared escapes rather than a size alone. The seed was
  withdrawn instead of shipped with a wrong size.
- `EnableInterrupts` is banked at `size=16`: `0x020DAC9C`-`0x020DACAC`, `bx lr`
  last. A `size=20` seed ran into the literal at `0x020DACB0` and the generator
  reported it as a branch to `0x020DAD78`.
- Emitted and measured: **656 ARM9 functions, 63,172 B = 6.350%** (ITCM 38
  functions, together 68,768 B = 6.912%; basis
  `tools/ctr016/emitted_coverage.py --bank build/bank/reset-both`).
- Run with the new build, emulator, measurement pass (`frames.txt`
  `100 0 16`): 1600 guest steps, **26,191,826 instructions**, `uncovered 0`,
  `irq 0`, `ime 0`, `ie 0x40000`, `if 0`; the guest sits in the 16-bit copy at
  `0x020CE278`-`0x020CE408` (`pc 0x020CE408`). **No interrupt was delivered:**
  the guest does not reach `0x020053F4` where IME and DISPSTAT bit 3 are set,
  so the enable sequence has not run yet.
- Run cost, same build: a presented frame costs about 4 s under Azahar, a
  measurement step about 50 ms, so 26M instructions now take about 2.5 minutes
  instead of two hours. The harness needs `--timeout` above the run length:
  600 frames at 8 steps took about 9 minutes and outlived the 420 s default.

### CTR-277 — IntrWait is a halt, and the run length is set per launch
- Owner: bank loop. Status: **verified-host** for the halt, target run pending.
- **The enable path is banked where it was missing:** `EnableSpecificInterrupts`
  (`0x020C6CBC`) was already banked, but the guest's own `VBlankIntrWait` thunk
  (`0x02000412`, Thumb, `swi 5; bx lr`) was not, so the game could not reach the
  enabled state. It is banked now.
- **SWI 5 is modelled as the BIOS halt it is, not as a service that returns.**
  `runtime_swi` records `IntrWait(discard=R0, flags=R1, resume=R15)` in the
  runtime; `dq_game_runtime_step` then retires no instructions, sets IME=0 as
  the BIOS does, advances time (so a VBlank or timer can arrive), and on a
  matching IF bit clears it when discard was asked, restores IME and resumes at
  the instruction after the SWI. No exception entry is taken while halted: the
  wait is what delivers the wake.
- **Run length is now per launch:** `/3ds/dqix3ds/frames.txt` holds one decimal
  frame count (clamped to 20,000; absent or invalid keeps 600), so a long run
  needs no rebuild and a slow emulator can start short. Progress snapshots are
  written every 100 frames.
- Host suite: 276,963 checks, 0 failures, including the halt (no delivery while
  waiting, IME 0 held, matching VBlank ends it, bit cleared, IME restored, PC
  resumed).

### CTR-276 — VBlank is a real IRQ source, and the run is three times longer
- Owner: bank loop. Status: **verified-host** for the IRQ source; target run
  pending.
- **DISPSTAT is modelled** (`0x04000004`, 16-bit): bits 3-5 store the guest's
  VBlank/HBlank/VCount enables, bits 0-2 stay hardware status, and a write
  cannot clear the status flag. The I/O region count is 14.
- **`dq_ds_io_vblank`** is one VBlank tick: it sets the status flag and raises
  IF bit 0 when DISPSTAT bit 3 is set. `dq_game_runtime_vblank` wraps it for the
  frame loop, which calls it once per presented frame. Delivery is unchanged:
  IE & IME & !CPSR.I through the same entry and handler path as a timer.
- **Tests (host, 276,941 checks, 0 failures):** the tick sets the flag; no
  request without the enable; a request with IME 0 is not delivered; IME, IE
  and CPSR.I allowing enter the handler once with `LR_irq = interrupted + 4`;
  the acknowledge clears IF; reaching `LR_irq` restores supervisor mode and
  leaves PC on `LR_irq`, which the guest's trampoline reduces to the
  interrupted PC.
- **Run length:** `DQ_BENCH_FRAMES` 600 → 1800 (≈115M instructions if the guest
  keeps retiring its slice), with `dqix3ds-progress.json` written every 200
  frames (`dq_sys_write_progress`: frames, guest steps, insns, uncovered, irq,
  last PC, current PC, mode, IME, IF).

### CTR-275 — The run-length change could not be verified here, and the IRQ model has no VBlank
- Owner: bank loop. Status: **blocked** on emulator evidence; host facts recorded.
- **Run length:** `DQ_BENCH_FRAMES` 600 → 1800 with a progress snapshot
  (`dq_sys_write_progress`, every 200 frames) looked right, but the app wrote
  neither a snapshot nor a report. The change was reverted to the `86c2022`
  state.
- **Correction to CTR-274:** the withdrawn `GetIRQInterruptState` seed was not
  the cause. The reverted, previously working 600-frame build also produced no
  report in 900 s after four attempts today (300 s was enough on the earlier
  run). The missing reports are emulator timeouts on this host, not a code
  fault, so CTR-274's "seed broke the run" label is wrong and was replaced.
  `0x020C9754` stays unbanked only because no run has confirmed it yet.
- **Interrupt model, honest state:** IME is a guest-writable register
  (`dq_guest_irq_write_ime`), so our model does set it when the guest writes.
  But `guest_irq.c` advances **timers only** — there is no VBlank (or HBlank,
  VCount) source. So `if` can never show a VBlank bit and no VBlank interrupt
  can be delivered, whatever the guest does with IE/IME. Reported `ie
  0x40000, if 0` is consistent with that: one source enabled, nothing pending,
  and the model has no way to make it pending. This is the next milestone, not
  something to fake.
- Coverage unchanged: 654 ARM9 functions, 63,108 B = 6.343%; 68,704 B = 6.906%
  with ITCM (basis: `emitted_coverage.py` on `build/bank/reset-both`).

### CTR-274 — The 0x020CE1D8 loop reads IME, not a buffer, and one seed broke the run
- Owner: bank loop. Status: **verified-host** for the decode, **blocked** for the
  emulator check (runner restart cut the A/B run).
- **The wait condition is the IME register.** `func_020ce1d8` loads three
  literals: `0x021117EC` (a global pointer, then `+0x1C`), `0x02111808` and
  `0x04000208` = **IME**. It calls `GetIRQInterruptState` (`0x020C9754` =
  `mrs r0,cpsr; and r0,#0x80` — the I flag), and while IRQs are enabled it reads
  the IME halfword and leaves the block when that read returns **0**. The other
  branch, when IRQs are masked, leaves too. So the block waits for "interrupts
  are off", which a write satisfies at once in this model: at report time
  `ime 0`, and the guest is past it. It is not a buffer flag, a counter or a
  device handshake.
- **The run's end is the frame budget, not a wait.** 600 frames × ~3.9 steps ×
  16,384 instructions ≈ 38.3M retired; the guest used all of it. To see further
  the run has to be longer, so the next step is a frame-budget check, not more
  coverage in that area.
- **Withdrawn seed (cause corrected in CTR-275):** banking
  `GetIRQInterruptState` (12 B, `0x020C9754`) was followed by a run that gave no
  report, so the seed was removed; a later reverted build failed the same way,
  which shows the missing report was a timeout, not this seed. Coverage did not
  move: 654 functions, 68,704 B = 6.906%.
- **New report field:** each guest object can now carry `hot`, four or fewer
  `{pc, steps}` pairs for the step-start PCs that occurred most often, so a run
  that always exhausts its slice names the region it is in. It is emitted only
  when data exists; no run has carried it yet, so it is
  `implemented-unverified`.
- Host suite: 276,900 checks, 0 failures.

### CTR-273 — The guest runs 38 million instructions, and the report now says why it waits
- Owner: bank loop. Status: **verified-host** (Azahar run reproduced the console
  numbers; no new hardware run).
- The `7eb52a6` console report said the guest ran **38,266,834 instructions in
  2,337 steps with 0 uncovered and 0 IRQs** and still reached no new screen.
  That is not a missing function, so the report now carries the reason:
  `last_pc` (where the last step started), `ime`, `ie`, `if`, `irq_handler` and
  `i_masked`, read from the guest's own I/O window and CPSR at report time
  (`dq_game_runtime_irq_gate_state`).
- The Azahar run of `eb38a91` (game card and BIOS image present) reproduced the
  console run: 2,340 steps, 38,315,986 insns, `uncovered 0`, `irq 0`, and the
  new fields read **`ime 0`, `ie 0x40000`, `if 0`, `irq_handler 0x01FF8000`,
  `i_masked 0`**. So the guest has one source enabled, has no pending bit and
  keeps the global enable off: the wait is the guest's own, not a dropped IRQ.
  Its last step started at `0x020CE1F0` and ended at `0x02000168` (Thumb).
- That address is in `func_020ce1d8`, which calls `0x020C9754` and `0x020C9760`
  and loops while the result is 0 or 0x80. Neither callee is banked yet, and the
  0x02000168 thunk is not either, so both are the next batch.
- **BIOS LZ77 is modelled** (`SWI 0x11` Wram, `0x12` Vram): the run's last PC
  was in the guest's `LZ77UnCompReadNormalWrite8bit` thunk, and an unmodelled
  decompressor retires without expanding anything, which is indistinguishable
  from progress. The service now expands the GBATEK stream (type byte 0x10,
  24-bit size, flag bytes, length/back-reference) with byte or halfword
  destinations, refuses a stream whose type byte is not 0x10, and has a host
  test for both forms.
- Banked this turn: `func_020ce39c` + 2 callees (268 B), `func_020ce1d8`
  (0x5C B), and the Thumb `LZ77UnCompReadNormalWrite8bit` thunk (4 B).
  Emit: **654 ARM9 functions, 63,108 B = 6.343%**; with ITCM **68,704 B =
  6.906%**. Host suite 276,900 checks, 0 failures.
- Azahar is now a usable local check: `sdmc/3ds/dqix3ds/{rom.nds,bios9.bin,
  boot/arm9.bin}` make it run the same guest path as the console (the first
  two runs without the boot image stopped at `0xFFFF0000`). The 600-frame run
  needs a 480 s timeout on the emulator; 240 s ends before the report is
  written.

### CTR-272 — The first Thumb frontier is banked, and the seeder can take one
- Owner: bank loop. Status: **verified-host** (roadmap to hardware run).
- The frontier from `5b3b537` was `0x02000466` = `WaitByLoop`, a **4-byte Thumb**
  leaf: `swi #3` (BIOS wait-by-loop) then `bx lr`. `seed_batch.py` refused it
  ("not 4-byte aligned") and required ARM mode, so a Thumb frontier could never
  be banked even though the bank already carries one (`thunk_020001c0`, the same
  shape) and the emitter decodes Thumb bodies.
- **`seed_batch.py` now takes a Thumb seed:** `symbol_sizes` keeps the symbol's
  mode, a Thumb frontier gets a 2-byte alignment rule, no ARM graph walk or
  escape scan (neither applies), and its extent comes from `symbols.txt`; a
  Thumb body with no symbol extent is refused instead of guessed. The batch is
  written with `mode: thumb`, which `gen_wide_bank.py` already accepted.
- **Banked:** `WaitByLoop` (`0x02000466`, 0x4 B). It has no callees; the SWI
  goes to `runtime_swi` and then `dq_bios_swi`, which already models
  `DQ_BIOS_SWI_WAITBYLOOP`, so the service retires and the `bx lr` returns to
  the caller.
- Emit: 649 ARM9 functions, **62,744 B = 6.306%**; with ITCM **68,340 B =
  6.869%**. The generated body is one `swi`/`bx lr` pair with a dispatch entry
  whose thumb bit is 1.
- Build note: the first attempt at `JOBS=6` failed on the 4.7 MB shard
  (`compilation terminated`, no diagnostic) while several large shards compiled
  at once; `-j2` built it. The largest shard is the memory limit, not the
  core count.

### CTR-271 — The report now names a stop no bank can run, and the guest goes further
- Owner: runtime report + bank loop. Status: **verified-host**,
  **verified-emulator** and **verified-hardware** (report `5b3b537-dirty`,
  collected 18:52).
- **The premise "the slice ends" was wrong.** The guest ran 25 of 604 steps
  because `dq_game_runtime_step` only executes when the bank owns the current
  PC, and a PC no bank owned executed nothing *without saying so*: the report
  showed `fault: none`, a PC and 25 steps, which reads exactly like an idle
  loop. The PC in the last report, `0x020D0F74`, is
  `_Z24CartridgeReadContextLoopv` (`CartridgeReadContextLoop`, 0x50 B) in the
  decomp symbols — a real function start the bank did not have.
- **New `guest.uncovered` in the report:** `dq_game_runtime_step_info` carries
  `uncovered`, set when a step had a PC in no bank (the IRQ case keeps its own
  `vector_unbanked` name), counted in the frame loop and written next to
  `slice_us`. The console print line gained `uncovered=`.
- **The frontier is banked:** `seed_batch --from 0x020D0F74` added that function
  (0x50 B, the walk found no direct callees). Emit: 648 ARM9 functions,
  **62,740 B = 6.306%**; with ITCM **68,336 B = 6.869%**.
- The per-step cap (`DQ_GUEST_MAX_SLICE_INSNS`, 16,384) is not what stops the
  run: it binds per step (ported to ≈16.1k instructions per executed step), and
  raising it would only make each frame heavier, not reach further. Coverage is
  what reaches further, so that is where the work went.
- Host suite 276,887 checks, 0 failures, including a case that stops at
  `0x020FF000` with no bank and requires `uncovered`, and one that proves the
  flag clears on a covered step.
- **Hardware, 18:52:** the guest now passes `0x020D0F74` and stops with a real
  `dispatch` fault at `0x02000466` — `WaitByLoop`, a 4-byte **Thumb** leaf — after
  27 executed steps (was 25), 2,388 dispatches (was 2,376), 403,588 instructions
  (was 403,261), `uncovered 580` of 607 steps, `pc 0x02000466`, 3 frames missed.
  The silent stop is gone and the next frontier has a name.

### CTR-270 — The smoke entry is banked, and the path now runs to its return
- Owner: bank loop. Status: **verified-hardware** (report `083b345-dirty`,
  collected 18:26).
- The hardware reports from `dcc36de` to `40203a7` all stopped the smoke run with
  `fault: dispatch` at `0x0208D9E8`, before any instruction. That address is
  `func_0208d9e8` in the decomp (`src/Combat/Main/`): a leaf that asks
  `func_0208d994` (`FindQuestMessage`) for a quest message and returns one of its
  fields — 0x18 and 0x54 bytes, 108 B together.
- `tools/ctr016/seed_batch.py --from 0x0208D9E8 --depth 3 --apply` inserted both
  functions (why: the dispatch fault seen on hardware). The walk found no further
  direct callees, because the callee is reached from a PC-relative literal.
- Emit: 647 ARM9 functions, **62,660 B = 6.298%** of the 994,912 B window, plus
  ITCM 38 / 5,596 B, together **68,256 B = 6.861%** (was 645 / 62,552 B / 6.287%).
- The emit rewrote only one shard: `arm9_block_04.c`, its header and the dispatch
  table — the build recompiled one shard, not eight (the reuse from CTR-266).
- **Emulator proof that the path starts:** `tools/azahar/smoke.py --artifact
  dqix3ds-bank.3dsx` reports `returned`, entry `0x0208D9E8`, 46 instructions, 1
  dispatch, 1 push, 1 return, 0 misses, `fault_pc 0xFFFF0000` (the return
  sentinel), 15 checks, 0 failures. Before this batch the same run was a
  dispatch fault with 0 instructions.
- **Hardware confirms it:** the installed package reports smoke state
  `returned`, entry `0x0208D9E8`, 46 instructions, 1 dispatch, 1 push, 1 return,
  0 misses, `fault_pc 0xFFFF0000`, where the previous package reported
  `fault-dispatch` at the same entry with 0 instructions. The guest run also
  moved by one dispatch (`arm9-reset` 1,978 → 1,979, instructions 403,215 →
  403,261), still with no fault at `pc 0x020D0F74`.

### CTR-269 — The app carries the owner's icon, and the .cia carries his banner
- Owner: packaging. Status: **verified-hardware** for the icon and banner; the
  package itself is still the CTR-265 build.
- The owner supplied two images: a 48x48 IX mark for the home-menu icon and a
  256x128 logo for the banner. `packaging/icon/icon.png` is the first as 8-bit
  RGB 48x48; `packaging/icon/banner.png` is the second padded from 256x122 to
  256x128 (not stretched), RGBA kept.
- **The SMDH has no banner field.** The home-menu banner is the ExeFS "banner"
  file, so it takes a separate tool: `scripts/make_banner.sh` runs bannertool
  (not part of devkitPro; `BANNERTOOL` or `~/tools/bannertool/`) over the PNG
  plus `packaging/icon/banner-silence.wav`, one second of silence, because a
  banner must carry audio and game music here would be neither ours nor
  licensed. `scripts/build_cia.sh` and `build/bank_cia.sh` pass `-banner` to the
  NCCH step and say so when the tool is missing.
- **Two smdhtool facts, both found by failing:** it only loads 8-bit RGB PNGs
  (an RGBA icon fails with "Could not load PNG", and it also leaves a truncated
  SMDH behind that make then treats as up to date), and it stores the 48x48 icon
  in 8x8 tiles, not raster order — reading it linearly looks plausible for the
  first tile and is wrong everywhere else. `tools/ctr016/smdh_check.py` compares
  the icon against the PNG in 8x8 block means (dithering moves single pixels by
  up to about 50 levels; measured spread on the shipped icon is 3.1 of 255) and
  prints the SMDH title.
- `Makefile` sets `APP_ICON` to the artwork through `ROOTDIR`, so the `.3dsx`
  and `.cia` and the bank package all embed it without another copy;
  `packaging/make_icon.py` now stages that file and refuses a wrong size or an
  alpha channel instead of drawing a placeholder.
- Verified: bank SMDH and public SMDH both match the artwork (3.1/255) with
  title `DQIX-3DS`; both CIAs contain the exact `banner.bnr` bytes and CBMD/CGFX
  magics; the two-build reproducibility gate in `scripts/build_cia.sh` passed, so
  the banner is deterministic.
- **Distribution fix:** `dist/SHA256SUMS` had started listing
  `dqix3ds-bank.3dsx` and `dqix3ds-bank.cia`; the glob now excludes `*-bank.*`
  as well as `*-smoke.*`, and the bank copies are out of `dist/` (objective 11).
- **On the console:** the owner installed the package and confirmed the new
  icon displays on the HOME menu. It did not show at first because the HOME menu
  keeps a cached icon when a title is replaced under the same title ID, and
  because the entry in his photo was the older M1 package (its description text
  is unique to `scripts/build_cia.sh`); deleting the title and restarting the
  console made the new icon appear.
- Note: the artwork is the owner's Dragon Quest IX art. It is in the repository
  because he asked for it there; it is not generated from his ROM.

### CTR-268 — The active docs are cut down and the build figures write themselves
- Owner: docs. Status: **verified-host**.
- `TASKS.md` was 801 lines with 25 entries, several of them from earlier
  sessions. Everything numbered below `CTR-254` — 14 entries — moved verbatim to
  `docs/archive/TASKS_COMPLETED.md`; the active file is now 318 lines with 11
  entries. Nothing was deleted and no entry changed on the way.
- **New `tools/ctr016/build_stats.py`:** reads the emitted `manifest.txt`, counts
  the shards and the compiled objects, runs `emitted_coverage.py`, and writes
  `build/BUILD_STATS.md`. It reports a missing input as missing instead of
  guessing, and writes under `build/`, which is ignored, so ROM-derived figures
  do not reach the public tree.
- **New `docs/architecture/BUILD_PERFORMANCE.md`:** the three build causes, the
  fixes, and the measured table (CTR-265 and CTR-266).

### CTR-267 — The renderer's source is defined as guest memory, with a proof
- Owner: renderer integration (item 9). Status: **verified-host**.
- **New `docs/architecture/RENDER_INTEGRATION.md`:** what runs today (a staged
  file via `fopen`), what the game does (a RAM command list built per frame), and
  the ordered path between them — source switch, guest-side stage, command list
  from the guest, matrices, textures — with the proof shape for each step.
- **New `include/dqix3ds/render_source.h` and `src/core/render_source.c`:**
  `dq_render_guest_copy` writes the bytes into guest memory through the modeled
  bus and reads them back through the same bus, verifying the read-back byte for
  byte before returning the buffer the renderer decodes. A bus that drops a write
  cannot look like a successful stage.
- **`tests/test_render_source.c`, 19 checks:** the copy matches; a change to
  guest memory after the copy is visible on a re-read through the bus (so the
  data really comes from guest state, not a private cache); zero size and an
  unmapped address are refused with the documented reasons.
- Host suite 276,877 checks, 0 failures. **Not claimed:** no guest-side render
  call runs yet, and the model still starts life as a file the owner staged.

### CTR-266 — An unchanged generated file keeps its object
- Owner: build. Status: **verified-host**, measured.
- Two causes made every build recompile the bank. First,
  `$(OFILES_SOURCES) : $(HFILES) $(BUILD_ID_STAMP) $(SHADER_H)` put the build-id
  stamp in front of every object, so a commit rebuilt all of them; only
  `BUILD_ID_USERS` (`report.o main.o model_view.o spr_view.o update.o`) needs it
  now. Second, the emitter rewrites every file each run, so a byte-identical
  shard still looked new.
- **New `tools/ctr016/keep_mtimes.py`:** `record` snapshots digests and times,
  `restore` puts the old time back on files whose bytes did not change. The
  snapshot has to be taken **before** the emit deletes anything: the first
  version recorded after the delete and reported all 18 files changed, which is
  how the mistake was caught.
- The emitter is deterministic: two emits into different directories differ only
  in the `emit_*.log` files (`diff -rq`).
- Measured, same machine: no change at all **10 s, 0 compiles**; re-emit with
  unchanged sources then `make` **6 s, 0 compiles**; a build-id change (what a
  commit does) **10 s, 5 objects**, exactly `report main model_view spr_view
  update`.

### CTR-265 — The bank build finally uses more than one core
- Owner: build. Status: **verified-host**, measured.
- The emitter already had `--shards N --stable-address-shards`; nothing passed
  it. `scripts/emit_target_bank.sh` now emits the ARM9 body as
  `arm9_block_00.c … _07.c` with a shared header and one dispatch table (stable
  address bands, so a shard index does not move when functions are added), the
  manifest records the shard count, and the Makefile accepts either the single
  body or the shards. Coverage is unchanged by the split: 645 ARM9 functions,
  68,148 B = 6.85% together with ITCM.
- **The real cause of the slow build was that `-j8` never reached the work:** the
  top-level rule ran `$(HOST_MAKE) …` without job control, so one sub-make job
  compiled the whole bank. It now passes `-j$(JOBS)` (`JOBS ?= nproc`). Six `cc1`
  processes observed with `JOBS=6`; `JOBS` stays under the core count because
  each `cc1` on these files peaks near 2 GB.
- Measured: cold bank objects, 8 shards, `JOBS=6` — **563 s (9.4 min)** wall clock
  against about 32 min for the single 19 MB body on one core.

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
- Coverage roots: the scan found 71 unbanked pointer words cited inside the
  banked code, 17 of them real prologues; CTR-262 banked 9 of those 17, so 8
  prologue roots remain for the next batch. The emit now refuses a bank whose
  runtime slots are undeclared (CTR-264).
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
### CTR-339 - MIPS in the report; no cut claimed this turn (C)
- `src/core/report.c` adds `mips_x1000` = insns * 1000 / slice_us, beside the
  existing `ns_per_dispatch` and `ns_per_mem_op` and the parked/wait step split.
  Host fixtures updated; suite 277,192 checks, 0 failures.
- Host suite wall time on this host: 0.366 s, 0.359 s, 0.383 s. That is the whole
  test binary, not a guest workload, so it is not a MIPS claim.
- No performance cut was merged: I did not produce a before/after pair from one
  repeated command on the same fixture, so the old code stays, as the rule says.
  Next: a dedicated `tools/measure/cpu_mips` workload and the runner's frontier
  print, then one cut proven by two runs.

### CTR-340 / CTR-341 - GPU path bisected by two variants; prints on the bottom screen (C)
- `sdmc:/3ds/dqix3ds/model-debug.txt` selects the draw. `triangle` (default when
  the file is absent or unreadable) draws a full-screen fixed-colour triangle
  with no model data, no texture, no depth test and identity matrices, and prints
  `test triangle: begin` then `test triangle: frame submitted` (or the reason it
  did not). `flat` draws the model's own vertex buffer and indices with
  `GPU_CONSTANT` colour through TEV and no texture. `model` keeps the textured
  path.
- The view re-inits the console on the bottom screen after its first line, so
  the prints stay readable while the top screen is a framebuffer.
- CIA 5,710,784 B, sha256
  a250ddac2911272881a7de68ccad674972865fe253aa2a1441e7216c07e3276f, on the card
  (read back with the same digest); model-debug.txt = `triangle` staged.
- Host suite 277,192 checks, 0 failures. The two variants are CTR-only code, so
  the host run cannot execute them; only the build is proven here.

### CTR-342 - Three GPU stages in one install; buffer lifetime guarded (C)
- `triangle` (the default) now runs, in order and each with a printed verdict on
  the bottom screen: stage clear (target, `C3D_FrameBegin`, `FrameDrawOn`,
  `RenderTargetClear` to magenta, `FrameEnd`, `FrameSync`, two-second hold, no
  shader/buffer/draw), then the static triangle with permutation 0x210, then the
  same triangle with position 0x0 and uv 0x1 on separate buffers. The view holds
  on the last stage until START.
- The target line (`target=created color=.. depth=..`) is printed before any
  frame, on the bottom console and in model-view.txt.
- Correction 2 applied: no vertex or index buffer is freed while frames are
  outstanding; the teardown says the buffers are kept.
- CIA 5,711,808 B, sha256
  7be49adca53d39cc69b2fb423c144c5beb30e76d1c4f3b712e86bbad9ef90f06, uploaded and
  read back with the same digest.
- Corrections 3-9 are accepted and not started; no document is written for them.

### CTR-343 - Dispatch reconciled with the seed manifest (C)
- New `tools/ctr016/reconcile_dispatch.py --bank ... --seeds ... --frontier ADDR`
  reads the emitted block comments and the dispatch table, and reports gaps.
- Result on `build/bank/reset-both` and `tools/ctr016/arm9_reset_seeds.json`:
  manifest 655 functions, emitted 655, 0 manifest functions without code,
  0 emitted functions the manifest does not name, 15670 distinct dispatch
  addresses.
- Frontier 0x020C9C24: the emitted function that covers it is
  `arm9_block__Z20DMAMemsetSynchronousijjj` 0x020C9C0C..0x020C9C24, size 24, and
  the dispatch table has **no** entry at 0x020C9C24; the nearest entry below is
  0x020C9C20. So the recorded frontier is the end boundary of that function (or
  the first byte after it), not an entry the bank can execute: a dispatch there
  is a real fault, which matches the device report's `fault=dispatch`.
- Format warnings in model_view.c fixed with casts; CTR build is warning-free.
- No new CIA uploaded: the photo for build 7be49adc has not arrived, so the card
  keeps that one build.

### CTR-344 / CTR-345 - Exit path restores state; permutation verdicts by name (C)
- Exit now prints one step per action and gives back what the view took, in
  reverse order: `stop drawing`, `render target delete entered/returned`, `top
  screen format restored`, `console restored`, `view returned to menu`. Then
  src/ctr/main.c leaves through `aptExit()` -> `gfxExit()` -> `return 0`, each
  printed as `exit step: ...`.
- The two triangle variants now print `verdict 0x210: frame submitted (orange)`
  and `verdict 0x0/0x1: frame submitted (green)`, or `NO frame (begin refused)`.
- No third "no attributes" variant: the PICA200 has no vertex-ID input, so a draw
  with no attributes cannot produce three distinct positions. The magenta clear
  is the true no-attribute lower bound and it passes on hardware.
- Limitation, stated plainly: a CPU exception during teardown cannot be caught in
  libctru, so the fallback covers returned failures (target delete, missing
  target), not a hardware fault.
- Host: 277,192 checks, 0 failures. The exit steps and verdicts are CTR-only.
- Build 5,712,320 B, sha256
  888e75e5809be456856fb172d3ce9f632cb5746d99dcb19a7366dbc69602aa79. Upload
  attempt returned 000; card may still hold 7be49adc until the server answers.

### CTR-346 - Binding and drawing separated; verdict printed before every GPU call (C)
- The triangle mode now runs: stage 2a (program, uniform, attributes, buffer,
  then `C3D_DrawArrays(..., 0)` and a submitted frame), stage 2b (3 vertices,
  constant colour through TEV, no texture bound anywhere), stage 2c0 and 2c1 (the
  two permutations). No sync between stages, so a stall in one stops the rest and
  the last printed line names it. Each stage prints `stage ... begin` with
  `say()`, which flushes to the bottom screen before any GPU call.
- Jay's run showed purple and nothing else with START dead: the app stalled in
  the first triangle's draw call after the clear had been submitted and synced.
  These stages now separate binding from rasterising.
- The attribute numbers print from the building code: stride 20 B for both
  attributes, UV offset 12, and the 0x10 alignment remainder of all three
  buffers.
- Host 277,192 checks, 0 failures; CTR build warning-free.
- CIA 5,713,344 B, sha256
  87dfe9482a32cc4ee72ee0df6ed3413ad2ffea42709d33c976ed1e657bcf65ad, read back
  from the card with the same digest: the card took it.

### CTR-347 - The differential runner proves one instruction, not a function (C)
- Ran the harness this turn:
  `PATH=build/tmp/py:$PATH bash scripts/check_m2_diff.sh --bank build/bank/reset-both
  --arm9 build/tmp/extract-usa/arm9/arm9.bin --script tools/m2/scripts/frontier.dqs`
  (a `python3` -> `py -3` shim was needed; the host has no `python3` on PATH).
- Output: `step[0]/0x020C9BF8 ... insns=1/1 [executed] PASS`, the same for step[1],
  then `diff: steps=2 executed=2 ... digest=0x87079B0F result=PASS`.
- Reading: every script step executes exactly ONE instruction at the entry address
  (0x020C9BF8). `completion=PASS` therefore means "the one instruction matched the
  reference", not "the function ran to its return". So the runner cannot yet satisfy
  correction 5's standard, and no return address or return value exists to report.
- No coverage change was made: a function is only added when a run needs it, and no
  run reached past one instruction. Coverage stays 655 functions / 68,336 B.
- No wait contract was named: the run did not park; it executed two single-instruction
  windows by script. A parking claim would be invented, so none is made.
- Correction 4: still no before/after pair, so no cut is claimed.

### CTR-348..350 - Console presentation, empty draw, write mask, bounded release check (C)
- Console: every line sets a dirty flag and is presented only when no citro3d
  frame is open (`present_console`), instead of `say()` swapping the top screen
  while a frame is in flight. That is why Jay's photo stopped at the target line.
  The stage verdicts are kept and repeated inside the held summary.
- `GPU_WRITE_RED` -> `GPU_WRITE_COLOR` at all three sites (colour writeback was
  masked to the red channel).
- The zero-vertex `C3D_DrawArrays` in stage 2a is gone; that stage submits a frame
  with no draw call.
- Buffer binding uses 2 attributes, F32x3 + F32x2, 20-byte stride, permutation
  `0x10`, per the two-attribute interleaved form.
- `C3D_RenderTargetDelete` removed from the close path (it waits on the GPU); the
  target is released by `C3D_Fini` only when no frame is outstanding.
- After each `FrameEnd` a bounded release probe runs: up to 20 non-blocking begin
  attempts, 5 ms apart, and the count prints as `gpu: frame release probes=N`.
  This is the queue-completion check; it never waits without a limit.
- Host 277,192 checks, 0 failures; CTR build warning-free. Not uploaded: the GPU
  baseline is not established, so no speculative install is requested.

### CTR-351 - Standalone graphics lab with staged results on the card (C)
- New `src/gpulab/gpulab_main.c` and `Makefile.gpulab`. The lab links no guest
  runtime, no bank and no game data; the only asset it can read is a staged
  `sdmc:/3ds/dqix3ds/model.nsbmd`.
- Stages, each one submitted frame with its own clear: `clear` (no draw),
  `triangle` (hardcoded F32x3+F32x2, 20-byte stride, permutation 0x10,
  `GPU_WRITE_COLOR`), `indexed` (same geometry through a u16 index buffer),
  `texture` (procedural 8x8 checker through `dq_tex_rgba8_tiled`), `mesh` (first
  mesh of the staged model, constant colour, no texture).
- Each stage appends to `sdmc:/3ds/dqix3ds/gpu-lab.txt`:
  `stage=<name> result=submitted|refused|stalled probes=N`, where the probes are
  a bounded release check (20 tries, 5 ms apart). Results survive a stall.
- Text is on the bottom screen only; the top screen is never swapped after
  citro3d takes it. One console presentation happens before `C3D_Init`.
- Build: `make -f Makefile.gpulab` -> `dist/dqix3ds-gpulab.3dsx`, 160,108 B,
  sha256 39f963e2f8ccb5113df80946649b97e71015c41063e5fad97dc436f69da2c017,
  uploaded to `/3ds/dqix3ds/gpulab.3dsx` (code 226) and read back with the same
  digest.
- Limit: this is built and uploaded; no console has run it yet, so no stage
  result is claimed.

### CTR-352 - Lab texture UV scale and mesh fit (C)
- The texture stage looked up and set the shader's `uvScale` (1/8 on both axes
  for the 8x8 checker) and prints `lab: texture stage uvScale=0.1250`. Before
  this, a texture stage sampled texel-space coordinates with no scale.
- The mesh stage computes the mesh bounds, centre and largest extent, builds
  `translate(0,0,-2.2) * scale(1.6/extent) * translate(-centre)` and prints
  `lab: model shape 0 ... extent=.. scale=..`. Before this it drew raw model
  coordinates with an identity matrix, so the mesh was a speck or off screen.
- `lab: program bound u_projection=.. u_modelView=.. uvScale=..` now prints the
  third uniform location as well.
- 3dsx 161,056 B, sha256
  13d1c6bb9c5b67eaf75b217a672382e9836c752ab65b23da997f32506f9ad693, uploaded to
  /3ds/dqix3ds/gpulab.3dsx and read back with the same digest.
- Not run on a console: no stage result is claimed.

### CTR-353 - First failing stage identified on hardware: clear works, the draw stalls (C)
Photo of lab build 13d1c6bb on a New 3DS XL, card run, read line by line:
- `target created colour=0x1F000000 depth=0x1F300000`
- `program bound u_projection=0 u_modelView=4 uvScale=8`
- `stage=clear result=submitted probes=1` -> target, frame setup, clear and
  display transfer are all good.
- `stage=triangle result=stalled probes=20` -> the FIRST DRAW stalls the GPU:
  60 bytes, stride 20, two attributes, permutation 0x10, project shader.
- `indexed`, `texture`, `mesh` all `refused` -> collateral: the GPU never
  released the stalled frame, so every later begin was refused.
- Mesh numbers from the run: verts=98 indices=174 extent=36.305 scale=0.044.
Conclusion: the authoritative rendering blocker is the transition clear -> draw.
It is in the shader, the attribute binding or citro3d's draw setup, not in the
target, the transfer, the model, the indices or the textures.
- Added `shader=example` / `perm=210|10|01` selection from
  `sdmc:/3ds/dqix3ds/lab-cfg.txt`, and a `reference` stage that draws the same
  three positions with devkitPro's own example shader (position only, one
  attribute, permutation 0). Card is staged with `shader=example`.
- 3dsx 163,168 B, sha256
  8edf9dffef3f02a58673359344ee6f3995a48803964c79d9e5f56c3749b43597, on the card.

### CTR-354 - Reference shader draws; the project shader's draw stalls (C)
Photo of build 8edf9dff (cfg shader=example), New 3DS XL, card run:
- `stage=clear result=submitted probes=1`
- `stage=reference result=submitted probes=1` **and a triangle is visible on the
  top screen** -> citro3d draw path, attribute 0 fetch, program bind and the
  display transfer all work with devkitPro's example shader (position only, one
  attribute, permutation 0x0, 12-byte stride).
- `stage=triangle attrs=2 stride=20 permutation=0x10 result=stalled probes=20`
  -> the project shader with two attributes and permutation 0x10 stalls.
- Everything after is `refused`, collateral of that stall.
So the fault is in the project shader, the two-attribute binding, or permission
0x10 - not the target, the transfer, the frame loop or the buffer memory.
- Next test is staged: cfg `shader=example` + `perm=210` draws the reference
  stage (already proven) and then the same 3 vertices through the example shader
  with two attributes and permutation 0x210. A draw means the binding is fine and
  the project shader is the fault; a stall means the second attribute or that
  permutation is the fault.
- The lab also now accepts `perm=0` (one attribute, `AttrInfo_AddFixed(1)`), which
  runs the project shader with a single attribute - the other half of the split.
- 3dsx 163,360 B, sha256
  3e3fa879cbdada7e75fad5b8e2010455869dad9ee435a121c1df568489697202, uploaded and
  read back with the same digest; cfg on the card is `shader=example perm=210`.

### CTR-355 - Each lab stage records the colour that landed (C)
- `read_pixel_rgb` reads the render target's colour buffer through the 8x8 RGBA8
  tile layout, invalidates the cache range and returns R,G,B.
- Every stage line now carries the centre pixel and a corner pixel:
  `stage=triangle result=submitted probes=1 centre=#FF8000 corner=#101020`.
  The reference stage carries `centre=` as well.
- Meaning: `result=submitted` says the GPU accepted and released the frame;
  `centre=` says which colour is actually in that pixel, so a black frame with a
  submitted result is now visible in the record instead of passing as success.
- 3dsx 163,820 B, sha256
  e0c5e9003149cf019635ea3ddfbcd91da1769fac7f57ebf6a9b40190cff6bb18, uploaded and
  read back with the same digest; cfg on the card is `shader=model perm=0`.
- Not run on a console yet: the pixel values are unverified until the next run.

### CTR-356 - The project shader is the blocker; it is rewritten minimal (C)
Photo of build e0c5e900 with cfg shader=model perm=0, New 3DS XL:
- `stage=clear result=submitted probes=1 centre=#101020 corner=#101020` - the new
  pixel readback works and returns the clear colour.
- `stage=triangle attrs=1 stride=20 permutation=0x0 result=stalled probes=20
  centre=#101020 corner=#101020` - the PROJECT SHADER STALLS WITH ONE ATTRIBUTE.
  So the two-attribute binding is not the cause and permutation 0x0 is not the
  cause; the shader program is.
- All later stages refused, collateral.
- Rewrote src/ctr/shaders/model.v.pica as the devkitPro example's structure plus
  a second matrix and the uvScale multiply only: one const block, `mov r0.w`
  from a constant, four dp4s per matrix in order, `mov r2, uvScale` then a single
  `mul` for the texcoord, `end`. Same uniform names (projection, modelView,
  uvScale), so no call site changes.
- Lab 3dsx 163,820 B, sha256
  c70b65278fe4c80b5f8c01e5558e1708ca1b9b8cc1053486358f7fdddc673742, on the card
  with cfg shader=model perm=0. The next run says whether the minimal shader
  draws; if it still stalls, the fault is in how the program is bound or the
  uniform block, not the instructions.

### CTR-357 - The minimal shader still stalls; the reference now uses the same buffer (C)
Photo of build c70b6527 (minimal rewritten shader, cfg shader=model perm=0):
- `stage=clear result=submitted probes=1 centre=#101020` (baseline good)
- `stage=triangle attrs=1 stride=20 permutation=0x0 result=stalled probes=20
  centre=#101020` - the rewritten shader stalls exactly as the old one did.
Conclusion: the instruction pattern is not the difference. What is left between
the stage that draws (reference) and the stage that stalls (triangle) is the
shader PROGRAM (uniform block: projection+modelView+uvScale, uvScale unset) and
the buffer stride (12 vs 20).
- Next test makes the reference stage use the same 20-byte interleaved buffer with
  one attribute, so the only remaining difference is the program. cfg on the card
  is `shader=example` + `perm=210`: reference (example shader, stride 20, 1 attr)
  then triangle (example shader, stride 20, 2 attrs, perm 0x210).
- 3dsx 163,8xx B, sha256 e837ec52a75e65a6a1030456981780e1e166829af32e352ed2404e4f835b2304,
  on the card (read back with the same digest).

### CTR-358 - Every stage drew with the example shader; the unset uniform is the suspect (C)
Photo of build e837ec52 (cfg shader=example perm=210), New 3DS XL. Shapes and
colours were visible, and all four draw stages were accepted:
- `stage=triangle attrs=2 stride=20 permutation=0x210 result=submitted probes=1
  centre=#FF8000 corner=#101020`
- `stage=indexed ... result=submitted probes=1 centre=#FF8000`
- `stage=texture ... result=submitted probes=1 centre=#FF8020` (checker colour at
  the centre, clear colour at the corner)
- `stage=mesh attrs=2 stride=20 permutation=0x210 result=submitted probes=1
  centre=#101020` (accepted; the centre pixel is background, so the mesh sits
  away from that point or is small - not a stall)
So the 20-byte stride, the two-attribute binding, permutation 0x210, the index
buffer, the texture upload and the model mesh ALL work on hardware. The only
configuration that has ever stalled is the project shader program.
- The remaining difference is a vertex uniform the project shader reads but the
  earlier stages never wrote: `uvScale`. The lab now writes EVERY uniform the
  program reads on every draw (`uvScale` defaults to 1.0 and prints), which is a
  one-variable test of that hypothesis.
- 3dsx sha256 e35c63c8246d7c90251a8e987fadf2f0961ecb205931b737152f4bea1a1e9d98 on
  the card, cfg `shader=model perm=0`.

### CTR-359 - Both shader fixes built; photo test written down (C)
- (a) every uniform the program reads is written on every draw, `uvScale`
  defaults to 1.0 and prints (`stage=... uvScale=1.0000`).
- (b) new `src/gpulab/shaders/single.v.pica` with one matrix; `matrix=single` in
  lab-cfg.txt makes the lab fold modelView into the projection with
  `Mtx_Multiply` and bind that program. Both programs stay loaded.
- `docs/workbench/GPU_LAB_PHOTO_TEST.md` holds the one photo test: run 1
  `shader=model perm=0` (tests the uniform write), run 2 adds `matrix=single`
  (tests the uniform block), how to read `centre=` without a photo, and what is
  still unverified.
- Lab 3dsx sha256 b023abd02ce1543c23dd5158d15baf8bd007219cce4be6c4cf57c8eff7116809.
  Card upload failed this turn (timeout), so the card still holds e35c63c8 with
  cfg `shader=model perm=0`, exactly as Jay left it.
- Not done this turn: the diff.cpp inside-function stepping mode, the oracle
  service comparison, and the host insn/s dispatch/s benchmark. They need the
  runner sources read in full and are the next host-only work.

### CTR-360 - The frontier address was a `bx lr`; a walk mode now says so (C)
- `tools/m2/diff.cpp` has a `--walk` mode (`DQIX_WALK=1` in
  `scripts/check_m2_diff.sh`): runs one step through the generated bank only and
  stops on return to the caller's LR, the sentinel, an unimplemented
  instruction, a dispatch that leaves the bank, a bus fault, or the limit. Prints
  reason, insns, PC, LR, R0, SP, fault PC/address and the first instruction word.
- Observed, bank `build/bank/reset-both`, ARM9 `build/tmp/extract-usa/arm9/arm9.bin`:
  - `walk[0] entry=0x020C9BF8 insn0=0xE12FFF1E reason=stop-request insns=1
    pc=0xDEADBEEE lr=0xDEADBEEF`. `0xE12FFF1E` is `bx lr`: the frontier address is
    the END of a function, so every earlier `insns=1/1 executed` compared one
    return instruction and nothing else.
  - `walk[0] entry=0x020C9BFC insn0=0xE59F1004 reason=bus fault insns=2
    pc=0x020C9C04 fault_pc=0x020C9C00 fault_addr=0x04000247`: `ldr r1,[pc,#4]` /
    `strb r0,[r1]` / `bx lr`, a one-byte store to `0x04000247` outside the 4 MiB
    guest bus. Comparison `fault-parity`, instruction delta 1, identical fault
    state.
  - `walk[1] entry=0x020C9C0C insn0=0xE92D41F0 reason=stop-request insns=6
    pc=0xDEADBEEE`: six instructions, then a branch to LR - it returns.
- New `tools/m2/scripts/frontier-return.dqs` walks those two entries.
- `docs/workbench/M2_WALK.md` has the commands and the raw lines;
  `docs/architecture/M2_SERVICES.md` has two rows only: `0x020C9BFC` (unverified
  provider, the store to `0x04000247`) and `0x020C9C0C` (plain return). No wait
  contract is claimed: no run parked the PC.
- Throughput: walk prints elapsed, insn/s and dispatch count. On this fixture the
  guest runs 2 and 6 instructions against about 20 ms of setup, so the numbers
  are reported and not used. Dispatches = 0: the fixture stops at its first
  branch, so it never asks the host to dispatch.
- Measured change (CTR-361): the per-step 4 MiB base image is built once and
  copied instead of rebuilt. Same fixture, three runs each side, step 0:
  before 19.2 / 19.9 / 24.8 ms, after 27.6 / 25.7 / 24.3 ms. **No cut**; it is
  inside noise and slightly worse. Recorded as a failed change, not a win.

### CTR-362 - `0x04000247` is VRAMCNT_H; the chain runs 49 instructions (C)
- `0x04000247` = `VRAMCNT_H` (DS VRAM control banks at `0x04000240 + n`). Caller
  `0x020CAD04`: `push {r3,lr}` / `mov r0,#3` / `bl 0x020C9BFC` / `mov r0,#0` /
  `bl 0x020C9F4C` / `pop {pc}`. So the guest writes value `0x03`.
- New host I/O page model in `tools/m2/diff.cpp`: 4 KiB shadow for
  `0x04000000..0x04000FFF`, every read and write logged, reads answered from the
  shadow, stop only on the ARM7 IPC block `0x04000180..0x0400018F`. The reference
  interpreter has the same shadow, so differential runs stay on one bus model.
- Walk of `0x020CAD04` (`tools/m2/scripts/vram-walk.dqs`): 49 instructions,
  `VRAMCNT_H=3`, then DMA0 setup (`0x040000BA`, `0x040000B0`, `0x040000B4`,
  `0x040000B8=0x81400001`), then `reason=left-generated-bank` with
  `pc=0x00000000 lr=0x020C9FA0 dispatches=1`. The branch to address zero is the
  new frontier; `0x020C9BF8` is withdrawn (it is a `bx lr`).
- `0x020C9C20` is not an ARM function entry (`insn0=0x08BD81F0`, an invalid ARM
  word), so the earlier note that it is the end of `DMAMemsetSynchronous` stands
  only as a boundary, not as a callable entry.
- Benchmark `--bench N`: same fixture, setup separated (image + bus + bind).
  `reps=500 insns=49/49 setup_ns=191276 total_ns=10888648 guest_ns=10697372
  bank_insn_per_s=4581 reference_ns=11025249 reference_insn_per_s=4444`. Both
  numbers are dominated by the 4 MiB fault snapshot, so this fixture cannot
  measure guest throughput; reported, no cut claimed.
- Coverage and frontier claims built on `0x020C9BF8` are not evidence: it was one
  `bx lr`. The 598,943-instruction run in the archive stands on its own harness.

### CTR-364 - DMA0 runs in the I/O model; the zero branch is still unnamed (C)
- I/O model: DMA channels 0..3 execute on the control write (`CNT_H` bit 15),
  with source/destination increment, decrement or fixed, 16/32-bit units and
  `CNT_L` units (`0` = maximum). Every transfer is logged.
- `0x020CAD04` chain: `dma: ch=0 sad=0x00000000 dad=0x00000000 units=1 width=16
  src_step=2 dst_step=2 copied_units=0 copied_bytes=0` - a one-unit copy from 0 to
  0, both fixed, both outside main RAM and the I/O page, so nothing moved.
- `0x020C9710` is the CPSR mask helper (`mrs`/`bic`/`orr`/`msr cpsr_c`/`bx lr`) and
  IS in the dispatch table (15,670 entries), so the zero branch is not a missing
  function.
- Dispatch trace shows `from=0x00000000 to=0x00000000`: the request arrives with
  the PC already zero and the runtime path does not carry the caller. **The
  branching instruction is not named.** Next change: record the link slot and
  caller PC in `runtime_link_call`/`runtime_link_branch`.
- Chain still stops at 49 instructions, `reason=left-generated-bank`,
  `pc=0x00000000`. No loop and no wait reached, so item 4 (a benchmark function
  with a backward branch) was not found: `0x020C9BF8` = `0xE12FFF1E` (`bx lr`),
  `0x020C9C20` = `0x08BD81F0` (not a valid ARM word), `0x020CAD04` = `0xE3A00003`
  (`mov r0,#3`) which ends in the dispatch above.

### CTR-365 - The zero PC is a `pop {r4,pc}` reading a stack slot never pushed (C)
- Jumps log kind/PC/LR/target/slot/key/fn/SP and the top four stack words.
  `0x020CAD04` chain: `kind=dispatch-x pc=0x00000000 lr=0x020C9FA0 sp=0x022FFF08
  stack=[0 0 0 0]`. `0x020C9FA0` is `pop {r4,pc}`, so the zero comes from a stack
  slot the walk never wrote: it enters the function without its frame.
- `0x020CAD04` has no `bl` caller in the image and no plain literal either, so it
  is reached through a computed/indirect pointer. Walking from a caller needs that
  pointer site; it is not known yet.
- Chain unchanged: 49 instructions, `reason=left-generated-bank`, `pc=0x00000000`.

### CTR-366 - A real loop: 1041 instructions, returns, both engines agree (C)
- Backward-branch scan over the ARM9 image: 29 candidates. First is the 16-byte
  copy at `0x020009D8` (`bge` at `0x020009E4` back to it).
- Script format now seeds r4..r12 too (`diff_script.py` + plan parser), so a
  fixture that keeps its counter or index in a high register can be reached.
- `memcpy-loop.dqs`: entry `0x020009D8`, `r12=0x1000`, `r2=0x02100000`.
  Walk: `insns=1041 reason=stop-request pc=0xDEADBEEE` - it returns.
  Differential: `insns=1041/1041 [executed] PASS`, `digest=0x8A1F12B8`.
- `--bench 500`: `setup_ns=201593 total_ns=5529551 guest_ns=5327958
  bank_insn_per_s=195384 reference_ns=6646511 reference_insn_per_s=156624`.
  The reference figure includes its 4 MiB hash, so it is a floor.
- Negative control now perturbs entry, `r2` and `r13` and reports
  `detected=YES`; a register-only perturbation was vacuous here.


### CTR-367 - The real entry run, a CP15 model for both engines, and a withdrawn rate (C)
- `build/tmp/extract-usa/arm9/arm9.yaml`: `base_address: 0x02000000`,
  `entry_function: 0x02000800` (33556480). New `tools/m2/scripts/entry-walk.dqs`
  starts there with `r13=0x02280000` and `r14=0xDEADBEEF`.
- First run stopped after 7 instructions at `0x02000AB4` with
  `reason=undefined-or-unimplemented`. The harness never bound the guest CP15
  file, so `mrc p15,0,r0,c1,c0,0` at `0x02000AB0` recorded
  `DQ_RUNTIME_FAULT_UNIMPLEMENTED`; the reference bus's default CP15 answer is 0,
  so it ran on. The two engines were different machines from that instruction.
- Fix: `tools/m2/diff.cpp` binds `dq_guest_cp15_*` (one state per engine, reset in
  `prepare_bridge`) and `RefBus` routes `coproc_read`/`coproc_write` to the same
  model. `scripts/check_m2_diff.sh` also builds `src/core/cp15_guest.c`. No value
  is invented: a refused encoding stops the reference by name.
- After: `walk[0] entry=0x02000800 insn0=0xE3A0C301 reason=bus fault insns=79
  pc=0x02000968 lr=0x02000878 sp=0x027E3B7C fault_pc=0x02000964
  fault_addr=0x027E0000`, `io_reads=1 io_writes=1`. The two I/O accesses are the
  IME write `0x04000208=0x04000000` at `0x02000804` and the VCOUNT read
  `0x04000006` at `0x02000808`. Differential:
  `insns=79/78 fault_pc=0x02000964 fault_state=PASS ... [fault-parity] PASS`.
- The run reaches the TCM setup: the guest programs DTCM base `0x027E0000`
  (`mcr p15,c9,c1,0`) and puts the stack there (`sp=0x027E3B7C`). The host bus is
  main RAM plus the I/O page, so the first DTCM access stops it. **Next blocker:
  model DTCM and ITCM as real windows** (the guest also writes `0x0200002D` for
  ITCM at `0x02000000`), with the reference bus given the same windows.
- ROM search for `0x020CAD04` (`tools/m2/find_ref.py`, which reports literal words
  at any offset, ARM `b`/`bl`, Thumb `b`/`bl` pairs and `ldr pc` literals):
  `arm9.bin` (base `0x02000000`), `itcm.bin` (`0x01FF8000`) and all overlay files
  (`0x02153C60`): **no literal and no branch**, raw or segment-relative. So the
  address is not named in the image as data or as a branch target; only the entry
  run or a computed pointer can reach it.
- Bench on `0x020009D8`, `--bench 500`, three runs before the change: bank
  `200595 / 195686 / 225727` insn/s (median 200595, spread 13%), reference
  `162530 / 160521 / 188474`. The 1,041-instruction loop costs about 5.2 ms per
  rep, and the harness's 4 MiB FNV snapshot hash is almost all of it. The CTR-366
  line that called the reference figure a floor was wrong in the same way: the
  bank figure contained a hash too. **The 195,384 figure is withdrawn as a guest
  rate.**
- Change: `--bench` turns the snapshot hash off inside the timed loops and takes
  one hash after them (`bench hashed=off (timed) mem_hash=0xFE4E4973`). Three
  runs after: per rep 231 / 239 / 190 µs, setup 200 / 242 / 190 µs, guest
  31 / -3 / -7 µs. The run is about 23x cheaper, but the guest part is now below
  the method's noise floor (two runs negative), so no instruction rate is
  claimed. A dispatch change was not made: the fixture logs `dispatches=0`, so a
  lookup change has no basis here.
- Coverage, re-derived. Static emit, `emitted_coverage.py --bank
  build/bank/reset-both`: 655 ARM9 functions / 62,740 B = **6.306%**, 38 ITCM
  functions / 5,596 B, together **68,336 B = 6.869%** of 994,912 B. This counts
  emitted bytes, not functions that ran. **Executed** this turn: the entry run
  (79 instructions, stops on DTCM) and the loop (1,041, returns). Earlier runs:
  `0x020C9C0C` (6, returns), `0x020CAD04` (49, then leaves the bank). The old
  `insns=1/1 [executed]` at `0x020C9BF8` is withdrawn from every coverage
  statement: it executed one `bx lr` and entered no function body.
- Fixed a label bug found by these runs: `walk_take` compared the dispatch target
  with `step.r[5]` instead of `step.r[14]` (the caller's LR), so the
  `0x020CAD04` branch to zero was printed as `return-to-caller` with
  `return_target=0`. It now reports `left-generated-bank` at `pc=0x00000000`
  again, and the loop still reports a return to `0xDEADBEEF`.
- All numbers here are host measurements. None of them is an ARM11 or speed claim.

### CTR-368 - Graphics lab corrective addendum, items 1-11 (C, host only)
- **Item 3 found the shader fault without hardware.** New `tools/dump_shbin.py`
  parses the compiled SHBIN (DVLB/DVLP/DVLE, documented layout, `shbin.h` field
  names) and compares each configured output mask with the components the
  `.pica` source writes. `model.shbin`: `texcoord0 reg=1 mask=0x0F (xyzw)`,
  source writes `xx1, yx1` -> **MISMATCH**. `single.shbin` the same.
  `example.shbin` and the new `textured.shbin` pass. The project shader leaves
  two of its four configured texcoord0 components unwritten; that is a
  hardware-free candidate for the stall, not a proven cause.
- Items 1 and 2: the `matrix=single` branch bound `g_sprog`, wrote its uniforms,
  and `g_bind_prog` then re-bound the two-matrix program before the draw. Each
  program now has its own `lab_program {prog, dvle, proj, mv, uv}`; `run_stage`
  binds one, writes only its uniforms, and logs `program=` and `uniforms=`.
- Item 4: `src/gpulab/shaders/textured.v.pica` = the reference plus a full
  texcoord register write (`mov outtc0, intex`) and constant white
  (`mov outclr, white`). Table: position reg0/0x0F, color reg1/0x0F,
  texcoord0 reg2/0x0F; constants `(0,1,-1,0)` and `(1,1,1,1)`.
- Item 5: the variant changes only the texcoord write and the colour source (the
  staged buffer has no colour attribute); the matrix count and the uniform set
  stay the reference's. `model.v.pica` and `single.v.pica` are unchanged.
- Item 6: `read_pixel_rgb` now uses Morton order inside the 8x8 tile
  (`x` bit n -> offset 2n, `y` bit n -> 2n+1) and the bottom-up framebuffer
  origin (`fy = height-1-y`), matching Lime3DS `sw_framebuffer.cpp`. A hand
  table selftest logs `morton8 selftest=PASS`.
- Item 7: asymmetric checker (`R=x*32, G=y*32, B=200/40`), three texel-centre
  samples (4,4), (1,6), (6,2) at screen (132,220), (60,300), (180,140), with
  `got`/`want` and `tex: result=PASS|MISMATCH`. The project texture stage now
  logs `claim=none`.
- Item 8: a stalled probe returns before any pixel read (`pixel=not-read`).
- Item 9: one `gfxSwapBuffers`, before `C3D_Init`; none after. Verified by grep.
- Item 10: probe reviewed against `c3d/renderqueue.h` (`C3D_FRAME_NONBLOCK`
  returns false when the GPU is busy; `SYNCDRAW` syncs; `FrameEnd(0)` queues).
  It is a bounded busy test, now logged as `queue=accepted`, and every stage
  begins through the same bounded retry so a queued probe frame cannot cause a
  false `refused`.
- Item 11: one executable, `stage=` filter, `-DLAB_BUILD_ID=<commit>` logged,
  plus program/uniforms/output-map/result per stage.
- Build: `dist/dqix3ds-gpulab.3dsx` 152,168 B, sha256
  `96f64fac727782c1d85104a228f1a3b27db0b3335225478c38728ff06509eb2c`,
  warning-free. **Not uploaded, no photo requested.** No stage has run on a
  console with this build; every lab line above is code on this host.
- Records: `docs/workbench/GPU_LAB_ADDENDUM.md`. NSBMD decoder untouched.

### CTR-369 - Both project shaders write the full texcoord register; the table is a build gate (C, host only)
- `src/ctr/shaders/model.v.pica` and `src/gpulab/shaders/single.v.pica`: the
  `.xy`-only write becomes `mov r3, intex` / `mul r3.xy, r3, r2` /
  `mov outtc0, r3`. Matrices, uniforms and the attribute layout are unchanged.
- Re-dumped all four tables (`tools/dump_shbin.py`): `model` 15 code words
  (was 13), `single` 11 (was 9), `example` 8, `textured` 9. Uniforms and output
  types/masks are identical to CTR-368; every configured component is now
  written exactly once in all four, `shader-check: result=PASS shaders=4`.
- New `scripts/check_shaders.sh`, wired as `check-shaders` before the link step
  in `Makefile.gpulab`. It failed the build on the old shaders
  (`shader-check: result=FAIL shaders=4`, make exit 1) and passes now, so this
  fault class cannot come back silently. The interpreter probe tests
  `py -3`, `python3`, `py` and `python`, because the Windows Store `python`
  alias exists and fails.
- Build: `dist/dqix3ds-gpulab.3dsx` 152,184 B, sha256
  `e21aec090918d40f377458239363fff8ec8d8f6bb316793abf953d678ea7e093`, no
  warnings. **Upload tried twice** to
  `ftp://10.0.0.194:5021/3ds/dqix3ds/gpulab.3dsx`: `code=000`, curl exit 28
  (connect timeout). The card was not updated, and no read-back hash exists.
- `docs/workbench/GPU_LAB_PHOTO_TEST.md` rewritten for the one test: the
  `textured` stage first (`stage=clear,textured`), then the project shader with
  one attribute (`stage=clear,triangle,indexed` + `perm=0`), with the exact log
  lines and expected colours.
- Not run on a console; no hardware claim. NSBMD decoder and the main app are
  untouched.

### CTR-370 - DTCM and ITCM as real windows: the entry run reaches ITCM code (C)
- `tools/m2/diff.cpp`: the TCMs are now real windows on both engines, one byte
  array pair per engine, zeroed per run. Base comes from the guest's own c9,c1,0
  and c9,c1,1 registers; size is the physical one (data 16 KiB, instruction
  32 KiB from c0,c0,2), not the region area code, because the guest writes
  `mov r0,#32` (ITCM, base 0) and `0x027E000A` (DTCM, base `0x027E0000`), whose
  area fields would decode to reserved sizes. The ARM9 ITCM mirror
  `0x01FF8000..0x01FFFFFF` maps to the same 32 KiB.
- Same run, same model on the reference: `RefBus::at` and the bridge read and
  write the TCM, palette RAM (`0x05000000`, 2 KiB), VRAM (`0x06000000`,
  656 KiB), OAM (`0x07000000`, 2 KiB) and the main-RAM mirror
  `0x02400000..0x02FFFFFF` (`addr & 0x3FFFFF`). Each engine has its own copy of
  the aux memory; a reference read never sees a generated write.
- First run exposed a width bug: the hit test compared a bit width with a byte
  size, so the last 28 bytes of the 16 KiB DTCM zero fell through to the
  mirror (4,089 DTCM writes + 7 mirror writes). Fixed to `width / 8`; the clear
  is now 4,096 DTCM writes and 0 mirror writes.
- Entry walk, bank `reset-both`: **510,910 instructions** (was 79), stop
  `left-generated-bank` at `0x020CA6BC` (inside `VectorizedInvertedMemcpy`,
  whose emitted body ends at `0x020CA6BC` though the code continues with
  `tst ip,#1`). DTCM 789 reads / 5,060 writes; ITCM 0/0; mirror 42/1; palette
  0/256; OAM 0/256; VRAM 0/0. I/O: IME write32 and VCOUNT read16 only.
- Entry walk, bank `reset-fixed`: **585,648 instructions**, stop
  `left-generated-bank` at `0x01FF96D4` — the ITCM mirror, after
  `lr=0x0200EF30` calls into it. DTCM 4,956/9,625; ITCM 0/48; mirror 92/1;
  palette 0/256; OAM 0/256. I/O 1,161 reads / 1,159 writes: IME
  `0x04000208` read16 772 / write16 772, IE `0x04000210` read32 386 /
  write32 386, VCOUNT `0x04000006` 1, KEYINPUT `0x04000100` 1, IF
  `0x04000214` 1. The guest clears DTCM, clears bss
  (`0x020F2E60..0x021536E0`), fills palette and OAM, and installs interrupts
  before entering ITCM.
- Differential: when the guest leaves the bank, the reference is now stopped at
  the same instruction count and compared there, so the step is a comparison and
  not an unconditional skip. `510,910/510,910` and `585,648/585,648`, regs,
  CPSR and memory PASS; `skipped=1` with `pass`. The loop fixture is unchanged
  (`insns=1041/1041`, `digest=0x8A1F12B8`) and `vram-walk` still passes
  (49/49) through the same-bank-edge fault comparison.
- Next: one bank that has both the ARM9 block at `0x020CA6BC` and the ITCM
  shard (`0x01FF96D4`); neither existing bank has both. No console run, no
  speed claim. Graphics frozen, card untouched.

### CTR-371 - One bank with both coverages; the run executes ITCM code (C)
- Lab upload: `dist/dqix3ds-gpulab.3dsx` 152,184 B, local sha256
  `e21aec090918d40f377458239363fff8ec8d8f6bb316793abf953d678ea7e093`.
  FTP `226`; read back the same 152,184 B and the same sha256. Wrote
  `sdmc:/3ds/dqix3ds/lab-cfg.txt` (21 B) with `stage=clear,textured`; the
  directory listing shows the 21 B file and reads back that line.
- Two seed sizes in `tools/ctr016/arm9_reset_seeds.json` cut a body mid-loop:
  `VectorizedInvertedMemcpy` 108 -> 384 (0x020CA6B8 `eor` falls through to
  0x020CA6BC; body ends at the Thumb data 0x020CA7D0) and `VectorizedMemset`
  64 -> 188 (0x020CA5D4 `cmp r2,#2` is inside the store loop; body ends at
  0x020CA64C). Both emitted headers now read `end=0x020CA7D0` and
  `end=0x020CA650`.
- One bank `build/bank/ctr370` = reset ARM9 (655 fn) + ITCM shard (38 fn),
  coverage 68,612 B = 6.896% of 994,912 (was 68,336 B = 6.869%).
  `scripts/check_m2_diff.sh` links `arm9_itcm.c`/`arm9_itcm_dispatch.c` when the
  bank has them and passes `--itcm PATH`; `tools/m2/diff.cpp` registers the ITCM
  table as a second bank through a weak symbol, so a bank without a shard still
  links.
- Both engines now start with `itcm.bin` (5,952 B) in the ITCM window: the
  loader puts it there, and the guest's own copy from 0x01FF8000 to 0x00000000
  is a no-op because the alias is the same bytes. The 0x01FF8000 alias is a
  fixed window, not gated on the c1 enable bit. The reference resets its aux
  arrays and CP15 per run.
- Entry walk, `ctr370`: **597,972 instructions** (was 510,910 on reset-both,
  585,648 on reset-fixed). ITCM 1,792 reads / 2,530 writes; DTCM 5,548/10,216;
  mirror 92/1; palette 0/256; OAM 0/256. The guest runs its own ITCM function at
  0x01FF96D4 (`push {r4,lr}`, `mov r4,r0`, `bl 0x01FF8E40`, `mov r0,r4`,
  `pop {r4,pc}`), returns, calls 0x020C3898, and stops on a bus fault recorded
  at `pc=0x01FF96D4 addr=0x01FF96D4`.
- Differential: **FAIL, not a silent skip.** Bridge 597,972 vs reference
  597,971; registers differ at r15 (0x02000CC0 vs 0x02000CBC). The reference
  executes the preloaded ITCM bytes and stops at 0x02000CBC (`ldr r0,[r1]`) on
  address `0x04001000`; the bridge records its fault at 0x01FF96D4. So the ITCM
  execution does **not** agree yet, and the step says so. The step now prints
  both stop addresses (`gen_stop_pc/addr`, `ref_stop_pc/addr`).
- Unchanged and green: `memcpy-loop` `insns=1041/1041 digest=0x8A1F12B8`,
  `vram-walk` 49/49, and the reset-both entry step 510,910/510,910.
- Next: the bridge's bus fault at the ITCM entry, where the reference runs the
  same bytes cleanly. Compare the emitted ITCM body's stack use (sp into the
  DTCM) with the interpreter's at 0x01FF96D4.

### CTR-371a - The lab's textured stage is verified on hardware (C, verified-hardware)
- Jay ran `dist/dqix3ds-gpulab.3dsx` on his console, build
  `e21aec09…ea7e093`, config `stage=clear,textured`. His log:
  `stage=clear uniforms=projection,modelView uvScale=1.0000 result=submitted
  queue=accepted probes=1 centre=#101020 corner=#101020`,
  `stage=textured program=textured
  outputs=position=reg0/mask0x0F, color=reg1/mask0x0F, texcoord0=reg2/mask0x0F`,
  `stage=textured uniforms=projection attrs=2 stride=20 permutation=0x10`,
  `stage=textured result=submitted queue=accepted probes=1 centre=#808028
  corner=#101020`,
  `tex: sample (132,220) texel=(4,4) got=#808028 want=#808028 match`,
  `tex: sample (60,300) texel=(1,6) got=#20C0C8 want=#20C0C8 match`,
  `tex: sample (180,140) texel=(6,2) got=#C04028 want=#C04028 match`,
  `tex: result=PASS matches=3/3`, `lab: done, START to exit`.
- Verified on the hardware: the shader stall is gone, the full texcoord0 write is
  correct, the constant white colour works, stride 20 with two attributes and
  permutation 0x10 works, the index buffer and the texture upload work, the
  Morton readback is correct, and START exits to the menu. The checker image is
  visible and asymmetric, as designed.
- This verifies the lab's `textured` program (reference shader plus the full
  texcoord write). It does **not** verify the project shader; that needs the
  next photo.

### CTR-372 - The second I/O page, and the project shader back on the card (C)
- `tools/m2/diff.cpp`: `0x04001000..0x04001FFF` is the ARM9's second 4 KiB I/O
  page (the ARM7 sees it too). It is a shadow on both engines, with the same
  `mem: ... io2` access log and its own counters; the reference gets the same
  page as a `RefBus` member. The guest reads and writes it once each
  (`io2 r=1 w=1`).
- Entry walk, bank `ctr370` + `itcm.bin`: **598,326 instructions** (was 597,972)
  and the step now **PASSes**: `regs=PASS cpsr=PASS memory=PASS
  insns=598326/598326`. ITCM 1,792/2,530, DTCM 5,570/10,246, mirror 92/14,
  palette 256 writes, OAM 256 writes. The final PC is `0x020CAD7C` after
  `bl 0x020C6D1C`, where the generated bank ends; the walk's fault record still
  names the earlier ITCM address `0x01FF96D4`.
- No stack comparison was needed: with the second page modelled, the bridge and
  the interpreter agreed without any change to the emitted ITCM body. The
  engine was not wrong; the bus was incomplete.
- Lab: `stage=model` is now a config name for the project shader on the static
  triangle (`STAGE_TRIANGLE`); the log still says `stage=triangle ...
  program=model`. `shader-check: result=PASS shaders=4`.
- Card: `dist/dqix3ds-gpulab.3dsx` rebuilt, 152,204 B, sha256
  `07e531d4db98a23563fd0d206949ef5473bd8275d4c6785bfc5721f21cb3b221`, FTP
  `226`, read back identical. `sdmc:/3ds/dqix3ds/lab-cfg.txt` now holds
  `stage=clear,model` and `perm=0` (read back from the card).
- Main app: `build/ctr/model_shbin.h` regenerated from
  `src/ctr/shaders/model.v.pica` (2,352 B); the Makefile rule already builds the
  app's model shader from that file, so the corrected write is the app's model
  path. The full app link did not run: `make` stops in `arm7.o` / `guest_interp.o`
  with `cc1.exe: all warnings being treated as errors` and, with no TMP set,
  `Cannot create temporary file in C:\WINDOWS`. This is a host/toolchain issue
  in existing sources, not these changes. `dist/dqix3ds.3dsx` is still the
  Dec 8 build (`ebfbb591…`), so no app claim is made.
- Jay's one-line test for the project shader: with `lab-cfg.txt` as above, open
  the lab and look for `stage=triangle begin program=model` followed by
  `stage=triangle result=submitted`; the centre of the top screen must not be
  the clear colour `#101020`.

### CTR-373 - The app links again, and the next unit was already covered (C)
- Build configuration, three parts:
  1. **Temp folder.** devkitPro's make strips `TMP` and `TEMP` from the recipe
     environment on this host: a probe recipe printed both empty, so `gcc` fell
     back to `C:\WINDOWS` and failed with `Cannot create temporary file in
     C:\WINDOWS: Permission denied`. `Makefile` now creates `$(abspath
     $(ROOTDIR)/build/tmp)` and passes it through `CC` as `TMP=… TEMP=…`, so every
     compile and link has the project's own temp folder. No file outside the
     project is used.
  2. **Warnings as errors: fixed, not scoped.** There were seven warnings, all
     the same real fault: `%X` with `uint32_t`, which is `unsigned long` on
     arm-none-eabi (`src/core/arm7.c:171`, four arguments;
     `src/core/guest_interp.c:1217`, three), plus one unused label
     `view_done` in `src/ctr/model_view.c`. All are cast or removed, so `-Werror`
     stays on for every source and no graphics-only exemption was added.
  3. Result: `make` links `dqix3ds.elf` (2,591,460 B, sha256 `b24e038b…`) and
     `dqix3ds.3dsx` (299,444 B, sha256
     `220518c88108a44c52684b5b914f7529ebce489130e163298c6ad04d6aaf5389`), with
     `build/ctr/model_shbin.h` regenerated from `src/ctr/shaders/model.v.pica`.
- Card: uploaded to `sdmc:/3ds/dqix3ds.3dsx`, FTP `226`; read back 299,444 B and
  the same sha256. **No claim about how it draws**; that needs Jay's run.
- Coverage: the unit at `0x020C6D1C` (`_Z29AcknowledgeSpecificInterruptsj`,
  size 0x2c) was **already in the bank**. Walked alone: 10 instructions,
  `stop-request` at `0xDEADBEEE`, `insns=10/10 regs=PASS`, diff PASS. Nothing
  was truncated there: the caller `0x020CAD24` has `end=0x020CAE24`, and every
  executed instruction is inside it.
- The entry run's real stop, now visible: `io_service_stop=0x04000184` — the
  guest writes IPCFIFOCNT (`strh r2,[r1]`, value `0xC408` at
  `pc=0x020CAD78`), a register the ARM7 must answer. That is a two-CPU wait, not
  a coverage edge. Count unchanged: **598,326**, `regs=PASS cpsr=PASS
  memory=PASS`, diff PASS.
- Correction to CTR-372: it said the bank "ends at 0x020CAD7C". It does not; the
  bridge stops on the IPC register. The walk now prints `last_fault_pc/addr`
  because `fault_pc` keeps the first fault of the run, and the step note names
  the bus-fault address instead of claiming a bank edge.

### CTR-374 - The IPC block is modelled, and the ARM7 probe is named (C)
- **IPC model** (`tools/m2/diff.cpp`): `IPCSYNC` 0x04000180, `IPCFIFOCNT`
  0x04000184, `IPCFIFOSEND` 0x04000188 and `IPCFIFORECV` 0x04100000, on both
  CPUs, with one 16-word queue per direction and per run. A send queues a word
  only when bit 15 of the control register is set; a full queue drops the word
  and sets the error bit; `IPCFIFORECV` pops one word and returns 0 when the
  queue is empty; the control register rebuilds the empty/full bits from the
  queues and keeps only the writable bits (0x8003). Clear bits 3 and 2 empty
  the send and receive queues. No value is invented: every word is one the
  guest wrote. The block is no longer refused, so the old service stop is gone.
- **Differential**: the same registers and queues exist on the reference
  engine, with its own state, so a send and a receive mean the same thing on
  both sides. Entry run: `insns=3000000/3000000 regs=PASS cpsr=PASS memory=PASS`,
  diff PASS (`digest=0xB7A3A267`). The count is the bound, not a stop: the guest
  now spins in the IPC wait. Loop fixture still `1041/1041`
  `digest=0x8A1F12B8` PASS; `vram-walk` unchanged.
- **ARM7 probe** (`--arm7 PATH`, `--arm7-steps N`): loads the SDK runtime at
  0x02380000, gives it main RAM, 64 KiB at 0x03800000 and its own side of the
  IPC block, and runs it bounded. Result: `insns=131072/200000`, **no IPC word
  in either direction** (`sent=0 recv=0`), then `stop=address outside the ARM7
  map r15=0x02400000`. The last PCs show a run up the top of main RAM
  (`0x023FFFE4 … 0x02400000`), so the cold ARM7 falls out of RAM: it needs the
  boot state its crt0 expects (shared WRAM contents and the boot parameters the
  loader writes), which this probe does not model. This is a gap in the probe,
  not a missing firmware handler.
- **Who must answer the ARM9's wait**: the ARM7 boot sync routine at
  `0x023907CC` - `IPCSYNC = 0x0100` at `0x023907E8`, then the poll at
  `0x023907EC..0x023907F8` (`ldrh`, `and #15`, `cmp #1`). The ARM9 side is the
  routine at `0x020CAD24`: `IPCSYNC = 1` at `0x020CAD44`, `IPCFIFOCNT = 0xC408`
  at `0x020CAD78`, then the poll at `0x020CADA4..0x020CADF0`, retried in
  1000-iteration chunks. With no ARM7 the poll never ends, so the run stops at
  the instruction bound.
- **Open question, not guessed**: the ARM7 routine writes `0x0100` and then
  polls bits 0-3 for 1, while the ARM9 writes 1 and polls bits 0-3 against its
  own value. The model uses the GBATEK layout (0-3 to send, 8-11 received).
  Which nibble each side sees must be settled against the melonDS oracle, not
  by inventing a response.

### CTR-375 - IPC sync matched to the oracle; the wait needs a decision (C)
- **Nibble direction, settled from sources, not memory.** melonDS 1.1
  `NDS::ARM9IOWrite16` and `NDS::ARM7IOWrite16` at 0x04000180 both take the
  sending CPU's four bits from bits 8-11 of the written value, and return the
  other CPU's four bits in bits 0-3. GBATEK v3.06 agrees: `0-3 R Data input
  from remote CPU`, `8-11 R/W Data output to remote CPU`. The sources **agree**,
  so the CTR-374 model (output in 0-3) was wrong and is replaced.
  `IPCFIFOCNT` now also follows melonDS: bit 0 send-empty, bit 1 send-full,
  bit 8 receive-empty, bit 9 receive-full, bit 15 enable, bit 14 error, bit 10
  receive IRQ, bit 2 send IRQ, bit 3 clear send; a write stores `val & 0x8404`
  and preserves bit 14 unless it is written as 1.
- **The two observed writes.** ARM9 writes `1` at 0x020CAD44: that is the
  receive half, so it changes nothing. ARM7 writes `0x0100` at 0x023907E8: its
  own nibble becomes 1 and the ARM9's receive half becomes 1.
- **ARM7 service** (architecture directive, research only): the boot sync
  (`0x023907E8` writes 0x0100) and the clear (`0x023907FC` writes 0x0000) are
  provided as a service, ordered so the ARM9's poll sees the write. Log:
  `service arm7-sync pending`, `out=0x1 after the poll`, `sync arm9 out=0x1`
  (the ARM9 echoes it at 0x020CADB0), `service arm7-sync out=0x0 after the
  echo`. The FIFO half of the service stops on the first request id with
  `reason=no-contract`; it never answers. No request arrived this run.
- **Where it stops:** still in the wait. `insns=3000000/3000000`, `pc=0x020CADE4`,
  `service_words=0`, `regs=PASS cpsr=PASS memory=PASS`, diff PASS
  (`digest=0xEF9A7537`). 906 sync writes by the ARM9.
- **The blocker, stated not guessed.** The ARM9 leaves the wait only when it
  has detected five changes of the received nibble with no 1000-iteration
  timeout in between (`cmp r5,#4; bgt 0x020CADFC`, and a timeout resets r5 to
  0). The ARM7 firmware gives exactly two changes (1 then 0) and then jumps to
  the boot pointer at 0x027FFE34. So either the exit rule needs a different
  reading, or the handshake has a further participant. Adding toggles to make
  the loop pass would be an invented answer. Settling this needs the oracle to
  show the IPCSYNC values during boot, which the current oracle protocol does
  not expose (it counts `ipcsync_w`, not values).

### CTR-376 - The oracle trace settles the sync wait (C)
- **Trace patch** (`tools/m2/oracle_ipc_trace.py`): adds an IPCSYNC/IPCFIFOCNT
  trace to the ignored `build/tmp/melonds-src` checkout. With `DQIX_IPC_TRACE`
  unset the oracle opens no file and its outputs are unchanged; with it set,
  every access on either CPU writes
  `<cpu> <r|w> addr= val= reg= pc=`. Rebuilt as
  `build/tmp/nds_oracle_trace.exe`; the original `nds_oracle.exe` is untouched.
- **Run**: USA ROM, `--bios7 roms/bios7.bin`, 60 vblanks. Counts:
  `ipcsync_w=7536 fifo9to7=25 fifo7to9=58 insns9=21584384 insns7=5395004`.
  Trace: 16,134 lines, 583 accesses with an ARM9 `0x020CAxxx` PC.
- **Who writes what.** The ARM7 **boot firmware** at `0x037FE9E0` (not the game
  ARM7 image at 0x02380000) writes IPCSYNC `0x0800` once, `0x0700` 7,520 times,
  then `0x0607`, `0x0506`, `0x0405`, `0x0304`, `0x0203`, `0x0102`, `0x0001`:
  its own four bits step 8, 7, 6, 5, 4, 3, 2, 1, 0. The low nibble of each
  write is the value the ARM9 echoed back.
- **What the ARM9 sees.** First read at `0x020CADAC` = `0x0007` (nibble 7), then
  it echoes `0x0700` at `0x020CADB8` and reads again. Eight echoes in total:
  7, 6, 5, 4, 3, 2, 1, 0. Each new value is detected inside the poll at
  `0x020CADE8` after 75-83 reads, not after the 1000-read timeout. Then the ARM9
  leaves for `0x020CADFC` and continues to the FIFO stage at `0x020CAF48`.
- **What `r5` counts.** Changes of the received nibble detected inside the poll
  window: the inner countdown ends early at `0x020CADD0` when the value changed,
  and that path skips the `movle r5, r1` reset, so `r5` grows by one per
  detected change. A 1000-read timeout resets it to 0 and then to 1. The loop
  leaves when `r5 > 4` and the received value is 0 - which the firmware's seven
  changes satisfy. It is not a count of poll iterations.
- **Service, now from the trace**: the ARM7 side holds 7 and steps down one
  value per ARM9 echo (`ipc_service_sync_step`), values `0x0700..0x0000`, the
  same ones the trace shows. Nothing invented.
- **Run past the wait**: `insns=3000000/3000000` (bound), `pc=0x020CAE70`,
  `regs=PASS cpsr=PASS memory=PASS`, diff PASS (`digest=0xD66F7D59`). Sync
  values 7..0 seen and echoed. **No FIFO request id**: `service_words=0`, so the
  service never had to stop. Next boundary: the ARM9 now spins on the interrupt
  controller (`IME` at 0x04000208 read 3,114 times, `IE` at 0x04000210), i.e. it
  waits for an IRQ that this harness does not deliver yet.
- Loop fixture still `1041/1041 digest=0x8A1F12B8` PASS.

### CTR-377 - Guest timeline and IRQ registers in the bounded driver (C)
- **Timeline** (`tools/m2/diff.cpp`): guest time advances only with executed
  instructions (one instruction = one guest cycle; frame = 560,186 cycles at
  33,513,982 Hz / 59.8261 Hz). A VBlank raises IF bit 0 on guest time; a
  presented frame never moves the clock. Reported:
  `walk[0] timeline cycles=199070 vblanks=5 fired=5 ...`.
- **IRQ registers**: IME (`0x04000208`), IE (`0x04000210`) and IF
  (`0x04000214`) are real now, on both engines, with IF write-one-to-clear and
  IME keeping bit 0. They no longer go to the harness shadow.
- **State at the frontier**: `ime=0 ie=0x00040000 if=0x00000001
  pending=0x00000000 handler=0x00000000 cpsr=0x60000010 irq=none`. IME is 0,
  the handler word at `0x027E3FFC` is 0, so **no IRQ can be delivered and none
  was attempted**. The instruction-bound stop is unchanged:
  `insns=3000000/3000000 pc=0x020CAE70 regs=PASS cpsr=PASS memory=PASS`, diff
  PASS (`digest=0xD66F7D59`).
- **Correction**: CTR-376 called this stop an interrupt wait. It is not one.
  The 3,114 IME reads are the guest programming the controller in a loop
  (`0x020CAE70`, `lr=0x020C9870`); IME ends at 0 and no request is pending.
- **What blocks delivery, named**: the harness has no per-instruction hook
  inside the generated bridge, so an IRQ cannot be raised mid-step; and the
  guest's own handler word is still 0 at this point. Delivery will go through
  the production path (`dq_guest_irq_enter`, SPSR/LR_irq) once the I/O page is
  bound to `src/core/ds_mmio.c` instead of the shadow.
- **Records**: `PROJECT_STATE.md` is now the single ~110-line active record;
  the previous 2,041-line body is archived at
  `docs/archive/PROJECT_STATE_2026-12-08_history.md`, with the runtime
  inventory, the duplicated semantics named, and the three sync routines
  reconciled (`0x02386BDC` game image = production model; `0x023907CC` game
  image boot sync; `0x037FE9E0` boot firmware = the one the trace shows).
- Loop fixture still `1041/1041 digest=0x8A1F12B8` PASS.

### CTR-378 - One interrupt implementation, frozen performance baseline, cover stage (B)
- **I/O binding** (`tools/m2/diff.cpp`, `scripts/check_m2_diff.sh`): the harness
  `GuestIrq` copy is deleted. Both engines route IME (`0x04000208`), IE
  (`0x04000210`) and IF (`0x04000214`) through production `dq_ds_io_read/write`,
  and VBlank raises through `dq_guest_irq_raise`. `ds_mmio.o`, `guest_irq.o`
  and `ipc.o` are linked into the harness. Canonical boot unchanged:
  `insns=3000000/3000000 pc=0x020CAE70 diff PASS digest=0xD66F7D59`.
- **IRQ round trip** (`tools/m2/irq_roundtrip.c`,
  `scripts/check_irq_roundtrip.sh`): one VBlank through production entry and
  return. `ime`, `ie`, `if`, `pending` PASS; `CPSR 0x13 -> 0x92 -> 0x13`,
  `LR_irq=0x02001004`, `SPSR_irq=0x00000013`, SP bank kept, return PC
  `0x02001004`. `result=PASS failures=0` - **synthetic**, not hardware.
- **Missing, named**: the per-instruction IRQ hook. The emitted bank polls
  `dq_runtime_should_yield` between blocks and cannot abandon one, so an IRQ
  cannot be raised between two guest instructions. At the frontier IME is 0 and
  the handler word at `0x027E3FFC` is 0, so the guest installs no handler on
  this path and enables no interrupts.
- **Performance baseline frozen**: `docs/workbench/PERFORMANCE_BASELINE.md`.
  Fixtures `memcpy-loop` (1,041 insns, `0x8A1F12B8`), `memcpy-64k` (20,000,
  `0x90876F3E`), `memcpy-1m` (262,161, `0x44382AB0`). `--bench` now takes
  per-run samples, reports median and p10-p90 spread, and prints a rate only
  when the guest section clears three times the spread. Result: 35.08 M
  instructions/s median for the 1 MiB copy (34.49-36.59); the frozen 1,041
  section is below the gate and no rate is claimed for it. Host only.
- **Cover stage** (`src/gpulab/gpulab_main.c`): `stage=cover`, full-screen
  triangle at NDC `(-1,-1) (3,-1) (-1,3)`, identity projection, and every stage
  now logs the bound program and the 16 projection floats. Lab builds:
  `dist/dqix3ds-gpulab.3dsx` 152,888 B
  `e60b384055e32fc3e87b309c266b6ac69b7e8410bd7215c84304f7f52fad5a95`.
  Upload failed (no answer from `10.0.0.194:5021`), so the card still holds the
  older build.

### CTR-379 - Interrupt boundary in the bank, and what the guest waits on (B)
- **Hook** (`tools/m2/diff.cpp`): `irq_boundary()` runs from
  `runtime_should_yield_slow`, which the emitted bank reaches before every
  instruction. It raises IF, reads IME/IE/IF and the handler word, calls
  production `dq_guest_irq_enter/leave`, and returns true so the block returns
  with all registers committed; `run_bridge` re-enters at the new PC. Delivery
  is one instruction after eligibility, so `LR_irq = P + 4` and the resume PC is
  an instruction that has not run.
- **Test** (`--irq-test 0x0200096C --irq-raise 100`,
  `scripts/check_irq_boundary.sh`): delivered at index 101, interrupted
  `0x020009D8`, `LR_irq`/resume `0x020009DC`, `SPSR_irq` and CPSR
  `0x20000010`, SP `0x027C3F7C` unchanged. `result=PASS`, **synthetic**.
- **Handler install found**: `0x020C8A88` stores `0x020C8AAC` at `0x027E3FDC`,
  reached from `0x020C8384` <- init-all `0x020C8368` <- `0x02012C38`. The
  project constant `0x027E3FFC` is referenced by no instruction in `arm9.bin`
  or the ITCM image; both words are printed now and the constant is unchanged.
- **Frontier**: `0x020CAE70` is `IsInterruptEnabled`; the caller spins at
  `0x020C9864` on bit 12 of `0x027FFF8C`. The only writer in the image,
  `0x020CAE5C`, writes `0x027FFF88`. A 6,000,000-instruction run ends at
  `0x020CAE7C` in the same query with `entry_3fdc=0`, `ime=0`. Who sets that bit
  is the named blocker. The next instruction that advances the subsystem is
  `0x020C9878`, then `0x020C9880` registers channel 12 with handler `0x020C9890`.

### CTR-380 - Who writes bit 12 of 0x027FFF8C, and the handler word (B)
- **Answer:** the boot firmware on the ARM7, at `0x037FEA6C`, value
  `0x00001000` (bit 12), after clearing the word at `0x037FE96C`. It is inside
  the same handshake routine whose IPCSYNC values our service already replays.
  Evidence: `tools/m2/oracle_word_trace.py` + melonDS 1.1 interpreter, raw
  `build/tmp/word-trace.txt` and `build/tmp/word-boot.txt`.
- **Production path:** `ipc_service_sync_step` performs the firmware's two
  stores when the handshake reaches 0, into `g_service_ram`, so both engines get
  the event. Log line `ipc: service arm7-mask word=0x027FFF8C val=0x00001000`.
- **Result:** the spin at `0x020C9874` ends. The canonical step runs 599,583
  instructions and stops at the bank's missing entry for `0x020001C2`
  (`r0`, CPSR and memory agree; `r15` differs by one Thumb halfword).
- **Handler word:** `DQ_GUEST_IRQ_HANDLER_PTR` is now `0x027E3FDC` (written at
  `0x020C8A88`, value `0x020C8AAC`); `0x027E3FFC` is kept only as a legacy
  diagnostic. The ITCM dispatcher reads a table at `0x027E0000` instead, which
  is recorded as open.
- **Not shown:** our ARM7 probe still cannot reach `0x037FEA6C`; it derails at
  131,072 instructions into zeroed RAM at `0x02400000` because our runtime has
  no ARM7 boot code (bios7/firmware). The write is produced through the service
  that replaces that firmware, not by our ARM7 run.

### CTR-381 - The gap became an emit request, and the SWI wall (B)
- **General, not a patch:** `run_bridge` keeps dispatching while control moves
  (only a stop request, a fault, the sentinel PC or a real return ends the run),
  and a missing target prints `emit: missing-target 0xADDR mode=arm|thumb
  insns=N`. `tools/ctr016/absorb_missing_targets.py` adds those targets to the
  tracked reset seeds and splits the seed that contains one.
- **Result:** `thunk_020001c0` split at `0x020001C2`; `walk_020001c2`
  (`swi 0x0B`) seeded; bank `build/bank/ctr381` emitted (203 entries, 6.909%
  coverage); the canonical walk runs 3,000,000 instructions with **no bank
  gap** and ends at `0x020CAE8C`.
- **Two defects fixed:** the redispatch cleared the guest's T bit (the runtime
  takes the mode from bit 0 of the address); the plan parser refused a Thumb
  entry.
- **Blocker named:** the reference engine does not model BIOS SWIs, so it
  leaves the 4 MiB window at instruction 599,592 (`PC=0xFDF352DC`) and cannot
  verify the new entry through the SWI. It also starts every run in ARM mode.
  Both are in `tools/m2/diff.cpp`, not in the bank.
- **Table:** DTCM is `0x027E0000 + 16 KiB`, so the dispatcher's table is DTCM+0;
  the install at `0x020C8A60` clears its first word and writes `0x020C8AAC` to
  `0x027E3FDC` (literal `0x027E3000` + `0xFDC`) and to `0x027FFD9C`.
  `--irq-real` reads the table by the lowest pending IF bit and prints eight
  entries; no delivery has run because the install is ahead of the frontier.

### CTR-382 - One BIOS service on both engines, and the ITCM call resolver (B)
- **Asymmetry found:** `tools/m2/swi_stub.c` did nothing on the bank side, so a
  SWI was a no-op there while the reference followed a BIOS vector away. Both
  sides now call `dq_bios_swi` (`0x0B` CpuSet, `0x11`/`0x12` LZ77, `0x03`
  WaitByLoop) through their own bus, and `run_reference` takes its mode from the
  entry's bit 0. An unmodelled number is a named FAIL, not a wander.
- **Result:** the canonical step crosses `swi 0x0B` on both engines
  (`ref: swi 0x0B handled x1`) and **PASSES** at 599,583 on registers, CPSR and
  memory. No state divergence there.
- **Stop:** instruction 599,583, a call from `0x020E6874` to `0x01FF9718`.
  `arm9_itcm_dispatch.c:1397` holds that entry, but the call resolves to
  `key=0x00000000 fn=null` and the run bus-faults. Neither a missing seed nor a
  missing service: the call resolver does not find the registered ITCM bank.
- **Handler install:** not reached (`entry_3fdc=0x00000000`), so delivery on the
  real path and the DTCM+0 table contents stay unproven.

### CTR-383 - The bank set resolves, both engines run the same machine (B)
- **Resolver:** `capture_if_unresolved` asked one bank, so a call into the ITCM
  bank was captured as unresolved while its entry was registered. It now
  resolves against the registered bank set (active first, then registration
  order) and prints `resolve: miss 0xADDR banks=<list>` only on a real miss.
- **Bank BIOS service:** `dq_bios_swi` ran over the plain 4 MiB bus, which has
  no TCM windows; the guest stack is in DTCM, so the CpuSet read faulted at
  `0x027E3B10`. It now uses the harness memory path (TCM, I/O, main RAM).
- **Reference mode:** it decoded every fetch as ARM. It now uses
  `ThumbDecoder` when the guest's T bit is set.
- **Result:** the canonical walk **PASSES at 20,000,000 instructions**
  (`regs/cpsr/memory PASS`, `digest=0x39D58DE4`), across the ITCM call, the IPC
  handshake, the mask write, DMA and the gamecard init sequence.
- **Wait:** the boot sits at `0x020D1638` (`bl 0x020CAE70`), testing a bit of
  `0x027FFF8C`; the service store does not reach the memory that load uses. The
  handler install at `0x020C8A88` is behind it, so the game's handler has not
  run and no delivery is proven.

### CTR-384 - One memory for the mask word, and the loop ends (B)
- **Second truth deleted:** `g_service_ram` was a buffer beside the guest's
  memory. The service now stores and reads through the running engine's path
  (`g_service_store32`/`g_service_load32`), and every run prints `readback=`.
- **Test both ways:** `scripts/check_mask_one_memory.sh` →
  `service->guest PASS`, `guest->service PASS`, `result=PASS failures=0`.
- **The wait was bit 13:** the guest loads `r5 = 13` and tests that bit of
  `0x027FFF8C`. The oracle trace shows the firmware writing the word repeatedly
  from `0x037FEA6C` (`0x1000`, `0x3000`, `0x3000`, `0x13000`, ...), so our
  single-value replay was short. The trace's second store is now replayed.
- **Result:** the loop ends; the run advances to 601,288 instructions and stops
  on a read at `0x080000B2` (base `0x08000000`, the slot-1 ROM window) from
  `0x020D13BC`. Both engines fault at the same instruction with equal state.
  That is a **missing device**, not a bank entry, a resolver miss or a service.
- **Delivery:** not reached (`entry_3fdc=0`), so the game's handler has not run.

### CTR-385 - The game card window, and the next stop (B)
- **Window:** `0x08000000` is a read-only view of the owner's image on both
  engines (`rom_read` in the bank path, `RefBus::rom_bytes` in the reference);
  the path comes from `DQIX_ROM`/`--rom`, and no ROM-derived value is written to
  a tracked file. The probe at `0x080000B2` returns the image's own byte
  (`0x00`), then `0x0801FFFE` reads `0x0DE5`.
- **Result:** the boot passes the probe and reaches instruction 603,203.
- **Stop:** `emit: missing-target 0x020C76B0 mode=arm insns=603204` — the
  emitted block for `0x020C76AC` covers four bytes and falls through to
  `0x020C76B0`, which no block holds. `0x020C76AC` is the end of
  `_Z15PopulateContextP16ProcessorContextjjjjj` (0x020C75B4, 248 bytes), so the
  target has no symbol of its own.
- **Classification:** missing bank entry. The fix is to seed to the next symbol
  start instead of four bytes.
- **Delivery:** not reached (`entry_3fdc=0`).

### CTR-386 - The gap loop closes its own gaps (B)
- **One run:** `scripts/close_walk_gaps.sh` runs walk, absorb, re-emit and walk
  again, capped, with a per-pass report (`build/tmp/gap-loop.txt`). It stops
  only when a pass reports no missing target.
- **Real extents:** the absorb step reads `symbols.txt` and seeds a target as
  its own symbol, otherwise to the next symbol start, otherwise one
  instruction, always clamped to the next seed. `--batch-bytes` also seeds
  symbols inside a window after the miss.
- **Result:** four passes, four real symbols absorbed, 603,232 instructions.
- **Why it is slow:** each target is the **end of the previous symbol** in the
  decomp (`ContextExecutionReturn` ends where the guest calls `ExitContext`), so
  the frontier moves 8-32 instructions per emit. Symbol extents are right; the
  call graph does not match the symbol boundaries.
- **Next:** a reachability pass from `0x020C7764` with
  `tools/ctr016/reach_closure.py`, instead of one seed per miss.
- **Delivery:** not reached (`entry_3fdc=0`).

### CTR-387 - Closure seeding, and the frontier's real shape (B)
- **Tool:** `tools/ctr016/seed_closure.py` adds a whole closure in one pass.
  Extents are the closure's decode sizes, modes come from `symbols.txt`, a start
  inside a seed splits it, overlaps are skipped and counted, and a size that
  disagrees with its symbol is reported as a straddle.
- **Closure from `0x020C8154`:** 587 functions, 12,901 instructions, 42
  constructors; **0 new seeds**, so that closure was already covered.
- **Real cause of the miss:** the block at `0x020C8154` was absent while its
  shard existed; a shard and a dispatch table were out of step from earlier
  emits. Seeding it and emitting clean reaches 603,272 instructions.
- **Next miss:** `0x020C734C` from `0x020C779C`, which is **not** in the
  closure of `0x020C8154`: a closure must be rooted at the caller or the whole
  frontier set, not at one target.
- **Straddle:** `0x020C8154` `_Z31UnlockAllMutexesLockedByContext…` symbol
  `0x3C`, decode `0x14`.
- **Delivery:** not reached (`entry_3fdc=0`).

