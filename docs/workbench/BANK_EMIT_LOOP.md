# The emit loop, the SWI wall, and the dispatch table (CTR-381)

Status: host work. **Compiled**, **CPU differential verified** up to the first
SWI, **not hardware**. No graphics change; lane C stays parked.

## 1. The gap became an emit request

The canonical walk used to end at `0x020001C2` with `bridge=dispatch miss`. Two
changes make that a request for the next emit pass instead of a verdict:

- `run_bridge` now keeps dispatching whenever the bank returns with control
  still moving: only a stop request, a runtime fault, the sentinel PC
  (`0x01FF96D4`) or a real return-to-caller (PC == the caller's LR) ends the
  run. Any other return re-enters at the PC the block left.
- A dispatch miss prints the request the seed list needs:

```
emit: missing-target 0x020001C2 mode=thumb insns=599583
```

`tools/ctr016/absorb_missing_targets.py` reads those lines, adds each target to
`tools/ctr016/arm9_reset_seeds.json` and **splits the seed that contains it**,
because the bank needs an entry at the address the guest jumped to, not only at
the range start. Here `thunk_020001c0` (`0x4770` `bx lr`, size 4) became size 2
and `walk_020001c2` (`0xDF0B`, `swi 0x0B`) became its own 2-byte Thumb seed.

## 2. Two defects the loop exposed, both fixed

- **The redispatch dropped the guest's mode.** `dq_runtime_enter` dispatches
  with exchange semantics and reads the mode from bit 0 of its argument, so
  passing an even PC cleared the guest's T bit and turned a Thumb run into ARM
  code. It now passes `pc | (T ? 1 : 0)`.
- **The plan format refused a Thumb entry.** `entry` had to be 4-byte aligned,
  so a Thumb target could not be the start of a run. `_entry` now accepts an
  odd address as a Thumb entry (bit 0) and rejects only the impossible 2 mod 4.

## 3. Result on the canonical boot

Bank `build/bank/ctr381` (reset profile, emitted from seeds, 203 entries,
coverage 6.909% of the ARM9 image). The walk now runs the full limit:

```
insns=3000000/3000000  gen stop 0x020CAE8C  entry_3fdc=0x00000000
```

There is **no bank gap** in 3,000,000 instructions. The stop at `0x020001C2` is
gone. The thickness that remains is the reference engine (section 4).

## 4. The SWI wall: the reference engine does not model a BIOS call

At the same instruction count the two engines agree except for the SWI:

| step | result |
| --- | --- |
| limit 599,583 | `r0=PASS cpsr=PASS memory=PASS`, `r15` gen `0x020001C2` ref `0x020001C4` |
| limit 3,000,000 | reference leaves the 4 MiB window at 599,592, PC `0xFDF352DC` |

The reference has executed the `swi 0x0B` and moved on; the generated bank has
not yet entered its block. Then the reference takes the BIOS path into an
unmapped address, because `run_reference` in `tools/m2/diff.cpp` does not call
`dq_bios_swi` — the service that exists in `src/core/guest_bios.c` (CpuSet
`0x0B`, LZ77 `0x11`/`0x12`, WaitByLoop `0x03`) and that the generated runtime
does call. Until the reference uses the same service, no differential can cross
the first SWI on this path, and the entry at `0x020001C2` cannot be verified
*through* it.

The isolated entry fixture (`tools/m2/scripts/gap-c2.dqs`, `entry 0x020001C3`)
also starts the reference in ARM mode: `run_reference` sets `cpu.thumb = false`
instead of taking the mode from the entry's bit 0. Both defects are in the
reference, not in the bank.

## 5. The dispatch table

The DTCM is `0x027E0000 + 16 KiB` (`walk[0] tcm ... dtcm=on base=0x027E0000`), so
"the table at `0x027E0000`" is **DTCM+0**, the first 32 words, one entry per IF
bit. The handler word is DTCM+`0xFDC`.

The install routine at `0x020C8A60` shows both forms:

```
20c8a64: str r1, [r0]        ; r1 = 0, clears the first table word
20c8a7c: ldr r1, [pc]  -> 0x027FFD9C
20c8a84: str r2, [r1]        ; the same handler at 0x027FFD9C
20c8a88: str r2, [r0,#0xFDC]; DTCM 0x027E3000 + 0xFDC = 0x027E3FDC
```

`r2` is `0x020C8AAC` from the literal at `0x020C8AA4`, and the base is the
literal `0x027E3000` at `0x020C8AA8`. So `0x027E3FFC` is **not** written by
this routine; `0x027FFD9C` is.

Delivery code reads the table: `--irq-real` selects the lowest pending bit,
takes `table[index]` from DTCM+0, prints the first eight entries and the
selecting bit. No delivery has run yet, because the install is still ahead of
the frontier (`entry_3fdc=0`).

## 6. What the run needs next

1. Reference engine: call `dq_bios_swi` for `swi 0x0B` (CpuSet) instead of
   following the BIOS path, and start from the entry's own Thumb bit.
2. Then the walk continues past `0x020001C2`, and the next stop names the next
   init subsystem — most likely the first `CpuSet` caller's stage.

Raw reports: `build/tmp/walk381e.txt`, `build/tmp/walk381f.txt`,
`build/tmp/gapc2.txt`, `build/tmp/emit381b.log`.

## 7. CTR-382: one BIOS service for both engines

The asymmetry was the bank side, not only the reference: `tools/m2/swi_stub.c`
did nothing and counted the call, so on the bank side a SWI was a no-op. Both
sides now run `dq_bios_swi` from `src/core/guest_bios.c`: the stub calls it
through the runtime's bus (`dq_runtime_active()->bus`), and `run_reference`
calls it through `RefBus`. `run_reference` also takes its mode from the entry's
bit 0 instead of assuming ARM. An unmodelled number is a named FAIL
(`reference swi 0xNN has no service`) and the bank records the boundary with
`dq_runtime_note_unimplemented`, so neither engine wanders.

Result on the canonical walk:

```
ref: swi 0x0B handled x1
step[0]/0x02000800: regs=PASS cpsr=PASS memory=PASS completion=PASS
                    insns=599583/599583  result=PASS
```

The SWI at `0x020001C0` is crossed on both engines and the two agree on
registers, CPSR and the memory hash at the crossing. No divergence in state.

The run then stops at instruction 599,583 on a call the bank resolves to
nothing:

```
jump: kind=call pc=0x01FF9718 lr=0x020E6874 target=0x01FF9718 key=0x00000000 fn=0
```

`build/bank/ctr381/arm9_itcm_dispatch.c:1397` holds that entry
(`{0x01FF9718u, 0u, arm9_itcm_func_01ff9718, 0}`), so this is **not** a missing
seed and **not** a missing service: it is the call resolver failing to find a
registered ITCM bank for a call made while the ARM9 bank is active. That is the
next defect to fix, and it sits before the handler install
(`entry_3fdc=0x00000000`), so delivery is still not proven.

One correction from CTR-381: the bytes at `0x020001C0` are Thumb `swi 0x0B` and
the bytes at `0x020001C2` are Thumb `bx lr` (the emitted block says so: `T swi
#0xb` at C0, `T bx r14` at C2). The seed at C2 stays Thumb with that reason
recorded; the walk reaches it with CPSR.T clear, which an ARM PC at 2 mod 4
cannot be, and the emitter rightly refuses an ARM seed there.

## 8. CTR-383: the bank set resolves, both engines run the same machine

Three defects, all found by the run and all fixed:

1. **The fault check resolved one bank.** `capture_if_unresolved` asked only the
   ARM9 bank, so a call into the ITCM bank was captured as unresolved while the
   entry was registered. It now resolves against the registered bank set (the
   active bank first, then registration order) and prints
   `resolve: miss 0xADDR banks=<list>` only when no bank holds the address.
2. **The bank's BIOS service read the wrong bus.** `dq_bios_swi` ran over the
   plain 4 MiB bus, which has no TCM windows. The guest stack is in DTCM
   (`0x027E3B10`), so the CpuSet at the swi thunk failed with a read fault at
   the source address. The service now uses the harness memory path
   (`bus_read_u32_slow` and friends): TCM, I/O and main RAM.
3. **The reference decoded every fetch as ARM.** It now decodes with
   `ThumbDecoder` when the guest's T bit is set, so the first Thumb block on
   the path is no longer read as four bytes of ARM.

Result — the canonical walk at 20,000,000 instructions:

```
step[0]/0x02000800: regs=PASS cpsr=PASS memory=PASS completion=PASS
                    insns=20000000/20000000  result=PASS  digest=0x39D58DE4
```

Both engines agree for 20 million instructions, across the ITCM call
(`0x020E6874 -> 0x01FF9718`), the IPC handshake, the mask write, the DMA setup
and the gamecard init sequence.

## 9. Where the boot waits now

The run ends in a wait loop, not a fault:

```
20d1634: mov r0, r5
20d1638: mov r1, r4        ; r4 = 1
20d163c: bl  0x020CAE70
20d1640: cmp r0, #0
20d1644: beq 0x020D1634
```

`0x020CAE70` loads `0x027FFC00 + (r1 << 2)` and tests `1 << r0` in the word at
`+0x388`, i.e. it tests bit `r0` of the **ARM7 mask word `0x027FFF8C`**. The
service writes `0x00001000` into `g_service_ram`, and it does not reach the
memory this read uses, so the test returns 0 and the loop spins. `entry_3fdc`
stays 0: the handler install is behind this loop.

Classification: **missing service behaviour** (the mask store must be visible
to the reader), not a bank entry and not a resolver miss. Both engines agree on
the wait, which is why the differential passes while the boot sits still.

## 10. CTR-384: one memory, and the loop that was not the mask

`g_service_ram` was a second buffer beside the guest's memory: the service
wrote the ARM7 mask word there, the guest load at `0x020CAE70` read its own
memory, and the two never met. It is gone. The service now stores and reads
through the running engine's own path (`g_service_store32` /
`g_service_load32`: the harness bus for the bank, `RefBus` for the reference),
and every run prints the readback:

