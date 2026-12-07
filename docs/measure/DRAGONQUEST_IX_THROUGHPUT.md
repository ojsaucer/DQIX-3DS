# DQIX guest throughput measurement (melonDS)

Status: **the instruction counter is verified and boot/title/attract windows are
measured; overworld, battle, menu and loading are still unreachable.** The
pinned melonDS 1.1 core now counts interpreter-dispatched instructions per CPU
(`insns9`/`insns7`), the frontend exposes them around `advance N`, and a
savestate round trip reproduces a window exactly. What is missing is a save or
savestate that reaches gameplay (OA-022), so every number below is a
consecutive time window after a fresh boot, **not a scene**, and nothing here is
a result for the port or for the 3DS.

Owner decision that governs this work: melonDS 1.1 is the differential oracle
(ADR-013). It is a separate GPL-3.0 process, never linked into the port and
never a build dependency, and it runs only with the owner's lawful ROM.

## What is on this host (verified 2026-12-07)

| Piece | Path | State |
|---|---|---|
| Pinned asset | `build/tmp/melonds/melonDS-1.1-windows-x86_64.zip` | 19,484,283 B (pin in `scripts/m2_oracle.sh`) |
| Pinned source, patched | `build/tmp/melonds-src` (tag `1.1`) | event counters plus `insns[2]` |
| Built core | `build/tmp/melonds-build/src/libcore.a` | 2,793,870 B, `d5a6115b…`, `CMAKE_BUILD_TYPE=Release` |
| Oracle frontend | `build/tmp/nds_oracle.exe` | 6,999,926 B, `a84c8663…`, line protocol on stdin/stdout |
| Owner ROM | under `roms/` (not named here on purpose) | 268,435,456 B, `a5bbe96f…` |
| BIOS | `roms/bios7.bin` (16,384 B) | `bios9.bin` exists but the frontend does not pass it |
| Save / savestate | — | **absent** from the tree before this run; the probe writes one under `build/tmp` |
| Probes | `tools/measure/throughput_probe.py`, `tools/measure/scene_probe.py` | instruction windows and event windows respectively |

## What the counter counts

`build/tmp/melonds-src/src/ARM.cpp` increments `OracleCounters::insns[Num]`
once per interpreter decode/dispatch iteration, after the ARM or THUMB handler
chain (including the ARM conditional-BLX fallback). So the number is
**instructions the interpreter dispatched**, per CPU:

- it includes ARM instructions whose condition failed (`AddCycles_C`) — they
  still occupy a fetch and a cycle, so this is not an ISA "retired" count;
- it excludes JIT execution and cycles in which no instruction was issued
  (a halted CPU).

That placement differs from the proposal this file carried before 2026-12-07,
which put the increment on the three executed paths only. The implemented
counter is the one above; the difference is stated here rather than hidden.

**JIT must stay off.** melonDS 1.1 defaults `NDSArgs::JIT` to `JITArgs()`
(enabled), and a JIT build never reaches the interpreter's execute point, so its
count would silently read zero. The frontend sets `args.JIT = std::nullopt` and
refuses to reply when `IsJITEnabled()`; the probe treats that refusal as a
failure. (An earlier version of this file claimed the frontend never set
`NDSArgs::JIT`, so the interpreters ran; that was wrong.)

The protocol commands the probe uses are `advance N` (exactly N frames, replies
with `insns9`/`insns7` deltas and `running`), `counts`, `savestate`,
`loadstate`, `fb a|b` and `quit`. `advance` is used instead of `run`, because
`run` targets a cumulative vblank counter that a savestate restores and so
cannot express a window after `loadstate`.

## Measured windows after one fresh boot

One process, fifteen consecutive windows of 200 frames, `advance 200` each.
Frame rate is the DS vblank rate (59.8261 Hz), so each window is 3.343
emulated seconds. `Δ insns9/frame` is the window's count divided by 200.

