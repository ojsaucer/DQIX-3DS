# Interrupt boundary in the generated bank (CTR-379)

## The hook that was missing

The emitted bank already polls before every instruction:

```
L_02000140:
    g_cpu.R[15] = 0x02000140u;
    if (runtime_should_yield()) return;
    ++g_insn_count[g_nds_active];
```

`runtime_should_yield()` is inline and reads the cycle deadline, so it reaches
`runtime_should_yield_slow()` out of line whenever the deadline has passed. With
the deadline at 0 (this harness) that is **every instruction**. The poll was
there; nothing used it to take an interrupt. CTR-379 uses it:

- `irq_boundary()` (in `tools/m2/diff.cpp`, called first by
  `runtime_should_yield_slow`) raises IF when the test says so, reads IME, IE,
  IF and the handler word, and calls production `dq_guest_irq_enter` /
  `dq_guest_irq_leave`.
- When it delivers, it returns true, so the block returns. Every register the
  previous instruction produced is already in `g_cpu`, and the bank keeps no live
  local across instructions, so the block is abandoned with all guest state
  committed. `run_bridge` then re-enters at the new PC (the handler), and again
  after the return.

### The exactness rule

Eligibility is read at one boundary, the instruction there runs and commits, and
the interrupt is taken at the next boundary. So:

- `LR_irq = P + 4`, where `P` is the boundary PC of the interrupted
  instruction.
- The handler returns to `P + 4`, an instruction that has **not** executed yet.
- `SPSR_irq` is the CPSR read at the delivery boundary, not at the enabling
  write.

This is one instruction later than the enabling store, and that is deliberate:
taking the interrupt in the same boundary would mean the instruction that
enabled it had not committed yet.

## The synthetic test and its result

```
./build/m2_diff/diff build/tmp/extract-usa/arm9/arm9.bin build/m2_diff/plan.txt \
    --irq-test 0x0200096C --irq-raise 100
```

The guest is the frozen copy loop at `0x020009D8` (1,041 instructions). The
harness plays the guest's init code: it writes the handler word at
`0x027E3FFC`, writes IME = 1 and IE = bit 0 through `dq_ds_io_write`, clears
CPSR.I, and gives the IRQ bank a stack with the production helper
(`dq_guest_irq_stack_from_constants(0x027C0000)` = `0x027C3F7C`). The handler is
the bank's own `bx lr` at `0x0200096C`. The VBlank is raised between two
instructions, at instruction index 100.

```
irq-test: polls=1044 raised=1 enter=entered
irq-test: regs ime=1 ie=0x00000001 if=0x00000000 pending=0x00000000
irq-test: deliveries=PASS got=0x00000001 want=0x00000001
irq-test: index=101 pc=0x020009D8 handler=0x0200096C insns=1042 cpsr_before=0x20000010
irq-test: lr=PASS got=0x020009DC want=0x020009DC
irq-test: spsr=PASS got=0x20000010 want=0x20000010
irq-test: sp=PASS got=0x027C3F7C want=0x027C3F7C
irq-test: cpsr=PASS got=0x20000010 want=0x20000010
irq-test: resume=PASS got=0x020009DC want=0x020009DC
irq-test: result=PASS failures=0 (synthetic, not hardware)
```

Read it as: the interrupt was delivered at instruction **101**, one after the
raise; `LR_irq` and the resume PC are `0x020009DC` = interrupted `0x020009D8` +
4; `SPSR_irq`, the restored CPSR and the IRQ bank SP are unchanged by the round
trip. **This is synthetic.** No console ran it, and no game code wrote those
registers or that handler word.

The handler is a bare `bx lr`, so it does not acknowledge the source. The test
writes IF one-to-clear after the handler returns, which is the guest's job in a
real program. That write is inside the test, not inside the runtime.

## A2 - does this guest path install a handler, and where?

The ARM9 image does install one. The install is one instruction:

```
20c8a78: ldr r2, [pc,#36]      ; 0x020C8AAC, the IRQ entry stub
20c8a7c: ldr r1, [pc,#24]      ; 0x027FFD9C
20c8a80: ldr r0, [pc,#32]      ; 0x027E3000
20c8a84: str r2, [r1]          ; *0x027FFD9C = 0x020C8AAC
20c8a88: str r2, [r0,#0xFDC]   ; *0x027E3FDC = 0x020C8AAC
```

