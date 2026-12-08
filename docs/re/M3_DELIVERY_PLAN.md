# M3 delivery layer — plan (first cycle in progress)

Status: **in progress**, cycles 1–3 (OA-023 option 1, chosen by the owner
2026-12-07). The install site is measured, the entry primitive has its
fixtures, CLZ executes, the exception is taken at a dispatch boundary in the
harness, and the peer answers command 13 with the ARM7's decoded readiness
event (M3-001..M3-003). Delivery is opt-in because the reference half of the
comparison has no exception model. No emulator or hardware result exists.

## Why M2 stops where it does

The reset path compares to 601,346 instructions with the owner's ROM and BIOS
mapped (`docs/re/NDS_IO_MODEL.md`), then waits on an ARM7 reply:

- `src/NitroSDK/Main/func_020d1564.cpp:10` sends IPC command `0xD`.
- `src/NitroSDK/Main/func_020d16b0.cpp:125` is
  `while (data_0211214c.unknown_0_ != true) WaitByLoop(1);`.
- `data_0211214C` is written only by the ARM9 IPC command-`0xD` handler
  (`src/NitroSDK/Main/func_020d18a4.cpp:13-14`, installed at
  `func_020d15fc.cpp:34`), which runs only from the FIFO-receive IRQ
  (`src/NitroSDK/IPC.cpp:80`, `:162-199`).

ADR-015 therefore put the peer and exception entry in M3, and M2 must not
fabricate the reply.

## What the CPU model lacks (from `docs/re/M2_IRQ_AUDIT.md`)

| Gap | What it needs |
|---|---|
| G1 | Vector fetch, SPSR save, CPSR mode switch to IRQ, LR_irq = return PC + 4 |
| G2 | A source that can set `IF` (today it reads 0) — for this path, the FIFO-receive bit |
| G3 | Consult CPSR I/F at the single delivery point G1 adds |

## Entry address, measured from the owner's BIOS

Disassembly of the owner's local `roms/bios9.bin` (never tracked):

- `0xFFFF0018` (IRQ vector) branches to `0xFFFF0274`.
- `0xFFFF0274`: `push {r0,r1,r2,r3,ip,lr}`, reads the DTCM base with
  `mrc p15,0,r0,c9,c1,0`, aligns it to 4 KiB, adds `0x4000`, sets `lr` to
  `0xFFFF0290`, then `ldr pc,[r0,#-4]` — i.e. it calls the user handler whose
  address sits at **DTCM base + 0x3FFC** (`0x027E3FFC` for the configured base),
  and returns with `subs pc, lr, #4`.

So a modelled entry can be exact: save CPSR/PC, switch to IRQ mode, jump to
`*(uint32_t*)0x027E3FFC`.

## Where the game installs the pointer (measured)

`Entry` (`0x02000800`, `src/Combat/Main/func_02000800.s`) writes it before any
reset-path work that can wait:

```
0x020008F4  ldr  r1, [pc, #52]   ; r1 = 0x027E0000   (literal at 0x02000930)
0x020008F8  add  r1, r1, #0x3FC0
0x020008FC  add  r1, r1, #0x3C   ; r1 = 0x027E3FFC  (DTCM + 0x3FFC)
0x02000900  ldr  r0, [pc, #64]   ; r0 = 0x01FF8000   (literal at 0x02000948)
0x02000904  str  r0, [r1]        ; interruptJumpAddress = 0x01FF8000
```

Both literals were read from the owner's `arm9.bin`; the destination field is
named `interruptJumpAddress // holds 0x01ff8000` in the decomp's `DTCM.h`, and
`0x01FF8000` is `func_01ff8000`, the ITCM interrupt dispatcher (`ldr r1,[IE];
ands r1,[IF];` then `ldr r0,[DTCM + n*4]; bx r0`, acknowledging IF first).
`Entry` is where the reset gate starts, so the pointer is set on the measured
path; the reset walk's `reset alias 0x027E3FFC->0x023E3FFC value=0x01FF8000 ok`
line is the same write observed from the guest side.

An entry therefore has a real handler to reach. The dispatcher's first
instruction is `clz r0, r1` (`0xE16F0F11` at `0x01FF8038`); CLZ now executes in
the interpreter (M3-002), and the rest of the dispatcher is ordinary code this
CPU model already covers. It has still never run, because nothing on the
measured path raises a request: the gate prints `if=0x00000000`.

## First cycle's scope (option 1 of OA-023)

1. **Done** — the write is `Entry+0xF4..0x104` (`0x02000904`), value
   `0x01FF8000`, measured above.
2. **Done** — `dq_guest_irq_enter()`
   (`src/core/guest_irq.c`, declared in `include/dqix3ds/guest_irq.h`) performs
   the entry and refuses by name: `masked-cpsr-i`, `masked-ime`, `masked-ie`,
   `no-handler`, `invalid-state`. It takes the handler address from the caller
   (the runtime reads `0x027E3FFC`), acknowledges nothing, and does not fetch
   through `0x00000018`. Fixtures: mode 0x12, I set, T clear, SPSR = old CPSR,
   LR_irq = PC + 4, PC = handler, caller's SP/LR bank intact on return, IF still
   pending, plus one refusal case per name. `dq_interp_run` delivers at an
   instruction boundary, and the harness delivers before each recompiled
   function (a bank cannot be interrupted mid-function); the gate reports
   `entries=0` because no request is pending. The return path (`subs pc, lr, #4`
   through the BIOS stub) is still not executed by any test.
3. **Started** — the peer answers exactly one command: a send of channel 13
   with argument low6 = 1 posts `0x4D` (the ARM7's own readiness event from
   `0x0238FA28`), the receive FIFO reports non-empty and IF bit 18 latches.
   The gate now stops with `if=0x00040000` pending and `entry=off`. Next is the
   rest of this step: a table of ARM9→ARM7 commands whose replies the
   harness (and, later, the runtime) enqueue, starting with `0xD` → argument
   low six bits `= 1`, delivered as a FIFO-receive IRQ.

## Criteria

- Both sides of the reset gate stay identical at every step, with the pass
  continuing past 601,346 rather than stopping at the wrapper.
- No flag, register or memory value is injected without a decoded producer in
  the image: every modelled reply cites the handler that would produce it.
- A host fixture covers entry and the masked cases (I set, IF clear, IME
  clear) — satisfied; the return fixture needs the dispatcher path and stays
  deferred to the cycle that raises a real request.
- The gate prints the new stop; the old stop stays pinned in the records. The
  default stop is still 601,346 with the reply pending. With `--irq-entry` the
  reference half now takes the same DS exception, the stop moves into the
  dispatcher (`0x01FF8004`, 602 entries) and the halves differ by 19
  instructions — the open item for the next cycle.

## Rejected

- Writing `0x0211214C` directly, or replying to IPC `0xD` without a delivery
  path: forbidden by ADR-015 and indistinguishable from having no model.
- Special-casing `func_020d16b0`'s loop or `0x020D184C`.
- Treating an emulator run as hardware evidence.
