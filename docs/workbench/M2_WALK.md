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