```
ipc: service arm7-mask word=0x027FFF8C val=0x00001000 readback=0x00001000
```

The round trip is a test, both ways (`scripts/check_mask_one_memory.sh`):

```
mask-test: service->guest store=0x00001000 read=0x00001000 PASS
mask-test: guest->service store=0x00002000 read=0x00002000 PASS
mask-test: result=PASS failures=0
```

The guest still waited after that, and the reason is in the guest's own code:

```
20d162c: mov r5, #13      ; the bit the card step waits for
20d1634: mov r0, r5
20d1638: mov r1, r4
20d163c: bl  0x020CAE70   ; test bit r0 of 0x027FFF8C
20d1640: cmp r0, #0
20d1644: beq 0x020D1634
```

Bit 13. The oracle trace shows the firmware writing the word more than once
from the same PC (`0x037FEA6C`): `0x00001000`, then `0x00003000`, then
`0x00003000`, `0x00013000`, `0x00033000`, ... — an enable loop that ORs one
source at a time. Our replay held only the first value, so bit 13 never
arrived. The service now replays the trace's second store from the same PC,
and nothing else: both values are read from the trace.

## 11. Where the boot stops now

The wait loop ends. The run advances 601,288 instructions and stops on a read
at an address we do not map:

```
walk[0] entry=0x02000800 reason=bus fault insns=601288 pc=0x020D13C0
        r0=0x08000000 fault_pc=0x020D13BC fault_addr=0x080000B2 width=8
```

