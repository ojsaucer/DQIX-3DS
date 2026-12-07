# NDS I/O block model (`0x04000000…0x04000FFF`)

Status: `verified-host`. This note records what the bus answers in the DS I/O
page, why each register is there, which addresses are named but refused, and
what is left unnamed. It is a model contract, not a hardware claim: no timing,
no IRQ exception entry, no frame or display effect, and no VBlank/HBlank/special
DMA is modeled. Immediate-start memory-to-memory DMA is retired (see the DMA row
below); the DMA interrupt is not raised. The owner's ROM and ARM9 BIOS can be
mapped read-only by the host tools (`--card`, `--bios9`); the runtime maps
neither, so nothing here claims a card or BIOS bus and no ROM or BIOS byte is
tracked.

## Current stop (M2-220, 2026-12-07)

With the owner's ROM supplied as a read-only card window (`--card`) and the
owner's ARM9 BIOS as a read-only BIOS window (`--bios9`), the reset path **reads
the header, validates it, reads the BIOS and stops on its first ARM9 BIOS
wrapper call**:

- The card window is the **whole ROM** (`card: header=0x08000000+268435456`), not
  the 0x200-byte header as in M2-218. `func_020d135c` (`src/NitroSDK/Main/
  func_020d135c.cpp:47`) validates the header against the mirror at `0x027FFC30`
  and, on its non-DSi path (`header[0xB2] != 0x96`), compares the mirrored
  halfword with `*(u16*)0x0801FFFE` — the end of a 128 KiB header window. A
  0x200-byte window cannot answer that read.
- The BIOS window is the owner's 4 KiB `bios9.bin` at `0xFFFF0000`
  (`bios9: mapped=0xFFFF0000+4096`), read-only like the card. It answers
  `func_020ca408`'s `ldmia r0!, {r2}` at `0x020CA418`, which reads the word at
  `0xFFFF0020` (M2-221).
- The gate passes at **601,346 instructions on both sides** (315 seeds, 601
  dispatch entries, `misses=0`, registers/cpsr/memory/dispatch/completion/insns
  all PASS, `dma: transfers=1 units=32 refusals=1`), final state
  `pc=0x02000466 lr=0x020D1850 r0=0x00000001 r1=0x40000010`.
- The run ends at `0x02000466`, which `config/usa/arm9/symbols.txt:33` names
  `WaitByLoop kind:function(thumb,size=0x4)` and whose two Thumb halfwords are
  `svc 3` and `bx lr`. `func_020d16b0` (the card-init routine that DMA-copies
  the header) calls it at `0x020D184C` — the first target outside both banks.
  The wide bank decodes ARM only (`tools/ctr016/gen_wide_bank.py:148` skips a
  Thumb body), so this is **M2-222**: the BIOS wrappers are four bytes each and
  must be recognised as SWI services, or decoded as Thumb.

A derived stop is a boundary, not the end of boot: the compared prefix now
covers the header, the GBA-bus release pair, the header validity check and the
BIOS data read.

**What the header check does (M2-220).** When the byte at `0xB2` is not `0x96`
(not a DSi header) the check compares the mirrored header halfword with
`*(u16*)0x0801FFFE`; any mismatch sets `0x027FFC35` bit 0 and returns 0. This is
a real 128 KiB-window read, not a stray access, so the window was widened rather
than the address special-cased.

The transfer is `DMAMemcpySynchronous16Bit(1, 0x08000080, 0x02112200, 0x40)` at
`0x020D1760` in `func_020d16b0`: 64 bytes of the cartridge header,
`0x08000080..0x080000BF` — Total Used ROM Size, ROM Header Size and the 56
reserved bytes between them (GBATEK, *DS Cartridge Header*, read 2026-12-07).
The Nintendo logo starts at `0x0C0` and is not in the copied range. The bytes
come from the local ROM file at run time; no ROM byte is tracked, and a missing
or short image is a usage error.