| frames | Δ insns9 | Δ insns9/frame | Δ insns7 | emulated s | mean guest MIPS9 |
|---|---:|---:|---:|---:|---:|
| 0–200 | 22,952,615 | 114,763 | 6,855,490 | 3.343 | 6.87 |
| 200–400 | 2,189,153 | 10,946 | 2,117,558 | 3.343 | 0.65 |
| 400–600 | 2,044,669 | 10,223 | 2,187,467 | 3.343 | 0.61 |
| 600–800 | 1,933,388 | 9,667 | 2,167,628 | 3.343 | 0.58 |
| 800–1000 | 23,335,271 | 116,676 | 2,138,893 | 3.343 | 6.98 |
| 1000–1200 | 35,409,764 | 177,049 | 2,243,781 | 3.343 | 10.59 |
| 1200–1400 | 31,451,710 | 157,259 | 2,250,205 | 3.343 | 9.41 |
| 1400–1600 | 34,082,051 | 170,410 | 2,253,432 | 3.343 | 10.19 |
| 1600–1800 | 34,560,710 | 172,804 | 4,151,039 | 3.343 | 10.34 |
| 1800–2000 | 41,488,673 | 207,443 | 6,905,935 | 3.343 | 12.41 |
| 2000–2200 | 47,169,932 | 235,850 | 6,969,650 | 3.343 | 14.11 |
| 2200–2400 | 44,733,446 | 223,667 | 6,919,473 | 3.343 | 13.38 |
| 2400–2600 | 47,222,359 | 236,112 | 6,978,627 | 3.343 | 14.13 |
| 2600–2800 | 56,510,260 | 282,551 | 6,853,660 | 3.343 | 16.90 |
| 2800–3000 | 51,285,361 | 256,427 | 6,693,830 | 3.343 | 15.34 |

Totals over the 3,000 frames (50.145 emulated seconds): **476,369,362 ARM9
instructions** and **67,686,668 ARM7 instructions** — a window mean of
158,790 insn9/frame (9.50 MIPS9) and 22,562 insn7/frame. The mean is not a
scene figure; it mixes the boot burst with everything after it.

### Where the boot burst ends (25-frame resolution, separate boot)

A second fresh boot sampled 40 consecutive 25-frame windows over frames 0–1,000.
Selected rows; the heavy start-up work is over by about frame 100, and the next
775 frames are an idle plateau:

| frames | Δ insns9 | Δ insns9/frame | Δ insns7 |
|---|---:|---:|---:|
| 0–25 | 11,410,300 | 456,412 | 4,949,621 |
| 25–50 | 7,975,955 | 319,038 | 333,285 |
| 50–75 | 2,346,207 | 93,848 | 258,969 |
| 75–100 | 248,434 | 9,937 | 246,473 |
| 100–125 | 244,393 | 9,776 | 243,721 |
| 200–225 | 243,941 | 9,758 | 278,496 |
| 850–875 | 249,557 | 9,982 | 251,557 |
| 875–900 | 5,255,028 | 210,201 | 250,700 |
| 900–925 | 5,647,201 | 225,888 | 238,339 |
| 975–1000 | 4,008,086 | 160,323 | 281,830 |

So there is no single drop at frame 200: the ARM9 goes from ~456k
instructions/frame in the first 25 frames to ~9.7k/frame by frame 100, stays
there through ~frame 875, and then sustained activity begins (875–900 jumps to
210k/frame). The two boots agree on the shape, not on exact counts: the
200-frame windows put the idle phase at 9.7k–10.9k insn9/frame, the 25-frame
windows at 9.7k–10.0k. They are separate runs, so their totals are not expected
to match.

**What the framebuffer hashes show, and no more.** The probe records a SHA-256
of each engine's RGB565 framebuffer at the end of every window. The upper-screen
hash differs between every consecutive 200-frame window from frame 100 onward;
the lower-screen hash is constant (`6f61fd…`) from frame ~900 through 3,000.
That proves the lower screen stopped changing while the upper screen kept
changing between window boundaries. It does **not** identify what is displayed:
no screenshot was taken and no scene is claimed. (Between consecutive 25-frame
windows the upper hash does repeat — for example frames 125–225 share one hash
— so this is a per-window observation, not a claim that every frame differs.)

## Determinism

At frame 1,000 of a fresh boot the probe writes a savestate (19,301,495 B, local
`build/tmp`), measures the next 100 frames in that process, then loads the same
savestate into a fresh process and measures the same 100 frames:

| path | Δ insns9 | Δ insns7 | running |
|---|---:|---:|---:|
| live continuation | 17,493,913 | 1,120,555 | 1 |
| restored savestate | 17,493,913 | 1,120,555 | 1 |

Identical, so a recorded savestate is a repeatable window boundary and the
counter is not affected by process state.

