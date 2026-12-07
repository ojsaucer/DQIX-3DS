# DQIX guest throughput measurement (melonDS)

Status: **tool ready and verified-host; the number it was built for does not
exist yet.** The probe runs, records per-scene event counters and host wall
time, and leaves nothing running — but the pinned core counts **events, not
executed instructions**, so no guest instruction throughput has been measured.
Nothing in this document is a performance result for the port, and no emulator
timing here satisfies any gate (AGENTS.md, OBJECTIVES.md).

Owner decision that governs this work: melonDS 1.1 is the differential oracle
(ADR-013). It is a separate GPL-3.0 process, never linked into the port and
never a build dependency, and it runs only with the owner's lawful ROM.

## What is actually on this host (verified 2026-12-07)

| Piece | Path | State |
|---|---|---|
| Pinned asset | `build/tmp/melonds/melonDS-1.1-windows-x86_64.zip` | 19,484,283 B (pin in `scripts/m2_oracle.sh`) |
| Pinned source, patched | `build/tmp/melonds-src` (tag `1.1`) | event counters in `src/oracle_counters.h` and `src/{NDS,GPU,SPI,SPU}.cpp` |
| Built core | `build/tmp/melonds-build/src/libcore.a` | 2,793,704 B, `CMAKE_BUILD_TYPE=Release`, `ENABLE_JIT=ON` |
| Oracle frontend | `build/tmp/nds_oracle.exe` | 6,997,702 B, line protocol on stdin/stdout |
| Owner ROM | `roms/…` (not named here on purpose) | 268,435,456 B, USA revision already used by the oracle |
| BIOS | `roms/bios7.bin` (16,384 B); `roms/bios9.bin` (4,096 B) | present |
| Save / savestate | — | **absent**: no `.sav` or `.mln` anywhere in the tree |
| Probe | `tools/measure/scene_probe.py` | new, runs today (see below) |

**Correction (2026-12-07):** this file said the frontend never sets
`NDSArgs::JIT`, so the interpreters ran. That was wrong: melonDS 1.1 defaults
`NDSArgs::JIT` to `JITArgs()` (enabled), so the JIT was compiled in *and* turned
on unless a caller cleared it. The frontend now sets `args.JIT = std::nullopt`
and refuses to report counts when `IsJITEnabled()`, and the counter patch counts
at the interpreter execute points only (`ARM.cpp`, both `ARMv5::Execute` and
`ARMv4::Execute`, before the THUMB/ARM dispatch), so a JIT build cannot silently
undercount. The earlier event-counter runs stay valid as event counts; no
instruction-style conclusion was ever drawn from them.

