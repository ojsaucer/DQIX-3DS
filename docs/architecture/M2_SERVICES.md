# Host service table (observed only)

Rule for this file: a row is written only for a call that a host run actually
made and stopped on. No row is filled in by reasoning. An address whose contract
is unknown stays unknown and says so.

Source: `docs/workbench/M2_WALK.md`, runs of `build/m2_diff` this turn on
`build/tmp/extract-usa/arm9/arm9.bin` with bank `build/bank/reset-both`.

| # | Call site | Guest instruction that stops | Expected contract | Observed provider | Verdict |
|---|---|---|---|---|---|
| 1 | `0x020C9BFC` (`func_020c9bfc`) | `strb r0,[r1]` at `0x020C9C00`, `r1 = 0x04000247` | one-byte write to `VRAMCNT_H`, value `0x03`. The DS map puts the VRAM control registers at `0x04000240..0x04000248` (`VRAMCNT_A`..`VRAMCNT_I`), so `0x04000247` is bank H; `0x03` selects master `3` for that bank. The helper ends in `bx lr` and the caller ignores the result, so it is fire-and-forget. | the ARM9's own video register, not an ARM7 service: the host I/O shadow now accepts it and the run continues (`io: write8 addr=0x04000247 value=0x03 pc=0x020C9C00`). A high-level replacement keeps the byte and answers reads with it. | **verified host** for the address, the value and the write path; the console effect is not verified. Source: DS VRAM control map (`0x04000240 + bank`), the caller `0x020CAD04` (`mov r0,#3` then `bl 0x020C9BFC`), and the walk this turn. The value is decided by the ROM's video-init code, so a different ROM or a different init path can write another value; nothing here hard-codes `3`. |
| 2 | `0x020C9C0C` (`func_020c9c0c`) | none: six instructions, then a branch to the LR the script supplied | a normal function return | not a service call | **verified as a plain return** on this path: `reason=stop-request`, `insns=6`, no fault, no dispatch. |

| 3 | `0x020C9F4C..0x020C9F98` (DMA setup reached from `0x020CAD04`) | `write16 0x040000BA`, `write32 0x040000B0`, `0x040000B4`, `0x040000B8 = 0x81400001` | DMA0: source, destination and a 32-bit control write (`CNT_L = 0x0001`, `CNT_H = 0x8140`, enable set). | the ARM9's DMA controller; host shadow accepts and logs it. | **verified host** as observed accesses; the transfer itself is not performed, so anything that waits for DMA completion has not been tested. |
| 4 | `0x020CAD04` chain end | no instruction: the guest dispatches to `0x00000000` after 49 instructions | the chain expects a call target at `0` | no provider: address zero is outside the generated bank, so the run stops with `reason=left-generated-bank`, `dispatches=1`, `lr=0x020C9FA0` | **unverified.** This is the new frontier: the branch to zero, not `0x020C9BF8`. |

## Cells deliberately left empty

- The `r0` value `0x02000000` and the six-instruction path are one input; other
  arguments were not run, so no second row is claimed.
- `0x020C9BF8` is not a call at all (it is a `bx lr`); it has no row.
- No wait contract is listed. No host run has parked the PC: every stop above is
  a return, a fault, the sentinel or a dispatch out of the bank. A wait row would
  be invented, so none is written.