**Correction to this file's earlier record.** It said the 200 frames after boot
were `9,332`/`10,639` instructions. That cannot be right: frames 200–300 alone
measure 1,220,655 ARM9 instructions (the same value the earlier savestate check
recorded), and frames 300–500 measure 1,944,819. The 9,332 figure is withdrawn;
the `22,952,615`/`6,855,490` boot window it was paired with re-measured exactly.

## What these numbers establish

- The interpreter-dispatched instruction count for every window above, with
  provenance pinned below. Emulated time is exact (`frames / 59.8261`).
- The start-up burst decays to an idle plateau by ~frame 100 and activity
  resumes at ~frame 875; both the 200-frame and 25-frame sweeps show it.
- A savestate at frame 1,000 reproduces a 100-frame window exactly.
- The ARM9's window mean rises from 0.58–0.65 MIPS9 in the idle windows to
  16.9 MIPS9 in the busiest 200-frame window measured; the ARM7 rises from
  ~2.2M to ~6.9M instructions per 200 frames at frame ~1,800.

## What they do not establish

- **No scene coverage.** Boot, title, attract sequence and whatever follows are
  one continuous run the probe cannot see. Overworld exploration, battles,
  menus and loading transitions are still missing, and no window above is
  labelled with any of them.
- **No port result.** Nothing here was measured on a 3DS, in the port, or with
  its interpreter. Emulator wall time is deliberately absent from the table.
- **No acceptance or gate.** These are measurement inputs, not a performance
  claim, and they do not satisfy the 27.4 × guest-IPS target on their own.

## Why the missing scenes are still blocked

There is no save file and no savestate in the tree, and blind input from boot is
not a reliable way to reach a battle or a specific menu. The two workable routes
are unchanged, in order of preference:

1. **Owner-provided savestates** (`.mln`, melonDS 1.1) standing in the overworld,
   in a battle, in a menu and during a map load. The frontend already has
   `loadstate`, so each scene becomes a fixed, repeatable window.
2. **Owner save file** loaded at boot (EEPMEM), then the same four windows
   reached with a handful of scripted keys. Less repeatable (enemy RNG,
   encounter state), so window boundaries must be recorded.

Either way the window definition (frames, vblank9 at both ends, whether
save/load or input preceded it) belongs beside the numbers. That is OA-022.

## Reproduce

```bash
py -3 tools/measure/throughput_probe.py \
    --rom <owner rom>.nds --bios7 roms/bios7.bin \
    --window 200 --windows 15 \
    --state-frame 1000 --verify-frames 100 \
    --out build/tmp/throughput.json

# 25-frame resolution over the first 1,000 frames, separate boot
py -3 tools/measure/throughput_probe.py \
    --rom <owner rom>.nds --bios7 roms/bios7.bin \
    --window 25 --windows 40 --skip-determinism \
    --out build/tmp/throughput_25f.json
```

Each run writes JSON with the ROM/oracle/core hashes, the counter-source hashes,
every window, and the determinism pair. The event-only probe
(`tools/measure/scene_probe.py`) still works and is unchanged in what it
measures; it now points here for instruction counts.

## Provenance for the tables above

| Input | SHA-256 | Bytes |
|---|---|---:|
| USA ROM | `a5bbe96f69256d973c145d92e69bb8813b6f07edf28abfd9d69b9c2c75599b32` | 268,435,456 |
| `nds_oracle.exe` | `a84c8663dbe271a5d270b8bb5e387b8744b2ae04be39d315ff821b81dc185413` | 6,999,926 |
| `libcore.a` | `d5a6115b0d812b5f5ae43a8c84aa3d12e20e0ccd9aca568334062e3ec8f25d69` | 2,793,870 |
| `src/ARM.cpp` (counter site) | `c1402e90f57dcd1992a0ad138d29022464f05fd97ab73a42db6a81c202057883` | 34,649 |
| `src/oracle_counters.h` | `32a13c3dee51796ad7b5210552a2ecb2dc51ab3ce772ad6f65a384305a5e7340` | 1,544 |
| `src/NDS.cpp` | `76883e6c89002f9066e9e6383c5924559837b206dfcd20289ca09900bdda9796` | 129,707 |

Core build: Release. JIT: disabled and asserted by the frontend. Counter:
interpreter dispatch loop as described above. No emulator process is left
running after a probe run (checked with `tasklist`), and no ROM bytes are
printed or written to a tracked file.
