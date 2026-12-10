# Who writes bit 12 of 0x027FFF8C (CTR-380)

The frontier was a spin: at `0x020C9864` the ARM9 polls
`IsInterruptEnabled(channel=12, mask=1)` until bit 12 of `0x027FFF8C` is set,
then registers channel 12 with handler `0x020C9890`. Nothing in `arm9.bin`
writes that word, so the spin never ended in our run.

## The writer, from the reference emulator

melonDS 1.1, same USA ROM, `bios7.bin`, interpreter (JIT off), 60 vblanks.
Patch: `tools/m2/oracle_word_trace.py` adds a trace to `NDS::ARM9Write16/32`
and `NDS::ARM7Write16/32` for a list of words (`DQIX_WORD_TRACE_ADDR`). Raw
trace: `build/tmp/word-trace.txt`, `build/tmp/word-boot.txt`.

Every write to `0x027FFF8C` in the boot comes from one place:

```
arm7 w32 addr=0x027FFF8C val=0x00000000 pc=0x037FE96C   clear, at the start
arm7 w32 addr=0x027FFF8C val=0x00001000 pc=0x037FEA6C   bit 12, first enable
arm7 w32 addr=0x027FFF8C val=0x00003000 pc=0x037FEA6C
... up to val=0x00037FF0                                more sources after
```

- The processor is the **ARM7**, and the PC is the boot firmware's handshake
  routine: `0x037FE9E0` is the IPCSYNC loop our harness already models; the
  mask writes are at `0x037FE96C` (clear) and `0x037FEA6C` (enable), inside the
  same routine, after the sync reaches 0.
- The interleaved IPC trace shows the order: firmware writes IPCFIFOCNT
  `0xC408` at `0x037FE994`, then IPCSYNC `0x0800` at `0x037FE9E0`, runs the
  8..0 handshake, then enables sources starting with 12.
- The ARM9 mirrors the same values into **`0x027FFF88`** from `0x020CAE5C`
  (`str r1,[r3,#904]`), one word lower. So `0x027FFF88` is the ARM9's copy and
  `0x027FFF8C` is the ARM7/firmware's word, and the ARM9's query with `mask=1`
  reads the ARM7's word.

Answer: **the boot firmware, running on the ARM7, writes it at `0x037FEA6C`;
the first value is `0x00001000`, which is bit 12.** It is not a game routine and
not a service request.

## What our runtime does now

`ipc_service_sync_step` in `tools/m2/diff.cpp` already replays that routine's
IPCSYNC values. It now performs the same routine's two stores, at the same point
(when the handshake reaches 0), with the value the trace shows:

```
ipc: service arm7-mask word=0x027FFF8C val=0x00001000 source=12 after the handshake
```

The store goes through `g_service_ram`, so the reference engine receives the
same event and the differential stays a comparison. This is the replaced
firmware's own write replayed where the firmware makes it, not a bit forced by
the test.

## What changed at the frontier

The spin ends. The canonical step now runs **599,583 instructions** instead of
spinning to the bound, and leaves the generated bank at `0x020001C2`:

```
step[0]/0x02000800: r0=0x027E3B10 ref_r0=0x027E3B10 regs=FAIL cpsr=PASS
memory=PASS completion=PASS insns=599583/599583 first_register_diff=r15
gen=0x020001C2 ref=0x020001C4
```

- `r0`, CPSR and the memory hash agree. Only `r15` differs, by one Thumb
  halfword, because the bank has no dispatch entry at `0x020001C2` (the
  reference executes the halfword there and stops at `0x020001C4`).
- `entry_3fdc=0` at the stop: the handler install at `0x020C8A88` is still
  ahead of this point.
- The next action is a bank entry at `0x020001C2`, not a new service.

## The handler word

`DQ_GUEST_IRQ_HANDLER_PTR` is now **`0x027E3FDC`**, from the game's own store at
`0x020C8A88` (`str r2,[r0,#0xFDC]`, `r2 = 0x020C8AAC`, `r0 = 0x027E3000`).
`0x027E3FFC` is kept only as `DQ_GUEST_IRQ_HANDLER_PTR_LEGACY` and printed as
`handler_3ffc=`; no image we hold writes it.

Open, and separate: the ITCM IRQ dispatcher at `0x01FF8000` does not read a
single handler word at all. It acknowledges the lowest set bit in IF and then
takes the address from a table indexed by that bit:

```
1ff8050: ldr r1, [pc,#8]      ; 0x027E0000
1ff8054: ldr r0, [r1, r0, lsl #2]   ; handler = table[bit]
1ff8058: ldr lr, [pc,#4]      ; 0x01FF8068
1ff805c: bx r0
```

What fills that table is not established. It is the next question about
delivery, and it is not answered by the word at `0x027E3FDC`.