**Without `--card` the previous behaviour is unchanged** (the negative control,
M2-217): the window is unmapped, the DMA is refused, and the run ends in the
bounded wait at `0x020C9D58` — 2,000,000 instructions on both sides,
`completion=FAIL`, `wait=PASS`, `dma: transfers=0 units=0 refusals=2`. That run
predates the M2-219 seeds and was not repeated (the new seeds are only reached
after the DMA that the no-card run refuses). **Correction (M2-216):** the
earlier `sentinel=1` in this note was the stop-dispatch counter, not a return to
the harness sentinel.

The previous device stop, kept for the model it establishes:

The reset path ran past the BIOS call and stopped on the step bound:
`step limit: insns=2000000 pc=0x020CAE8C`, both sides identical
(`registers`, `cpsr`, `memory`, `dispatch`, `insns` PASS, `completion=FAIL`
because neither reached a terminal stop). The PC is a `bx lr`, so the budget
belongs to a caller: 107,720 steps are calls from `0x020D1640`, the loop that
repeats `IsIPCCommandHandlerRegistered(13, side 1)` until bit 13 of
`0x027FFF8C` is set, then registers its own handler 13. The port seeds bit 12
only (`dq_ipc_peer_command_mask()`), so that registration never appears and the
loop cannot exit; whether the ARM9 needs anything from the ARM7 beyond the
registration is M2-211.

How the path got here (M2-208, kept for the model it establishes):

Before the BIOS call, the path executed **599,595** instructions and stopped on
`service boundary: swi=0x0B at=0x020001C0 pc=0x020001C2` — the THUMB BIOS-call
thunk. Both sides agreed (`registers`, `cpsr`, `memory`, `dispatch`,
`completion`, `insns` all PASS at 599595/599595, 586 dispatch entries,
`misses=0`), so the next blocker was the service the SWI represents, not a
device.

`VRAMCNT_A..H` (`0x04000240..0x04000247`) is now modeled: eight one-byte
bank-control registers that store what the ARM9 writes and read it back
(`DQ_DS_REG_VRAMCNT` in `ds_mmio.c`). No bank is mapped, no address is
redirected and no display effect is claimed. The write that used to stop the
run is the video init's `strb` of `VRAMCNT_H` at `0x020C9C04`
(`r1=0x04000247`).

What that work changed in the model:

- **`0x04001000` (`DISPCNT_SUB`, engine B) is answered.** Four bytes that read
  back as written, matching `DQ_DS_REG_DISPCNTSUB` in `ds_mmio.c`. The crt0
  reads it, clears bit 16 and writes it back; before this the address was not
  in the answered window and stopped the run at `0x02000CC0`.
- **An unmodelled address no longer aliases main RAM.** The harness used to map
  every address with `(addr - 0x02000000) & 0xFFFFFF`, which put device writes
  into main RAM. Measured: the 1 KiB palette clear at `0x05000000` (`str` at
  `0x02000964`) zeroed the cartridge header including the THUMB thunk at
  `0x020001C0`, `DISPCNT_SUB` aliased to `0x02001000`, and `0x04000247` aliased
  to `0x02000247`. Palette RAM and OAM now come from the port's own
  `dq_ds_vram` stores, and anything outside main RAM, ITCM, palette, OAM and the
  I/O page is recorded and stops the run.
- **Byte lanes go through the device model.** `bus_read_u8_slow`,
  `bus_write_u8_slow` and the reference bus's `read8`/`write8` used to touch
  main RAM (or the unmapped scratch) directly, so a `strb` to any modeled
  register — including `VRAMCNT_H` — never reached `ds_mmio`. They now call
  `ds_io_read8`/`ds_io_write8`, which try the port's model first, then the
  harness's wider display window, and only then record the address.
- **The harness answers through the port's register table.** `ds_io_read*` and
  `ds_io_write*` call `dq_ds_io_read/write` (the same handler table
  `dq_ds_io_attach` hands the runtime bus) before their own fallback, and the
  duplicated timer/IME/IE/IF/IPC/DMA/EXMEMCNT code is gone. The two sides of
  the comparison now exercise one implementation.
- Display-register state (`0x04000000..0x0400005F`) is reset before each side
  of the comparison, and palette/OAM join the compared memory hash.
