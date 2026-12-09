# Host service table (observed only)

Rule for this file: a row is written only for a call that a host run actually
made and stopped on. No row is filled in by reasoning. An address whose contract
is unknown stays unknown and says so.

Source: `docs/workbench/M2_WALK.md`, runs of `build/m2_diff` this turn on
`build/tmp/extract-usa/arm9/arm9.bin` with bank `build/bank/reset-both`.

| # | Call site | Guest instruction that stops | Expected contract | Observed provider | Verdict |
|---|---|---|---|---|---|
| 1 | `0x020C9BFC` (`func_020c9bfc`) | `strb r0,[r1]` at `0x020C9C00`, `r1 = 0x04000247` | one-byte write to the hardware register area; the guest treats it as fire-and-forget, since the next instruction is `bx lr` | none on the host: the guest bus is 4 MiB of main RAM at `0x02000000`, so the address is outside it and the store faults | **unverified provider.** Both the generated bank and the reference interpreter stop on the same instruction with identical state, so the two sides agree where it stops. Which device register this is, and what the ARM7 side must do with it, is not established by this run. |
| 2 | `0x020C9C0C` (`func_020c9c0c`) | none: six instructions, then a branch to the LR the script supplied | a normal function return | not a service call | **verified as a plain return** on this path: `reason=stop-request`, `insns=6`, no fault, no dispatch. |

## Cells deliberately left empty

- The `r0` value `0x02000000` and the six-instruction path are one input; other
  arguments were not run, so no second row is claimed.
- `0x020C9BF8` is not a call at all (it is a `bx lr`); it has no row.
- No wait contract is listed. No host run has parked the PC: every stop above is
  a return, a fault or the sentinel. A wait row would be invented, so none is
  written.
