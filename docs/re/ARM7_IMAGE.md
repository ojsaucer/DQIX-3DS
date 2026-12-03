# ARM7 image identity

Status: **verified-host** (byte comparison of three owner dumps).

## What it is

The three retail dumps the owner supplied carry an **identical** ARM7 image:

| Region | ROM SHA-1 | ARM7 offset | ARM7 entry | ARM7 size | ARM7 SHA-1 |
|---|---|---|---|---|---|
| USA `YDQE` | `c7c3014c…` | `0x001E2400` | `0x02380000` | `0x00028FC4` | `a662d5c6a78e990244299926cf6862ce910a475d` |
| EUR `YDQP` | `ff761d34…` | `0x001E2400` | `0x02380000` | `0x00028FC4` | `a662d5c6a78e990244299926cf6862ce910a475d` |
| JPN `YDQJ` | `4b219246…` | `0x001D9E00` | `0x02380000` | `0x00028FC4` | `a662d5c6a78e990244299926cf6862ce910a475d` |

Zero differing bytes between USA/EUR/JPN. ARM9 compressed size differs
(`0x0009BD08` USA/EUR, `0x0009BCF8` JPN), so the images are not simply the
same build; the ARM7 module is a **shared SDK component**, not game code.

## Consequence for the port

- `HLE_CONTRACTS.md` keeps the original ARM7 runtime as the oracle for sound
  (SDAT sequencing), touch (ADC sampling), IPC (FIFO command pairs), timers,
  power and Wi-Fi. That oracle is the standard SDK runtime, so contracts can
  target the documented SDK service set instead of unknown game-specific
  commands.
- **Nothing in ARM7 needs recompilation**: it carries no DQIX logic. The
  recompiler banks stay ARM9 + ITCM only.
- ARM7 layout remains ROM-region dependent (offset changes on JPN), so the
  identifier and the layout parser must not assume one offset.

## How this was established

Header parse plus SHA-1 over the ARM7 region of the three dumps, compared in
memory. No ROM content left the owner's machine and nothing was committed;
only the values above are tracked.
