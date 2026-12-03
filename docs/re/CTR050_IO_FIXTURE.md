# CTR-050 I/O Fixture

The reset path's bank now ends at the interrupt/IPC zero-init body
`ZeroInitializeIPCCommandHandling` (`0x020CAD24`, `0x100`). This note
records why, and what the harness models to get there.

## Placeholder stubs (removed)

`tools/ctr016/harness.cpp` used to serve two constant placeholders:

- VCOUNT (`0x04000006`) always `0` — the crt0 waits for a frame;
- IME (`0x04000208`) writes ignored.

Everything else in `0x04000000`…`0x04001000` aliased main RAM, so
`ZeroInitializeIPCCommandHandling`'s `IPCSYNC` poll read a constant zero.
Its loop then reset every round: the miss run never returned and the gate
was killed after ~5 minutes with no output.

## Fixture (in place)

Both buses (`RefBus` and the generated slow paths, read and write) now
share one deterministic fixture, so the reference and the recompiled code
see identical values:

| Address | Register | Behaviour |
| --- | --- | --- |
| `0x04000006` | VCOUNT | advances every 64 I/O reads; wraps `0..159` and latches VBlank into IF |
| `0x04000004` | DISPSTAT | read/write storage |
| `0x04000180` | IPCSYNC | writes keep the local send nibble; every read returns the next remote nibble, so the remote value changes |
| `0x04000208` | IME | read/write storage (masked to bit 0) |
| `0x04000210` | IE | read/write storage |
| `0x04000214` | IF | reads the pending mask; writing ones acknowledges |

The fixture is state in the harness, incremented by the accesses both
sides make, so the two executions stay symmetric (compare stays exact).

## Measured result

- **Without** the poll body seeded, the gate passes exactly as before:
  stop `0x020CAD24`, entries `578`, compare `636147/636147`, finder
  `undefined=2` — the fixture does not move the miss.
- **With** the poll body seeded (236 → 237), the miss run still never
  returns (killed after ~5 minutes, 3 log lines, no exit). The poll loop
  itself now terminates (the remote nibble changes), but execution then
  waits on **IRQ/VBlank delivery**.

## Limitation

The harness has no vector/IRQ model: it never raises the ARM exception at
`0x18` or calls the handler installed by `SetInterruptHandler`. So a
register-level I/O fixture cannot carry the path past the poll — the next
fixture item is a frame/vector one that delivers VBlank (and the IPC
handshake beyond a bare nibble). That is a harness capability, not a
recompilation gap; the poll body stays unseeded and the boundary stays
`0x020CAD24`.

## IRQ/VBlank delivery (added)

`Interpreter::enter_irq` already implements the ARM IRQ entry (SPSR<-CPSR,
IRQ mode and its banked SP/LR, LR<-pc+4, I/F set, PC<-0x18), so the
harness applies it to the same state on both sides at a bank entry when
`IME & 1` and `IE & IF` are set (`--irq`, or `CTR050_IRQ=1` for the reset
wrapper, which only passes known options).

Measured with the poll body seeded and delivery enabled: the miss run
still derived no stop (killed after ~5 minutes, 3 log lines), and in the
passing (unseeded) run `irq: deliveries=0`. So the poll's remaining wait
is not only the IPCSYNC nibble: it also needs the IPC FIFO/handshake state
and the BIOS `0x18` trampoline to the handler `SetInterruptHandler`
installs (the vector body is not in the image, so 0x18 would be the next
boundary rather than an executed trampoline).

Gate after the harness change: PASS, stop `0x020CAD24`, entries `578`,
compare `636147/636147`, IRQ deliveries `0`. The poll body stays
unseeded.
