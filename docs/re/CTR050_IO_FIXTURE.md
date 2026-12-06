# CTR-050 I/O Fixture

The reset-path bank ends at the first address the documented bus model does
not cover. This note records that model, the two sub-boundaries and why the
IPC poll must not be seeded as a whole-bank entry.

## The documented model (not this harness's invention)

`docs/re/ARM9_ENTRY.md` §4 and `docs/architecture/M2_RUNTIME.md` §2.13:

- only **VCOUNT** (`0x04000006`, reads 0, writes ignored) and **IME**
  (`0x04000208`, bit 0 only) exist in `0x04000000…0x04000FFF`;
- every other address is **unmapped on purpose**, so "an unmodeled device is
  a recorded address rather than a fabricated zero";
- IPC and IRQ scheduling are *queued* in `docs/re/HLE_CONTRACTS.md`.

The harness now implements exactly that: `ds_io_*` answers only inside the
4 KiB window (otherwise the bus keeps its normal mapping) and records the
first unmapped access. Earlier revisions fabricated IPCSYNC, IPCFIFNT, IE,
IF and DISPSTAT values; that was wrong by this contract and caused the
silent hangs.

## Sub-boundary A: entry → IPCSYNC poll loop top

`0x02002024` → `0x020CADA4`, compared with an in-bank PC stop (the emitted
bank runs one function as one C function, so `runtime_should_yield_slow`
honours `--stop`). It needs no device model beyond VCOUNT/IME.

## Sub-boundary B: through the poll to the first undocumented device

With both banks linked the path is fully covered without seeding the poll
body: the miss run ends at the first unmapped I/O access (`0x04000100`),
reaching `0x020C8D74`, and both sides stop there and compare exactly:

```
unmapped io: addr=0x04000100 pc=0x020C8D74
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (523055/523055)
```

That is 523,055 exactly matching instructions (same memory hash, same
registers), ending on a recorded device, not a fabricated one. The earlier
561,027 on the old pin is not reproduced and stays unexplained. The gate
script now derives that PC as the stop and the entry count from the run.

## Why the whole bank is not seeded

The poll loop is a **timing wait on the IPC peer**: its exit depends on the
number of rounds and the peer's nibble sequence. Seeding it as a whole-bank
entry (to derive a dispatch stop) was the wrong goal from the start — the
same reason frame waits are excluded in CTR-014/040. The correct treatment
is the sub-boundary above, with the IPC device itself recorded as queued.

## Removed with this analysis

The IRQ/VBlank delivery (`Interpreter::enter_irq` + `--irq`/`CTR050_IRQ`),
IE/IF/DISPSTAT storage, the IPCSYNC fixture and the scratch PC-budget
diagnostics are all gone: the comparisons do not read them, and the device
boundary replaced the fabricated values.

## What remains

The gate script still derives a stop from a dispatch miss; when the path
ends on the recorded device it must treat the `unmapped io` PC as the stop
(the derivation is updated), and the exact-size check's entry count needs
to be derived rather than defaulted for that case. The IPC device model
itself (FIFO pairs, command IDs, error codes) remains queued per
`HLE_CONTRACTS.md`.
