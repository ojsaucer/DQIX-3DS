# M2 IRQ and exception delivery — audit

Read-only static audit, 2026-12-06 (CTR-166). Nothing here is behavioural
evidence: no run was made, and no claim is made about hardware.

**Answer.** The guest cannot take an IRQ. The interrupt controller is modelled;
the CPU has no entry path at all, and nothing can raise a request.

## 1. Exception entry: absent

`include/dqix3ds/guest_cpu.h` says the CPU module "does not decode or execute
instructions, access guest memory, take exceptions, or model
exception-entry/return timing". That statement holds against every caller.

- No vector fetch. The only `0xFFFF0000` in the tree is
  `DQ_SMOKE_RETURN_PC` (`include/dqix3ds/smoke.h:24`), a sentinel return
  address, not a fetch; nothing reads `0x00000018`.
- `dq_cpu_set_cpsr` (`src/core/guest_cpu.c:141-158`) is the primitive a mode
  switch needs, and nothing calls it to enter IRQ mode.
- `banked_lr` is written only by the mode-switch save/restore
  (`guest_cpu.c:38`, `:56`), never as LR_irq.
- `include/dqix3ds/generated_runtime.h:14` independently lists "IRQ/FIQ entry
  and timing" as not modelled.

## 2. Interrupt controller: modelled, inert

`src/core/ds_mmio.c:186-189` registers IME (`0x04000208`), IE (`0x04000210`)
and IF (`0x04000214`); handlers at `:253-256`.

- IME stores bit 0 (`:50-67`).
- IE stores and reads back the mask (`:137-150`).
- IF **always reads 0** (`:152-158`): there is no source that can set a bit. A
  write is treated as a write-1-to-clear acknowledge of nothing (`:171`).
- `docs/re/NDS_IO_MODEL.md:70-72` records the same three registers.

## 3. CPSR I/F: stored, never consulted

`dq_cpu_set_cpsr` accepts any legal mode and assigns the value wholesale
(`src/core/guest_cpu.c:156`), so MSR can clear I (`src/core/guest_interp.c:954-1010`).
But `DQ_CPSR_I_BIT` and `DQ_CPSR_F_BIT` are referenced **only at their
definitions** (`include/dqix3ds/guest_cpu.h:52-53`); no other file in `src/`,
`include/` or `tools/` reads them. Clearing I changes a stored bit and nothing
else.

The recorded stop after the IPC boundary is `cpsr=0x6000009F` — mode 0x1F
(System) with I=1 — so even a working entry would be masked at that point.

## 4. No interrupt source

- VCOUNT reads 0 with no beam (`src/core/ds_mmio.c:28-30`).
- TIMER0 stores reload and control without ticking
  (`include/dqix3ds/ds_mmio.h:53-58`).
- IF has no setter anywhere.
- `include/dqix3ds/timing.h` is presentation pacing in microseconds
  (`dq_timing_*`), not guest time, and cannot raise one.

## 5. SWI: refused, under the wrong name

`0xEF......` has cond = `0xE`, so it passes the `cond == 0xF` undefined check
(`src/core/guest_interp.c:1214-1218`). Its bits 27-25 are `111`, so the space
switch (`:1297-1299`) falls to `coprocessor()`, whose first test
`(insn & 0x0F000010u) != 0x0E000010u` (`:1147-1151`) rejects it and names
`DQ_INTERP_UNSUPPORTED_COPROCESSOR` — the string `"coprocessor"` (`:66`).
`0xEF000000 & 0x0F000010 = 0x0F000000`.

**Exact refusal name: `coprocessor`.** `"undefined"` (`:67`) is unreachable for
SWI. A SWI stop and an MRC/MCR stop are therefore indistinguishable in every
log, and the interpreter has no SWI class.

## Named gaps

| ID | Gap | Scope | Closing it requires |
| --- | --- | --- | --- |
| G1 | Exception entry absent | M3 | Vector fetch, SPSR save, CPSR mode switch, LR_irq and PC load in one place; `dq_cpu_set_cpsr` already exists |
| G2 | No interrupt source | M3 | Guest time that can set a pending bit, plus an IF setter (today IF is hardwired to 0) |
| G3 | CPSR I/F ignored | M3 | Consult I/F at the single delivery point G1 adds |
| G4 | SWI has no class; refused as `coprocessor` | **M2** — closed 2026-12-07 | `DQ_INTERP_UNSUPPORTED_SWI` → `swi`, decoded before the space switch (`src/core/guest_interp.c`), with a refusal fixture in `tools/m2/interp_coverage.c` and a test entry `0xEF00000B`; an unmodelled service is still the runtime's named boundary, never CP15 traffic |
| G5 | `runtime_exception_return` restores a mode nothing enters | M2 record / M3 | Pair it with G1, or mark it unreachable with an assert so it cannot mask a missing entry |
| G6 | Real code uses forms the interpreter refuses | **M2** — half closed 2026-12-07 | Pre-indexed **immediate** writeback (`ldrb r5,[r3,#-1]!` at `0x0200099C`, 16 words) is implemented in `src/core/guest_interp.c` with tests for `STR r2,[r1,#4]!` and `LDRB r3,[r4,#-1]!`; the odd-shift register offset (`0x0200C204`, 9 words) stays the named `load-store-register-offset` refusal, because its bits 7-4 are shared with ARMv5TE media multiplies and disambiguating them is not evidence-backed |

G4 and G6 are M2's own defects, found by the censuses. G1-G3 are the M3
delivery layer; under ADR-015 they are out of M2's scope but now recorded so
M3 cannot be silently blocked by a missing primitive.
