# M2 walk: run a guest function to its stop, not just one instruction

`tools/m2/diff.cpp` grew a diagnostic mode (CTR-360). It runs one script step
through the generated bank only, and prints why the guest stopped instead of
only comparing one instruction.

```
PATH=build/tmp/py:$PATH DQIX_WALK=1 bash scripts/check_m2_diff.sh \
    --bank build/bank/reset-both \
    --arm9 build/tmp/extract-usa/arm9/arm9.bin \
    --script tools/m2/scripts/frontier-return.dqs
```

The walk stops on the first of: return to the caller (a branch to the LR the
script supplied), the stop sentinel, an instruction the runner cannot do, a
dispatch that leaves the generated bank, a bus fault, or the script limit. It
prints the reason, the instruction count, the final PC, LR, R0, SP, the fault
address and the first instruction word. It also prints elapsed time,
instructions per second and host dispatch count, which is a throughput probe,
not a correctness claim.

## What the walk found (build of this commit, bank `reset-both`)

`tools/m2/scripts/frontier.dqs` (entry `0x020C9BF8`):

```
walk[0] entry=0x020C9BF8 insn0=0xE12FFF1E reason=stop-request insns=1
        pc=0xDEADBEEE lr=0xDEADBEEF ...
```

`0xE12FFF1E` is `bx lr`. So the frontier address is the **last instruction of a
function, not a function entry**. It returned at once, to the sentinel the
script left in LR. This is why every earlier run reported `insns=1/1` and
`executed`: nothing was being tested beyond one `bx lr`.

`tools/m2/scripts/frontier-return.dqs` (the next two entries):

```
walk[0] entry=0x020C9BFC insn0=0xE59F1004 reason=bus fault insns=2
        pc=0x020C9C04 fault_pc=0x020C9C00 fault_addr=0x04000247
walk[1] entry=0x020C9C0C insn0=0xE92D41F0 reason=stop-request insns=6
        pc=0xDEADBEEE lr=0xDEADBEEF
```

- `0x020C9BFC` is `ldr r1,[pc,#4]` / `strb r0,[r1]` / `bx lr`, a one-byte store
  to `0x04000247`. The generated bank and the reference interpreter both stop on
  that store: the host guest bus is 4 MiB of main RAM from `0x02000000`, so a
  hardware-register address is outside it. The comparison is `fault-parity` with
  an instruction delta of 1 and identical fault state, so the two sides agree on
  where it stops.
- `0x020C9C0C` runs six instructions (`push {r4-r8,lr}` and five more) and then
  branches to the sentinel in LR. It returns. Six instructions is the whole
  function on this path.

## What this does not say

- It does not say the console behaves the same. It is a host run of the emitted
  bank against the reference interpreter.
- It does not name the register contract at `0x04000247`. The walk shows the
  address and the store; which provider must serve it is unverified here.
- The throughput numbers are too small to judge: 2 and 6 guest instructions
  against about 20 ms of per-step setup. They are reported, not claimed.

## CTR-362/363: the I/O page, the real chain, and the benchmark

The walk now models the DS I/O page (`0x04000000..0x04000FFF`) as a shadow
register file. Every read and write is logged; the shadow answers reads; only the
ARM7 IPC block (`0x04000180..0x0400018F`) still stops the run, because that needs
an answer from the other CPU, not a byte. The reference interpreter got the same
shadow, so a differential run now compares two machines with the same bus model.

The deepest chain that runs to a real stop (`tools/m2/scripts/vram-walk.dqs`,
entry `0x020CAD04`):

```
io: write8 addr=0x04000247 value=0x03 pc=0x020C9C00
io: write16 addr=0x040000BA value=0x0000 pc=0x020C9F58
io: write32 addr=0x040000B0 value=0x00000000 pc=0x020C9F88
io: write32 addr=0x040000B4 value=0x00000000 pc=0x020C9F94
io: write32 addr=0x040000B8 value=0x81400001 pc=0x020C9F98
walk[0] entry=0x020CAD04 reason=left-generated-bank insns=49 pc=0x00000000
        lr=0x020C9FA0 dispatches=1
```

So the store no longer stops anything: the chain runs 49 instructions, writes
`VRAMCNT_H = 3`, sets up DMA0, and then dispatches to `0x00000000`. That branch is
the new frontier. `0x020C9BF8` was a `bx lr` and is withdrawn as a frontier.

