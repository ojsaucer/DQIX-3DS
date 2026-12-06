# NDS I/O block model (`0x04000000…0x04000FFF`)

Status: `verified-host`. This note records what the bus answers in the DS I/O
page, why each register is there, and what is deliberately refused. It is a
model contract, not a hardware claim: no timing, IRQ delivery, DMA, frame or
display effect is modeled.

## Where the reset prefix now stops

With the ITCM bank placed (`reset_walk --itcm`), the prefix executes **598,325**
instructions and stops on a **2-byte write to `0x04000184` (IPCSYNC)** at
`0x020CAD78` (`ZeroInitializeIPCCommandHandling`, `0x020CAD24`):

```
20cad6c: e59f20a0  ldr r2, [pc, #160]   @ 0x020CAE14 -> 0x0000C408
20cad70: e59f10a0  ldr r1, [pc, #160]   @ 0x020CAE18 -> 0x04000184
20cad74: e3a00701  mov r0, #0x40000
20cad78: e1c120b0  strh r2, [r1]         @ IPCSYNC = 0xC408
20cad7c: ebffefe6  bl 0x020C6D1C         @ AcknowledgeSpecificInterrupts
```

That is the boundary the documented model already names: the IPC **peer** is a
timing wait, so `docs/re/HLE_CONTRACTS.md` keeps the device queued rather than
fabricating a peer's nibble sequence. Mapping the register alone would only
move the stop into a poll loop that never sees an answer.

## Modeled registers (seven)

| Address | Name | Width | Behaviour | Evidence |
|---|---|---|---|---|
| `0x04000000` | DISPCNT | 32-bit | stored and read back; starts at 0 |
| `0x04001000` | DISPCNTSUB | 32-bit | stored and read back; starts at 0; `main` clears bit 16 (`0x02000CBC`–`0x02000CC4`, literal `0x020014F8` = `0x04001000`) | SDK header `NitroSDK/HWRegisters.h` (`#define DISPCNT (*(volatile unsigned int *)0x04000000)`); `func_020c3898` at `0x020C3898` read-modify-writes it (`ldr ip,[lr]` `0x020C38A0`, `and r2,ip,#0x30000` `0x020C38A8`, `bic r0,ip,#0x30000` `0x020C38C0`, `str r0,[lr]` `0x020C38C4`) |
| `0x04000006` | VCOUNT | 16-bit | reads 0; writes counted and ignored | the crt0's wait-for-VBlank poll exits on its first read |
| `0x04000100` | TIMER0 | 32-bit (counter + control) | reload and control stored, no divider, no ticking | `Initialize64BitTimer` `0x020C8C6C`, `GetCurrentTimestamp` `0x020C8D5C` |
| `0x04000208` | IME | 32-bit, bit 0 | bit 0 stored, other bits dropped | the crt0 writes the literal `0x04000000`; `EnableSpecificInterrupts` `0x020C6CBC` |
| `0x04000210` | IE | 32-bit | mask stored, never delivered | `EnableSpecificInterrupts` `0x020C6CBC` |
| `0x04000214` | IF | 32-bit | reads 0; a write is a write-1-to-clear acknowledge of nothing | `AcknowledgeSpecificInterrupts` `0x020C6D1C` |

## Why DISPCNT starts at zero

This loader does not run the DS firmware: the reset path hands over from the
ARM9 image directly, so no earlier boot code has set DISPCNT. Its stored value
is therefore the game's own writes. That is a **model boundary, not a hardware
claim** — on a real DS the firmware configures the display before handing over.
Nothing here interprets the bits: no engine, layer, mode or frame effect.

## What is refused, by address

Every other offset in both engine pages is unmapped on purpose, so the bus
records a fault at the exact address of a device that does not exist yet —
IPCSYNC (`0x04000184`), `TIMER1+` (`0x04000104`), DMA (`0x040000B0`), the sub
engine's other registers (`0x04001008` and up), sound, card and the GPU
registers — instead of handing generated code a fabricated zero that hides the
gap. A register is added when a run needs it, not because the page has room.

`reset_walk` names this in its output: a refusal in the page prints
`io refused addr=… register=<name|unmodeled> named=<modeled list>`, so a named
register's own access (an unaligned one, for example) is never reported as an
unmodeled device, and an unmodeled address is never implied to be modeled.

## Related

`docs/re/CTR050_IO_FIXTURE.md` (the reset-path device boundary) and
`docs/architecture/M2_RUNTIME.md` §2.13 (the bus model). IPC, IRQ/VBlank
delivery and DMA stay queued in `docs/re/HLE_CONTRACTS.md`.