Both engines fault at the same instruction with the same registers, CPSR and
memory (`fault-parity PASS`), so this is one machine stopping on a missing
device, not a divergence. `0x08000000` is the slot-1 ROM window; the guest is
probing a cartridge header. The handler install at `0x020C8A88` is behind that
probe (`entry_3fdc=0`).

Classification: **missing device** (the ROM window at `0x08000000`), not a
missing bank entry, not a resolver miss and not a service.

## 12. CTR-385: the game card window, and the next stop

The stop at `0x020D13BC` was a read of the slot-1 ROM window. `0x08000000` is
now a read-only view of the owner's image, on both engines:

- the bank reads through `rom_read`, before the 4 MiB bus, so a TCM or I/O
  access is unchanged;
- the reference reads through `RefBus::rom_bytes`, in front of its memory map;
- the path comes from `DQIX_ROM`/`--rom`; the image is never copied into a
  tracked file and no header value is written to the repository.

Logged from the run (raw log only, under `build/tmp`):

```
rom: image=...nds bytes=268435456 window=0x08000000..0x17FFFFFF (read-only)
rom: read8 addr=0x080000B2 value=0x00 pc=0x020D13BC
rom: read16 addr=0x0801FFFE value=0x0DE5 pc=0x020D13F0
```

The probe returns the image's own byte (`0x00`; the four bytes at `0xB2` are
`00 00 00 00`), and the boot moves on.

## 13. The next stop: a missing bank entry, one block wide

```
emit: missing-target 0x020C76B0 mode=arm insns=603204
walk[0] entry=0x02000800 reason=left-generated-bank insns=603204
        pc=0x020C76B0
```

`0x020C76AC` is where the symbol `_Z15PopulateContextP16ProcessorContextjjjjj`
(0x020C75B4, 248 bytes) ends, so the guest called an address that has no
symbol of its own. The emitted block covers four bytes and falls through to
`0x020C76B0`, which no block holds. Seeding four bytes at a time walks the
function one block per emit pass.

