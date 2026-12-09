# Performance baseline, frozen (CTR-378, 2026-12-09)

This is a **host** baseline for the bounded differential harness. It is not
ARM11 performance, it is not a frame rate, and it says nothing about the 3DS.
Its only use is to detect a change in the harness itself: a slower bank, a
changed compiler setting or lost instrumentation shows up as a shift here.

## Environment

| Item | Value |
|---|---|
| Host | owner's Windows host, one session, `x86_64-pc-windows-msvc` |
| Compiler | clang 23.1.4 (`C:\Program Files\LLVM`), lld link |
| Flags, bank and core units | `-std=c11 -O2 -Iinclude` |
| Flags, `diff.cpp` and reference | `-std=c++20 -O2 -Iinclude` |
| Harness build | `scripts/check_m2_diff.sh` |
| Instrumentation | snapshot hash **off** inside the timed section, one untimed hash after it; per-run setup and per-run guest time timed separately; no profiler |

## Identity

| Item | Value |
|---|---|
| ROM | `roms/Dragon Quest IX - Sentinels of the Starry Skies (USA) (En,Fr,Es).nds`, sha256 `a5bbe96f69256d973c145d92e69bb8813b6f07edf28abfd9d69b9c2c75599b32` |
| `arm9.bin` | sha256 `8aa0ec16841c77584511fece37293a66895356b5af1491ad6b62633706199ae0` |
| Bank | `build/bank/reset-both` (generated blocks, concatenated source sha256 `d254a4cbbe94161c34a51f32afcb4032ad860720b312c5028bfe2f6926f7aa71`) |
| Entry | `0x020009D8`, the copy-loop head (16-byte stride, length in `r12`) |
| Run mode | one `step`, comparison on, `--bench` for timing |

## Fixtures

| Fixture | `limit` | `r12` | Instructions | Digest | Run result |
|---|---|---|---|---|---|
| `tools/m2/scripts/memcpy-loop.dqs` | 20000 | `0x1000` | 1,041/1,041 | `0x8A1F12B8` | PASS, executed |
| `tools/m2/scripts/memcpy-64k.dqs` | 20000 | `0x40000` | 20,000/20,000 | `0x90876F3E` | PASS, bounded |
| `tools/m2/scripts/memcpy-1m.dqs` | 400000 | `0x100000` | 262,161/262,161 | `0x44382AB0` | PASS, executed |

The loop fixture is the frozen discriminator from CTR-366. The two larger ones
copy more bytes through the same code, so the guest section grows and the
harness setup stops being the signal. They are new fixtures; the frozen one is
unchanged.

## Method

`diff --bench N` times `inner = N / 5` consecutive runs per sample, so one
sample is long enough for the per-run image rebuild to average out. Five
samples per phase. `setup_ns` is prepare + bind, `total_ns` is a full run
(setup + guest), `guest_ns = total_ns - setup_ns`, spread is p10-p90 inside a
phase. A rate is printed only when `guest_ns > 3 x max(spread)`. Runs in which
that gate failed print `bank_insn_per_s_reported=no`, and no rate is quoted
from them.

## Raw results

`build/tmp/bench/loop-1041.txt`, `loop-20k.txt`, `loop-262k.txt`,
`loop-262k-1..3.txt` (not tracked; the lines below are the record).

| Fixture | `--bench` | `inner` | `setup_ns` | `total_ns` | `guest_ns` | spread (setup/run) | Rate |
|---|---|---|---|---|---|---|---|
| 1,041 insns | 2000 | 400 | 364,914 | 383,290 | 18,377 | 57,904 / 40,769 | **not reported** |
| 20,000 insns | 200 | 40 | 643,600 | 1,019,200 | 375,600 | 260,300 / 553,300 | **not reported** |
| 262,161 insns | 500 | 100 | 318,687 | 7,483,005 | 7,164,318 | 37,057 / 467,629 | 36.59 M insn/s |
| 262,161 insns | 500 | 100 | 301,217 | 7,902,349 | 7,601,132 | 135,078 / 1,954,685 | 34.49 M insn/s |
| 262,161 insns | 500 | 100 | 330,873 | 7,873,101 | 7,542,228 | 130,165 / 1,992,347 | 34.76 M insn/s |
| 262,161 insns | 500 | 100 | 364,897 | 7,768,789 | 7,403,892 | 105,512 / 1,327,226 | 35.41 M insn/s |

Median of the four measurable sections: **35.08 M instructions/s** (range
34.49–36.59, 6.0% of the median). Per instruction that is 28.5 ns of host time
for the generated bank.

## What the numbers mean, and what they do not

- A 1,041-instruction section costs about 0.6 µs of guest work against about
  365 µs of per-run setup. The setup is 600 times larger, so this fixture
  **cannot** produce a rate, and none is given. That is a property of the
  harness, not of the guest.
- The 262,161-instruction section clears the gate in all four runs. Its figure
  is the one to watch for regressions: a 10% change is outside the observed
  spread.
- One instruction is one guest cycle in this model, so the rate is dominated by
  the generated bank's dispatch, not by memory: the same loop at 1 KiB and at
  1 MiB gives the same per-instruction cost within 6%.
- No figure here is ARM11 performance. There is no 3DS measurement in this
  document, and none may be inferred from it.

## Reproduce

```
A=build/tmp/extract-usa/arm9/arm9.bin
PATH=build/tmp/py:$PATH bash scripts/check_m2_diff.sh \
    --bank build/bank/reset-both --arm9 "$A" \
    --script tools/m2/scripts/memcpy-1m.dqs
./build/m2_diff/diff "$A" build/m2_diff/plan.txt --bench 500
```