- The stop is therefore **earlier in the path but later in the boot**: the old
  599,594 was measured with the corrupted aliasing bus and is not comparable.

## Stop history: CTR-194 (2026-12-07)

The reset path executes **599,594** instructions and stops on the **entry of the
THUMB BIOS-call thunk at `0x020001C0`** — the first target outside both banks.
The thunk is the two halfwords `0xDF0B 0x4770` (`swi 0x0B; bx lr`), i.e. the
ARM9 `CPUSet` BIOS wrapper the SDK keeps in the tail of the module header. It is
reached by `blx 0x020001C0` at `0x020D12FC` inside the routine at `0x020D12E4`:

```
20d12e4: push  {r3, lr}
20d12e8: ldr   r1, [pc, #0x20]
20d12ec: mov   r3, #0
20d12f0: ldr   r2, [pc, #0x1c]
20d12f4: add   r0, sp, #0
20d12f8: str   r3, [sp]
20d12fc: blx   #0x20001c0        @ -> 0x020001C0, THUMB (0xFAFCBBAF, sign-extended imm24)
20d1300: bl    #0x20c7080
```

Encoding note: `blx <imm>` is ARMv5T, not ARMv4T; the encoding at `0x020D12FC`
sets cond `1111`, `101`, H=0, so the target is `PC+8+(sign_extend(imm24)<<2)` =
`0x020001C0`. The thunk is outside the seeds because it has no decomp symbol;
its bytes are constant in the image, so it is a declared code extent rather
than a symbol. The section below records the earlier IPC boundaries at 599,500
and 598,325 and is kept as history.

### The IPC registration wait now completes (M2-205)

CTR-193 stopped at `func_020c983c` (`0x020C983C`) because it polls
`IsIPCCommandHandlerRegistered(0x0C, IPC side 1)` forever. The transport is
**not** an IPC FIFO message: it is a plain **shared-main-RAM write by the ARM7**.
Measured from the two images:

- ARM9 `IsIPCCommandHandlerRegistered` (`0x020CAE70`) computes
  `base + side*4 + 0x388` with `base` from pool `0x020CAE90` = `0x027FFC00`, so
  side 1 is `0x027FFF8C`. Its setter `SetArm9IPCCommandHandler` (`0x020CAE24`)
  writes table `0x021116A8` and the **side-0** mask `0x027FFF88`
  (`str r1,[r3,#0x388]` at `0x020CAE5C`), and
  `InitializeInterProcessorCommunication` clears side 0 only
  (`str r2,[r0,#0x388]` at `0x020CAD54`). **No instruction in the ARM9 image
  mentions offset `0x38C`** (a word-at-a-time capstone sweep of all 994,912
  bytes), so the ARM9 never writes the side-1 mask.
- ARM7 (loaded at `0x02380000`): its twin initialiser clears the side-1 mask with
  `str r2,[r0,#0x38C]` at `0x02386B80` (pool `0x02386C30` = `0x027FFC00`) and
  zeroes its own table `0x0380918C`; its setter at `0x02386C48` stores into that
  table and sets/clears bit `id` of `[0x027FFC00+0x38C]` (`str r1,[r3,#0x38C]`
  at `0x02386C80`); and its boot routine `0x023865FC` does `mov r0,#0xC`
  (`0x02386618`) then `bl 0x02386C48` (`0x02386620`). So the ARM7 registers
  command `0x0C` itself, and the ARM9 sees it by reading the shared word.

The model therefore supplies exactly that word and nothing else:
`DQ_IPC_SHARED_BLOCK`/`DQ_IPC_SIDE_MASK1_ADDR` and
`dq_ipc_peer_command_mask()` (`include/dqix3ds/ipc.h`, `src/core/ipc.c`) return
`1u << 0x0C`; the gate fixture writes it into guest RAM before either side runs,
and `dq_game_runtime_init`/`_reset` write it into the runtime's guest window
(`src/core/game_runtime.c`). No handler table is fabricated: the ARM9 still
writes its own table and side-0 bit, and only the documented side-1 bit is
supplied.

### The derived THUMB stop (harness fix)

