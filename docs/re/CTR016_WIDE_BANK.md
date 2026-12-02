# CTR-016 wide ARM9 bank

Date: 2026-12-02. Scope: widen the exact-size recompiler probe from two
hand-picked functions to a deterministic bank of real USA symbol boundaries.
This is a scale probe, not general whole-ARM9 acceptance.

## Seed selection

- Source: `references/dqix-decomp/config/usa/arm9/symbols.txt`, the read-only
  USA symbol map. ARM9 SHA-1 remains
  `cfd424453f10115736d2a167e41e5c440a57cd98`.
- Window: `0x0208C000`-`0x0208E800`, containing 47 ARM function symbols.
- Selected: **44 functions**, **6,112 bytes** of exact-size entry extents,
  range `0x0208C9CC`-`0x0208E824`.
- The known seeds are included exactly: `0x0208D994` size `0x54` and
  `0x0208D9E8` size `0x18`.
- The three known data-in-code extents are excluded and recorded in
  `arm9_wide_seeds.json` under `unsupported`: `func_0208ca00` (264 B),
  `func_0208cfcc` (884 B), and `func_0208e0c4` (508 B).
- Rejections across the map: 26 Thumb functions, 1,342 data symbols, 348 BSS
  symbols, one label, 6,132 functions outside the window, and 3 unsupported
  data-in-code extents. No selected address overlaps.
- The window is covered by the global `.text` range in `delinks.txt`, but no
  per-unit delink range covers these functions. The extents are exact symbol
  sizes, not independently confirmed code-only boundaries.

Reproduce the seed manifest and config:

```bash
/c/msys64/ucrt64/bin/python.exe tools/ctr016/collect_arm9_symbols.py --check
/c/msys64/ucrt64/bin/python.exe tools/ctr016/gen_wide_bank.py
```

Regeneration is deterministic; the config is written with LF endings on every
host. The generated bank keeps the name `arm9_block` because
`tools/ctr016/harness.cpp` resolves that dispatch table.

## Gate result

Command:

```bash
DQIX_ARM9_BIN=/tmp/ctr016/arm9.bin \
  bash tools/ctr016/check_exact_size_boundary.sh \
  --config tools/ctr016/arm9_wide.toml --expected-functions 44
```

Observed:

```text
[finder] functions=44 (arm=44 thumb=0) indirect=66 undefined=0
[finder] indirect outcomes (non-return): resolved=1 ... unknown=1 ...
[emit] bank 'arm9_block': 44 functions (1 body shard)

== host comparison ==
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
dispatch: table=1528 entries=1 ... bad=0 misses=0
normal: dispatch=PASS
injected: exit 1, misses=1, dispatch=FAIL

== 32-bit host comparison ==
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
dispatch: table=1528 entries=1 ... bad=0 misses=0

== ARMv6K compile ==
   text     data    bss     dec     hex filename
 949982     3184      0  953166   e8b4e arm9_block_armv6k.o
  24452        0      0   24452    5f84 arm9_block_dispatch_armv6k.o
Tag_CPU_arch: v6K
forbidden instruction scan: clean

CTR-016 exact-size boundary: PASS
```

The original two-function gate still passes with unchanged `.text` 21,784 B /
dispatch 436 B. The 44-function gate passes without the aborting SWI/coprocessor
stubs that the previous 47-function probe needed, so the three excluded extents
were the link-visible boundary problem.

## Excluded data-in-code extents

The finder disassembles the full exact-size extent, including post-return
literal-pool words. The three excluded functions are:

| Function | Data address | Word | Decoded as |
|---|---|---|---|
| `func_0208ca00` | `0x0208CAF0` | `0x3E99999A` | SWI/coprocessor |
| `func_0208ca00` | `0x0208CAF8` | `0x3FE66666` | SWI/coprocessor |
| `func_0208cfcc` | `0x0208D338` | `0x3E4CCCCD` | SWI |
| `func_0208e0c4` | `0x0208E2B0` | `0xFFFFE00F` | SWI |

They are not in the bank; their names, sizes and reasons are retained in the
seed manifest so the exclusion remains auditable. The harness has no
`runtime_swi` or coprocessor stubs for this bank.

## Remaining unsupported boundaries

A post-return tail audit of the 44 selected extents flagged 17 additional
candidates with words after the last terminal return. These decode as ordinary
ARM instructions rather than SWI/coprocessor hooks, so they do not break the
link and are **not** excluded yet. They are still data-in-code candidates, not
proven executable code:

```text
func_0208c9cc func_0208cb08 func_0208d340 func_0208d42c
func_0208d550 func_0208d594 func_0208d82c func_0208d860
func_0208daf4 func_0208dc00 func_0208dc84 func_0208df20
func_0208e0a8 func_0208e2c0 func_0208e35c func_0208e444
func_0208e520
```

The finder also reports one remaining unknown non-return indirect, down from
three. It is not a link failure, but it is another unresolved boundary. Only
the known start function has runtime comparison evidence; the other 43
functions are emitted, linked and ARMv6K-compiled but not executed. The gate's
`entries=1` result is the known-start result, not per-function coverage.

One symbol-map overlap exists outside this window: `func_020C0E9C` overlaps
`Mat2x2_ApplyScale` at `0x020C1128`. It is excluded by the window and must be
rejected if the bank is widened later.

## Verdict

The 44-function scale probe passes emission, host-state comparison at both
widths, dispatch-miss regression and ARMv6K compilation, with the three known
link-breaking data extents removed. It does **not** close general-bank
acceptance or whole-ARM9 claims: 17 static tail candidates, one unknown
indirect, missing per-unit delinks and the lack of per-function runtime
evidence remain. The next boundary step is to reject all post-return tails
generically rather than maintaining a small exclusion list.