Classification: **missing bank entry**. The next action is to give the absorb
step the real extent: read `references/dqix-decomp/config/usa/arm9/symbols.txt`
and seed from the target to the next symbol start, instead of four bytes.

The handler install at `0x020C8A88` is still ahead (`entry_3fdc=0`), so no
delivery has been taken.

## 14. CTR-386: the gap loop, and what it hit

`scripts/close_walk_gaps.sh` now does absorb, re-emit and re-run in one run,
with a cap and a report per pass:

- `tools/ctr016/absorb_missing_targets.py` reads `symbols.txt` and gives every
  target a real extent: the symbol's own name, mode and size when the target is
  a symbol; otherwise the distance to the next symbol start; otherwise one
  instruction. Every extent is clamped to the next seed already in the list, and
  a target inside a seed splits that seed first.
- `--batch-bytes N` also seeds every symbol that starts inside `N` bytes after
  the furthest miss, so one emit can cover many calls.
- The loop stops only when a pass reports no missing target; the pass line
  carries the stop reason, the instruction count and the fault fields.

Result over four passes (raw: `build/tmp/gap-loop.txt`):

| pass | target | symbol | size | insns |
| --- | --- | --- | --- | --- |
| 1 | `0x020C76B0` | `_Z26ContextExecutionReturnProcv` | `0x20` | 603,204 |
| 2 | `0x020C76D0` | `_Z11ExitContextP16ProcessorContexti` | `0x5C` | 603,215 |
| 3 | `0x020C772C` | `_Z18ExitCurrentContexti` | `0x38` | 603,224 |
| 4 | `0x020C7764` | `_Z22ShutdownCurrentContextv` | `0x5C` | 603,232 |

Every target has a symbol of its own, so extents are real. But the frontier
moves 8 to 32 instructions per pass, because each target is the **end of the
previous symbol** in the decomp's numbering: the guest calls
`ExitContext` at the address where the decomp ends `ContextExecutionReturn`.
The batch window adds nothing there, because no symbol *starts* in the gap.

That is the answer to why the loop is slow: not missing extents, but a call
graph that does not match the symbol boundaries. Closing it needs a
reachability pass from the frontier (`tools/ctr016/reach_closure.py` already
computes that closure), not one seed per miss.

With those four seeds in one clean bank the walk reaches 603,262 instructions
and its next miss is `0x020C8154`, called from `0x020C7780` — 0xA00 bytes closer
to the install than the first miss of the pass. The handler install at
`0x020C8A88` is still ahead; `entry_3fdc=0`; no delivery.

The stop is a **missing bank entry**, not a service and not a device. The table
delivery has not run, so there are no table entries, no selecting bit, no
handler address, no LR_irq, no SPSR_irq and no resume address to report.

## 15. CTR-387: closure seeding, and why it did not move the frontier

`tools/ctr016/seed_closure.py` seeds a whole reachability closure in one emit
pass. Every extent is the closure's own size (a real instruction decode), the
mode comes from `symbols.txt`, a start inside a seed splits it, an overlapping
function is skipped and counted, and a size that disagrees with the symbol is
reported as a straddle.

Closure from `0x020C8154` (`reach_closure.py --roots 0x020C8154`):

```
587 functions, 12901 instructions, max depth 9, indirect 1, constructors 42,
symbol clamp 6205, function pointers 113, roots 1
```

Seeding it added **0** functions: every function the closure reached was
already in the seed list. So the gap was not coverage of that closure. The
missing block was `0x020C8154` itself, which no seed held because earlier emits
had left a shard and a dispatch table out of step. Seeding that one address and
emitting clean moved the walk from 603,262 to 603,272 instructions, and the
next miss is `0x020C734C`, called from `0x020C779C`.

**The finding:** `0x020C734C` is not in the closure of `0x020C8154`, so a
closure from one target does not contain the peer calls the guest makes from a
shared parent. The closure walks symbol extents, and the guest's calls land on
addresses the decomp marks as the *end* of another function. Closure seeding is
implemented and correct per function; it needs the closure of the **caller** as
well as the target, or a closure rooted at the whole frontier set.

Straddle reported (the rule the task asked for):

```
0x020C8154 _Z31UnlockAllMutexesLockedByContextP16ProcessorContext
           symbol=0x3C decode=0x14
```

An earlier emit refused some seeds (`_fdiv` branches leaving the image) because
a seeds file carried sizes that a decode does not support; the tracked file was
returned to its committed state and the bank emits clean again.

The handler install at `0x020C8A88` is still ahead (`entry_3fdc=0`), so there
are no table entries, no selecting bit, no handler address, no LR_irq, no
SPSR_irq and no resume address.