The gate derives its stop from the dispatch miss unchanged, so a THUMB target
arrives as an odd address (`0x020001C1`). The harness compared a PC masked with
`& ~1u` against that unmasked value in five places (`runtime_should_yield_slow`,
`call_generated_at`, `run_generated`'s completion, the reference loop and
`run_reference`'s completion), so the odd stop could never match: the reference
ran past `0x020001C0`, decoded the THUMB halfwords as ARM data and wandered to
`0x02000408`, while the generated side reported the miss and stopped. All five
now compare `(pc & ~1u) == (g_stop & ~1u)`. That is a stop-comparison fix, not a
gate relaxation: the comparing run now ends at the same instruction on both
sides, `599594/599594`, registers/CPSR/memory/dispatch **PASS**.

Earlier function stops (`UnlockGamecardBusLock` 0x020C6EA4, `func_020c84b4`
0x020C84B4, `func_020c9bfc` 0x020C9BFC, `func_020c9a54` 0x020C9A54) were closed by
seeding the closure by call-graph degree (CTR-190/191) and its degree-1 tail
(CTR-193); the DMA0CNT_H device boundary was closed in CTR-192, and the IPC
registration wait in CTR-194.

## Where the reset prefix stops after the IPC block (CTR-160 history)

With the ITCM bank placed (`reset_walk --itcm`), the prefix executes **598,325**
instructions and stops on a **2-byte write to `0x04000184` (IPCFIFOCNT)** at
`0x020CAD78` (`ZeroInitializeIPCCommandHandling`, `0x020CAD24`):

```
20cad6c: e59f20a0  ldr r2, [pc, #160]   @ 0x020CAE14 -> 0x0000C408
20cad70: e59f10a0  ldr r1, [pc, #160]   @ 0x020CAE18 -> 0x04000184
20cad74: e3a00701  mov r0, #0x40000
20cad78: e1c120b0  strh r2, [r1]         @ IPCFIFOCNT = 0xC408
20cad7c: ebffefe6  bl 0x020C6D1C         @ AcknowledgeSpecificInterrupts
```

`0xC408` is bits 3, 10, 14 and 15: send-FIFO clear, receive-FIFO-not-empty IRQ,
error acknowledge, and FIFO enable — FIFO control, not a synchronise nibble.
Two instructions later the same function starts polling:

```
20cad98: e59f3080  ldr r3, [pc, #128]   @ 0x020CAE20 -> 0x04000180
20cada4: e1d300b0  ldrh r0, [r3]         @ IPCSYNC
20cada8: e210e00f  ands lr, r0, #15      @ the peer's received nibble
```

So the path is *enable the FIFO, then wait for the peer's nibble* — the
documented `0x04000184` = IPCFIFOCNT and `0x04000180` = IPCSYNC
(`problemkaputt.de/gbatek-ds-inter-process-communication-ipc.htm`, read
2026-12-06). **Earlier revisions of this note called `0x04000184` "IPCSYNC";
that was wrong** and is corrected here. The addresses and the stop are
unchanged; only the name was.

That is the boundary the documented model already names: the IPC **peer** is a
timing wait, so `docs/re/HLE_CONTRACTS.md` keeps the device queued rather than
fabricating a peer's nibble sequence. Mapping the register alone would only
move the stop into a poll loop that never sees an answer (M2-166).

This is measured, not assumed: the class census (CTR-159) runs the prefix
through the interpreter and reports **every interpreter refusal class at zero
refusals**, ending on this bus fault — so the wall here is the device, not an
unimplemented instruction. The prefix reaches the IPC init through a thunk
(`InitializeInterProcessorCommunication` at `0x020CAD18`, `ldr ip,[pc]` to
`0x020CAD24`) called from eight sites, so the handshake is a repeated service
rather than a one-shot start-up step. Consequently the walk reports the end as
`stop=ipc … peer=unmodeled` and the gate accepts it as a **named end**; the
device stays unattached.

Why a zero-reading IPCSYNC is not enough either: with the peer's nibble stuck
at 0 the retry counter is reset by the inner wait
(`0x020CADD8` `movle r5, r1` runs when the 1,000-iteration budget expires), so
`r5` never exceeds 4 and the `bgt 0x020CADFC` exit is never taken — the loop
runs until the caller's `--max-steps`. This is a disassembly reading, not a
measurement; it is recorded so a later attempt to "just model the register as
zero" does not expect the loop to fall out after five rounds.

## Modeled registers (nine registers plus the IPC and DMA blocks)

| Address | Name | Width | Behaviour | Evidence |
|---|---|---|---|---|
| `0x04000000` | DISPCNT | 32-bit | stored and read back; starts at 0 | SDK header `NitroSDK/HWRegisters.h` (`#define DISPCNT (*(volatile unsigned int *)0x04000000)`); `func_020c3898` at `0x020C3898` read-modify-writes it (`ldr ip,[lr]` `0x020C38A0`, `and r2,ip,#0x30000` `0x020C38A8`, `bic r0,ip,#0x30000` `0x020C38C0`, `str r0,[lr]` `0x020C38C4`) |
| `0x04001000` | DISPCNTSUB | 32-bit | stored and read back; starts at 0; `main` clears bit 16 (`0x02000CBC`–`0x02000CC4`, literal `0x020014F8` = `0x04001000`) | SDK header `NitroSDK/HWRegisters.h` |
| `0x04000006` | VCOUNT | 16-bit | reads 0; writes counted and ignored | the crt0's wait-for-VBlank poll exits on its first read |
| `0x04000100` | TIMER0 | 32-bit (counter + control) | reload and control stored, no divider, no ticking | `Initialize64BitTimer` `0x020C8C6C`, `GetCurrentTimestamp` `0x020C8D5C` |
| `0x04000204` | EXMEMCNT | 16-bit | stored and read back; bits 8-10 and 12 read zero; bit 13 stored (documented "always set ?", so not invented); starts at 0 | GBATEK 2.4.3; `InitializeGamecardBusOwnership` `0x020C6D7C` reads at `0x020C6E00`, sets bit 11 (`0x020C6E0C`/`0x020C6E10`), then reads and sets bit 7 (`0x020C6E14`/`0x020C6E18`/`0x020C6E1C`) |
| `0x04000180` | IPCSYNC, IPCFIFOCNT, IPCFIFOSEND | 2/2/4 bytes | one 12-byte region routed to `src/core/ipc.c`; the ARM7 handshake is an HLE peer enabled by the harness/runtime, not a fabricated nibble | reset path writes `0xC408` to IPCFIFOCNT (`0x020CAD78`) and polls IPCSYNC (`0x020CADA4`); the peer sequence is the game's own ARM7 firmware at `0x02386BF0`-`0x02386C18` (CTR-185) |
| `0x040000B0` | DMA0-DMA3 | four 12-byte channels (SAD +0, DAD +4, CNT_L +8, CNT_H +10) | one 48-byte region; every byte is stored and read back. A write that raises enable on a channel with immediate start copies CNT_L units (16- or 32-bit, increment/decrement/fixed per CNT_H bits 5-8) through caller-supplied accessors and then clears enable, which is the edge the guest polls. VBlank/HBlank/special start, IRQ-on-end, a prohibited source control, misalignment, a length of zero or a refused address are **refused and counted**, with enable left set — never approximated | `ResetDMAChannel` `0x020C9F2C`; `DMAMemcpySynchronous16Bit` `0x020C9CFC` waits for enable clear at `0x020C9D34`, calls the ITCM helper `0x01FF84C0` with `(channel, src, dst, (bytes>>1)|0x8000)`, and polls enable again at `0x020C9D58`; the helper stores SAD/DAD as words and CNT_L/CNT_H as one 32-bit store (`0x01FF84F8`); GBATEK 2.4.3 "DS DMA Transfers" gives the control bits |
| `0x04000208` | IME | 32-bit, bit 0 | bit 0 stored, other bits dropped | the crt0 writes the literal `0x04000000`; `EnableSpecificInterrupts` `0x020C6CBC` |
| `0x04000210` | IE | 32-bit | mask stored, never delivered | `EnableSpecificInterrupts` `0x020C6CBC` |
| `0x04000214` | IF | 32-bit | reads 0; a write is a write-1-to-clear acknowledge of nothing | `AcknowledgeSpecificInterrupts` `0x020C6D1C` |

## No named refusals remain

The IPC block moved from named-refused to modeled in M2-198, so
`dq_ds_io_refused_name` now answers `NULL` for every address and the bus has no
named-but-refused device in this page. An address that is not in the table above
is **unnamed**, not a different device, and still faults.

`IPCFIFORECV` (`0x04100000`) is the peer's receive port and lies outside this
page, so it is not modeled or named here.

## Why DISPCNT starts at zero

This loader does not run the DS firmware: the reset path hands over from the
ARM9 image directly, so no earlier boot code has set DISPCNT. Its stored value
is therefore the game's own writes. That is a **model boundary, not a hardware
claim** — on a real DS the firmware configures the display before handing over.
Nothing here interprets the bits: no engine, layer, mode or frame effect.

## What is refused, by address

Every other offset in both engine pages is unmapped on purpose, so the bus
records a fault at the exact address of a device that does not exist yet —
`TIMER1+` (`0x04000104`), the sub engine's other registers
(`0x04001008` and up), sound, card and the GPU registers — instead of handing
generated code a fabricated zero that hides the gap. A register is added when a
run needs it, not because the page has room.

`reset_walk` prints the distinction in one line:

```
reset_walk: io refused addr=0x04000184 register=IPCFIFOCNT modeled=DISPCNT,VCOUNT,TIMER0,IME,IE,IF,DISPCNTSUB
```

- `register=` is the modeled register whose block was hit, or the map's name
  for a named-but-refused device, or `unmodeled` when the address has no name
  at all;
- `modeled=` lists what the bus actually answers, so a named refusal is never
  read as a modeled device.

## The post-IPC sub-boundary (CTR-160)

`reset_walk --arm9 IMAGE --itcm SLICE --resume-ipc` runs the entry to the
refused store, keeps the state that run reached, and continues at the next
instruction. It is a **sub-boundary**, and it says so on every line:
`handshake=not-crossed ipc-store=not-performed`. Nothing is reset between the
two runs, so `r0-r14`, `cpsr` and every byte the prefix wrote are the run's own
state; the single omitted effect is the FIFO-control store the bus refused. The
premise is checked, not assumed: a run that does not first reach exactly
`0x020CAD78` refuses with `boundary=post-ipc refused=premise` (without the ITCM
bank it reports the real end, `0x01FFD364`).

What it reaches, measured on the pinned image:

```
boundary=post-ipc premise=0x020CAD78 resume=0x020CAD7C reached=598325
boundary executed=189 next=bus fault_pc=0x020CADA4 addr=0x04000180 width=2 write=0 device=IPCSYNC
boundary result=PASS end=ipc device=IPCSYNC
```

**189 instructions**, ending on a 2-byte **read** of IPCSYNC — the poll at
`0x020CADA4`. In between it calls `AcknowledgeSpecificInterrupts`
(`0x020C6D1C`), `0x020C6AEC` and `EnableSpecificInterrupts` (`0x020C6CBC`),
which the modeled IME/IE/IF already serve. Two consequences follow, and both
are recorded rather than assumed:

- Modelling IPCFIFOCNT alone would buy exactly those 189 instructions and stop
  at the same place, so the FIFO register is not the next useful device.
- The 491-function static closure rooted at `0x020CAD7C` is **not reachable by
execution** as things stand: only its prologue runs. Reaching the rest needs
the IPCSYNC read answered, which is the peer decision M2-166 refused to fake.

`boundary result=PASS` means "the continuation ran and stopped at a device the
map names". It is not evidence that the handshake happened, that the closure
ran, or that anything was measured on a console.

## Related

`docs/re/CTR050_IO_FIXTURE.md` (the reset-path device boundary) and
`docs/architecture/M2_RUNTIME.md` §2.13 (the bus model). IPC, IRQ/VBlank
delivery, the DMA interrupt and VBlank/HBlank/special-timed DMA stay queued in
`docs/re/HLE_CONTRACTS.md`.
