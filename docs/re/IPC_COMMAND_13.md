# IPC command 13: what the ARM9 waits for, and what the port models

Evidence from `arm9.bin` (loaded at `0x02000000`) and `arm7.bin` (loaded at
`0x02380000`), both disassembled with devkitARM's `arm-none-eabi-objdump -D
-b binary -marm --adjust-vma=...`. Addresses are file-virtual addresses.

## The waiter: `func_020d15fc`

```
0x020D15FC  push {r3, r4, r5, lr}
0x020D1600  r0 = 0x02112160; if (*(u32 *)(r0 + 8) != 0) return;
0x020D1610  *(u32 *)(0x02112160 + 8) = 1              ; one-shot guard
0x020D1618  bl  func_020d12e4                          ; CpuSet: clears 0x0211214C
0x020D161C  *(u32 *)(0x02112160 + 0xC) = 0             ; phase-done flag cleared
0x020D1628  bl  0x020cad18                             ; ZeroInitializeIPCCommandHandling
0x020D162C  r5 = 13; r4 = 1
0x020D1634  r0 = r5; r1 = r4                           ; IsIPCCommandHandlerRegistered(13, side 1)
0x020D163C  bl  0x020cae70
0x020D1640  if (r0 == 0) goto 0x020D1634               ; wait for the ARM7's registration
0x020D1648  r1 = 0x020d18a4; r0 = 13
0x020D1650  bl  0x020cae24                             ; SetArm9IPCCommandHandler(13, ...)
0x020D1654  bl  func_020d16b0                          ; start-up proper
0x020D1658  SetArm9IPCCommandHandler(13, 0)            ; unregister
0x020D1664  SetArm9IPCCommandHandler(13, 0x020d18d0)   ; re-register, different handler
0x020D1670  *(u32 *)(0x02112160 + 0x18) = 0
0x020D1680  bl  0x020d1954
0x020D1688  SetArm9IPCCommandHandler(17, 0x020d1940)
0x020D1694  bl  func_020d15b4
```

`IsIPCCommandHandlerRegistered` (`0x020CAE70`) reads
`0x027FFC00 + side*4 + 0x388` and tests bit `id`; side 1 is `0x027FFF8C`. The
ARM9 never writes that word (no instruction in the image mentions `+0x38C`), so
the bit comes from the ARM7 or not at all.

`0x020CAD18` is a thunk to `ZeroInitializeIPCCommandHandling` (`0x020CAD24`),
which zeroes the *handler table*; it does not clear either mask word. Measured
on the booted run: side 0 reads `0x00001000` at the stop, exactly the bit the
ARM9 set for its own handler 12 at `0x020C987C`, so the seed survives it.

## The registrations on the ARM7

`SetArm7IPCCommandHandler` is `0x02386C48`; it stores the handler in table
`0x0380918C` and ors bit `id` into `[0x027FFC00+0x38C]` (`0x02386C7C..0x02386C80`).

| site | id |
|---|---|
| `0x02386618/0x02386620` | 12 |
| `0x0238A7E4/0x0238A7E8` | 7 |
| `0x0238AF84/0x0238AF88` | 11 |
| `0x0238BE20/0x0238BE24` | 14 |
| `0x0238CCF0/0x0238CCF4` | 6 |
| `0x0238CCFC/0x0238CD00` | 9 |
| `0x0238CD08/0x0238CD0C` | 8 |
| `0x0238CD14/0x0238CD18` | 4 |
| `0x0238F8A4/0x0238F8A8` | 13 (handler `0x0380784C`) |
| `0x0238F8B4/0x0238F8B8` | 13 again (handler `0x03807890`) |
| `0x0238F8C0/0x0238F8C4` | 16 |
| `0x0238F8CC/0x0238F8D0` | 17 |

Only 12 and 13 are waited on by ARM9 code reached so far, so only those two are
seeded (`dq_ipc_peer_command_mask()`).

## What command 13 carries

The ARM9's handler for id 13 inspects the **low six bits of its argument**, so
13 is an event channel rather than a single call:

- `func_020d18a4` (registered first): `(arg & 0x3F) == 1` sets the halfword at
  `0x0211214C` to 1 — the word `func_020d12e4`'s CpuSet clears and
  `func_020c7080` reads back into `0x02112148+6`. Anything else goes to
  `func_020c9be0` (the generic unhandled-command path).
- `func_020d18d0` (registered after the start-up): `(arg & 0x3F) == 17` runs
  the callback at `[0x02112160+0x18]`, calls `0x020d192c` on its result and sets
  `[0x02112160+0xC]` — the flag `func_020d15fc` cleared at `0x020D1624`. Both
  words sit in the struct whose +8 flag guards this whole function, which is why
  this reads as a cross-CPU start-up barrier: event 1 says a phase is ready,
  event 17 says one finished.

No ARM7 exists in this port, so no such event is ever sent, and the port does
not synthesise one: it supplies the *registration* the ARM9 polls, and the
handlers are registered by the guest's own code and simply never called. That is
the same shape as command 12, and it keeps the port from claiming a peer that
has not said anything.

## What this does not establish

- The ARM7's runtime ordering. `0x0238F854` (the block that registers 13, 16 and
  17) is guarded by a once-flag at `0x0380CB80+0x14` and skips registration when
  `0x02383EA4` returns `-3`. Whether that happens before or after the ARM9's
  wait on real hardware is not executed here; the seed states the set, not an
  ordering.
- Any ARM7 behaviour for the events themselves. The two ARM7 handler bodies live
  at `0x0380784C`/`0x03807890`, outside the dumped `arm7.bin`, and are not
  modelled.
