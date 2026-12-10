# The emit loop, the SWI wall, and the dispatch table (CTR-381)

Status: host work. **Compiled**, **CPU differential verified** up to the first
SWI, **not hardware**. No graphics change; lane C stays parked.

## 1. The gap became an emit request

The canonical walk used to end at `0x020001C2` with `bridge=dispatch miss`. Two
changes make that a request for the next emit pass instead of a verdict:

- `run_bridge` now keeps dispatching whenever the bank returns with control
  still moving: only a stop request, a runtime fault, the sentinel PC
  (`0x01FF96D4`) or a real return-to-caller (PC == the caller's LR) ends the
  run. Any other return re-enters at the PC the block left.
- A dispatch miss prints the request the seed list needs:

```
emit: missing-target 0x020001C2 mode=thumb insns=599583
```

`tools/ctr016/absorb_missing_targets.py` reads those lines, adds each target to
`tools/ctr016/arm9_reset_seeds.json` and **splits the seed that contains it**,
because the bank needs an entry at the address the guest jumped to, not only at
the range start. Here `thunk_020001c0` (`0x4770` `bx lr`, size 4) became size 2
and `walk_020001c2` (`0xDF0B`, `swi 0x0B`) became its own 2-byte Thumb seed.

## 2. Two defects the loop exposed, both fixed

- **The redispatch dropped the guest's mode.** `dq_runtime_enter` dispatches
  with exchange semantics and reads the mode from bit 0 of its argument, so
  passing an even PC cleared the guest's T bit and turned a Thumb run into ARM
  code. It now passes `pc | (T ? 1 : 0)`.
- **The plan format refused a Thumb entry.** `entry` had to be 4-byte aligned,
  so a Thumb target could not be the start of a run. `_entry` now accepts an
  odd address as a Thumb entry (bit 0) and rejects only the impossible 2 mod 4.

## 3. Result on the canonical boot

Bank `build/bank/ctr381` (reset profile, emitted from seeds, 203 entries,
coverage 6.909% of the ARM9 image). The walk now runs the full limit:

```
insns=3000000/3000000  gen stop 0x020CAE8C  entry_3fdc=0x00000000
```

There is **no bank gap** in 3,000,000 instructions. The stop at `0x020001C2` is
gone. The thickness that remains is the reference engine (section 4).

## 4. The SWI wall: the reference engine does not model a BIOS call

At the same instruction count the two engines agree except for the SWI:

| step | result |
| --- | --- |
| limit 599,583 | `r0=PASS cpsr=PASS memory=PASS`, `r15` gen `0x020001C2` ref `0x020001C4` |
| limit 3,000,000 | reference leaves the 4 MiB window at 599,592, PC `0xFDF352DC` |

The reference has executed the `swi 0x0B` and moved on; the generated bank has
not yet entered its block. Then the reference takes the BIOS path into an
unmapped address, because `run_reference` in `tools/m2/diff.cpp` does not call
`dq_bios_swi` — the service that exists in `src/core/guest_bios.c` (CpuSet
`0x0B`, LZ77 `0x11`/`0x12`, WaitByLoop `0x03`) and that the generated runtime
does call. Until the reference uses the same service, no differential can cross
the first SWI on this path, and the entry at `0x020001C2` cannot be verified
*through* it.

The isolated entry fixture (`tools/m2/scripts/gap-c2.dqs`, `entry 0x020001C3`)
also starts the reference in ARM mode: `run_reference` sets `cpu.thumb = false`
instead of taking the mode from the entry's bit 0. Both defects are in the
reference, not in the bank.

## 5. The dispatch table

The DTCM is `0x027E0000 + 16 KiB` (`walk[0] tcm ... dtcm=on base=0x027E0000`), so
"the table at `0x027E0000`" is **DTCM+0**, the first 32 words, one entry per IF
bit. The handler word is DTCM+`0xFDC`.

The install routine at `0x020C8A60` shows both forms:

```
20c8a64: str r1, [r0]        ; r1 = 0, clears the first table word
20c8a7c: ldr r1, [pc]  -> 0x027FFD9C
20c8a84: str r2, [r1]        ; the same handler at 0x027FFD9C
20c8a88: str r2, [r0,#0xFDC]; DTCM 0x027E3000 + 0xFDC = 0x027E3FDC
```

`r2` is `0x020C8AAC` from the literal at `0x020C8AA4`, and the base is the
literal `0x027E3000` at `0x020C8AA8`. So `0x027E3FFC` is **not** written by
this routine; `0x027FFD9C` is.

Delivery code reads the table: `--irq-real` selects the lowest pending bit,
takes `table[index]` from DTCM+0, prints the first eight entries and the
selecting bit. No delivery has run yet, because the install is still ahead of
the frontier (`entry_3fdc=0`).

## 6. What the run needs next

1. Reference engine: call `dq_bios_swi` for `swi 0x0B` (CpuSet) instead of
   following the BIOS path, and start from the entry's own Thumb bit.
2. Then the walk continues past `0x020001C2`, and the next stop names the next
   init subsystem — most likely the first `CpuSet` caller's stage.

Raw reports: `build/tmp/walk381e.txt`, `build/tmp/walk381f.txt`,
`build/tmp/gapc2.txt`, `build/tmp/emit381b.log`.

## 7. CTR-382: one BIOS service for both engines

The asymmetry was the bank side, not only the reference: `tools/m2/swi_stub.c`
did nothing and counted the call, so on the bank side a SWI was a no-op. Both
sides now run `dq_bios_swi` from `src/core/guest_bios.c`: the stub calls it
through the runtime's bus (`dq_runtime_active()->bus`), and `run_reference`
calls it through `RefBus`. `run_reference` also takes its mode from the entry's
bit 0 instead of assuming ARM. An unmodelled number is a named FAIL
(`reference swi 0xNN has no service`) and the bank records the boundary with
`dq_runtime_note_unimplemented`, so neither engine wanders.

Result on the canonical walk:

```
ref: swi 0x0B handled x1
step[0]/0x02000800: regs=PASS cpsr=PASS memory=PASS completion=PASS
                    insns=599583/599583  result=PASS
```

The SWI at `0x020001C0` is crossed on both engines and the two agree on
registers, CPSR and the memory hash at the crossing. No divergence in state.

The run then stops at instruction 599,583 on a call the bank resolves to
nothing:

```
jump: kind=call pc=0x01FF9718 lr=0x020E6874 target=0x01FF9718 key=0x00000000 fn=0
```

`build/bank/ctr381/arm9_itcm_dispatch.c:1397` holds that entry
(`{0x01FF9718u, 0u, arm9_itcm_func_01ff9718, 0}`), so this is **not** a missing
seed and **not** a missing service: it is the call resolver failing to find a
registered ITCM bank for a call made while the ARM9 bank is active. That is the
next defect to fix, and it sits before the handler install
(`entry_3fdc=0x00000000`), so delivery is still not proven.

One correction from CTR-381: the bytes at `0x020001C0` are Thumb `swi 0x0B` and
the bytes at `0x020001C2` are Thumb `bx lr` (the emitted block says so: `T swi
#0xb` at C0, `T bx r14` at C2). The seed at C2 stays Thumb with that reason
recorded; the walk reaches it with CPSR.T clear, which an ARM PC at 2 mod 4
cannot be, and the emitter rightly refuses an ARM seed there.

