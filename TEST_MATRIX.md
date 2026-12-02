# Test matrix

Five tiers. A test's tier is part of its result: host success never implies
hardware success.

| Tier | Meaning | Current status |
|---|---|---|
| 1. Host | native build, deterministic fixtures | **passing** (192,336 assertions) |
| 2. ARM compile/link | ARMv6K objects, ABI tags, instruction audit, linked ELF | **passing** (12 core + 5 platform objects + linked `.3dsx`) |
| 3. Emulator | Azahar smoke/behaviour (no timing claims) | not run (no ROM, no emulator) |
| 4. Hardware | real Old/New 3DS | **partial**: two New 3DS XL runs. Display path and audio confirmed; pacing fixed (16.68 ms mean), gate budget corrected, rerun pending |
| 5. Differential | guest state/save/render vs oracle | not started |

## Suites

### Core (tier 1) — `tests/`

| Area | What is checked |
|---|---|
| Arena | alignment, overflow, exhaustion without state change, mark/rewind, high water |
| Frame clock | rate rounding, sub-step remainders, alpha, stall cap and dropped-step accounting |
| JSON | exact document bytes, escaping, nesting, truncation flag, NUL termination |
| Hashes | CRC-32 `123456789` = `0xCBF43926`; SHA-1 empty/`abc`; streaming vs one-shot |
| ROM header | three regions, field decoding, six rejection paths |
| Asset pack | structural validation, bounds, alignment, CRC mismatch, lookup, Python-written fixture |
| Input | touch scaling/clamping, key mapping, analog, 8-way synthesis, hysteresis |
| Timing | percentiles, misses, on-time ratio, empty histogram |
| Diag | ring wrap, oldest/newest order, counters |
| Report | exact keys, p50, truncation failure, summary text |
| Framebuffer | derived rotation is a bijection over 400x240 and 320x240 |
| Python tools | ROM identity JSON, rejection, expected SHA-1, package round-trip, corruption detection |

### ARM compile (tier 2) — `scripts/check_arm.sh`

- Every core module compiles `-march=armv6k -mfloat-abi=hard -mfpu=vfp`
  freestanding with `-Werror`.
- ELF attributes: `Tag_CPU_arch v6K`, `Tag_FP_arch VFPv2`,
  `Tag_ABI_VFP_args VFP registers`.
- Disassembly scan rejects NEON, Thumb-2-only, and ARMv7-only divide mnemonics.
- Platform sources compile against libctru headers with `-D__3DS__`.
- The **linked ELF** is scanned after linking: zero `movw`, `movt`, `sdiv`,
  `udiv`, `dmb`, `dsb`, `isb`, `clrex`, `ubfx`, `sbfx`, `bfi`, `bfc`, `rbit`,
  and zero Thumb-2 `it` blocks.
- Known caveat: the merged ELF attribute reports `v7`/`Thumb-2` because
  devkitARM 16.1's libgcc multilib ships v7-tagged members. Our objects,
  `crt0.o` and libctru members are `v6K`; the instruction scan is the gate
  (CTR-030).

**Not covered:** runtime behavior of crt0/libctru, and anything that needs a
console or emulator. Linking itself is now covered (CTR-012).

### On-device (tier 4) — M1 packet

| Check | Expected |
|---|---|
| Boot | title, model, memory, clock, storage, audio lines visible on top |
| Bottom screen | upright 4:3 pattern, frame progress bar advancing, no tearing — **owner reports pattern and advancing bar visible on New 3DS XL (2026-12-02)**; uprightness and tearing not confirmed |
| Touch | crosshair follows the stylus and stays inside the DS coordinate range |
| START | aborts the benchmark and still writes a report |
| Exit | returns to the Homebrew Launcher without a crash (20 s auto-exit) |
| Report | JSON on SD matches the on-screen summary; `.prev.json` preserved — **received** (`b78f805`, 833 B, schema 1, no personal data) |
| Audio | "ok" when `dspfirm.cdc` exists, "unavailable" otherwise, never a crash |

## Missing test infrastructure

- No emulator build or lawful ROM in this environment (tier 3).
- No console (tier 4).
- No oracle harness yet (tier 5); protocol sketched in benchmarks/PROTOCOL.md.