## Benchmark (CTR-363)

`diff ARM9 plan --bench N` times the same fixture N times and separates setup
(memory image, bus, runtime bind) from the run:

```
bench entry=0x020CAD04 reps=500 insns=49/49 setup_ns=191276 total_ns=10888648
      guest_ns=10697372 bank_insn_per_s=4581 reference_ns=11025249
      reference_insn_per_s=4444
```

Read that number carefully: 49 instructions of guest code do not take 10.7 ms.
The run ends in a dispatch miss, and the fault snapshot hashes 4 MiB of main RAM;
the reference side hashes 4 MiB per run for its own comparison. So both
instructions-per-second figures measure the snapshot, not the guest. This fixture
cannot measure guest throughput, and no cut is claimed from it. A fixture that
returns normally, with a loop long enough to dominate the snapshot, is needed.

## CTR-364: DMA0 is real, and the branch to zero is not a missing function

The I/O model now runs DMA channel 0..3 transfers. A write to a channel's control
half-word with the enable bit performs the move the control word describes:
source and destination control choose increment, decrement or fixed, bit 10
chooses 32-bit units, `CNT_L` holds the unit count (`0` means the maximum).
Observed on the `0x020CAD04` chain:

```
dma: ch=0 sad=0x00000000 dad=0x00000000 units=1 width=16 src_step=2 dst_step=2
     copied_units=0 copied_bytes=0
```

So the guest programs DMA0 to copy **one 16-bit unit from `0x00000000` to
`0x00000000`**, with source and destination both fixed. Both addresses are
outside main RAM and outside the I/O page, so nothing was copied: the transfer is
a no-op write into the vector area. The channel is marked busy and then done.

The branch to zero: `0x020C9F90` loads the control word `0x81400001` from
`0x020C9FA4`, `0x020C9F9C` calls `0x020C9710` (the CPSR mask helper:
`mrs`/`bic`/`orr`/`msr cpsr_c`/`bx lr`), and `0x020C9FA0` is `pop {r4,pc}`.
`0x020C9710` **is** in the dispatch table (15,670 entries), so the stop is not a
missing function. The dispatch trace reports `from=0x00000000 to=0x00000000`,
which means the request arrived with the PC already zero and the runtime's
dispatch path does not carry the calling address. **The instruction that made the
branch is therefore not named by this run.** Naming it needs the link-slot path
(`runtime_link_call`/`runtime_link_branch`) to record the slot and the caller,
which is the next change and is not claimed here.

## CTR-365: the zero PC comes from a stack slot the walk never pushed

Every runtime jump now logs its kind, PC, LR, target, link slot and the top four
stack words. The `0x020CAD04` chain:

```
jump: kind=dispatch-x pc=0x00000000 lr=0x020C9FA0 target=0x00000000 sp=0x022FFF08
      stack=[0x00000000 0x00000000 0x00000000 0x00000000]
```

`lr=0x020C9FA0` is the instruction after the `bl` at `0x020C9F9C`, and
`0x020C9FA0` is `pop {r4,pc}`. So the zero is a **`pop {r4,pc}` reading a stack
slot that was never written**, and the stack words at the jump are all zero. The
walk enters `0x020CAD04` with a bare stack, so the frame that holds the return
address does not exist. That is proven by the zero stack, not assumed.

`0x020CAD04` has **no `bl` caller anywhere in the ARM9 image** (a full BL scan
finds none), so it is reached through a pointer, not a call. Walking "from its
caller" therefore has nothing to start from until the pointer site is known; the
literal `0x020CAD04` does not appear in the image either, so the pointer is
computed or stored in a form the scan does not see.

## CTR-366: a real loop, found by scanning

A scan for backward branches in the ARM9 image finds **29** of them. The first is
the 16-byte-stride copy at `0x020009D8`, whose `bge` at `0x020009E4` jumps back to
it. Walked with a length in `r12` (`tools/m2/scripts/memcpy-loop.dqs`):

```
walk[0] entry=0x020009D8 insn0=0xE7D20007 reason=stop-request insns=1041
        pc=0xDEADBEEE lr=0xDEADBEEF
```

