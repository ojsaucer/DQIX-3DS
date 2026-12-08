# Agent queue

## Critical path (owner directive, 2026-12-06)

Priority is impact on playable execution, never task number. The seven
architectural corrections, in order, with current status:

| # | Correction | Status |
| --- | --- | --- |
| 1 | Recompiler expansion and ARM11 throughput | **Floored at 27.4, 2.28x over the worst-case 12.0** (archived CTR-174); PC-passing variants are fast but fail 4 of 46 comparisons. The real gate is `27.4 x guest IPS`, which needs a running scene |
| 2 | Guest ARM946E-S CP15 vs physical ARM11 | **Split implemented-host** (archived CTR-180): guest register file in `cp15_guest.c`, physical side in `host_arm11.c`. Still not installed: `dq_host_arm11_install/apply` are called only from `tests/test_cp15_guest.c`, never by the app. Console values still need OA-019 |
| 3 | ARM7 peer or game-specific service replacement | **Decided: HLE** (archived CTR-173). IPC block modelled (archived CTR-183); the ARM7's command-0x0C registration is supplied as the shared-RAM word it really is (active CTR-194, verified-host) |
| 4 | Guest scheduling, timers, interrupt delivery | **Wired and called** (archived CTR-175/177): `src/ctr/main.c` calls `dq_game_runtime_step` every frame step, and that function executes one bounded bank slice when a bank covers the PC (`src/core/game_runtime.c`). CTR-196 fixed the registration half (`dq_smoke_bank_register()` after the reset-entry step, static descriptor), and CTR-198's console run of the no-bank package proves the loop and the entry on hardware. CTR-199 measured the bank-linked build on hardware (build `9ae2260`, 2026-12-08): 600 steps, **0 executed, 0 instructions**, `irq 0`. The reset bank's `Entry` body ends at `0x0200084C` with `b 0x02000854`, and the bank contains no block there, so every step starts on an uncovered PC. CTR-200 fixed the cause: the pinned exact-size boundary patch had never been applied (`git apply` skipped it inside the extracted tree), so every seed stopped at its first branch; with `patch -p1` the bank has 8,726 rows and `Entry` covers `0x02000800`–`0x02000930`, and a new package (build `7a43dd0`) is on the card. The console then measured it (build `7a43dd0`, 2026-12-08): **385,648 guest instructions retired** in one slice (585,648 counting the entry run's 200,000), then the guest reaches `0x01FF96D4` — the first target outside the ARM9 bank, in ITCM code — and every later step starts on an uncovered PC. CTR-201 then emitted, linked and registered both banks (ARM9 8,726 rows, ITCM 1,399) and capped a step at 4,096 instructions; the two-bank gate retires its full 2,000,000-instruction budget and parks at `0x020C9D58` with `ime=1`, `ie=0x00040000`, `if=0` — a bounded interrupt wait, which is now the blocker (objective 4, IRQ boundary). The `guest` object names `pc`, `mode`, `fault`, `fault_pc` and `slice_us`. CTR-202 is the OA-027 report: 600/600 steps, 2,457,600 instructions, `pc 0x020CADD8`, no fault, 0 dropped frames, 2.005 M instructions/s at 0.499 µs/insn. Per-instruction cost is now the blocker (~17× short of real time at full budget), so the next task is objective 5. CTR-203 did the first half: `guest.banks` now counts dispatches per bank ("both banks ran" is read from counters, not inferred), `guest.dispatches` gives instructions per block entry, and `tools/ctr016/check_emitted_bank_cost.sh` shows the shipped bank is the **stock scaffolding** shape on all 10,125 instructions (counter, yield check, hook check, code timing, tick) — the CTR-170/171 lean transforms (55.3, then 27.5) were probe-bank experiments never carried into the emit path. Also found: the bank lookup is a linear scan over 8,726/1,399 rows although the table is sorted. CTR-204 then measured dispatch frequency on the gate's generated run: 593 entries for 2,000,000 instructions, i.e. **3,373 instructions per dispatch**, so the scan is ~1 % of the cost and is not worth touching yet. Instead the frame's idle budget went into guest work: the per-step cap rose from 4,096 to **16,384** instructions (~8.2 ms of a 16.75 ms frame) for 4× progress per frame, pending OA-029's frame numbers. Next: the emitted per-instruction body (counter, timing, yield check) is where the 0.499 µs lives, so the next engineering step is one semantics-preserving emitter transform measured against the 2M-instruction differential gate. CTR-205 then found and named the actual stall at the reset boundary: the guest's synchronous DMA reads the card's ROM header at `0x08000080`, the bus refuses it (`refused=access at=0x08000080 w=0`), enable never clears and the guest spins at `0x020C9D58`; with the card mapped (`--card`) both banks run the **whole reset path to a terminal stop in 600,262 instructions, every comparison PASS**. So the next structural task is a card window in the runtime/console package (data-source decision: owner-supplied ROM file on SD, never in the package), not another bank |
| 5 | Shared runtime against the melonDS oracle | Oracle frontend built (M2-113, recorded in this file below and in `docs/architecture/M2_ORACLE.md`, not in `TASKS.md`); needs a native run to compare |
| 6 | CPU speed comparison | Answered by the expansion measurement in `TASKS.md`: real-time needs at most `host_clock / guest_clock` host instructions per guest instruction, **4.0 at 268 MHz and 12.0 at 804 MHz**, and archived CTR-171/174 divide by that 12.0 budget. Any record that compares clocks without that ratio is wrong |
| 7 | Speed-control / battle acceleration research | **All 85 sites classified** (archived CTR-176): one simulation site at `0x02049964` rules out global scaling; ov025's 20 battle-pacing gates are the convertible set. 24 sites still need runtime tracing |

Table provenance (2026-12-08): the ids marked *archived* (CTR-171/173/174/175/176/177/180/183) are headings in `docs/archive/TASKS_COMPLETED.md`, not in `TASKS.md`; `TASKS.md` has since reused CTR-167/173/174/175/176 for unrelated newer entries (smoke-binary withdrawal, GPU tiling, framebuffer format, sprite hardware run, build stamp), so an unqualified CTR number here means the archived task (CTR-171 is a collision too: its active `TASKS.md` heading is the FTP card transfer). CTR-194 is the only id in this table that names the same work on both sides; CTR-195, also active, is the THUMB BIOS-thunk harness task and is not one of the seven corrections.

**TOOL-1 (accepted, 2026-12-07): the DQ9 code-intelligence server is local and
usable.** `dq9-code` v4 (clangd 23.1.0 + ripgrep) lives in the git-ignored
`.tools/dq9/`, queried through `tools/dq9-code.sh`; both downloaded packages and
the clangd archive matched their published SHA-256 digests, and the Windows
build cannot read the Linux-compressed caches, so the USA index was regenerated
locally. Capabilities, limits and the Phase-4 cross-check table are in
`docs/tools/DQ9_CODE_INTEL.md`; usage rules are in AGENTS.md. Use it for
semantic questions (references, calls, types, returns, locals) before broad
`rg`/disassembly work; addresses still come from `config/usa/arm9/symbols.txt`.

**M2-209 (done, 2026-12-07): the GitHub backup restores to a passing suite.**
A fresh clone of `origin` (`7636155`) rebuilt and re-checked in a temp folder:
index identical to this working copy (328 entries), `git fsck --full --strict`
clean, no dirty or untracked path, then **274,374 checks / 0 failures** and
**622 tests OK (29 skipped)**, `records-artifacts: PASS`, and
`sha256sum -c dist/SHA256SUMS` 4/4 OK — after the two documented external steps
(the four pinned devkitPro checkouts and the pinned ndsrecomp checkout with its
submodules). The recipe and the boundary (game image, `references/`, `build/`
stay local) are in `PROJECT_STATE.md` under "Backup and restore".
The proof found and fixed three clone-only defects: the two M2 smoke packages
were named by the records and `dist/SHA256SUMS` but git-ignored; the manifest
came back CRLF under a Windows `core.autocrlf` checkout; and four tests built
their helper with an absolute `make` target that has no rule before the binary
exists. The smoke packages and the linked `dqix3ds.elf` are tracked, and
`.gitattributes` pins the manifest to LF and marks the packages binary.

**M2-208 (done, 2026-12-07): VRAM bank control, and one register model for
both sides.** `VRAMCNT_A..H` is one 8-byte, stored/read-back region in
`ds_mmio.c` (no bank mapping, no address redirection); `dq_ds_io_read/write`
expose the same handler table `dq_ds_io_attach` gives the runtime bus, and the
CTR-016 harness answers every byte, halfword and word through it — its own
timer/IME/IE/IF/IPC/DMA/EXMEMCNT copies are deleted. The run passes the write
that used to stop it: **599,595 instructions**, all comparisons PASS
(`599595/599595`), 586 dispatch entries, `misses=0`, stop
`service boundary: swi=0x0B at=0x020001C0 pc=0x020001C2`. I/O regions 10 -> 11
(`io=13`), bus table 12 -> 16 slots. Two defects fell out of the consolidation:
byte stores never reached the device model (they went to main RAM or the
unmapped scratch), and the `speedup_enabled` comparison in `src/ctr/sys.c`
accepted an unchanged rate — the exact signature of a failed speedup request.

**M2-210 (done, 2026-12-07): CpuSet runs and the path continues past the BIOS
thunk.** `dq_bios_swi` (`src/core/guest_bios.c`, host-tested) implements
`swi 0x0B` with the documented control word (count 0-20, 32-bit bit 24, fill bit
26) over the guest bus; an unmodelled SWI still stops at the boundary. The
emitter ends a function at its SWI, so after a handled service `runtime_swi`
resumes the same bank entry at the return address: the thunk's `bx lr` then
executes for real (targeted run: 9/9 instructions, all comparisons PASS).

**M2-206 (done, 2026-12-07): bound a wait and name where it waits.**
`runtime_should_yield_slow()` enforces the reference's 2,000,000-step limit on
the generated side and reports `step limit: insns=... pc=...`; both sides stay
comparable under the same bound (`2000000/2000000`, state identical,
`completion=FAIL`). The bound's PC turned out to be a `bx lr`, not a loop: a
temporary histogram of call sites by return address showed **107,720 calls from
`0x020D1640`**, the loop that waits for bit 13 of `0x027FFF8C`
(`IsIPCCommandHandlerRegistered(13, side 1)`) before registering its own handler
13. The port seeds bit 12 only, so that wait can never clear.

**M2-211 (done, 2026-12-07): command 13 is a start-up event channel; the path
completes.** `func_020d15fc` waits for the ARM7's registration of id 13, then
registers its own handler 13 (`0x020d18a4`), runs `func_020d16b0`, re-registers
13 with `0x020d18d0` and registers 17. The ARM9 handler tests the low six bits
of its argument: `1` clears `0x0211214C`, `17` runs the `0x02112160+0x18`
callback — a cross-CPU event channel, not a call the port has to answer. The
side-1 mask now supplies bits 12 and 13 from the ARM7's own registration sites;
16/17 are not claimed because no reached ARM9 path polls them. Gate: exit 0,
`PASS` at 599,698 instructions, stop `unmapped io: addr=0x04000300`.

**M2-212 (done, 2026-12-07): `0x04000300` is `POSTFLG`, and the path completes.**
GBATEK: bit 0 `0 = boot in progress, 1 = boot complete`, bits 2-7 zero, bit 1
read/writeable, bit 0 latches until reset; the guest reads it as a halfword and
returns early while bit 0 is clear. Modelled as two bytes in `ds_mmio` (`POSTFLG`
latched and seeded `0x01`, `HALTCNT` write-only at `+1`), with the same seed in
`dq_game_runtime_init` and the harness fixture. Gate: exit 0, `PASS` at 599,773
instructions, `sentinel=1`. The earlier label `POWCNT2` in the records was wrong
and is corrected.

**M2-222 (blocked by design, ADR-015): the last stop is the ARM7 IPC wait.** The
path sends IPC command 0xD (`func_020d1564.cpp:10`) and waits on
`data_0211214c` (`func_020d16b0.cpp:125`), which only the IPC command-0xD
handler sets (`func_020d18a4.cpp:13-14`) from the FIFO-receive IRQ
(`IPC.cpp:80,162-199`). M2 has no exception entry and no ARM7 peer, and ADR-015
puts both in M3. Do not inject the flag, special-case the loop, or retire the
Thumb wrapper in the harness (tried; reverted). The gate's 601,346-instruction
stop at the `WaitByLoop` call is M2's boundary.

**M2-221 (done, 2026-12-07): the harness maps the ARM9 BIOS.** `--bios9` maps
the owner's 4 KiB `bios9.bin` at `0xFFFF0000` read-only (`bios9:
mapped=0xFFFF0000+4096`); the gate passes at 601,346 instructions and the stop
moved past the BIOS read to `0x02000466`.

**M2-220 (done, 2026-12-07): the card window is the whole ROM, and the header
check passes.** `--card` maps the owner's ROM at `0x08000000` and reports
`card: header=0x08000000+268435456`. `func_020d135c`'s validity check reads
`*(u16*)0x0801FFFE` on its non-DSi path, so the 0x200-byte window was the
defect. Gate: 600,262 instructions both sides, 601 entries, `misses=0`,
`dma: transfers=1 units=32 refusals=1`; stop moved to `0xFFFF0020`.

**M2-219 (done, 2026-12-07): the release half of the GBA-bus pair, and a harness
defect it exposed.** `_Z21InternalReleaseGBABust` (0x020C6F94) -> stop
`0x020C6FF8` = `_Z18MarkGBABusReleasedv` (314 seeds, 599,935 instructions both
sides); seeding the release callback (315) -> 600,154 both sides, 598 entries.
The first 315-seed run failed because the generated bank's `NdsBus` methods
didn't consult the card window (only the interpreter bus and the DMA callbacks
did): generated reads of `0x080000B2` returned zero and the sides diverged at
`0x020D13F4` (600,154 vs 600,146, `gen r0=0` vs `ref r0=0x08000000`). Fixed in
`harness.cpp`; the re-run matches.

**M2-218 (done, 2026-12-07): the cartridge header is a read-only window.** The
reset path's first DMA is `DMAMemcpySynchronous16Bit(1, 0x08000080, 0x02112200,
0x40)` at `0x020D1760` inside `func_020d16b0`: 64 bytes from the cartridge header
into main RAM. `--card ROM` (`DQIX_ROM`) now maps the first 0x200 bytes of the
owner's ROM read-only at `0x08000000` in the harness and the gate; bus and DMA
reads hit it, card writes and card-targeted DMAs are refused and recorded, and
no `--card` keeps the old refusal by construction. The transfer retires
(`dma: transfers=1 units=32 refusals=1`) and the run leaves the wait at
`0x020C9D58` for `0x020C6F94`. The runtime is unchanged and has no card window.

**M2-217 (done, 2026-12-07): immediate-start DMA retires honestly.**
`dq_ds_io` takes memory accessors; an enable edge on an immediate-start channel
copies CNT_L units (16/32-bit, increment/decrement/fixed per GBATEK CNT_H bits
5-8) and clears enable.

**M2-216 (done, 2026-12-07): the `sentinel=1` reading was wrong.** It was the
stop-dispatch counter, not a return to `kSentinel`: the derived stop was the
unseeded `_Z18MarkGBABusAcquiredv` (`0x020C6FE0`), the GBA-bus-acquired callback.
Seeded (312 -> 313); the path passes the gamecard/GBA lock callbacks and reaches
the DMA. The crt0's `bx r1` (`r1=0x02000C9C`) never returns to the harness.

**M2-213 (done, 2026-12-07): the `reset` bank links on target.** `runtime_swi`
lives in `src/m2/smoke_bank.c`, over the application bus and the port's
`dq_bios_swi`, resuming at `R15` with the THUMB rule; `make BANK=build/bank/reset`
links 327,160 B / 2,417,208 B with 312 + 38 generated functions. The resume path
is verified structurally and by the harness's twin, never executed.

**M2-214 (done, 2026-12-07): the animation-speed mechanism, off, and the claim
refuted.** `anim_speed.{c,h}` is applied in `dq_game_runtime_step`; identity
writes nothing, 52 host checks. A non-identity factor is **not**
presentation-only: the four getter callers advance `animationTime_` and set
`animationReachedEnd_`/`animationEnded_`, and overlay 025's actor state machine
advances when those completion flags return nonzero: handler-table entries
`0x021EF548`/`0x021EF5A0`/`0x021EF68C`, i.e. `func_ov025_021e2c34`,
`func_ov025_021e4868` and `func_ov025_021e6f44` (the earlier text called the
table slots "handlers"; the dq9-code symbol query settled it). The hook stays disabled and
experimental.

**M2-215 (boot/title measured; scenes blocked on OA-022): the throughput
number.** The pinned melonDS frontend counts interpreter-dispatched instructions
(`insns9`/`insns7`), clears JIT, and reproduces a savestate window exactly. Boot
to frame 3,000 in fifteen 200-frame windows is recorded in
`docs/measure/DRAGONQUEST_IX_THROUGHPUT.md` (476,369,362 ARM9 / 67,686,668 ARM7
instructions over 50.145 emulated seconds), including a boot burst that ends by
frame ~100 and sustained activity from frame ~875. Those are time windows, not
scenes; overworld/battle/menu/loading still need an owner save.



**M2-207 (done, CTR-195): the THUMB BIOS-call thunk and the SWI boundary.**
`thunk_020001c0` is declared as a constant 4-byte THUMB extent (seeds 311 -> 312,
finder `arm=311 thumb=1`); the reference harness decodes in the CPU's state
(`ThumbDecoder` when `cpu.thumb`), and a BIOS `swi` is a named service boundary
on both sides (`runtime_swi()` now exists in the harness): it records
`swi=0x0B at=0x020001C0`, advances R15 by 2 and stops, with no SVC frame and no
copy result. Verified in a targeted run from the caller: `--start 0x020D12E4
--stop 0x020001C2` -> 8/8 instructions, all comparisons PASS.
The same round removed a false bus model: the harness masked every address onto
main RAM, so the palette clear at `0x05000000` zeroed the cartridge header (and
the thunk), `DISPCNT_SUB` aliased to `0x02001000` and the `VRAMCNT_H` byte to
`0x02000247`. Palette/OAM now come from the port's `dq_ds_vram`, `DISPCNT_SUB`
is a 4-byte read-back register, and an unmodelled address is recorded and stops
the run instead of being aliased. Run: all comparisons PASS at 598,943
instructions (not comparable with CTR-194's 599,594, which was measured under
the aliasing bus).

**M2-206 (queued, tool): bound the generated run so a wait is a reported stop.**
The harness caps only the reference interpreter (2M steps); a wait loop compiled
into the bank never returns to that driver, so the gate hung for 13 minutes of
CPU instead of reporting. Add a bound the generated side cannot escape and a
distinct verdict (for example `step-limit`/`wait` with the polling PC), so a
future hardware wait becomes a measured boundary. Keep the two sides comparable
under the same bound. CTR-194's stop-comparison fix (`g_stop & ~1u`) is
adjacent but separate: it makes an odd THUMB stop reachable, it does not bound
the run.

**M2-205 (done, CTR-194): the ARM7 registration transport is a shared-RAM write.**
The ARM9 never writes the side-1 mask (no instruction in the image uses offset
`0x38C`); the ARM7 writes it directly in shared main RAM — `str r1,[r3,#0x38C]`
at `0x02386C80` (setter `0x02386C48`), cleared at `0x02386B80`, and `0x023865FC`
registers command `0x0C` at `0x02386618`-`0x02386620`. Modelled as
`dq_ipc_peer_command_mask()` (`1u << 0x0C`) written by the fixture and the
runtime; `func_020c983c` re-seeded (seeds 310 -> 311). Run **599,500 -> 599,594**,
PASS, and the path left the wait.

**M2-204 (done, CTR-192): the DMA block is modelled.**
`0x040000B0`-`0x040000DF` is one 48-byte region, stored and read back with no
transfer effect; the run went 598,960 -> **599,018** and now stops on the function
`0x020C9A54`.

**M2-203 (done, CTR-191): the init closure was seeded by call-graph degree.**
42 unseeded closure functions with degree >= 2 were added in one batch
(255 -> 297 seeds), headed by `func_020c9be0` (40 callers), `func_020ca408`
(26), `InvalidateDataCacheRange` (25) and `func_020d16b0` (11 callees). The run
went **598,941 -> 598,960**, left the function chain and stopped on DMA0CNT_H.
The run is inside the init tree that follows gamecard ownership and now stops on
`func_020c9bfc` (`0x020C9BFC`, ARM 0x10), called from `func_020cad00`. Seeding one
function per gate run costs ~8 minutes each, so decode the direct `bl` targets
from the named functions in that tree (root `func_020c8368`, entry of the
sequence that calls `InitializeGamecardBusOwnership`), add every target that has
a decomp symbol extent, and re-run once. Do not invent an extent: a target with
no symbol stays a named refusal until its boundaries are established from the
arm9 image. The new stop is the next objective, and the run should say whether it
is a device or another missing bank entry.

**M2-202 (done, CTR-190): the stop was a function, and three seeds advanced it.**
EXMEMCNT modelling left a dispatch miss at `UnlockGamecardBusLock` (0x020C6EA4).
Seeding it moved the run to `func_020c84b4` (0x020C84B4); seeding that moved it to
`func_020c8a2c`; seeding that plus six named init/CP15 helpers moved it to
`func_020c9bfc`. The run went **598,759 -> 598,846 -> 598,893 -> 598,941** (+182
in total), every comparison PASS at each gate. Seeds 246 -> 255. Also outstanding:
the gamecard lock's second id `0x7F` has no established purpose, and any path
reaching `WaitByLoop` (`0x02000466`, `svc 3`) needs an explicit SWI service rather
than a stub.

**M2-201 (done, CTR-189): EXMEMCNT is modelled, and the stop moved to a function.**
0x04000204 is a ninth I/O region: it stores what the ARM9 writes and returns it
with GBATEK 2.4.3's always-zero bits (8-10, 12) dropped, bit 13 stored rather
than invented, and starts at 0 because no firmware runs. The harness mirrors it,
`device_census.MODELED` mirrors the table, and the region count is 9. The run
goes **598,748 -> 598,759** (+11), all comparisons PASS, and stops on
`UnlockGamecardBusLock` at `0x020C6EA4` — a dispatch miss, not a device.

**M2-200 (done, CTR-187): 0x020C6D7C was `InitializeGamecardBusOwnership`.**
The IPC handshake now completes and the run stops on a **function**, not a
refusal: `0x020C6D7C`, unbanked, with `IE = 0x00040000` set. Identify it from the
decomp symbols, add it to `arm9_reset_seeds.json` with its size and mode, re-run
the gate and report the new stop. When execution later reaches the second ARM7
sync routine (`0x023907EC`, waits for received == 1 then clears IPCSYNC), model
that handshake too.

**M2-199 (done, CTR-185): the ARM7 sync peer came from the game's own firmware.**
The IPC register model exists (CTR-183) but routing it hangs the gate at
`0x020CADEC`: the game waits for a *changing received nibble*, so the ARM7
service must supply the sync handshake, not just FIFO status. Establish what
NitroSDK's PXI init sends (or what an ARM7 firmware trace shows), implement it as
an explicit HLE service with a cited source, then route IPC in the harness and
report the new stop.

**M2-198 (done, CTR-183): IPC block modelled, peer decision outstanding.**
The run now executes 598,326 instructions and stops writing IPCFIFOCNT
(`0x04000184`) inside `ZeroInitializeIPCCommandHandling` (`0x020CAD78`, then
`bl 0x020C6D1C`). Model the IPC block per GBATEK (IPCSYNC, IPCFIFOCNT,
send/receive FIFOs) as the HLE service replacement decided in CTR-173, re-run the
gate, and report the new stop.

**M2-197 (done, CTR-182): the 0x020CAD24 boundary was a missing function, now
seeded.**
After modelling display I/O and installing guest CP15 the reset path reaches
598,175 instructions with no unmapped I/O left, and dispatches to
`r15=0x020CAD24` with `sentinel=1`. Follow that boundary: identify the function
that reached it, why the sentinel (rather than a modelled device) is the
boundary, and what the runtime should do at it. Then re-run the gate and take
up the guest instruction-rate measurement (M2-195).

**M2-196 (done, CTR-181): display I/O modelled, CP15 installed.**
`unmapped io: addr=0x04000000 pc=0x020C38A4` after 597,960 instructions. The
next task is modelling the display I/O registers the game touches at that
boundary (evidence: the instruction at the stop PC and its register use), then
re-running the gate; install `dq_guest_cp15` at runtime init in the same slice,
since both change reset-path behaviour.

**M2-194 (done, CTR-179): the ITCM divergence was two harness defects.**
With `DQIX_ITCM_BIN` linked the generated side and the interpreter disagree on
first state (`r15 gen=0x020C38A4 ref=0x02000408`, `first_mem_diff=0x020F33B0`),
so the ITCM module's generated code or its 0x01FF8000 mapping is wrong. This is
ahead of the IPS measurement: fix the ITCM path, then rerun the reset gate, then
measure guest instruction rate.

**M2-195 (after): measure the game's actual guest instruction rate, then decide.**
The 12.0 budget assumes the guest runs at 1 IPC (67.03 M/s); the real requirement
is `27.4 x guest IPS`. At ~0.7 ARM11 IPC, 27.4 fits only below ~20.5 M guest
instructions/s. Until that number exists, cutting the ratio further is a guess.
The measurement needs a host-executed scene (the melonDS oracle frontend or the
interpreter over a real frame) reporting guest instructions per frame; then
hardware IPS (owner-batched) closes the comparison. In parallel: the fixed-step
loop that calls `dq_ds_io_step`, and the G1 entry that consumes it.

**M2-192 (done, CTR-171): a superblock transform floors at 27.5, 2.29x over the
12.0 budget, so 12.0 is not reachable by transforming generated C.** The next
throughput task is a native lookup-table/dispatch-and-register backend with a
PC-passing entry convention (M2-193), and separately the two real emitter wins
the probe found should be folded into the lean path: remove the leftover
`nds_code_numc`/`runtime_mul_cycles` calls (55.3 -> 45.4) and localize the
instruction counter (45.4 -> 27.9). Those two are tracked code changes, not
probe artifacts, and are the cheapest measurable throughput gain available now.

**M2-191 (done, CTR-170): none of the three lowering cuts helped.** Inline
main-RAM ld/st measured 71.1 (the stock bus is already inline over a registered
fast window), inlined flag setters 58.0 (no lazy work exists — generated code
never reads NZCV), and a register-resident PC is blocked by the runtime's
per-instruction `R[15]` observation (diverges at 2/46). Lean stays at 55.3,
4.6x over budget. **Next: M2-192** — the gap is structural: emit superblocks
with guest registers mapped to host registers, an explicit PC handoff at block
exits instead of a per-instruction store, a register-resident instruction
counter, and block-level timing. Re-measure on the same two workloads against
12.0.

**M2-190 brief (original): measure a lean backend.** Take the wide bank and cut the
per-instruction overhead at the emitter (not by post-processing): no per-insn
PC store, lazy NZCV, inline RAM fast path, block chaining. Target the measured
ratio against the 12.0 budget at 804 MHz and report the per-feature
contribution. This is the gate for whether the project continues on AOT
translation or needs a different execution strategy.

M2-176/177/188/189 remain valid but are **background**: they improve the
diagnostic interpreter and the device map, not the shipping path.


This is the dispatch backlog for the coding agents. The coordinator (the main
agent) reads it at the start of every `orchestrate` turn, picks the lowest open
`M2-###`, spawns one subagent per task with the task's brief, verifies the
evidence it returns, writes the record in `TASKS.md`, and updates the status
here. The owner does not need to name tasks.

Rules that bind every dispatch (see `AGENTS.md`):

- Subagents never edit `TASKS.md`, `PROJECT_STATE.md`, `OWNER_ACTIONS.md` or
  `docs/`. Records are coordinator-owned.
- Every task is **host/compile evidence** unless its brief says otherwise.
  Nothing here is a hardware or game-boot claim.
- No game bytes in tracked files; synthetic fixtures only. Never load, commit
  or upload a ROM, extracted assets, saves or generated game-derived code.
- Never weaken a gate, skip a test or relax an assertion to make a check pass.
  A refusal or a named gap is a result and must be recorded, not worked around.
- Statuses: queued, in progress, blocked, implemented-unverified,
  verified-host, accepted.
- Two tasks that list the same file must not run in the same dispatch.

Backlog state (2026-12-05, after CTR-122): M2-101…M2-112 are done, M2-110
is blocked on the real ARM9 image (OA-016), and the entry stop is measured on
hardware (CTR-122). Off-device work is now the runtime past that stop:
M2-133 (CP15 resolver), M2-136 (class coverage), M2-134 (PSR/multiply/
block transfer) and M2-135 (host reset walk) are done (CTR-123, CTR-125,
CTR-124, CTR-126), so **M2-166 (the IPC peer decision) and a sibling in the
interpreter are dispatchable together**: with the ITCM bank placed the reset
prefix executes 598,325 instructions and stops on the IPCFIFOCNT write at
`0x020CAD78`, and the interpreter still refuses several classes.
None of this waits on hardware: OA-019 now carries a concrete request
(CR1 read/write, CR2, CR3, CR5, CR6 c0-c7, CR9 c1) built from the tools'
own CP15 list, with a console trace as the preferred source — a data
input, not a blocker for the interpreter work. The items at the end need
the owner or hardware.

## M2-112 — App writes the same-run trace document
- Status: **verified-host and verified-hardware, done (CTR-095, CTR-099)**:
  the console ran this build and wrote its own trace, and the gate accepted
  the real same-run pair (`verdict: consistent`, exit 0). Why it was
  needed: the harness validated a trace document but nothing captured one,
  so with only a real report (CTR-094) the gate could never return
  `consistent`.
- Files: `src/ctr/main.c`, `include/dqix3ds/report_digest.h` (read-only),
  new `include/dqix3ds/trace.h`, new `src/core/trace.c`,
  new `tests/test_trace.c`.
- Do not touch: `scripts/check_m2_gate.sh`, `docs/`, records, `tools/azahar`.
- Acceptance: at the end of a run the app writes
  `sdmc:/3ds/dqix3ds/dqix3ds-trace.json` in the gate's `dqix3ds-tracedump`
  schema (schema 1, kind, tool, build_id, workload, device{model, launch,
  memory_mode, clock_mode, display_mode}, frames > 0, digests{cpu,memory,
  render} where present), refusing (by name) to write a trace whose clock
  mode cannot be derived or whose digests are absent; the file is
  deterministic for identical state; a synthetic fixture test covers the
  writer, and the gate then compares the two same-run documents.
- Record: CTR-095.
- Depends on: CTR-091, CTR-094.

Baseline figures to keep green (verified 2026-12-05): `make -f Makefile.host
check` 194,780 checks, 0 failures; `python -m unittest discover -s tools/tests`
527 tests (1 skip); ARM9 replay `cases=64 functions=27
full=23 partial=4 skipped=8 failed=0 result=PASS`, CTR-016 boundary and wide
gates PASS.

## M2-101 — Bridge runtime symbols (unblocks linking a real bank)
- Status: **verified-host, done (CTR-079)**. Why: CTR-077 proved a real overlay bank needs 54 runtime
  symbols that only the test shim `src/m2/smoke_bank.c` supplies, so no bank can
  link into the application. This blocks `docs/architecture/M2_RUNTIME.md` §3
  step 5 and every replay of real code.
- Files: `include/dqix3ds/generated_runtime.h`, `src/core/generated_runtime.c`,
  new `src/core/runtime_abi.c`, `tests/test_generated_runtime.c`, and extend
  `tools/ctr016/check_bridge_link.sh` with a `--bank` mode.
- Do not touch: `src/m2/smoke_bank.c` (the shim stays the test oracle),
  `tools/ctr016/gen_wide_bank.py`, records.
- Acceptance: the extended check reports `bridge_undefined=0` for a real
  overlay bank with no shim; the existing synthetic ABI check and
  `scripts/check_m2_smoke.sh` still pass; the host gate stays green. Helpers
  that cannot be honestly implemented must raise
  `DQ_RUNTIME_FAULT_UNIMPLEMENTED`, never return a made-up cycle count, and
  each implemented helper must be documented as a deterministic counter, not a
  DS timing model.
- Record: CTR-079 "bridge runtime ABI" with resolved/undefined counts and the
  helpers still stubbed as faults.
- Depends on: none. Runs alone (shares `generated_runtime.c` with M2-102).
- Result: a real ov030 bank links with `bridge_undefined=0 abi_layout=pass`, the
  shim still drives the smoke link, `bus_read_u8_slow` was corrected to return
  `uint8_t`, and the gate stands at 193,407 checks / 470 tests.

## M2-102 — Bank registration API
- Status: **verified-host, done (CTR-084)**. Why: `docs/architecture/M2_RUNTIME.md` §5 question 2 — a
  single link-time `g_dispatch_arm9_block` cannot hold an overlay bank beside
  the ARM9 bank.
- Files: `include/dqix3ds/generated_runtime.h`, `src/core/generated_runtime.c`,
  `tools/ctr016/gen_wide_bank.py` (emit a bank name), plus tests.
- Do not touch: `tools/ctr016/check_bridge_link.sh` (M2-101 owns it), records.
- Acceptance: two banks link into one binary with distinct names, each resolves
  through dispatch, and a duplicate name is refused by name; ARM9 replay
  unchanged (`cases=64 functions=27 result=PASS`).
- Record: CTR-084.
- Depends on: M2-101 (**done**, CTR-079). Done, alone (same file).

## M2-103 — Overlay class model (no id guessing)
- Status: **verified-host, done (CTR-085)**. Why: overlay 30's replay needs the class mapping that
  `func_020a1940` performs; `0x0218B5A0` stays unresolved because ids 15–21
  share a class-4 base.
- Files: new `include/dqix3ds/overlay.h`, `src/core/overlay.c`,
  `tests/test_overlay.c`.
- Do not touch: `tools/m2/replay.cpp`, records.
- Acceptance: a synthetic table fixture reproduces the six load bases and the
  slot mapping (ids 22–30 → slot 3) and answers "which id occupies this class"
  only from recorded loads; an unknown class is a named refusal. No code may
  assume which id the game loads.
- Record: CTR-085, stating the model's limits (static table, not a trace).
- Depends on: M2-101. May run alongside M2-102/M2-105 (different files).

## M2-104 — Overlay table parse, LZ decompression, DS-Protect
- Status: **verified-host, done (CTR-086)**; premise corrected — the stored
  overlays are not LZ10, so the decoder is LZ10-only and BLZ is a named gap.
  Verified premise (CTR-081): stored FAT extents are
  60.8% of `ram_size` for 35/35 overlays and 35/35 are flagged compressed;
  overlay 29 additionally needs DS-Protect decryption, which the flags do not
  reveal. Why: `docs/architecture/M2_RUNTIME.md` §4 "overlay
  loading/switching" — cartridge overlays are compressed and must be parsed,
  decompressed and, for protected ones, decrypted at runtime.
- Files: new `include/dqix3ds/lz.h`, `src/core/lz.c`, new
  `include/dqix3ds/overlay_table.h`, `src/core/overlay_table.c`,
  `tests/test_lz.c`, `tests/test_overlay_table.c`.
- Do not touch: `tools/l5compress.py` (reference behaviour, read-only),
  records, or any fixture containing game bytes.
- Acceptance: synthetic fixtures for LZ10 and the 35 × 32-byte table
  (`overlay_id`, `ram_address`, `ram_size`, `bss_size`, `sinit_start`,
  `sinit_end`, `file_id`, `flags`); malformed input refused with a named
  error; sizes bounded the way `tools/l5compress.py` documents; a fixture
  reproduces dsd's decompressed `ov030.bin` from its stored bytes, and a
  protected overlay without its key path is a named refusal, not garbage.
  Write from dsd's observed behaviour, never copy the reference checkout's
  code.
- Record: CTR-086. No overlay bytes were available for the dsd comparison,
  so that comparison is recorded as not run and BLZ/DS-Protect stay refusals.
- Depends on: M2-103.

## M2-105 — Cross-image closure (static, honest)
- Status: **verified-host, done (CTR-087)**. Why: the boot path
  crosses ARM9 → overlay bases and back; the
  static call graph across images is needed to know what to bank next.
- Files: `tools/ctr016/reach_closure.py` (repeatable `--load ADDR:PATH`), new
  `tools/tests/test_reach_closure_multi.py`.
- Do not touch: `tools/m2/replay.cpp` (separate owner), records.
- Acceptance: closure from `main` with ARM9 plus a loaded overlay reports
  cross-image edges and names every target with no loaded bytes (including
  `0x0218B5A0`); the single-image default output is byte-identical;
  unresolved targets are counted, never guessed.
- Record: CTR-087.
- Depends on: M2-103 (**done**, CTR-085). Done; ran alongside M2-108
  (Python tools only, so no shared file).

## M2-106 — Reset-path MMIO devices
- Status: **verified-host, done (CTR-080)**. Why: `docs/architecture/M2_RUNTIME.md` §4 "full MMIO/device
  models"; the reset path stops at the first undocumented device `0x04000100`.
- Files: `include/dqix3ds/ds_mmio.h`, `src/core/ds_mmio.c`,
  `tests/test_ds_mmio.c`, `tools/m2/reset_probe.c` (probe listing).
- Do not touch: `src/core/ds_vram.c`, records.
- Acceptance: each newly attached register has alignment, direction and
  side-effect tests; every other address still faults as unmapped;
  `scripts/check_m2_reset.sh` reports its new counts explicitly (currently
  `ok=10 fault=0`).
- Record: CTR-080.
- Depends on: none. May run alongside M2-101/M2-105.
- Result: TIMER0 counter/control, IE (`0x04000210`) and IF (`0x04000214`) are
  modelled (5 regions, 7 mapped with palette/OAM), `closure ok=15 fault=0`,
  `closure_first_unmapped=none`, and `0x04000104` is now the next unmapped
  address. Interrupt delivery stays an honest gap.

## M2-107 — Save-state serialization of guest state
- Status: **verified-host, done (CTR-088)**. Why: `docs/architecture/M2_RUNTIME.md` §4 "save-state
  serialization of the guest CPU, call-return stack, bank state and pending
  events".
- Files: new `include/dqix3ds/savestate.h`, `src/core/savestate.c`,
  `tests/test_savestate.c`.
- Do not touch: `tools/dqixsave.py` (game saves, a different format), records.
- Acceptance: deterministic round-trip of `ArmCpuState`, the return stack and
  the bank identity; a versioned header; a wrong version or truncated input is
  refused by name.
- Record: CTR-088.
- Depends on: M2-102.

## M2-108 — Interpreter fallback design (host module, default off)
- Status: **implemented-unverified, done (CTR-089)**; the module is default
  off and nothing in the app calls it. Why: §4 "interpreter fallback for PCs outside the generated
  bank" is the only honest way overlay 30 can progress past its bank edge.
- Files: new `include/dqix3ds/guest_interp.h`, `src/core/guest_interp.c`,
  `tests/test_guest_interp.c`.
- Do not touch: `references/` (read-only; no GPL code copied),
  `tools/m2/replay.cpp`, records.
- Acceptance: a small documented ARM subset executes on synthetic bytes with
  exact state comparison; anything outside the subset raises a named
  unimplemented fault; coverage is stated per instruction class.
- Record: CTR-089, labelled `implemented-unverified` and explicitly not a DS
  timing model.
- Depends on: M2-101.

## M2-109 — First-town differential harness scaffolding
- Status: **verified-host, done (CTR-090)**; `docs/architecture/M2_GATE.md`
  documents the verdicts, the trace schema and the refusal names. Why: the M2
  gate needs whole-game differential evidence; the
  harness can be built and tested without the game.
- Files: new `scripts/check_m2_gate.sh`, `docs/architecture/M2_GATE.md`,
  `tools/tests/test_m2_gate.py`.
- Do not touch: records.
- Acceptance: the harness accepts a captured trace and report JSON, validates
  their schema and refuses a missing device, build ID or clock mode; a synthetic
  trace produces a deterministic verdict; no hardware numbers are invented.
- Record: CTR-090.
- Depends on: M2-107.

## M2-111 — App report state digests (CPU / memory / render)
- Status: **verified-host, done (CTR-091)**; package republished and the
  live preview verified. Why: `docs/architecture/M2_GATE.md` — the report carries no state
  digests, so a real run can only ever come out `incomplete`.
- Files: `include/dqix3ds/report.h`, `src/core/report.c`, new
  `include/dqix3ds/report_digest.h`, `src/core/report_digest.c`,
  `src/ctr/main.c`, new `tests/test_report_digest.c`.
- Do not touch: `docs/`, records, `scripts/check_m2_gate.sh` (the gate
  already accepts an optional `digests` object), `tools/azahar`.
- Acceptance: three optional digests, each exactly 64 lowercase hex via the
  existing `dq_sha256_hex`; CPU after canonicalising the 45 CPU words field
  by field, memory over the sampled guest-RAM window, render over the
  framebuffer; emitted only when computed, so a run without them keeps the
  document byte-identical; deterministic (same state twice → same hex).
  No claim that equal digests mean correct gameplay.
- Record: CTR-091.
- Depends on: M2-107, M2-109.

## M2-110 — Promote `referenced` tails (coordinator only)
- Status: **measured, promotion open** (2026-12-05). The earlier "blocked"
  reading was wrong: `build/tmp/arm9/arm9.bin` is the stored region (a
  different file), but OA-016's real image is still on this PC at
  `build/tmp/extract-usa/arm9/arm9.bin` (994,912 B, SHA-1 `c7bd3a50…`).
  Measured there: `extents=6178 tails=2482 escapes=0 indirect=3503
  contradictions=0 assumed_data=0`, `known: recorded=20 matched=20
  differences=0` (window `0x02000000-0x020F2E60`), and both gates PASS
  (`check_exact_size_boundary.sh` PASS; wide config `--expected-functions
  27 --switch-check --function-check --tail-audit` PASS, `tail audit:
  extents=20 passed=20 failures=0`). The acceptance's measurement half is
  met; the recorded-figures half is not yet done: `audit_extents.py`
  still defaults to `last` and the seed exclusions are still the hand
  table, so deciding whether the recorded mode becomes `referenced` (and
  how the 8 widened tails enter the seeds) is the open part, not a
  measurement gap.
- Why it was queued: CTR-077 measured the gain
  (`assumed_data` 5→0, 128 B correctly declared data, no narrowing) but
  promoting it rewrites a recorded CTR-067 figure.
- Files: `tools/ctr016/collect_arm9_symbols.py`,
  `tools/ctr016/arm9_wide_seeds.json` exclusions,
  `docs/architecture/M2_COVERAGE.md`, `TASKS.md` CTR-067.
- Acceptance: re-measure `tails=2482 assumed_data=0`, `--validate-known`
  20/20, boundary and wide gates PASS, then update CTR-067's figures and the
  coverage doc.
- Record: CTR-067 amendment, not a new entry.
- Depends on: none. The coordinator does this itself; a subagent must not.

## M2-113 — Pinned melonDS oracle capture path (done, CTR-020 amendment)
- Status: **in progress, frontend and all nine counters done** (2026-12-05).
  Done: pin
  `verify` passes (`9f3f8a24…`); protocol + comparison implemented and
  host-tested (20 cases; suite 524 OK, 1 skip; gate 194,780 / 0 failures);
  melonDS 1.1 cloned (`b86390e`), core built
  (`build/tmp/melonds-build/src/libcore.a`); `tools/m2/nds_oracle.cpp`
  implements the `Platform::*` hooks, IRQ/VBlank counters and the line
  protocol; `oracle_server.py --backend melonds` spawns it and owns the
  loopback JSON server. Boots the owner's USA ROM to `vblank9:1`: main RAM
  SHA-256 `ad59c175…41aa4`, engine A framebuffer SHA-256
  `1bffa7ef…916b0`, two runs byte-identical. All nine counters are
  hooked (`ipcsync_w`, `fifo9to7`, `fifo7to9`, `spi_w`, `soundbias_w`
  added; at vblank9:30000: `ipcsync_w=7819 fifo9to7=693 fifo7to9=29397
  spi_w=144805 irq9=1458440 irq7=288766 soundbias_w=0`); `soundbias_w`
  is wired but unobserved on this ROM (0 at 10 s/60 s/500 s, no dropped
  8-bit write logged). Seeded target is now `vblank9:60000`
  (`SEEDED_EVENT`, the `--event` default): at 60000 `ipcsync_w=7819`
  (flat since boot), `fifo9to7=1383`, `fifo7to9=58791`, `spi_w=288775`,
  `irq9=3024908`, `irq7=577760`, `soundbias_w=0`, main RAM
  `9c72be77…e406`. Rates are not constant, so a future run compares exact
  counts. Trap fixed: the build helper linked a stale `libcore.a`, which
  showed the newer counters as 0; it now always rebuilds the core. The
  server now reports `identity` (backend +
  SHA-256 of the executable) and the compare refuses two runs of one
  real binary (`identity-not-a-differential`, exit 2), so an identity
  result can no longer read as a differential. Remaining: the native side
  of the differential (our runtime is the 3DS app, no host build), so
  native-vs-oracle cannot run yet. Successor: M2-114.
- Superseded note: an earlier version of this entry said the build was a
  named gap because no host C++ compiler existed; that was true for the
  default PATH but the UCRT64 toolchain was present all along.
- Original brief: why: the owner chose melonDS as the differential
  oracle (ADR-013), so CTR-020 now needs a capture path the repository can
  use: state snapshots plus a scripted input transcript.
- Files: `scripts/m2_oracle.sh`, `docs/architecture/M2_ORACLE.md`,
  `tools/tests/test_m2_oracle.py`, `tools/m2/nds_oracle.cpp`; local
  unshipped patch to the pinned checkout (`src/oracle_counters.h`,
  `NDS.cpp`, `GPU.cpp`).
- Do not touch: `scripts/check_m2_gate.sh` (M2-109 owns it), `DECISIONS.md`,
  records, `build/tmp/melonds/` contents beyond verifying the pinned
  SHA-256, or any game data.
- Acceptance: the script verifies the pinned zip's SHA-256 before use and
  refuses on mismatch; it documents how a state snapshot and an input
  transcript are produced and how the guest state hash is computed; it
  names the scripted-input gap (melonDS 1.1 has no movies or Lua) and the
  chosen workaround; a synthetic state fixture produces a deterministic
  hash; nothing claims hardware evidence and no emulator is left running.
- Research (2026-12-05) changed the best option: `ndsrecomp`'s `oracle/`
  (documentation only, NOASSERTION license) already proves the shape — a
  separate `nds_oracle` binary embedding melonDS, serving a JSON command
  set (`run_to_event`, `event_counts`, `read_mem`, `framebuffer`, `touch`,
  `keys`) on loopback, with `diff_mem`/`diff_frame`/`find_first_diverge`
  synced on hardware events. So the task is: verify the pin, then
  implement that shape ourselves (never copying that repo's code), with
  `BizHawk-nds-mcp` (MIT) or `agent-desmume` (GPL-3.0) named as the
  fallbacks if we do not patch melonDS.
- Record: CTR-020 amendment.

## M2-114 — Reset entry runs in the runtime (done)
- Result (2026-12-05, CTR-100): the opt-in interpreted entry runs the real
  crt0 and stops at `0x02000808` (`unimplemented`/`extra-load-store`, 2
  instructions executed, IME masked); host gate **194,892 checks, 0 failures**
  with the real image, Python suite **528 OK**, reset gate `PASS`. The CTR
  boot path now calls it (`run_reset_entry()` in `src/ctr/main.c`, reading
  `/3ds/dqix3ds/boot/arm9.bin`), and the host gate passes with the default
  `cc` (GCC) after the TMP fixes in `Makefile.host` and `scripts/
  check_arm.sh`; `src/ctr` itself stays uncompiled here (`references/
  libctru` absent). Next: halfword load/store in the interpreter to pass the
  VCOUNT poll, then whatever stops after the `bl` at `0x02000814` (not
  measured).
- Original why: the M2 gate needs the recompiled ARM9 to boot to the first town. Today
  the runtime reaches its dispatch layer at `0x02000800` and records
  `DQ_RUNTIME_FAULT_DISPATCH` because no generated body covers the reset
  entry (`docs/re/ARM9_ENTRY.md` §5.1, CTR-050) — while the bus preflight is
  green (`reset: result=PASS`, `first_unmapped=none`).
- Task: make the runtime **execute** the reset entry instead of faulting: from
  `0x02000800`, decode the ARM-mode crt0 on the `dq_bus` and record the first
  stop (pc + reason: dispatch fault, stop request, or an unmapped access). A
  stop on an unmapped access is the result — do not guess a device for it.
- Files: `src/core/guest_interp.c`, `src/core/guest_cpu.c`,
  `src/core/generated_runtime.c`, `src/core/game_runtime.c`,
  `src/core/ds_mmio.c`, `src/core/memory.c`, `src/core/arena.c`,
  `tests/test_guest_interp.c`, `tests/test_game_runtime.c`,
  `tests/test_generated_runtime.c`, `src/core/*.h` they need.
- Do not touch: `TASKS.md`, `AGENT_QUEUE.md`, `PROJECT_STATE.md`,
  `DECISIONS.md`, `docs/**` (report observations instead),
  `scripts/check_m2_gate.sh`, or any game data.
- Acceptance: a host test runs a synthetic crt0 image that starts with the
  entry's decoded words (`mov ip, #0x04000000`, the IME store, the VCOUNT
  poll, the stack block) from `0x02000800` on the modelled bus and asserts
  the observed first stop and the executed-instruction count; with
  `DQIX_ARM9_BIN` set (e.g. `build/tmp/extract-usa/arm9/arm9.bin`) it runs
  the same path on the real image and reports the real stop and count; no
  fixture or game bytes are committed; nothing claims hardware evidence and
  no emulator is left running.
- Record: CTR-100, coordinator-written after verifying the report.
- Note (2026-12-05): `scripts/check_m2_reset.sh` linked `cc` on this host
  with the inherited `TMP=C:\WINDOWS` and failed with "Cannot create
  temporary file"; it now exports an in-tree `build/tmp/gcc-tmp` for
  TMP/TEMP/TMPDIR. The gate then printed `reset: result=PASS`.

## M2-115 — Extra load/store in the interpreter (done)
- Result (2026-12-05, CTR-101): LDRH/STRH/LDRSB/LDRSH with an immediate
  offset are implemented; an odd halfword address is refused as `unaligned`,
  LDRD/STRD and register offsets are named refusals. The real entry now runs
  **6 instructions** and stops at `0x02000AB0` with `unimplemented`/
  `coprocessor` (`mrc p15,…`). Host gate 194,905 checks / 0 failures with
  the image (194,892 without); Python 528 OK.
- Next: CP15 control-register read, which needs its semantics documented
  before implementation — not guessed.

- Original why: with the interpreted reset entry (M2-114) the real crt0 executes two
  instructions and stops at `0x02000808` with
  `DQ_INTERP_UNSUPPORTED_EXTRA_LOAD_STORE` — the `ldrh r0,[ip,#6]` VCOUNT
  poll. That class is the halfword / signed-byte / signed-halfword family
  with an immediate offset; it is the next gap between the entry and a boot.
- Task: implement the extra load/store immediate-offset forms (LDRH, STRH,
  LDRSB, LDRSH, and the LDRD/STRD refuse explicitly) in the interpreter's
  exact-register/flag/memory style, so the real entry passes the VCOUNT poll
  and the run records the next stop (pc + reason). Do not change what a
  refused class means: anything newly unsupported is still a named refusal.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tests/test_game_runtime.c` (the real-image
  stop assertions move to the new stop).
- Do not touch: `TASKS.md`, `AGENT_QUEUE.md`, `PROJECT_STATE.md`,
  `DECISIONS.md`, `docs/**` (report the new stop instead),
  `scripts/check_m2_gate.sh`, any game data.
- Acceptance: host tests for each new form (aligned and unaligned
  behaviour, signed extension, PC-relative halfword literal, a refused
  LDRD/STRD) with exact before/after register, flag and memory state;
  the real image (`DQIX_ARM9_BIN`) reports its next stop, pc and executed
  count; host gate `make -f Makefile.host check` (default `cc`) and the
  Python suite stay green; no fixture or game bytes committed; nothing
  claims hardware evidence.
- Record: CTR-101, coordinator-written after verifying the report.

## M2-116 — Bootstrap the pinned libctru reference (done)
- Result (2026-12-05, CTR-102): `scripts/bootstrap_references.sh` pins
  `references/libctru` at `0347d0da689131a650edee476022ebc64c6cebba`
  (`--check` re-verifies, exit 0). `scripts/check_arm.sh` now compiles the
  CTR sources against the pinned headers (`8 objects`, not linked without
  devkitARM) instead of `skipped`, and the ARMv6K audit passes. Only libctru
  is pinned; citro3d/citro2d/picasso are not fetched yet.
- Original why: `scripts/check_arm.sh` compiles the CTR platform sources against
  `references/libctru/libctru/include`, but this checkout has no
  `references/libctru`, so it prints `skipped` and the new `src/ctr` boot
  wiring was never compiled. REFERENCES.md pins libctru `0347d0da6891`.
- Task: add `scripts/bootstrap_references.sh` that clones the pinned
  reference checkouts (at least `devkitPro/libctru` at `0347d0da6891`) into
  the ignored `references/` tree, with the commit in the path it records,
  refusing on a missing git or a mismatched commit. `check_arm.sh` itself is
  not modified.
- Files: `scripts/bootstrap_references.sh` (new).
- Do not touch: `REFERENCES.md`, records/docs, `references/` beyond the
  pinned clones, `scripts/check_arm.sh`, or any game data.
- Acceptance: run the script on this host, then `sh scripts/check_arm.sh`
  compiles the CTR sources (not `skipped`) and passes; if the network
  refuses the clone, the script exits non-zero with a named reason and the
  report says blocked — never a fabricated pass.
- Record: CTR-102, coordinator-written after verifying.

## M2-117 — Pin the remaining references (done)
- Result (2026-12-05, CTR-103): four pins, each verified at its commit with a
  present include dir — libctru `0347d0da6891` (`libctru/libctru/include`),
  citro3d `9f21cf7b380c` (`citro3d/include`), citro2d `147b02aae021`
  (`citro2d/include`), picasso `d522455ea59c` (`picasso/source`). `--check`
  exits 0 with all four `ok`; `check_arm.sh` still passes (504K). Measured
  correction: picasso has no `include/` — its headers are in `source/` (the
  first pin was refused as `include-missing`). citro3d/citro2d/picasso are
  pinned for M3; no audit compiles against them yet.
- Original why: `scripts/bootstrap_references.sh` pins only `libctru`, so any audit
  needing `citro3d`, `citro2d` or `picasso` still skips, and M3 shaders
  need `picasso` (REFERENCES.md pins them).
- Task: extend the pin table with `devkitPro/citro3d` at `9f21cf7b380c`,
  `devkitPro/citro2d` at `147b02aae021` and `devkitPro/picasso` at
  `d522455ea59c`, each at the path REFERENCES.md names, with the same
  `--check` verification and named refusals.
- Files: `scripts/bootstrap_references.sh`.
- Do not touch: `REFERENCES.md`, records/docs, `scripts/check_arm.sh`, or
  anything under `references/` other than the pinned clones.
- Acceptance: `bash scripts/bootstrap_references.sh` fetches all four pins
  and re-verifies each commit; `--check` exits 0 printing every pin; a
  wrong commit or missing include directory is a named refusal; nothing is
  committed and no background process is left.
- Record: CTR-103.

## M2-118 — Real-image run must be visible, not silent (done)
- Result (2026-12-05, CTR-104): the test prints `real-image skipped
  (DQIX_ARM9_BIN unset)` / `real-image ran (<path>)` / `real-image FAILED
  (cannot open <path>)` and a bad image fails the gate (measured: `nope.bin`
  → 195,013 checks, **1 failure**). This host's make does not inherit
  exported variables, so the working form is `make … DQIX_ARM9_BIN=<path>`
  or `env … make …`. Measured now: unset **195,012 checks, 0 failures**,
  528 Python OK; relative path runs and gives **195,024 checks, 0
  failures**. Three stale tests fixed on the way (pointer vs int compare in
  `test_overlay.c`, a `LDRH r5,[pc,#0]` fixture spelled Rn=0 in
  `test_guest_interp.c`, and a pre-M2-115 stop in `test_generated_runtime.c`).
  Hazard found and not fixed: `build/host/dqix3ds_tests` can stay stale
  while make and gcc both exit 0 (same md5/mtime), so past gate numbers
  from this host are suspect unless the binary changed; a stale-binary guard
  is a follow-up.
- Original why: with a relative or unpropagated `DQIX_ARM9_BIN` the host gate still
  reports 194,892 checks and **silently skips** the real-image block (194,905
  when it runs), so a broken real-image run could read as green.
- Task: make the test say, on stderr, whether the real-image block ran or was
  skipped and why, and prove whether `make -f Makefile.host check` passes the
  variable through to the test binary; if it does not, fix the harness (not the
  test's assertions) so a set `DQIX_ARM9_BIN` is always used or refused.
- Files: `tests/test_game_runtime.c`, `Makefile.host` (only if the variable
  is dropped).
- Do not touch: records/docs, `scripts/check_m2_gate.sh`, any game data.
- Acceptance: with an absolute `DQIX_ARM9_BIN` the gate reports that the
  real-image block ran and the measured checks; with a relative path or a
  missing file it must fail loudly (a named refusal), never skip silently;
  without the variable it prints `real-image skipped (DQIX_ARM9_BIN unset)`
  and still passes with **194,892 checks, 0 failures**; Python suite stays
  green.
- Record: CTR-104.

## M2-119 — Gate binary freshness (done)
- Result (2026-12-05, CTR-105): all gate binaries link via `<target>.tmp` +
  `mv -f` with `error: link-produced-nothing`, and a `freshness` target
  fails on `error: binary-missing` / `error: stale-binary … older than
  <source>`; `test` prints `binary <path> md5 <hash>`. Verified: gate
  **195,012 checks, 0 failures** + 528 Python OK; a binary touched to 2020
  makes freshness exit 1; the real-image run prints md5 `e511c779…` and
  **195,024, 0 failures**. Limit: timestamp-based, a same-second tie passes
  safely; the probes print no md5.
- Original why: `build/host/dqix3ds_tests` was seen **stale while make and gcc both
  exited 0** (same md5 and mtime), so a gate run can execute old code and
  read as green. Every number from that host is suspect until this is fixed.
- Task: link the gate binaries to a temporary name and move them into place
  atomically (a failed move is loud), and have the test print the binary's
  md5/mtime so a run names the code it exercised; if make still decides not
  to relink after a source change, make that a named failure rather than a
  silent stale pass.
- Files: `Makefile.host`.
- Do not touch: tests, records/docs, `scripts/check_m2_gate.sh`, game data.
- Acceptance: after touching a source, the gate relinks (binary md5/mtime
  change) and prints them; a forced-stale binary is detected, never pass;
  without changes the gate stays green: **195,012 checks, 0 failures**
  (195,024 with `DQIX_ARM9_BIN`) and **528 Python OK**.
- Record: CTR-105.

## M2-120 — CP15 register-transfer read, documented only (done: not implemented)
- Result (2026-12-05, CTR-106): nothing was implemented; the entry still
  stops at `0x02000AB0` as `coprocessor` after 6 instructions. The ARM11
  MPCore TRM (DDI 0360 r2p0, Table 3.2, §3.4.7) pins the generic reset
  value `0x00054078`, but the V/U/EE bits are configuration inputs
  (VINITHI, endian) with no reachable 3DS-specific source; and a read
  alone would not advance `func_02000ab0` (CR1 writes, CRn 7 no-op, CR6
  DTCM follow), while changing only the interpreter would desynchronise it
  from `runtime_coproc_read` in the generated-bank side. Extending the
  documented rule is a DECISIONS.md change that needs that missing source.
- Settled (2026-12-05): the rule is ADR-014 (CP15 CRn 7 no-op only; every
  other access refused on both sides; no fabricated value), `docs/
  architecture/M2_RUNTIME.md` §2.14 states it, and OA-019 (open) requests the
  3DS-specific VINITHI/endian/TCM source. `scripts/check_arm.sh` also parses
  the three pinned reference headers now: citro3d `citro3d.h`, citro2d
  `citro2d.h` (needs citro3d's include dir and `-D__3DS__`, since citro3d's
  non-3DS fallback omits `u16`), and picasso `picasso.h` as C++.
- Original why: the real reset entry now stops at `0x02000AB0` with
  `unimplemented`/`coprocessor` — the CP15 control-register read
  `0xEE110F10` (`mrc p15,0,r0,c1,c0,0`). The design note says CRn 7 is a
  documented no-op and any other CP15 access records
  `DQ_RUNTIME_FAULT_UNIMPLEMENTED`, so extending it needs documented
  semantics, not a guess.
- Task: gather and cite public documented semantics for the ARM11 CP15
  register-transfer read at that encoding (register, fields, reset behaviour)
  from public architecture/3dbrew documentation that is *available in this
  checkout or reachable*; implement only what those documents establish,
  and keep any undocumented register a named refusal. Report the exact
  citation and what it does and does not establish.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tests/test_generated_runtime.c`,
  `tests/test_game_runtime.c`.
- Do not touch: `Makefile.host`, records/docs, `scripts/check_m2_gate.sh`,
  any reference checkout, or game data.
- Acceptance: with documented semantics the real entry passes the CP15 read
  and reports the next stop (pc + reason + executed count); with semantics
  that no reachable document establishes, nothing is implemented and the
  run still stops at `0x02000AB0` as `coprocessor`, with the missing
  document named in the report; host gate and Python suite stay green.
- Record: CTR-106.

## M2-121 — One shared pin table (done)
- Result (2026-12-05, CTR-107): `scripts/references.pins.tsv` is the only
  place the four pins are written (name, language, url, commit, checkout path,
  include dir, header); `bootstrap_references.sh` and `check_arm.sh` both read
  it, and the audit's hardcoded include/header lists are gone. Drift proven:
  a broken citro3d include dir made `--check` refuse `include-missing` and the
  audit skip citro3d then fail on citro2d's `#include <citro3d.h>`; restored,
  the audit exits 0 with three headers parsing (504K). The first table layout
  was wrong and running it said so: libctru's `checkout path` is `libctru`
  (where `.git` is), while its include dir stays `libctru/libctru/include`.

## M2-122 — Gate the shared pin table (done)
- Result (2026-12-05, CTR-108): `tools/tests/test_references_pins.py` (6
  tests) parses `scripts/references.pins.tsv`, enforces seven columns and
  well-formed fields, requires each include dir to be inside its own clone,
  compares every pin to REFERENCES.md, and requires both scripts to name the
  table with no pin literal of their own. Proven failures, then reverted: a
  wrong citro3d commit, a literal appended to `check_arm.sh`, and a
  five-column row each fail the gate with the named assertion. Restored:
  suite **534 OK**, host gate **195,012 checks, 0 failures**, audit exit 0.

## M2-123 — The reset gate covers the interpreted entry (done)
- Result (2026-12-05, CTR-109): with `DQIX_ARM9_BIN` the gate builds and
  runs the host test and requires `real-image ran (…)`; measured
  `interpreted-entry: result=PASS`, `195,024 checks, 0 failures`,
  `reset: result=PASS`, exit 0. Unset prints `interpreted-entry skipped
  (DQIX_ARM9_BIN unset)` and passes; `nope.bin` exits 1 with
  `error: interpreted-entry failed (make exited 2)`. Harness property found
  on the way: a parent shell's exported variables do not reach child
  processes here, so gates must be invoked as `env VAR=… sh script`.
- Original why: `scripts/check_m2_reset.sh` only replays the crt0's *access sequence*
  (a preflight) and passes with `first_unmapped=none`, while the interpreted
  entry itself stops at `0x02000AB0` (`coprocessor`) after 6 instructions.
  A regression in that stop is only caught by the host gate, not by the
  reset gate.
- Task: when `DQIX_ARM9_BIN` is set, the gate also builds and runs
  `build/host/dqix3ds_tests` with that image (via `make -f Makefile.host`,
  the `DQIX_ARM9_BIN=<path>` form this host requires) and requires exit 0
  plus the test's `real-image ran (<path>)` line — which asserts the
  recorded stop (`0x02000AB0`, `coprocessor`, 6 executed). When the image
  is unset it prints that the interpreted-entry check was skipped (the
  preflight still runs). No real-image run may silently pass.
- Files: `scripts/check_m2_reset.sh`.
- Do not touch: tests, `Makefile.host`, records/docs, or game data.
- Acceptance: with the image, the gate runs both checks and exits 0 only
  if both pass (and fails loudly on a bad image path); without it, the
  preflight still prints `reset: result=PASS` and the skip is named.
- Record: CTR-109.

## M2-124 — Functional pin-table test (done)
- Result (2026-12-05, CTR-110): six new tests run `bootstrap_references.sh`
  in a temporary root with local `git init`/`commit` clones and assert the
  refusals come from that fixture table (`ok … (good/include)`,
  `wrong-commit`, `include-missing`, `not-cloned (fake-pin…)`,
  `pins-table-columns`, `pins-table-missing`). Proven to fail when the
  script stops reading the table (hardcoded list → `not-cloned (olde-pin…)`).
  Suite **540 OK**, gate **195,012 checks, 0 failures**, audit exit 0.
  Limits: `--check` only, skips without bash/git, `check_arm.sh` is not run
  functionally.
- Original why: `tools/tests/test_references_pins.py` reads the scripts as text, so
  a script that names the table in a comment while dropping the parse
  still passes; the drift was proven by hand (M2-121) and is not gated.
- Task: add a functional test that runs `scripts/bootstrap_references.sh`
  in a temporary root (copy the script and a table) with a made-up pin
  row and asserts the refusal names that row, plus a row whose include dir
  is missing and asserts `include-missing` — so the failure proves the
  script read this table and not a hardcoded list. Skip cleanly when git
  is unavailable; it never fetches.
- Files: `tools/tests/test_references_pins.py`.
- Do not touch: the scripts, `REFERENCES.md`, records/docs, or game data.
- Acceptance: the new test fails if the script stops reading the table
  (make it read a broken copy and check the named refusal) and passes on
  the current scripts; the full suite and host gate stay green
  (534 tests now; 195,012 checks, 0 failures).
- Record: CTR-110.

## M2-125 — Every gate run names its code (done)
- Result (2026-12-05, CTR-111): `reset-probe` and `budget-probe` print
  `binary <path> md5 <hash> mtime <time>` before running; `reset_probe` md5
  `3cfae224…` still gives `reset state=preflight` / `first_unmapped=none`,
  `budget_probe` md5 `370798aa…` still gives `verdict: PASS`. The subagent
  died without a report; its edit had landed and I verified it.
- Original why: only the test binary prints its md5; `reset_probe` and `budget_probe`
  print no identity, so a stale probe is known only by reading the
  freshness target. The stale-binary hazard from M2-119 is closed for the
  test only.
- Task: have the `reset-probe` and `budget-probe` targets print each
  probe's path, md5 and mtime before running it (md5sum when available, a
  named fallback when not), so every gate run names the binary it
  exercised; a missing/empty probe still fails loudly.
- Files: `Makefile.host`.
- Do not touch: the probes' C sources, the scripts that call the targets,
  tests, records/docs or game data.
- Acceptance: `make -f Makefile.host reset-probe` and `budget-probe` each
  print `binary <path> md5 <hash>` and still give their current results
  (`reset state=preflight`, `first_unmapped=none`; budget `verdict: PASS`,
  `both model high-water marks inside their caps`); `bash
  scripts/check_m2_budget.sh` and `sh scripts/check_m2_reset.sh` still
  pass; host gate stays **195,012 checks, 0 failures**.
- Record: CTR-111.

## M2-126 — The forbidden-instruction scan covers src/ctr (done)
- Result (2026-12-05, CTR-112): `scan_forbidden <name> <dir>` now runs for
  `core` and `ctr`, with `ctr: skipped (no CTR objects…)` when libctru is
  absent. The agent's first injection (`vpmax.s8`, `0xF2000A00`) **passed**
  the mnemonic list, so the scan also matches the NEON encoding space
  (`0xF2`/`0xF3`/`0xF4`; VFPv2 is `0xEE`/`0xED`). Verified: both sets
  clean, `504K`, passed; an injected raw NEON word fails with its line;
  refs absent → named skip. Also reported: `/c/devkitPro/devkitARM` is
  installed — see A6 and CTR-113.
- Original why: `scripts/check_arm.sh` disassembles and scans only `$OUT/core/*.o`,
  while the CTR platform sources are compiled and never scanned, so a
  NEON/Thumb-2-only instruction emitted there would pass the audit.
- Task: extend the scan to the CTR objects too, with the same forbidden
  list; report per object set (`core`, `ctr`) and keep the CTR part a named
  skip when libctru is absent (nothing to scan then).
- Files: `scripts/check_arm.sh`.
- Do not touch: sources, tests, records/docs, `Makefile.host` or game data.
- Acceptance: with the refs pinned the audit scans both sets and still
  passes (`ARMv6K verification passed`); a deliberately injected NEON or
  Thumb-2 mnemonic in a CTR object fails the audit loudly (prove it, then
  revert); with libctru absent the CTR scan is a named skip.
- Record: CTR-112.

## M2-127 — A build gate for the CTR app (done)
- Result (2026-12-05, CTR-114): `scripts/check_ctr_build.sh` is a named
  skip without devkitARM and otherwise asserts fresh, non-empty artifacts,
  ARMv6K/VFPv2/hard-float attributes, weak-only undefined symbols, the
  linked boot wiring and that both artifacts are git-ignored (never
  `dist/`). Verified `ctr-build: PASS` (elf 1,543,104 B, 3dsx 200,148 B,
  `4 weak, 0 strong`, `dq_game_runtime_enter_interpreted linked`); proven
  loud with a temporary syntax error (exit 2), then reverted. Limit: the
  no-toolchain skip branch is unexercised here, and this is build
  evidence only.
- Original why: `make` now links with the installed devkitARM (A6: `dqix3ds.elf`
  1,543,104 B, `dqix3ds.3dsx` 200,148 B), but no gate checks the build:
  nothing asserts the artifacts are fresh, that the ELF attributes are
  ARMv6K/VFPv2/hard-float, that only weak symbols stay undefined, that
  the boot wiring is linked, or that the artifacts are git-ignored.
- Task: add `scripts/check_ctr_build.sh` that builds with the official
  toolchain (named skip when `DEVKITARM` is absent), then asserts: exit 0;
  `dqix3ds.3dsx` and `dqix3ds.elf` exist, are non-empty and newer than
  the build's start; the ELF is ARM with `Tag_CPU_arch v6K`,
  `Tag_FP_arch VFPv2`, `Tag_ABI_VFP_args VFP registers`; `nm -u` lists
  no strong undefined symbol; `dq_game_runtime_enter_interpreted` is in the
  binary; and the artifacts are ignored (`git check-ignore`), never
  committable.
- Files: `scripts/check_ctr_build.sh` (new).
- Do not touch: `Makefile`, sources, tests, records/docs, or game data;
  do not commit any build artifact.
- Acceptance: on this host the gate exits 0 printing the artifact sizes,
  the three attributes, the undefined-symbol verdict and the ignore check;
  without `DEVKITARM` it is a named skip; a deliberately broken source
  fails it loudly (prove it, then revert).
- Record: CTR-114.

## M2-128 — The report carries the reset-entry stop (done)
- Result (2026-12-05, CTR-115): the report's optional `entry` object
  (`pc`, `executed`, `fault`, `detail`, `fault_pc`, `ime`) is filled from
  the same measured values `run_reset_entry()` prints, omitted when nothing
  ran, and its writer always emits `detail` (as `"none"` without a refusal
  class) to match the gate's check. Host gate **195,025 checks, 0
  failures**, Python **543 OK**, build gate `PASS` (elf 1,544,504 B, 3dsx
  200,488 B). `pc` is the entry start; `fault_pc` is where it stopped.
- Original why: the app prints the interpreted entry's stop (`entry stop 0x02000800
  insns=6 fault=unimplemented pc=0x02000AB0 ime=0`) to the console only,
  so the owner would have to scrape the console for it. The report is the
  device evidence path.
- Task: add an optional `entry` object to `dqix3ds-report.json` (pc, fault
  string, detail, executed instructions, ime) filled only when the boot
  step actually ran the entry; omit the key entirely when no image is
  present or the run was refused. Never write a placeholder value.
- Files: `include/dqix3ds/report.h`, `src/core/report.c`,
  `src/ctr/main.c`, `tests/test_report.c`, plus a host header only if
  `run_reset_entry()` needs one.
- Do not touch: `Makefile.host`, `scripts/check_m2_gate.sh`, records/docs
  or game data.
- Acceptance: host tests cover the object's presence with the measured
  values and its absence when nothing ran; the report stays valid for the
  M2 gate (it ignores unknown keys); host gate **195,012 checks, 0
  failures** and Python suite stay green; the built app still links.
- Record: CTR-115.

## M2-129 — The gate validates the report's entry stop (done)
- Result (2026-12-05, CTR-116): the gate validates `entry` structurally
  (pc unsigned, fault non-empty, detail a string, executed >= 0, ime 0/1),
  prints it with `(not compared: the trace has no entry field)`, and refuses
  a malformed one as `gate: refused (report-entry)` with exit 2; absent,
  `entry: not in the report` leaves the verdict unchanged. Verified
  end-to-end by me with a synthetic report: exit 0, `entry: pc=0x02000800
  fault=unimplemented detail=coprocessor executed=6 ime=0`, `verdict:
  consistent`. Its own tests: 15 OK.
- Original why: the M2 gate compares only shared fields and would ignore a new
  `entry` object, so a malformed or bogus stop could sit in the report
  unchecked.
- Task: when the report carries `entry`, validate it structurally (pc,
  fault, detail, executed >= 0, ime 0..1), print it in the gate's output
  line, and refuse a malformed one with a named reason (e.g.
  `report-entry`); when it is absent, keep the current behaviour with no
  verdict change (it is not a trace field, so it is not compared).
- Files: `scripts/check_m2_gate.sh`.
- Do not touch: sources, `Makefile.host`, tests, records/docs or game
  data.
- Acceptance: a synthetic fixture with a well-formed `entry` prints it;
  a malformed one is refused with the named reason and a non-zero exit;
  a report without `entry` still yields its current verdict; `bash
  scripts/check_m2_gate.sh` still passes its existing cases.
- Record: CTR-116.

## M2-130 — The report carries the entry stop on hardware (done: empty entry, CTR-118)
- Result: the report carried `entry`, but empty — `pc=0x02000800 executed=0
  fault=none detail=none fault_pc=0 ime=0` — because the guard required a
  generated bank. See CTR-118; the fix is M2-131.
- Why: CTR-117's real packet had no `entry` because the SD card has no
  image; the code (CTR-115) and the gate check (CTR-116) are already in
  place, so only the owner's SD copy is missing. Not dispatchable: no
  console here.
- Task when OA-020 arrives: the owner sends the report, and I run `bash
  scripts/check_m2_gate.sh` on it, record the stop it prints and compare it
  with the host twin or name the difference.
- Files: none (evidence only; no source changes expected).
- Do not touch: sources, tests, records/docs or game data.
- Acceptance: the report's `entry` is printed (`pc=0x02000800`,
  `executed=6`, `fault=unimplemented`, `detail=coprocessor`,
  `fault_pc=0x02000AB0`, `ime=0`) or the run is a named refusal.
- Record: written when the packet arrives.

## M2-131 — The interpreted entry runs without a bank (done)
- Result (2026-12-05, CTR-119): `dq_runtime_enter_interpreted()` no longer
  requires `rt->bank`, because the interpreter is the fallback for a body no
  bank covers. Host gate **195,037 checks, 0 failures** (new test
  `test_runtime_interpreted_without_bank`), Python **543 OK**, build gate
  `ctr-build: PASS` (elf 1,544,664 B, 3dsx 200,552 B, sha256 `07b80790…`);
  the new app is on the card, verified by round-trip hash.
- Original why: on the console the entry returned before interpreting and
  recorded no fault, so the packet read as "nothing happened".

## M2-132 — The interpreted entry's stop on hardware (done)
- Result (2026-12-05, CTR-122): the owner installed the rebuilt CIA from
  `sdmc:/cias/` with FBI and launched the Home-Menu icon; the report
  (1,189 B, `32a1c2af…`) printed `entry: pc=0x02000800 executed=6
  fault=unimplemented detail=coprocessor fault_pc=0x02000AB0 ime=0`, the
  predicted stop, and the gate finds 3 digests equal (`verdict:
  consistent`). CTR-119 is `verified-hardware`.

## M2-133 — CP15 resolver: the 3DS-specific reads become a registered input (done)
- Status: **done, verified-host (CTR-123)**. Result: `dq_cp15_register` plus
  `dq_cp15_read/write`, interpreter MRC/MCR routed there, the identical
  refusal with no resolver, the CRn 7 no-op kept when none is registered;
  7 new cases in `tests/test_cp15.c`; host **195,147 checks / 0 failures**,
  Python **543 OK**, `ctr-build: PASS`. No resolver is registered in the
  app, so the stop on hardware is unchanged.
- Why: ADR-014 refuses every CP15 access but CRn 7, so the
  reset path stops at `0x02000AB0` on `mrc p15,0,r0,c1,c0,0` (CTR-122's stop).
  The register *values* (VINITHI, endian, TCM geometry) are OA-019's, but the
  *plumbing* does not need them: a caller registers a resolver, and an
  unregistered resolver keeps the named refusal. That is off-device design and
  host-testable, and it turns OA-019 from a code blocker into a data input.
- Files: new `include/dqix3ds/cp15.h`, `src/core/cp15.c`, `tests/test_cp15.c`;
  `src/core/guest_interp.c` (the `mrc`/`mcr` refusal path only),
  `src/core/generated_runtime.c` (`runtime_coproc_read`/`write`).
- Do not touch: `scripts/check_m2_gate.sh`, `scripts/check_m2_reset.sh`,
  `tests/test_generated_runtime.c` except one registration test, records,
  `docs/`.
- Acceptance: `dq_cp15_register(resolver)` installs one resolver with a
  context; `dq_cp15_read/write` call it for `p15` accesses, and *without* one
  they return the existing `coprocessor` refusal (interpreter and
  generated-bank helper agree on fault and `fault_pc`); the resolver receives
  `{opcode, reg, crn, crm, cp}` and returns a value or a named refusal; CRn 7
  stays the documented no-op; a host test proves the unregistered path is
  byte-identical to today (same result, `fault_pc`, no CPU or memory change)
  and a registered resolver unblocks the control read with a *test-configured*
  value labelled as such. No real 3DS value is invented.
- Record: CTR-123.
- Depends on: M2-108 (**done**). Owns `guest_interp.c` and
  `generated_runtime.c` in this dispatch.

## M2-134 — Interpreter: PSR transfer, multiply and block transfer (done)
- Status: **done, verified-host (CTR-124)**. Result: MRS/MSR, MUL/MLA/MULL,
  LDM/STM in all four modes with writeback, UNPREDICTABLE forms refused by
  name, `DQ_INTERP_STOP`'s wording aligned; host **195,390 checks / 0
  failures**, Python **552 OK (1 skip)**, `ctr-build: PASS`.
- Why: past the
  CP15 read the reset path's next constructs are MSR and the stack work before
  the constructor walk (section 2.11: 3 `msr cpsr` sites in `Entry`). Without
  these classes the interpreter can only refuse them.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`.
- Do not touch: `src/core/cp15.c` (M2-133 owns it), records, `docs/`.
- Acceptance: MRS/MSR (CPSR/SPSR moves, bank switch through the existing
  CTR-042 container), MUL/MLA/UMULL/SMULL and LDM/STM (ARMv5 writeback and
  user-mode forms refused by name where they are UNPREDICTABLE) pass exact
  state tests; every form outside the added subset still refuses with a named
  class; no timing claim.
- Record: CTR-124.
- Depends on: M2-133. It also aligns `DQ_INTERP_STOP`'s wording with the
  measured `bx lr` (the step executes, the stop applies to the next step),
  which is CTR-125's named gap.

## M2-135 — Host reset walk: how far the reset prefix executes (host) (done)
- Status: **done, verified-host (CTR-126)**. Result: the pinned image walks
  `executed=8`, past the hardware's six, with the CP15 read answered by a
  test-configured resolver; the next refusal is `bic r0,r0,r1` at
  `0x02000AB8` (`data-processing-opcode`); two runs hash identically; host
  **195,390 / 0**, Python **552 OK**.
- Why: the console's stop is measured (CTR-122) and the
  CP15 read is a registered input (CTR-123), but nothing runs the real reset
  prefix off-device to say which instruction class refuses next. A host walk
  with a *test-configured* CP15 resolver is that progress measure, and it is
  not hardware or gameplay evidence.
- Files: new `tools/m2/reset_walk.c`, new `scripts/check_m2_reset_walk.sh`,
  new `tools/tests/test_m2_reset_walk.py`.
- Do not touch: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c` (M2-134 owns them), `src/core/cp15.c`, records,
  `docs/`.
- Inputs: the local USA ARM9 image by path argument (the pinned image
  `c7bd3a50…`, 994,912 B; git-ignored, never committed), loaded into the
  4 MiB window at `0x02000000`, entry `0x02000800`, and a resolver that
  answers CP15 CRn 1 with a *test-configured* `0x00054078` labelled as such
  (not a 3DS value; OA-019 owns those).
- Acceptance: prints `entry=0x02000800 executed=N next_refusal=<class>
  fault_pc=0x… resolver=test-configured image=c7bd3a50…` where N > 6 (the
  hardware stop's six instructions) and the refusal is a named class at an
  address, never invented; a missing or other image is a named refusal with
  exit 2; the tool never writes outside the window and never prints game
  strings; a test asserts a synthetic fixture's result is deterministic and
  that the output is labelled host-only.
- Record: CTR-126.
- Depends on: M2-133 (**done**). May run beside M2-134 (own files only).

## M2-137 — The remaining data-processing opcodes (done)
- Status: **done, verified-host (CTR-127)**. Result: all 16 data-processing
  opcodes execute in immediate and register forms (S and non-S, carry/borrow
  in/out, comparisons/test write no register, MVN complements operand 2);
  host **195,522 checks / 0 failures**, Python **559 OK (2 skipped)**.
- Why: CTR-126's host walk goes past the CP15 stop and
  refuses at `0x02000AB8` on `bic r0,r0,r1`; the subset has AND/EOR/SUB/ADD/
  ORR/MOV/CMP/TST, so RSB, ADC, SBC, RSC, TEQ, CMN, BIC and MVN are all
  refused with the class name and the reset path cannot go further.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c` (its fixtures
  move only where a previously refused encoder now executes).
- Do not touch: `tools/m2/reset_walk.c`, `scripts/check_m2_reset_walk.sh`,
  `tools/tests/test_m2_reset_walk.py` (M2-135 owns them), records, `docs/`.
- Acceptance: the 8 missing opcodes pass exact state tests in immediate and
  register forms (carry for ADC/SBC/RSC, borrow for RSB, `TEQ`/`CMN`/`TST`/
  `CMP` write no register but set flags, `MVN` complements operand 2), an
  S-bit form writes the flags and the non-S form does not, and every form
  outside the subset still refuses by name; re-running `reset_walk --arm9`
  must name a later refusal than `0x02000AB8` and the tool's own expectation
  stays a named class, never a fabricated pass.
- Record: CTR-127.
- Depends on: M2-134 (**done**). May run beside M2-138 (own files).

## M2-138 — Executed-address trace up to the stop (host) (done)
- Status: **done, verified-host (CTR-128)**. Result: `reset_trace --arm9`
  prints 15 executed lines and the refusal `pc=0x02000AD4
  word=0xEE060F10 class=cp15-config refused`; two runs hash identically.
- Depends on: M2-135 (**done**).

## M2-139 — CP15 write hook for a registered (test-configured) handler (done)
- Status: **done, verified-host (CTR-129)**. Result: a registered write
  handler records the write and changes nothing; with none registered the
  refusal is byte-identical to today's console stop. Host **195,619 checks /
  0 failures**, Python **561 OK (3 skipped)**. Named gap: the walk registers
  no writer, so it still stops at 15 (M2-141).
- Why: the reset walk now executes 15 instructions and
  refuses on the DTCM configuration write `mcr p15,0,r0,c6,c0,0` at
  `0x02000AD4`; the app has no resolver registered and unregistered
  writes still refuse, so a registered *write* path is what the walk needs.
- Files: `include/dqix3ds/cp15.h`, `src/core/cp15.c`,
  `src/core/guest_interp.c` (the MCR hook), `tests/test_cp15.c`,
  `tests/test_guest_interp.c`.
- Do not touch: `tools/m2/reset_walk.c`, `scripts/check_m2_reset_walk.sh`,
  `tools/tests/test_m2_reset_walk.py` (M2-140 owns them), `tools/m2/
  reset_trace.c`, `scripts/check_m2_reset_trace.sh`, records, `docs/`.
- Acceptance: with no resolver the write still refuses with the same class,
  PC and zero executed instructions (byte-identical to today's console
  stop); a registered handler answers a *test-configured* write (labelled
  as such, never a 3DS value) and the walk then executes more than 15
  instructions and names its next refusal; the handler **must not change
  the bus/DTCM layout** — it records the write only, and the walk proves
  the memory map is unchanged; an unregistered access still refuses
  identically whether it is a read or a write.
- Record: CTR-129.
- Depends on: M2-133 (**done**). May run beside M2-140 (own files).

## M2-140 — Host walk without a resolver equals the console stop (done)
- Status: **done, verified-host (CTR-130)**. Result: `--no-resolver` prints
  `executed=6 next=coprocessor next_pc=0x02000AB0` and
  `console-stop=equal`; two runs hash identically; the resolver mode is
  unchanged. It also fixed a real gate bug (`next=[a-z-]+` cannot match a
  digit-bearing class, so the real-image branch had been failing silently
  since CTR-127). Host **195,522 / 0**, Python **561 OK (3 skipped)**.
- Why: the console's simulated stop (CTR-122:
  `executed=6`, `fault_pc=0x02000AB0`, `coprocessor`) is the only
  hardware evidence; the walk's no-resolver mode must prove the app path
  still equals it while test tools answer CP15 reads.
- Files: `tools/m2/reset_walk.c` (`--no-resolver` mode),
  `scripts/check_m2_reset_walk.sh`, `tools/tests/test_m2_reset_walk.py`.
- Do not touch: `src/core/cp15.c`, `src/core/guest_interp.c`,
  `tests/test_cp15.c`, `tests/test_guest_interp.c` (M2-139 owns them),
  `tools/m2/reset_trace.c`, records, `docs/`.
- Acceptance: `reset_walk --arm9 <image> --no-resolver` prints
  `resolver=none executed=6 next=coprocessor fault_pc=0x02000AB0` and
  `result=PASS`; any other count, class or address fails the script; two
  runs hash identically; the resolver mode's numbers are unchanged.
- Record: CTR-130.
- Depends on: CTR-122 (**done**). May run beside M2-139 (own files).

## M2-141 — Register a test writer in the walk so it passes the DTCM write (done, one clause unmet)
- Status: **done, verified-host (CTR-131), one acceptance clause NOT met**.
  Result: both tools register a test-configured recorder; the prefix now
  executes `4096` steps (`next=budget fault=stop` at `0x02000958`) and the
  DTCM write is recorded (`recorded=15 last_write=0x15111011`), and the bus
  is digested equal in both modes, so the handler records only. The unmet
  clause: it does **not** name a next refusal — it enters a zeroing loop
  between `0x02000958` and `0x02000968` that runs to the budget instead of
  terminating. It was not faked; the loop and its bounds are M2-143.
- Why: the walk stops at 15 on the DTCM configuration
  write `mcr p15,0,r0,c6,c0,0` at `0x02000AD4`; a registered handler now
  exists (CTR-129) but the walk registers no writer, so the reset path still
  cannot be measured past that point.
- Files: `tools/m2/reset_walk.c`, `scripts/check_m2_reset_walk.sh`,
  `tools/tests/test_m2_reset_walk.py`, `tools/m2/reset_trace.c`,
  `scripts/check_m2_reset_trace.sh`, `tools/tests/test_m2_reset_trace.py`.
- Do not touch: `src/core/cp15.c`, `src/core/guest_interp.c`,
  `include/dqix3ds/cp15.h`, `tests/test_cp15.c`, `tests/test_guest_interp.c`
  (M2-139 owns them), records, `docs/`.
- Acceptance: with a *test-configured recorder* registered, the walk and the
  trace each execute more than 15 instructions and name the next refusal
  (never a fabricated class); the bus digest is identical in both modes, so
  the handler is proven to record only and the memory map is unchanged; the
  `--no-resolver` mode still equals the console stop exactly (`executed=6`,
  `0x02000AB0`, `coprocessor`); two runs hash identically.
- Record: CTR-131.
- Depends on: M2-139 (**done**). May run beside M2-142 (own files).

## M2-143 — Classify the zeroing loop and raise the bound honestly (done)
- Status: **done, verified-host (CTR-133)**. Result: the loop is finite —
  `executed=18546 next=load-store-post-index next_pc=0x02000A34` on
  `ldr r5,[r1],#4`; budget ends are strict failures. Host **195,640 / 0**,
  Python **562 OK (3 skipped)**.
- Why: with a recorder registered the prefix reaches
  `0x02000958` and zeroes memory between `0x02000958` and `0x02000968`
  (`cmp r1,r12` / `stmia r1!,{r0}`) until the 4096-step budget — 4096 words
  is ~16 KiB, so the loop may simply be longer than the budget rather than
  endless.
- Files: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`,
  `scripts/check_m2_reset_walk.sh`, `scripts/check_m2_reset_trace.sh`,
  `tools/tests/test_m2_reset_walk.py`, `tools/tests/test_m2_reset_trace.py`.
- Do not touch: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c` (M2-144 owns
  them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: with the raised bound the prefix either names a real next
  refusal (a class the interpreter itself names, at an address) or prints
  `loop=<start>..<end> words=N bounds=stable` with the loop's own bounds —
  never a fabricated refusal and never an invented class; the loop bounds
  must be identical over two runs; `--no-resolver` still equals the console
  stop exactly; the bus equality in recorder mode is still measured and
  reported, and the budget being hit is named, never called a stop.
- Record: CTR-133.
- Depends on: M2-141 (**done**). May run beside M2-144 (own files).

## M2-144 — A named budget verdict in the interpreter API (done)
- Status: **done, verified-host (CTR-134)**. Result: `dq_interp.run_executed`
  plus `DQ_INTERP_BUDGET` for a caller-set bound, with the counts the run
  reached; the coverage tool prints its own lines. Host **195,640 / 0**.
- Why: CTR-131 shows the tool cannot tell "ran out of
  budget" from "no progress" except through its own loop counter; the
  runtime's step loop needs a verdict the interpreter owns, so a budget is
  never reported as a stop or a refusal.
- Files: `include/dqix3ds/guest_interp.h`, `src/core/guest_interp.c`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-143 owns them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: a bounded run that exhausts its step budget returns a verdict
  named `DQ_INTERP_BUDGET` (not a class, not a stop), with the step count
  it reached; the C API documents it as a *caller-set* budget, not a
  hardware behaviour; an unbounded run never returns it; the class-coverage
  tool counts it as its own line and keeps the pinned counts true; no
  existing refusal changes.
- Record: CTR-134.
- Depends on: M2-134 (**done**). May run beside M2-143 (own files).

## M2-145 — Post-indexed load/store (the next refusal in the reset path) (done)
- Status: **done, verified-host (CTR-135)**. Result: post-indexed LDR/STR/
  LDRB/STRB with writeback execute; the prefix reaches **488,159**
  instructions and refuses at `0x0200EDD4` as `thumb` (a BLX exchange).
  Host **195,722 / 0**, Python **562 OK (3 skipped)**.
- Why: the reset prefix now executes 18,546 instructions
  and refuses at `0x02000A34` on `ldr r5,[r1],#4` (`0xE4915004`) as
  `load-store-post-index` — the next class in the reset path.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-146 owns them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: post-indexed LDR/STR/LDRB/STRB with an immediate offset
  (positive and negative) read/write the right address, write back the base
  register and honour the PC rules; the pre-indexed and register-offset
  forms keep their named refusals; a test proves base writeback and a bus
  refusal mid-transfer keeps the base unwritten; the walk then executes more
  than 18,546 instructions and names a real next refusal.
- Record: CTR-135.
- Depends on: M2-134 (**done**). May run beside M2-146 (own files).

## M2-147 — Thumb-mode execution (the reset path exchanges at 0x0200EDD4) (done, premise corrected)
- Status: **done, verified-host (CTR-137)**. Result: the target table at
  `0x020EEB18` is all even (ARM), so the path does not enter Thumb; BX/BLX
  state exchange is implemented and the prefix now refuses at
  `0x0200BA08` as `register-shift`. Host **195,729 / 0**.
- Why: the reset prefix now executes 488,159
  instructions and refuses at `0x0200EDD4` as `thumb`: the game hands
  control to Thumb code, which the interpreter does not decode, so the
  reset path cannot go further.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-148 owns them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: `bx`/`blx` switch state and the FREE[0] bit drives the
  decode; the Thumb subset the reset path needs (MOV/CMP/ADD/SUB, push/pop,
  LDR literal, conditional/unconditional branch, BL) executes with correct
  flags; every other Thumb class is refused by its own name (never
  `thumb`); the walk then executes more and names a real next refusal;
  nothing becomes a timing or gameplay claim.
- Record: CTR-137.
- Depends on: M2-145 (**done**). May run beside M2-148 (own files).

## M2-149 — ARM register-specified shift (the next refusal in the reset path) (done)
- Status: **done, verified-host (CTR-139)**. Result: register shifts and
  RRX execute; the prefix now reaches `executed=488419 next=
  extra-load-store-register-offset next_pc=0x020CA3C8` with `bus=changed`
  (the guest writes memory), a gate invariant corrected deliberately.
  Host **195,785 / 0**, Python **567 OK (5 skipped)**.
- Why: the prefix executes 488,183 instructions and
  refuses at `0x0200BA08` on `0xE1B02211` (`MOVS r2,r1,LSL r2`) as
  `register-shift`, so a register-specified shift is the next class (the
  immediate-shift forms already execute).
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-150 owns them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: LSL/LSR/ASR/ROR/RRX with a register shift amount execute in
  the data-processing forms that already use immediate shifts, including the
  C/V rules (logical C from the shifter, arithmetic overflow only for
  ADD/SUB, a shift of 0 or 32 and RRX by register); a shift that
  overflows the word and the ARMv5 UNPREDICTABLE forms stay refusals; the
  walk then executes more than 488,183 instructions and names a real next
  refusal.
- Record: CTR-139.
- Depends on: M2-145 (**done**). May run beside M2-150 (own files).

## M2-150 — Cross-check the walk and the trace observe the same stop (done)
- Status: **done, verified-host (CTR-140)**. Result: a new gate compares
  count, class, PC and all three snapshot lines between the walk and the
  trace; `snapshots=3 equal`, `determinism=equal`, `result=PASS`.
- Why: the walk and the trace are separate tools with
  their own interpreter binding, and CTR-138's snapshot is only printed by
  each; nothing proves they agree on the count, refusal, PC and snapshot.
- Files: new `scripts/check_m2_state_consistency.sh`, new
  `tools/tests/test_m2_state_consistency.py`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-148 owns them), `src/core/guest_interp.c`,
  `tests/test_guest_interp.c` (M2-149 owns them), records, `docs/`.
- Acceptance: the new script runs both tools on the pinned image and fails
  unless the executed count, next class, next PC and every snapshot line
  agree exactly and are labelled host-only; a missing image is a named
  skip, never a pass; two runs of the pair hash identically.
- Record: CTR-140.
- Depends on: M2-148 (**done**). May run beside M2-149 (own files).

## M2-151 — Extra load/store with a register offset (done)
- Status: **done, verified-host (CTR-141)**. Result: the prefix executes
  **488,732** instructions and refuses at `0x020C9A44` on
  `LDMIA r13!,{r4,pc}` (`POP {r4,pc}`, a function return) as `pc`. Host
  **195,822 / 0**, Python **567 OK (5 skipped)**. Named gap: LDRD/STRD
  still refuse as `extra-load-store`.
- Why: the prefix executes 488,419 instructions and
  refuses at `0x020CA3C8` as `extra-load-store-register-offset` (the
  halfword/signed-byte/doubleword forms with a register offset), the next
  class in the game's setup code.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-152 owns them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: LDRH/STRH/LDRSB/LDRSH and LDRD/STRD with a register offset
  (and with writeback where ARMv5 allows it) execute with correct
  addressing and base writeback; the ARMv5 UNPREDICTABLE forms (PC as the
  base or the offset register, writeback into a transferred base) stay
  refused by name; the walk then executes more than 488,419 instructions
  and names a real next refusal.
- Record: CTR-141.
- Depends on: M2-145 (**done**). May run beside M2-152 (own files).

## M2-152 — Say what the guest wrote (`bus=changed` is not a regression) (done)
- Status: **done, verified-host (CTR-142)**. Result: a fourth snapshot
  line quantifies the writes (`changed=45 first=0x020F33BA
  last=0x023E3FFF`); `--no-resolver` reports `changed=0`. Host
  **195,822 / 0**, Python **567 OK (5 skipped)**.
- Why: CTR-139 corrected `bus=equal` to `bus=changed`
  because the guest now writes memory itself; the tools report only the
  final digest, so a reader cannot tell how much the guest wrote or where.
- Files: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`,
  `scripts/check_m2_reset_walk.sh`, `scripts/check_m2_reset_trace.sh`,
  `tools/tests/test_m2_reset_walk.py`, `tools/tests/test_m2_reset_trace.py`.
- Do not touch: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c` (M2-151 owns
  them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: both tools print the number of changed bytes and the first
  and last changed address as host-only lines, measured by comparing the
  bus before and after; two runs hash identically; `--no-resolver` still
  reports `bus=equal` with zero changed bytes, and the CP15 unit test still
  proves a handled CP15 write changes no byte.
- Record: CTR-142.
- Depends on: CTR-139 (**done**). May run beside M2-151 (own files).

## M2-153 — LDM with the PC in the list (the game's function return) (done)
- Status: **done, verified-host (CTR-143)**. Result: the return is taken
  (writeback before the branch, PC loaded last, odd target refused); the
  prefix reaches **489,472** instructions and refuses at `0x0207C34C` as
  `load-store-register-offset`. Host **195,860 / 0**, Python **567 OK**.
- Why: the reset prefix executes 488,732 instructions
  and refuses at `0x020C9A44` on `0xE8BD8010` (`LDMIA r13!,{r4,pc}`) as
  `pc` — a real function return; refusing it stops the path at every
  return, so it is the next class.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-154 owns them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: LDM/STM execute for all four addressing modes with
  writeback as now; an LDM whose list holds the PC **branches** to the
  loaded value (with the ARMv5 state rules: an odd value is UNPREDICTABLE
  and stays refused, and the PC is loaded last); an STM with the PC in the
  list stays refused by name; a writeback into a base that the list also
  loads keeps its named refusal; the branch is reported as a class (never
  as `pc`), and the walk then executes more and names a real next refusal.
- Record: CTR-143.
- Depends on: M2-134 (**done**). May run beside M2-154 (own files).

## M2-154 — `--max-steps` for the walk and the trace (done)
- Status: **done, verified-host (CTR-144)**. Result: `--max-steps N`
  bounds a run, its end is a named budget failure with no snapshot, the
  default is unchanged, and invalid values are `exit 2` usage errors.
  Host **195,918 / 0**, Python **571 OK (7 skipped)**.
- Why: the step bound is a compiled constant, so a
  caller cannot raise it for one run (CTR-135 needed a code change to go
  from 65,536 to 1,048,576) and cannot lower it to prove a budget end is
  a failure.
- Files: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their scripts
  and Python tests.
- Do not touch: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c` (M2-153 owns
  them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: `--max-steps N` bounds a run and its end is a named budget
  failure (never a stop/refusal), the default stays the compiled constant,
  a zero/negative/absent value is a named usage error, and a lowered bound
  demonstrably fails the same way while the scripts keep using the default;
  `bus`, snapshot and count/class/PC output is unchanged on the default.
- Record: CTR-144.
- Depends on: M2-143 (**done**). May run beside M2-155 (own files).

## M2-155 — Single word/byte load/store with a register offset (done)
- Status: **done, verified-host (CTR-146)**. Result: register-offset loads
  and stores execute pre- and post-indexed; odd shift amounts stay a named
  refusal (the Smulbb encoding collision). The prefix reaches **496,558**
  instructions and refuses at `0x02001A4C` on a post-indexed *extra*
  load/store. Host **195,918 / 0**, Python **571 OK (7 skipped)**.
- Why: the prefix executes 489,472 instructions and
  refuses at `0x0207C34C` as `load-store-register-offset` — `LDR/STR
  r,[r,r]` with a register offset, the last common addressing form the
  game's code uses (the extra load/store register-offset forms already
  execute).
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-154 owns them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: LDR/STR/LDRB/STRB with a register offset (shifted or not, as
  ARMv5 allows) execute for the pre-indexed and post-indexed forms with
  correct base writeback; PC as base or offset register, writeback into a
  transferred base and the unprivileged forms keep their named refusals;
  the walk then executes more and names a real next refusal.
- Record: CTR-146.
- Depends on: M2-145 (**done**). May run beside M2-154 (own files).

## M2-157 — Post-indexed extra load/store (halfword/signed) (done)
- Status: **done, verified-host (CTR-147)**. Result: post-indexed
  halfword/signed loads and stores execute with the base written back
  after the transfer; the prefix reaches **511,603** instructions and
  refuses at `0x02001F68` as `pc` (a switch-table jump). Host **195,948
  / 0**, Python **580 OK (7 skipped)**.
- Why: the prefix executes 496,558 instructions and
  refuses at `0x02001A4C` on `0xE0D130D1` (`LDRSB r3,[r1],#0xD1`) as
  `load-store-post-index` — the extra (halfword/signed-byte) form with a
  post-index, which the extra path does not yet take.

## M2-158 — Gate the artifact table against `dist/SHA256SUMS` (done)
- Status: **done, verified-host (CTR-148)**. Result:
  `scripts/check_records_artifacts.sh` is a real gate (it flagged the
  stale elf row and a missing row), the rows were corrected and it now
  reports `issues=0 result=PASS`. Run by hand before a handoff, not in
  `make check` (a fresh clone has no `dist/`).
- Why: PROJECT_STATE's artifact table has carried a stale size/hash row
  at least twice (the `dqix3ds.cia` row once said it was on the card,
  which the FTP failures contradict), and nothing checked the table
  against the files it describes.
- Files: new `scripts/check_records_artifacts.sh`, new
  `tools/tests/test_records_artifacts.py`.
- Do not touch: the tools and their scripts/tests, `src/core/*`,
  `tests/*` (M2-157 owns them), `TASKS.md`, `PROJECT_STATE.md`,
  `OWNER_ACTIONS.md`, `docs/` — the gate only **reads** them.
- Acceptance: for each `dist/` package the script compares the table's size
  and sha256 with the actual file and with `dist/SHA256SUMS`, failing with
  the differing field named; a missing file is a named failure; one
  recently-superseded row (named `superseded`) may differ only because it
  is labelled as superseded; a report names the card status as `unknown`
  when the last upload failed, never `on the card`.
- Record: CTR-148.
- Depends on: CTR-145 (**done**). May run beside M2-157 (own files).

## M2-159 — Data-processing with the PC as destination (switch jump) (done)
- Status: **done, verified-host (CTR-149)**. Result: the switch jump
  branches (at `BASE` with `r0=1`, `PC=BASE+12`), `MOV pc,lr` returns and
  a failed condition continues; the prefix reaches **584,291**
  instructions. Host **196,003 / 0**, Python **588 OK (9 skipped)**.
- Why: the prefix executes 511,603 instructions and
  refuses at `0x02001F68` on `0x908FF100` (`addls pc,pc,r0,lsl #2`) as
  `pc` — a PC-relative switch-table jump (data-processing with
  `Rd=R15`), the idiom the game's compiled jump tables use.
- Files: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c`.
- Do not touch: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their
  scripts and tests (M2-160 owns them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: ADD/SUB/MOV/MVN/CMP-style data-processing where the
  destination is the PC (conditionally, when the condition passes) branches
  with an interworking-correct state change, while an unwritten or
  unreadable destination, register-specified shifts of the PC and the
  UNPREDICTABLE forms keep their named refusals.
- Record: CTR-149.
- Depends on: M2-157 (**done**). May run beside M2-160 (own files).

## M2-160 — A permanent write-report mode for the tools (done)
- Status: **done, verified-host (CTR-150)**. Result: `--dump-writes`
  prints the changed aligned words and a digest up to a named cap, with a
  plain run byte-identical (default stdout `eed85948…` = the recorded
  `ee85948d…` on the committed interpreter). Host **195,918 / 0** at that
  point, Python **588 OK (9 skipped)**.
- Why: the write report (`changed=N first last`) was
  verified by a temporary diagnostic that had to be reverted, and nobody
  can repeat that check. A capped `--dump-writes` that prints the changed
  bytes (aligned word runs, capped and hashed)   makes the report routine auditable, with temp files under the ignored
  build/tmp.
- Files: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`,
  `tools/tests/test_m2_reset_walk.py`, `tools/tests/test_m2_reset_trace.py`.
- Do not touch: `src/core/*`, `include/dqix3ds/*`, `tests/*`,
  `tools/m2/interp_coverage.c` (M2-159 owns them), records, `docs/`.
- Acceptance: `--dump-writes` prints at most a named cap of changed bytes
  with their addresses and a digest, and with no flag the output is
  byte-identical to today; the scripts keep the default.
- Record: CTR-150.
- Depends on: M2-154 (**done**). May run beside M2-159 (own files).

## M2-161 — Serve the ITCM as its own RAM window
- Status: **done, verified-host (CTR-151)**. Result: the brief's alias
  premise was wrong - the mirror at `0x02400000` already worked, and a
  temporary debug print (reverted) found the refused byte write at
  `0x01FFD364`, inside the ITCM at `0x01FF8000`. The bus gained
  `dq_bus_attach_ram_window` (its own bytes), the runtime attaches a
  zeroed 32 KiB ITCM, and the walk/trace `inside` criterion covers
  attached windows. The prefix now reaches **589,524** instructions and
  refuses on a fetch at `0x01FFD364`. Host **196,040 / 0**, Python
  **589 OK (9 skipped)**.
- Files: `src/core/memory.c`, `include/dqix3ds/memory.h`,
  `src/core/game_runtime.c`, `include/dqix3ds/game_runtime.h`,
  `tests/test_memory.c`, `tests/test_game_runtime.c`; plus the `inside`
  criterion in `tools/m2/reset_walk.c` and `tools/m2/reset_trace.c`.
- Record: CTR-151.

## M2-162 — Load the ITCM bank in the reset path (done)
- Status: **done, verified-host (CTR-153)**. Result: the bank's real
  source is `arm9/itcm.bin` (5,952 B, sha1 `d76b5a10…`, the autoload
  record `{0x01FF8000, 0x1740, 0x5B40}`), placed by
  `dq_itcm_bank_place_verified` with named refusals; the app is not wired
  yet and the tools are wired by CTR-155 (`--itcm`).
- Why: the prefix reaches 589,524 instructions and
  refuses on a fetch at `0x01FFD364` of `0xFFFFFFFF` (the guest's own
  fill): the guest jumps into ITCM code it expects to have been placed
  there by the entry loader, which this project does not do yet.
- Files: new `src/core/reset_entry.c` + `include/dqix3ds/reset_entry.h`,
  new `tests/test_reset_entry.c`, `Makefile.host` (only to register the
  new test file).
- Do not touch: `src/core/memory.c`, `include/dqix3ds/memory.h`,
  `src/core/game_runtime.c` or `game_runtime.h` (M2-161 owns them), the
  tools, records, `docs/`.
- Acceptance: the reset path places a named bank into the ITCM window
  before the prefix starts (bounded by the window size, with a short bank
  a named refusal and never a silent overrun), proven with a synthetic
  fixture that executes the placed bank; the pinned image's ITCM source
  data must be identified from the image, and if it cannot be, that is
  reported as a gap rather than fabricated.
- Record: CTR-152.
- Depends on: M2-161 (**done**). May run beside M2-163 (own files).

## M2-163 — Measure the digest and write report over every window (done)
- Status: **done, verified-host (CTR-154)**. Result: the digest, the
  `bus-write` line and `--dump-writes` cover every attached window with
  true min/max and named window lines; the real image now reports
  `first=0x01FFD364` (48 ITCM bytes), and `--fixture-window` proves a
  window-only write (`main=equal`).
- Why: the bus digest, the write report and
  `--dump-writes` still digest main RAM only, so “the handler records
  only” and the 6,327 changed bytes are measured over part of the
  guest's memory: an ITCM write today would not appear in the report.
- Files: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`,
  `tools/tests/test_m2_reset_walk.py`, `tools/tests/test_m2_reset_trace.py`.
- Do not touch: `src/core/*`, `include/dqix3ds/*`, `tests/*`,
  `tools/m2/interp_coverage.c` (M2-162 owns the reset path), records,
  `docs/`.
- Acceptance: the digest, the `bus-write` line and the dump cover main
  RAM **and** each attached window, with the window named per line, a
  bounded total and a named truncation; a plain run is byte-identical to
  today, and a synthetic fixture proves an ITCM-only write is reported.
- Record: CTR-153.
- Depends on: M2-160 (**done**). May run beside M2-162 (own files).

## M2-164 — Dual (extra) load/store transfers (done)
- Status: **done, verified-host (CTR-152)**. Result: LDRD/STRD execute
  pre/post-indexed, and a **silent misdecode was found**: an LDRD had been
  read as a byte store (the shared bits 7-4), so the write report moves
  `changed=6327` → `10748` with the executed count unchanged. Host
  **273,887 / 0**, Python **589 OK (9 skipped)**.

## M2-165 — Map the NDS IO register block at `0x04000000` (done)
- Status: **done, verified-host (CTR-156)**. Result: DISPCNT and
  DISPCNTSUB are stored and named (evidence in `docs/re/NDS_IO_MODEL.md`),
  the names are printed by the walk, and the prefix now stops on IPCFIFOCNT
  at `0x04000184` after **598,325** instructions. Host **273,935 / 0**,
  Python **589 OK (9 skipped)**.
- Why: with the ITCM bank placed (CTR-155) the reset prefix executes
  **597,959** instructions (`+8,435`) and stops on a **bus read of width 4
  at `0x04000000`** - the NDS IO register block, which the bus did not map.

## M2-166 — The IPC peer, or a named device stop
- Status: **done, verified-host (CTR-157)**. Decision: **named end**, not a
  modeled peer — a peer would need a documented nibble sequence and its
  timing. The walk prints `stop=ipc device=IPCFIFOCNT addr=0x04000184
  peer=unmodeled` then `result=PASS`, gated on the address being one
  `dq_ds_io_refused_name` names (so TIMER1/DMA/unnamed gaps still fail),
  `executed >= MIN_EXECUTED`, a recorded write, and the PC inside guest
  memory. `--fixture-io` is the negative control (TIMER1 store → still
  `UNEXPECTED`); `--fixture`/`--fixture-window` and the non-ITCM run are
  byte-identical. The devices stay unattached and unmodeled.
- Why: the prefix reaches 598,325 instructions and
  stops on a 2-byte write of `0xC408` to IPCFIFOCNT (`0x04000184`) at
  `0x020CAD78` in `ZeroInitializeIPCCommandHandling`, then polls IPCSYNC
  (`0x04000180`) for the peer's nibble. Mapping the FIFO alone
  would only move the stop into a poll that never sees an answer, so this is
  a decision, not a register: model a peer (a documented nibble sequence,
  which is a timing claim this project may not make) **or** record the IPC
  device as the run's named end.
- Files: `docs/re/HLE_CONTRACTS.md` (the decision), and, if the decision is
  "named end", `tools/m2/reset_walk.c` + its Python tests only.
- Do not touch: `src/core/*`, `include/dqix3ds/*`, `tests/*`, records
  outside the decision line.
- Acceptance: the decision is recorded with its reason and its limit; if a
  peer is modeled, every value comes from a source and the run still names
  a real next refusal; if it is a named end, the walk prints `ipc` as its
  stop class and the gate accepts it as an end rather than a PASS-by-luck.
- Record: CTR-157.
- Depends on: M2-165 (**done**).

## M2-148 — Snapshot the CPU state where the reset path stops (done)
- Status: **done, verified-host (CTR-138)**. Result: three deterministic
  host-only snapshot lines (r0-r15, CPSR, bus digest) at the stop; a
  budget end prints none. Host **195,729 / 0**, Python **562 OK (3
  skipped)**.
- Why: the walk and trace name the refusal and the
  step count, but not the register file, CPSR or the bus digest at that
  point, so the owner cannot compare the stop's state with the console's.
- Files: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`,
  `scripts/check_m2_reset_walk.sh`, `scripts/check_m2_reset_trace.sh`,
  `tools/tests/test_m2_reset_walk.py`, `tools/tests/test_m2_reset_trace.py`.
- Do not touch: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c` (M2-147 owns
  them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: at the stop both tools print r0-r15, CPSR and the bus digest
  as one deterministic multi-line block labelled host-only; two runs hash
  identically; the values are the interpreter's own (never presented as
  the console's), and a budget end still fails instead of printing a
  snapshot that did not happen.
- Record: CTR-138.
- Depends on: M2-143 (**done**). May run beside M2-147 (own files).

## M2-146 — List the CP15 writes the game actually performs (done)
- Status: **done, verified-host (CTR-136)**. Result: the tools group the
  CP15 accesses per register with a count and first/last value; the prefix
  writes CP15 37,094 times (cache maintenance). Host **195,722 / 0**, Python
  **562 OK (3 skipped)**.
- Why: OA-019 needs to know which CP15 values the
  reset prefix uses; CTR-131 reports only `last_write`, so the set of
  writes is not listed, and the owner cannot supply the real values.
- Files: `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`,
  `scripts/check_m2_reset_walk.sh`, `scripts/check_m2_reset_trace.sh`,
  `tools/tests/test_m2_reset_walk.py`, `tools/tests/test_m2_reset_trace.py`.
- Do not touch: `src/core/guest_interp.c`, `include/dqix3ds/guest_interp.h`,
  `tests/test_guest_interp.c`, `tools/m2/interp_coverage.c` (M2-145 owns
  them), `src/core/cp15.c`, records, `docs/`.
- Acceptance: both tools print one deterministic line per CP15 access
  (`cp15 write crn=6 value=0x…`, `cp15 read crn=1`), capped and labelled
  host-only; the list is identical over two runs; a register/read the walk
  refuses still names its class, so the list is only about what executed;
  the list is never presented as a 3DS value and the tests assert the
  labels and the determinism.
- Record: CTR-136.
- Depends on: M2-141 (**done**). May run beside M2-145 (own files).

## M2-188 — Name SWI as `swi`, not `coprocessor` (done 2026-12-07)
- Status: **done** (recorded as M2-224). `DQ_INTERP_UNSUPPORTED_SWI` with the
  name `swi`, decoded before the space switch; fixtures in `interp_coverage`
  and `test_guest_interp`, and the pinned counts (18 -> 19 classes, 49 -> 50
  fixtures) moved in `check_interp_coverage.sh`, `check_opcode_census.sh` and
  the Python tests. `python-test` and `tool-gates` PASS.

## M2-189 — Decide the two refused load/store forms on real code (done 2026-12-07)
- Status: **done** (recorded as M2-223). Pre-indexed **immediate** writeback at
  `0x0200099C` (`ldrb r5,[r3,#-1]!`, 16 words) is implemented with tests; the
  odd-shift register offset at `0x0200C204` (`ldrb r1,[r0,lr,lsr #15]`, 9 words)
  stays a named `load-store-register-offset` refusal because bits 7-4 are shared
  with ARMv5TE media multiplies and the encoding cannot be told apart from the
  image alone. The reset gate is unchanged at 601,346 instructions.

## M2-173 — M2 exits at the IPC boundary (done)
- Status: **done** — owner chose Option A; recorded as **ADR-015**. Peer,
  exception entry, interrupt sources and timing are M3.

## M2-174 — Whole-image opcode census (done)
- Status: **done, verified-host (CTR-164)**. `words=248728 supported=239575
  refused=8544 bus=609 swi=950` on `arm9.bin`; no second decoder; gate in
  `make check`; 8 tests.
- Files: `tools/m2/opcode_census.c`, `scripts/check_opcode_census.sh`,
  `tools/tests/test_opcode_census.py`, `Makefile.host`.

## M2-175 — SWI census (done)
- Status: **done, verified-host (CTR-165)**. 950 SWI-encoded words, 737
  distinct; every plausible site is data; refusal name is `coprocessor` (G4,
  now M2-188).

## M2-187 — IRQ delivery audit (done)
- Status: **done** (CTR-166), recorded in `docs/re/M2_IRQ_AUDIT.md`. G1–G3 are
  M3 (ADR-015); G4/G6 are M2 tasks above; G5 is a record/assert task.

## M2-172 — Gate hygiene: the `$1`-as-the-flag class (done)
- Status: **done, verified-host (CTR-163)**. Three more instances swept and
  fixed; `check_m2_reset.sh` was also unwired and had drifted (`io=7` vs the
  probe's `io=9`), so it is now in `tool-gates`. Census `--itcm`,
  `--no-constructors` and the duplicate make target cut.

## M2-171 — Trace the sub-boundary address by address (done)
- Status: **done, verified-host (CTR-162)**. Result: `reset_trace --itcm
  --resume-ipc` traces the continuation from `0x020CAD7C`: the 189
  instructions are **63 distinct PCs** and **8 call targets**, all interrupt
  setup. The tool had no `--itcm` at all before, so the premise could not be
  reached there.
- Files: `tools/m2/reset_trace.c`, `tools/tests/test_m2_reset_trace.py`,
  `scripts/check_m2_reset_trace.sh`.

## M2-170 — Which functions of the post-IPC closure touch a device? (done)
- Status: **done, verified-host (CTR-161)**. Result: 491 functions, **20 name a
  candidate device**, 471 name none, 17 distinct addresses (5 modeled, 2
  named-refused, **10 unmodeled**). A lower bound: only PC-relative literals
  and rotated `mov` immediates are seen, which the tool prints.
- Files: `tools/ctr016/device_census.py`, `scripts/check_device_census.sh`,
  `tools/tests/test_device_census.py`, `Makefile.host`.

## M2-169 — The post-IPC closure as an executed sub-boundary (done)
- Status: **done, verified-host (CTR-160)**. Result: `reset_walk
  --resume-ipc` continues at `0x020CAD7C` with the state the run itself
  reached (registers printed, nothing reset, the refused store omitted and
  named), and executes **189 instructions** before ending on a 2-byte
  **read** of IPCSYNC at `0x020CADA4`.
- What that means: the code between the store and the poll is interrupt
  plumbing served by the modeled IME/IE/IF, so modelling IPCFIFOCNT alone
  buys 189 instructions and no more; the 491-function static closure is not
  reachable by execution, only its prologue runs.
- Labelling: every line carries `handshake=not-crossed ipc-store=not-
  performed`, the premise is checked (no ITCM bank → refuse with the real
  end), and the gate fails if the wording ever flips.
- Files: `tools/m2/reset_walk.c`, `tools/tests/test_m2_reset_walk.py`,
  `scripts/check_m2_reset_walk.sh`, `docs/re/NDS_IO_MODEL.md`.

## M2-167 — The walk gate must cover the named end (done)
- Status: **done, verified-host (CTR-158)**. Why: `check_m2_reset_walk.sh`
  never ran `--itcm`, so M2-166's named end was covered only by a Python
  test, and its documented `--arm9 PATH` was parsed as `$1` (the flag), so
  the real-image branch could not run from the command line at all.
- Result: arguments parsed (unknown → exit 2); `--itcm` slice derived from
  the image's directory (missing slice = named skip of that check); exact
  stop line asserted; `itcm_executed > non-itcm_executed` read from the runs
  instead of pinning a count; `--fixture-io` negative control kept and
  mutation-tested. Both this gate and `check_interp_coverage.sh` now run in
  `make check` (`tool-gates`, image-free, ~1 s, named skip).
- Files: `scripts/check_m2_reset_walk.sh`, `Makefile.host`.

## M2-168 — Which refusal class does the real prefix reach? (done)
- Status: **done, verified-host (CTR-159)**. Result: **none**. With the ITCM
  bank placed the prefix executes 598,325 instructions and ends on a bus
  fault at the IPC device; all 18 classes report `refusals=0`. So the next
  blocker on this path is a device, not an instruction class — which is the
  measured reason not to prioritise interpreter classes for the reset path.
- Limit stated by the tool itself: it stops at the first refusal and steps
  over nothing, because skipping an instruction would fabricate state.
- Files: `tools/m2/interp_coverage.c`, `scripts/check_interp_coverage.sh`,
  `tools/tests/test_interp_coverage.py`.

## M2-142 — A CP15-write fixture in the class-coverage tool
- Status: **done, verified-host (CTR-132)** — the entry was stale at
  "queued"; the fixture landed in `dd218f7` and was re-verified 2026-12-06:
  `interp-coverage: image=none covered=3 refused=18 fixtures=49`, with
  `cp15-write fixture=test-configured result=PASS … bus=unchanged` and
  `cp15-write unregistered=refused class=coprocessor`. The MCR is
  `0xEE060F10` (`mcr p15,0,r0,c6,c0,0`); the bus must be byte-unchanged;
  counts unchanged because the fixture runs outside `k_fixtures`; two runs
  byte-identical; 4 tests OK. Not mutation-tested (that would edit the tool
  the task froze).
- Why: CTR-129 registers a write handler, but
  `tools/m2/interp_coverage.c` covers the classes only through read and
  `coprocessor` fixtures; a registered write has no synthetic fixture, so
  the write path is uncovered while the read path is gated.
- Files: `tools/m2/interp_coverage.c`, `tools/tests/test_interp_coverage.py`,
  `scripts/check_interp_coverage.sh`.
- Do not touch: `src/core/cp15.c`, `include/dqix3ds/cp15.h`,
  `tests/test_cp15.c`, `tests/test_guest_interp.c` (M2-139 owns them),
  `tools/m2/reset_walk.c`, `tools/m2/reset_trace.c`, their scripts and tests
  (M2-141 owns them), records, `docs/`.
- Acceptance: the tool registers a *test-configured* writer (labelled as
  such), runs `mcr p15,0,r0,c6,c0,0`, asserts the recorded value and that
  the bus is byte-unchanged, and names a `cp15-write` fixture; the pinned
  `covered=` / `refused=` / `fixtures=` counts stay true; without a
  registered writer the same MCR is refused as today and counted as
  `coprocessor`; `uncovered_classes=0` and `result=PASS` still print, and
  two runs are identical.
- Record: CTR-132.
- Depends on: M2-139 (**done**), M2-136 (**done**). May run beside M2-141
  (own files).

## M2-136 — Interpreter class coverage on synthetic words (host) (done)
- Status: **done, verified-host (CTR-125)**. Result: `tools/m2/interp_coverage.c`
  plus `scripts/check_interp_coverage.sh` and its Python test print
  `covered=3 refused=17 fixtures=33 uncovered_classes=0 result=PASS`; host
  **195,147 / 0**, Python **546 tests OK**; named gap: per-class coverage
  is a fixture declaration, and `DQ_INTERP_STOP`'s wording differs from a
  measured `bx lr` (M2-134).
- Why: the interpreter states its subset in prose; nothing
  counts which classes a fixture exercises, so a regression can drop a class
  without failing a test.
- Files: new `tools/m2/interp_coverage.c`, new
  `scripts/check_interp_coverage.sh`, new
  `tools/tests/test_interp_coverage.py`.
- Do not touch: `src/core/guest_interp.c` (read-only consumer of its API),
  `tests/test_guest_interp.c` (another owner), records, `docs/`.
- Acceptance: a fixture list of synthetic instruction words (not game bytes)
  decodes each through `dq_interp_step` and prints per-class counts of
  executed/refused, with every class the header claims covered and a named
  refusal for each class it excludes; the tool never opens a ROM and never
  prints an address from one; a refused class stays refused with no resolver
  registered.
- Record: CTR-125.
- Depends on: M2-108. May run beside M2-133 (own files only).

## Needs the owner or hardware (not dispatchable)
- **OA-020 (open): the game image on the SD card** — CTR-117's report had
  no `entry` because `sdmc:/3ds/dqix3ds/boot/arm9.bin` is absent. The app
  prints `entry   no-image`, so the interpreted entry cannot run on a
  console until the owner copies that one file.
- OA-004 console session: touch crosshair and any measured platform gate.
  **Not** a first-town trace: the port cannot reach the first town yet, so a
  capture of the port there is impossible until the runtime boots it (the
  real blocker, and it is code, not evidence).
- **A decision on the reference oracle (owner):** differential evidence
  needs the *original* game's behaviour, not the port's. The repo names a
  pinned melonDS build as oracle-only (REUSE_MATRIX, no code reuse) and
  CTR-020 is queued/blocked on a lawful ROM plus a pinned emulator build;
  TEST_MATRIX tier 5 differential is "not started". Real-DS capture
  hardware is the other option. Until one is chosen, no differential
  verdict can be more than self-consistency.
- Whole-game differential evidence and M2 gate acceptance.
- First overlay **code** entry: a runtime trace is required (static evidence
  only bounds it to "request 29, code entry unsettled").
- **OA-019 (open): the 3DS-specific CP15 configuration inputs** — the
  VINITHI level, endian configuration and TCM geometry. Until it arrives
  ADR-014 keeps every CP15 access but CRn 7 a refusal, and the reset entry
  stops at `0x02000AB0`.
- OA-003 CI (deferred), Old/2DS hardware (deferred), DLC/quest-guest items
  (CTR-058/059/060).

## Do not do
- Never edit records or docs from a subagent.
- Never fabricate timings, coverage or a "PASS" label, and never quote a
  fixture-stamped run as evidence.
- Never load, commit or upload game bytes, saves or ROMs; synthetic fixtures
  only.
- Never weaken a gate, skip a test or relax an assertion to make a check pass.
- Never resolve the overlay class question by loading an arbitrary overlay at a
  shared base.