The chain:

| Step | Address | What it does |
|---|---|---|
| 1 | `0x02012C38` | early main calls the init-all routine |
| 2 | `0x020C8368` | init-all: `bl 0x20C83B0`, `0x20CAD18` (interrupt table init), ... |
| 3 | `0x020C8384` | `bl 0x020C8A3C` |
| 4 | `0x020C8A3C` | reads `*0x027FFD9C`; if it is outside `0x02600000..0x027FFFFF` it clears `*0x02111588` |
| 5 | `0x020C8A74` | if `*0x02111588` is not 0, **skip the install** |
| 6 | `0x020C8A88` | store the IRQ entry `0x020C8AAC` at `0x027E3FDC` |

At the frontier neither word is written yet: `handler=0x00000000` and
`entry_3fdc=0x00000000`. The path does not reach step 3, because it is held
earlier, at `0x020C9864` (below). So the answer is: **yes, this path installs a
handler, at `0x027E3FDC`, with the value `0x020C8AAC`, but only two init stages
after the frontier.**

### Correction to the record

`DQ_GUEST_IRQ_HANDLER_PTR` is `0x027E3FFC`. A full disassembly of `arm9.bin`
contains **no reference to `0x027E3FFC`** (literal, `#0xFFC` offset or base
`0x027E3000 + 0xFFC`), and the ITCM image has none either. The game writes
`0x027E3FDC`, one word 0x20 lower. Either the constant is the wrong word for
this game, or `0x027E3FFC` is written by the boot firmware or the ARM7, which
this run does not execute. The constant is **not** changed this turn; the
discrepancy is recorded and both words are now printed.

## Frontier: what `0x020CAE70` is, and the instruction that would advance it

`0x020CAE70` is `IsInterruptEnabled(channel = r0, mask = r1)`:

```
20cae70: ldr r2, [pc,#24]       ; 0x027FFC00
20cae74: mov r3, #1
20cae78: add r1, r2, r1, lsl #2 ; mask selects a word in the table
20cae7c: ldr r1, [r1,#0x388]
20cae80: tst r1, r3, lsl r0     ; test `channel`
20cae84: moveq r3, #0
20cae88: mov r0, r3
20cae8c: bx lr
```

The caller is `0x020C986C`, inside the routine at `0x020C983C`:

```
20c9840: ldr r0, =0x02111668
20c9844: ldrh r1, [r0,#2]       ; already initialised?
20c984c: popne {r3,r4,r5,pc}
20c9858: bl 0x20CAD18           ; interrupt table init
20c985c: mov r5, #12            ; channel 12
20c9860: mov r4, #1             ; mask word 1
20c9864: mov r0, r5             ; spin: is channel 12 enabled?
20c9868: mov r1, r4
20c986c: bl 0x020CAE70
20c9870: cmp r0, #0
20c9874: beq 0x020C9864
20c9878: ldr r1, =0x020C9890    ; <- the next instruction that advances it
20c987c: mov r0, #12
20c9880: bl 0x020CAE24          ; register channel 12 with that handler
20c9884: pop {r3,r4,r5,pc}
```

- The spin reads bit 12 of `0x027FFF8C` (`0x027FFC00 + 1*4 + 0x388`).
- The only writers of that table word block in the image are at `0x020CAD54`
  (`= 0`) and `0x020CAE5C` (bit set/clear), and both address
  **`0x027FFF88`**, one word lower. No instruction in `arm9.bin` mentions
  `0x027FFF8C`.
- A 6,000,000-instruction run ends at `pc=0x020CAE7C`, still inside this query,
  with `entry_3fdc=0`, `handler=0`, `ime=0`. The loop does not end from any
  ARM9 write in the image.

**Next instruction that advances an init subsystem:** `0x020C9878`, then
`0x020C9880` registers channel 12 with handler `0x020C9890`. It is taken only
when bit 12 of `0x027FFF8C` becomes 1. Nothing in the ARM9 image sets that bit,
so the next thing to establish is who does: the ARM7 image, the boot firmware,
or a store through a base register this search cannot see. That is the named
blocker, not a guess.