1041 instructions, 256 iterations of four instructions, and it **returns**. Run
through both engines the same script gives
`step[0]/0x020009D8 ... insns=1041/1041 [executed] PASS`: the generated bank and
the reference interpreter agree on registers, CPSR and memory after a real loop.

Benchmark, setup separated (`--bench 500`):

```
bench entry=0x020009D8 reps=500 insns=1041/1041 setup_ns=201593
      total_ns=5529551 guest_ns=5327958 bank_insn_per_s=195384
      reference_ns=6646511 reference_insn_per_s=156624
```

So the generated bank runs this loop at **195,384 guest instructions per second**
and the reference interpreter at **156,624**, on the same input, with about
0.20 ms of per-run setup removed. The reference figure still contains its 4 MiB
memory hash, so it is a floor, not a fair race.

The negative control had to change: a register-seed perturbation is vacuous when
the fixture overwrites that register in its first instruction. The control now
perturbs the entry, `r2` and `r13`, and reports `detected=YES` on this fixture.

## CTR-367: the real ARM9 entry, and a rate that was the harness

`build/tmp/extract-usa/arm9/arm9.yaml` gives `base_address: 0x02000000` and
`entry_function: 0x02000800`, so the walk can start where the ROM starts instead
of in a guessed function:

```
PATH=build/tmp/py:$PATH DQIX_WALK=1 bash scripts/check_m2_diff.sh \
    --bank build/bank/reset-both \
    --arm9 build/tmp/extract-usa/arm9/arm9.bin \
    --script tools/m2/scripts/entry-walk.dqs
```

The first run stopped at instruction 7 with `reason=undefined-or-unimplemented`.
The cause was in the harness, not the guest: it had no CP15 resolver, so
`mrc p15,0,r0,c1,c0,0` at `0x02000AB0` recorded `DQ_RUNTIME_FAULT_UNIMPLEMENTED`,
while the reference bus's default answer is 0 and it ran on. Two different
machines from that instruction. `tools/m2/diff.cpp` now binds
`dq_guest_cp15_*` (one state per engine, reset per run) and the reference bus
asks the same model, so a refused encoding stops both by name.

After that change:

```
walk[0] entry=0x02000800 insn0=0xE3A0C301 reason=bus fault insns=79
        pc=0x02000968 lr=0x02000878 r0=0x00000000 sp=0x027E3B7C
        fault_pc=0x02000964 fault_addr=0x027E0000
io: write32 addr=0x04000208 value=0x04000000 pc=0x02000804
io: read16  addr=0x04000006 value=0x0000     pc=0x02000808
step[0]/0x02000800: ... fault_pc=0x02000964 fault_state=PASS
        [fault-parity] both stopped at 0x02000964 (insn delta 1) PASS
```

So the real entry sets IME, reads VCOUNT, disables the caches and the MPU,
programs DTCM at `0x027E0000` and ITCM at `0x02000000`, puts the stack in DTCM
(`sp=0x027E3B7C`), and stops at the first DTCM access. The host bus has main RAM
and the I/O page only. **The next work is DTCM and ITCM as real windows**, on
both engines. The two engines stop at the same instruction with the same
register, CPSR and memory state (79 vs 78 instructions, delta 1).

## The rate in this document was the harness

`bank_insn_per_s=195384` (CTR-366) is wrong as a guest rate. The 1,041-instruction
loop took about 5.2 ms per rep, and almost all of it was the harness hashing
4 MiB of RAM for the snapshot. `--bench` now turns that hash off inside the timed
loop and takes one hash after it:

```
bench hashed=off (timed) mem_hash=0xFE4E4973 (one run, untimed)
```

Three runs before the change: 200595 / 195686 / 225727 insn/s (median 200595,
spread 13%). Three runs after: per rep 231 / 239 / 190 µs, setup
200 / 242 / 190 µs, guest 31 / -3 / -7 µs. The run is about 23x cheaper, but the
guest part is now smaller than the method's noise (two runs negative), so **no
instruction rate is claimed**. 195k instructions per second was a host
measurement of this harness, not an ARM11 measurement, and it is withdrawn.

## A label bug this exposed