What the patched frontend reports today (verified twice, identical across
processes, owner's USA ROM, boot → 200 frames): `insns9=22952615
insns7=6855490`; the next 200 frames: `insns9=9332 insns7=10639`; a savestate
written at frame 200 and reloaded into a fresh process gives the same 100-frame
window on both paths (`insns9=1220655 insns7=1033161`). Those are boot/title
numbers, not scene coverage, and nothing here is a hardware result.

## What the probe does today

`tools/measure/scene_probe.py` drives the existing line protocol over stdin:
for each named window it advances `vblank9` by N frames, samples the nine event
counters before and after, and records the host wall time it took. It writes
JSON (untracked `build/` path) with the SHA-256 and size of the ROM and of the
frontend, never the ROM bytes or a path that names the owner's file.

    py -3 tools/measure/scene_probe.py \
        --rom <owner rom>.nds --bios7 roms/bios7.bin \
        --segment boot=300 --segment title=300 \
        --out build/tmp/scene_probe.json

**Verified run (2026-12-07, USA ROM, 3 × 200 frames, one boot):**

| window | frames | wall s | vblank9 Δ | ipcsync_w Δ | fifo9to7 Δ | fifo7to9 Δ | spi_w Δ | irq9 Δ | irq7 Δ |
|---|---|---|---|---|---|---|---|---|---|
| boot | 200 | 0.79 | 200 | 7819 | 86 | 183 | 1415 | 2246 | 1742 |
| early | 200 | 0.56 | 200 | 0 | 34 | 156 | 615 | 1475 | 1887 |
| later | 200 | 0.61 | 200 | 0 | 32 | 196 | 820 | 1496 | 1931 |

`ipcsync_w` reaching 7819 and then staying flat is the same value
`docs/architecture/M2_ORACLE.md` records for a boot, so the probe reproduces the
oracle's own counters; the run left no `nds_oracle` process behind.

What those numbers are **not**: the 250–360 frames per wall second is melonDS's
speed on this PC. It says nothing about the port, the 3DS, or the 27.4 × guest
IPS gate. A scene label is typed by the operator — the oracle cannot see what is
on screen — so `boot/early/later` above are time windows, not verified scenes.

One trap the probe hit and now avoids: `quit` breaks the frontend's command loop
**without a reply**, so closing the pipe through the request/reply helper hangs
until timeout. `Oracle.close()` writes `quit` directly.

## The missing piece: executed instruction counts

The patch is small and additive; it was **not** applied by this task (the
pinned melonDS checkout is local, unshipped state under `build/tmp`, and the
change belongs with whoever owns the oracle frontend next).

1. `build/tmp/melonds-src/src/oracle_counters.h` — alongside the event
   counters:

       extern std::atomic<unsigned long long> insn9;

2. `build/tmp/melonds-src/src/NDS.cpp` (or wherever the other counter
   definitions live) — one definition, matching the header.
3. `build/tmp/melonds-src/src/ARM.cpp`, `ARMv5::Execute` (this template is the
   ARM9; `ARMv4::Execute` is the ARM7 and stays uncounted unless a second
   counter is wanted). Count at the three sites where an instruction is
   actually *executed* in the interpreter branch, so the count is retired
   instructions and a failed ARM condition code is not counted:

   - THUMB (line ~674): after `ARMInterpreter::THUMBInstrTable[icode](this);`
   - ARM (line ~691): after `ARMInterpreter::ARMInstrTable[icode](this);`
   - ARM conditional-BLX fallback (line ~695): after
     `ARMInterpreter::A_BLX_IMM(this);`
   - **not** the `AddCycles_C();` path (line ~698): the condition failed, no
     instruction retired.

   A single `++OracleCounters::insn9;` at those three sites is enough. It costs
   one atomic increment per instruction — acceptable for a counting run, never
   used for timing.
4. `tools/m2/nds_oracle.cpp` command loop — add one command beside `counts`:

       insns                      -> insn9=<n>

   and print `ReadCounter(OracleCounters::insn9)` with `\n` (the loop flushes
   stdout after every command).
5. Rebuild and relink: `scripts/m2_oracle.sh build` (it always rebuilds the
   core first, which is what caught the stale-core trap recorded in
   `M2_ORACLE.md`).

**Counting invariants to check after the patch**, because each of these would
make a number look plausible and be wrong:

- Monotonic across a run, and 0 before the first `run`.
- `insns` advances when `vblank9` does not (a busy wait is not a frame).
- A reset returns it to a known state (`reset` re-boots; decide explicitly
  whether the counter is cleared there, and record which).
- If `NDSArgs::JIT` is ever set, the count silently stops including JIT-executed
  instructions. Assert `!nds->IsJITEnabled()` in the frontend, or the number
  becomes an undercount that still looks like a measurement.
- ARM7 is excluded by construction (ARMv4 template); say so in any table.

## The other missing piece: reaching the scenes

The directive asks for overworld exploration, battles, menus and loading. Boot,
title and anything before a save is created can be reached by running frames;
the rest cannot, because:

- there is **no save file and no savestate** in the tree, and
- the oracle has **no command to load one** (`nds_oracle.cpp` supports reset,
  run, counts, mem, fb, touch, keys, quit), and
- melonDS 1.1 has no movie/Lua playback (CTR-020), so the only input is
  `keys MASK` / `touch X Y 1` — blind scripting from boot to a battle is not a
  reliable measurement method.

Two workable routes, in order of preference:

1. **Owner-provided savestates** (`.mln`, melonDS 1.1) taken standing in the
   overworld, in a battle, in a menu and during a map load, plus a `loadstate`
   frontend command using melonDS's savestate API. Then each scene is a fixed,
   repeatable window and the counter is comparable across runs.
2. **Owner save file** loaded at boot (EEPMEM), then the same four windows
   reached with a handful of scripted keys. Less repeatable than a savestate
   (enemy RNG and encounter state vary), so record the window boundaries.

Either way the window definition has to be recorded with the numbers: frames
counted, `vblank9` start/end, whether save/load or input preceded it, and the
counter's state at both ends.

## What to record when the counter exists

Per scene, one row: `scene`, `frames`, `insn9 start`, `insn9 end`, `Δ insn9`,
`Δ insn9 / frame`, and the emulated-time rate. Then, and only then, the derived
figure the port actually needs — guest instructions per emulated second, which
compared with the port's measured ARM11 rate gives the multiplier the runtime
must deliver. Emulated-time rate is exact (frames × 59.826 Hz); wall-clock rate
stays out of the derivation entirely, because it measures this PC.

Report provenance with every row: ROM SHA-256, oracle executable SHA-256, core
build type, whether JIT was enabled, and the counter patch revision.

## Limits of this document

- No instruction count, no per-scene figure, no throughput number: none exists
  yet, and none is estimated here.
- The three windows above are consecutive 200-frame windows after boot with
  operator-typed labels; they are not overworld, battle, menu or loading.
- Emulator wall time is recorded only to show the probe works and to size a
  future run; it is never port performance.
