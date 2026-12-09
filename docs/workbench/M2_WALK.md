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