`walk_take` compared every dispatch target with `step.r[5]` instead of
`step.r[14]`, the caller's LR. No script defines r5, so a branch to `0x00000000`
matched the "return" test: the `0x020CAD04` chain printed `return-to-caller` with
`return_target=0`. It now reports `left-generated-bank` at `pc=0x00000000`, and
the loop fixture still reports a return to `0xDEADBEEF`.

## Where a function can be reached from

`tools/m2/find_ref.py ADDR FILE:BASE ...` lists literal words at any offset,
segment-relative words, ARM `b`/`bl`, Thumb `b`/`bl` pairs and `ldr pc`
literals. For `0x020CAD04` over `arm9.bin`, `itcm.bin` and every overlay:
**no literal, no branch**. The address is named nowhere in the image, so the
entry run or a computed pointer is the only way in.

# CTR-370: the TCMs are real windows, and the run reaches ITCM code

The host bus had main RAM and an I/O page. The guest programs its TCMs before it
uses them, so the first DTCM write stopped the run. Both engines now model the
ARM946E-S memory the guest builds for itself.

## The windows, from the guest's own registers

| Window | Base | Size | Source |
| --- | --- | --- | --- |
| ITCM | `0x00000000` | 32 KiB | c9,c1,1 = `0x20` (written at `0x02000B1C`) |
| DTCM | `0x027E0000` | 16 KiB | c9,c1,0 = `0x027E000A` (written at `0x02000B28`) |
| ITCM mirror | `0x01FF8000` | 32 KiB | same bytes, the ARM9 ITCM mirror |
| Palette RAM | `0x05000000` | 2 KiB | zeroed by `memset(0,0x400)` at `0x0200884` |
| OAM | `0x07000000` | 2 KiB | filled with `0x200` at `0x0200894` |
| VRAM | `0x06000000` | 656 KiB | address space, untouched so far |
| Main RAM mirror | `0x02400000` | 4 MiB | `addr & 0x3FFFFF` |

The sizes are the physical ones from c0,c0,2, not the region area code: the
guest's ITCM value `0x20` carries area 16, which the area code decodes to
32 MiB, so the model uses the physical 32 KiB instead. A region write moves the
window; the bytes stay across a move inside a run, and each run starts with both
TCMs at zero (a model choice: the TRM leaves the contents undefined).

The first run found a bug in the hit test: it compared the access width in bits
with the window size in bytes, so the last 28 bytes of the DTCM clear fell
through to the main-RAM mirror (4,089 DTCM writes plus 7 mirror writes). With
`width / 8` the clear is 4,096 DTCM writes and no mirror write.

## What the entry run does now

`reset-both`, entry `0x02000800`:

```
walk[0] reason=left-generated-bank insns=510910 pc=0x020CA6BC lr=0x02082C14
walk[0] tcm itcm=on base=0x00000000 bytes=32768 r=0 w=0 dtcm=on base=0x027E0000 bytes=16384 r=789 w=5060
walk[0] mem ram-mirror r=42 w=1 palette r=0 w=256 vram r=0 w=0 oam r=0 w=256
step[0]: regs=PASS cpsr=PASS memory=PASS insns=510910/510910
```

`reset-fixed`, same script:

```
walk[0] reason=left-generated-bank insns=585648 pc=0x01FF96D4 lr=0x0200EF30
walk[0] io_reads=1161 io_writes=1159
walk[0] tcm itcm=on base=0x00000000 bytes=32768 r=0 w=48 dtcm=on base=0x027E0000 bytes=16384 r=4956 w=9625
walk[0] mem ram-mirror r=92 w=1 palette r=0 w=256 vram r=0 w=0 oam r=0 w=256
step[0]: regs=PASS cpsr=PASS memory=PASS insns=585648/585648
```

The I/O of the deeper run, per single run: IME `0x04000208` read16 772 and
write16 772, IE `0x04000210` read32 386 and write32 386, VCOUNT `0x04000006`
once, KEYINPUT `0x04000100` once, IF `0x04000214` once.

That is real init, not a stop: the guest disables the caches and the MPU,
programs both TCMs, zeroes DTCM, zeroes bss (`0x020F2E60..0x021536E0`), fills
palette and OAM, sets IME/IE, and calls into ITCM at `0x01FF96D4` — the first
code the guest copied into its own instruction TCM.

## Why each bank stops where it does

