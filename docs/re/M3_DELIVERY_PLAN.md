# M3 delivery layer — plan (not started)

Status: **queued**, scope decision in `OWNER_ACTIONS.md` OA-023. This document
records what is known and what the first cycle must prove; nothing here is
implemented, and no emulator or hardware result exists.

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
`*(uint32_t*)0x027E3FFC`. Whether the game has installed that pointer by the
time the reset path reaches the IPC wait is **not yet measured** — that is the
first thing the cycle must check, because an entry to an unset pointer would be
an invented behaviour.

## First cycle's scope (option 1 of OA-023)

1. Locate where the game writes `0x027E3FFC` (or the vector table it copies) in
   the reset path; record it or record that it is not set.
2. Add one delivery point: at an instruction boundary, if `IME & IE & IF` and
   CPSR I is clear, perform the entry above; add a host fixture for mode switch,
   SPSR, LR and return (`subs pc, lr, #4`).
3. Only then model the peer: a table of ARM9→ARM7 commands whose replies the
   harness (and, later, the runtime) enqueue, starting with `0xD` → argument
   low six bits `= 1`, delivered as a FIFO-receive IRQ.

## Criteria

- Both sides of the reset gate stay identical at every step, with the pass
  continuing past 601,346 rather than stopping at the wrapper.
- No flag, register or memory value is injected without a decoded producer in
  the image: every modelled reply cites the handler that would produce it.
- A host fixture covers entry, return and the masked cases (I set, IF clear,
  IME clear).
- The gate prints the new stop; the old stop stays pinned in the records.

## Rejected

- Writing `0x0211214C` directly, or replying to IPC `0xD` without a delivery
  path: forbidden by ADR-015 and indistinguishable from having no model.
- Special-casing `func_020d16b0`'s loop or `0x020D184C`.
- Treating an emulator run as hardware evidence.