- `reset-both` stops at `0x020CA6BC`. Its emitted `VectorizedInvertedMemcpy`
  has `end=0x020CA6BC`, but the code at `0x020CA6B8` (`eor ip, r1, r0`) falls
  through into `tst ip, #1` at `0x020CA6BC`: a block the build did not emit.
- `reset-fixed` has that block and runs 74,738 instructions further, then stops
  at `0x01FF96D4` because that bank has no ITCM shard. `reset-both` has the
  ITCM shard (38 functions) but lacks the `0x020CA6BC` block.

Neither bank has both, so the next host step is one bank with both coverages,
not another device model.

## The differential at a bank edge

A dispatch miss used to mark the step `skipped` and pass without a comparison,
so the run past the last compiled block was never checked. Now, when the bridge
stops at a dispatch miss, the reference is run again with the exact instruction
count and the two states are compared; a reference that stops on its own fault
at the same address is compared as a fault. Both fixtures above then print
`regs/cpsr/memory=PASS` with equal counts, and the loop fixture still reports
`insns=1041/1041 digest=0x8A1F12B8`.

# CTR-371: one bank with both coverages, and the run executes ITCM code

## The two truncated bodies

`VectorizedInvertedMemcpy` was emitted with `end=0x020CA6BC`, but
`0x020CA6B8 eor ip, r1, r0` falls into `0x020CA6BC tst ip, #1` and the body
runs to its `bx lr` at `0x020CA7CC` (0x020CA7D0 is Thumb data).
`VectorizedMemset` had the same fault one function earlier: its size 64 ends at
`0x020CA5D4 cmp r2, #2`, inside the store loop, and the body ends at
`0x020CA64C`. Both symbol sizes are corrected in
`tools/ctr016/arm9_reset_seeds.json` (384 and 188 bytes), so the emitted headers
now read `end=0x020CA7D0` and `end=0x020CA650`.

One bank, `build/bank/ctr370`, holds the reset ARM9 bank (655 functions) and the
ITCM shard (38 functions): coverage 68,612 B = 6.896% of 994,912.

## The ITCM shard is a second bank

The harness linked only `g_dispatch_arm9_block`, so `0x01FF96D4` was a dispatch
miss even though the shard was present. `tools/m2/diff.cpp` now declares the
ITCM table weak, registers it as a second bank (`ctr016-itcm`), and
`scripts/check_m2_diff.sh` links `arm9_itcm.c` + `arm9_itcm_dispatch.c` and
takes `--itcm PATH`. A bank without a shard still links.

Both engines also start with `itcm.bin` (5,952 B) in the ITCM window. The guest
copies `0x01FF8000 -> 0x00000000`, which on hardware is a no-op (the alias is
the same memory), so a zeroed ITCM made the reference execute zeros where the
generated bank executes the loaded code. The `0x01FF8000` alias is now a fixed
window, not gated on the c1 enable bit.

## Where the run goes

```
walk[0] reason=bus fault insns=597972 pc=0x02000CC0 lr=0x04000000
walk[0] tcm itcm=on base=0x00000000 bytes=32768 r=1792 w=2530 dtcm=... r=5548 w=10216
walk[0] mem ram-mirror r=92 w=1 palette r=0 w=256 vram r=0 w=0 oam r=0 w=256
```

The guest enters its own ITCM function at `0x01FF96D4`
(`push {r4,lr}`, `mov r4,r0`, `bl 0x01FF8E40`, `mov r0,r4`, `pop {r4,pc}`),
returns, calls `0x020C3898`, and the bridge records a bus fault at
`pc=0x01FF96D4 addr=0x01FF96D4`.

## The step does not pass, and says so

```
insns=597972/597971 regs=FAIL memory=PASS
gen_stop_pc=0x01FF96D4 gen_stop_addr=0x01FF96D4
ref_stop_pc=0x02000CBC ref_stop_addr=0x04001000
```

The reference runs the preloaded ITCM bytes and stops one instruction earlier
than where the bridge faults: at `0x02000CBC ldr r0, [r1]` with
`r1 = 0x04001000`, one word past the 4 KiB I/O page. So the two engines do not
agree at this stop, the step is a `FAIL`, and it is **not** counted as a skip
that passes. The loop fixture (`1041/1041`), `vram-walk` (49/49) and the
reset-both entry step (510,910/510,910) stay green.

Next: the bridge's fault at the ITCM entry, where the interpreter runs the same
bytes. The first thing to compare is the emitted body's stack use at
`0x01FF96D4` against the interpreter's `sp`.

# CTR-372: the second I/O page, and the ITCM step passes

The guest read `0x04001000`, one word past the first I/O page, and that stopped
the run. It is the ARM9's second 4 KiB I/O page, which the ARM7 also sees, so it
is a window and not a fault. Both engines now serve it from their own zeroed
shadow, with the same `mem: ... io2` log line and the same read/write counters
the first page has.

```
walk[0] entry=0x02000800 reason=bus fault insns=598326 pc=0x020CAD7C
walk[0] tcm itcm=on base=0x00000000 bytes=32768 r=1792 w=2530 dtcm=... r=5570 w=10246
walk[0] mem ram-mirror r=92 w=14 palette r=0 w=256 vram r=0 w=0 oam r=0 w=256 io2 r=1 w=1
step[0]: regs=PASS cpsr=PASS memory=PASS insns=598326/598326
diff: steps=1 skipped=1 failed=0 mismatched=0 result=PASS
```

That is 12,354 instructions further than CTR-371, and the two engines agree at
the same count for the first time since the guest entered its ITCM code. No
change to the emitted ITCM body was needed: the interpreter was not wrong, the
bus was incomplete. The plan to compare `sp` at `0x01FF96D4` was therefore not
carried out.

The bank ends at `0x020CAD7C`, the `bl 0x020C6D1C` call: the guest has just
programmed 32 DMA channel registers and set an interrupt handler, so the next
coverage unit is the function at `0x020C6D1C`.

The walk's `fault_pc` still names `0x01FF96D4`: the fault record keeps the first
fault of the run rather than the last stop, so read the `pc=` field for the real
one.

# CTR-373: the stop was the IPC register, not the bank

CTR-372 read the stop at `0x020CAD7C` as the end of the bank. That was wrong.
The run now prints the fault that actually ended it:

```
walk[0] entry=0x02000800 reason=bus fault insns=598326 pc=0x020CAD7C
        last_fault_pc=0x020CAD78 last_fault_addr=0x04000184
walk[0] io_reads=1162 io_writes=1161 io_service_stop=0x04000184
step[0]: regs=PASS cpsr=PASS memory=PASS insns=598326/598326 PASS
```

The guest writes IPCFIFOCNT (`strh r2,[r1]`, value `0xC408`) at
`pc=0x020CAD78`. That register must be answered by the ARM7, so the harness
stops the run there by design. It is a two-CPU wait, not missing code.

`fault_pc` keeps the first fault of a run because fault parity compares the
state at that instruction; a separate `last_fault_pc/addr` pair now names the
stop, and the step note prints the bus-fault address.

The unit at the call target, `0x020C6D1C`
(`_Z29AcknowledgeSpecificInterruptsj`, 0x2c bytes), was already in the bank: it
walks alone in 10 instructions and returns to the sentinel, `insns=10/10
regs=PASS`. Its caller `0x020CAD24` extends to `0x020CAE24`, so no body is cut
mid-block. Nothing was added to the bank, because nothing was missing.

# CTR-374: the IPC block, and the ARM7 probe

The service stop at `0x04000184` is gone: the block is modelled.

| Register | Address | Model |
|---|---|---|
| `IPCSYNC` | 0x04000180 | 16-bit, own nibble written, other nibble read |
| `IPCFIFOCNT` | 0x04000184 | enable, error, empty/full from the queues, clear bits 3 and 2 |
| `IPCFIFOSEND` | 0x04000188 | one word into the other CPU's queue, dropped when full |
| `IPCFIFORECV` | 0x04100000 | one word out of this CPU's queue, 0 when empty |

One queue of 16 words per direction, one state per run, one state per engine.

The entry run now goes past the old stop and spins in the sync wait:
`insns=3000000/3000000 regs=PASS cpsr=PASS memory=PASS`, diff PASS. That count
is the bound, so it is not a new stop.

The ARM7 probe (`--arm7 arm7.bin --arm7-steps N`) loads the SDK runtime at
0x02380000 and runs it bounded: 131,072 instructions, no IPC word in either
direction, then a fetch at `0x02400000`, past the end of main RAM. The last PCs
run up from `0x023FFFE4`, so the cold ARM7 falls out of RAM. The probe lacks the
boot state the crt0 expects: shared WRAM and the loader's parameters.

The ARM9 waits in `0x020CAD24` after writing `IPCSYNC = 1` and
`IPCFIFOCNT = 0xC408`. The routine that answers it is the ARM7 boot sync at
`0x023907CC`: `IPCSYNC = 0x0100` at `0x023907E8`, poll at `0x023907EC`.
The nibble direction the two routines expect does not yet match the GBATEK
layout the model uses, so that is the next thing to check against the oracle.

# CTR-375: IPCSYNC direction and the wait that will not end

Sources, both read in this turn:

| Source | bits 0-3 | bits 8-11 |
|---|---|---|
| melonDS 1.1 `NDS::ARM9IOWrite16`/`ARM7IOWrite16` 0x04000180 | other CPU's data, read-only | this CPU's data |
| GBATEK v3.06 | "Data input from remote CPU" | "Data output to remote CPU" |

They agree, so the register now sends from bits 8-11. Consequence for the two
observed writes: the ARM9's `strh 1` at 0x020CAD44 writes the read-only half and
does nothing; the ARM7's `strh 0x0100` at 0x023907E8 makes the ARM9's received
nibble 1.

The ARM7 service answers the boot sync (1, then 0 from 0x023907FC), and the log
shows the ARM9 read 1 and echoed it:

```
ipc: service arm7-sync pending reg=0x0100 evidence=0x023907E8 pc=0x020CAD78
ipc: service arm7-sync out=0x1 after the poll pc=0x020CADA4
ipc: sync arm9 out=0x1 reg=0x0100 pc=0x020CADB0
ipc: service arm7-sync out=0x0 after the echo evidence=0x023907FC pc=0x020CADB0
```

The run still stops in the wait: `insns=3000000/3000000`, `pc=0x020CADE4`,
no FIFO word (`service_words=0`), diff PASS.

The reason is in the ARM9's own exit rule: it continues only after five
detected changes of the received nibble with no timeout between them
(`cmp r5,#4; bgt 0x020CADFC`; a timeout resets r5). The ARM7 firmware provides
two changes and then leaves for 0x027FFE34. Making up three more toggles would
be a fabricated answer, so the run stops here until the oracle can show the real
IPCSYNC sequence.

# CTR-376: the oracle trace, and the real sync sequence

`tools/m2/oracle_ipc_trace.py` patches the ignored melonDS checkout to log every
IPCSYNC/IPCFIFOCNT access when `DQIX_IPC_TRACE` names a file. Unset: no file, no
change to any existing oracle output. Rebuilt as `build/tmp/nds_oracle_trace.exe`.

Run: USA ROM, `--bios7 roms/bios7.bin`, 60 vblanks, `insns9=21584384`.

The handshake is with the **ARM7 boot firmware** at `0x037FE9E0`, not with the
game's ARM7 image:

| ARM7 writes | Count | Meaning |
|---|---|---|
| `0x0800` | 1 | own bits 8 |
| `0x0700` | 7,520 | own bits 7, held while the ARM9 starts |
| `0x0607` .. `0x0001` | 1 each | own bits 6,5,4,3,2,1,0 - one step per ARM9 echo |

The ARM9 reads `0x0007` at `0x020CADAC`, echoes `0x0700`, and sees 6, 5, 4, 3,
2, 1, 0 in turn; each change is caught inside the poll at `0x020CADE8` after
75-83 reads. Eight echoes, seven changes. Then it leaves for `0x020CADFC` and
reaches the FIFO stage at `0x020CAF48`.

`r5` counts **detected changes of the received nibble**: the early exit at
`0x020CADD0` skips the reset, so a change adds one; a 1000-read timeout resets it
to 0 and then to 1. `r5 > 4` plus a received 0 is what the seven changes give.

The service now holds 7 and steps down one value per echo, using exactly the
trace's values. Result: `insns=3000000/3000000`, `pc=0x020CAE70`,
`regs=PASS cpsr=PASS memory=PASS`, diff PASS (`digest=0xD66F7D59`), no FIFO
request id yet. The next boundary is the interrupt controller: `IME` read 3,114
times, so the guest waits for an IRQ the harness does not deliver.
