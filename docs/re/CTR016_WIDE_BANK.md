# CTR-016 wide ARM9 bank

Date: 2026-12-02. Scope: widen the exact-size recompiler probe from two
hand-picked functions to a deterministic bank of real USA symbol boundaries.
This is a scale probe, not general whole-ARM9 acceptance.

## Seed selection

- Source: `references/dqix-decomp/config/usa/arm9/symbols.txt`, the read-only
  USA symbol map. ARM9 SHA-1 remains
  `cfd424453f10115736d2a167e41e5c440a57cd98`.
- Window: `0x0208C000`-`0x0208E800`, containing 47 ARM function symbols.
- Selected: **27 functions**, **1,232 bytes** of exact-size entry extents,
  range `0x0208CF98`-`0x0208E824`.
- The known seeds are included exactly: `0x0208D994` size `0x54` and
  `0x0208D9E8` size `0x18`.
- Rejections across the map: 26 Thumb functions, 1,342 data symbols, 348 BSS
  symbols, one label, 6,132 functions outside the window, and **20 confirmed
  data-in-code extents**. No selected address overlaps.
- The window is covered by the global `.text` range in `delinks.txt`, but no
  per-unit delink range covers these functions. The selected extents are exact
  symbol sizes whose post-return tails were audited, not per-unit delinked
  code-only boundaries.

All 20 exclusions are explicit and recorded in `arm9_wide_seeds.json` under
`unsupported`. Each was checked against the USA ARM9: the final unconditional
return is followed by words that are PC-relative literal-load targets, and no
branch targets the tail.

```text
func_0208c9cc func_0208ca00 func_0208cb08 func_0208cfcc
func_0208d340 func_0208d42c func_0208d550 func_0208d594
func_0208d82c func_0208d860 func_0208daf4 func_0208dc00
func_0208dc84 func_0208df20 func_0208e0a8 func_0208e0c4
func_0208e2c0 func_0208e35c func_0208e444 func_0208e520
```

The three previously identified link-breaking extents (`func_0208ca00`,
`func_0208cfcc`, `func_0208e0c4`) are in that set. The gate passes without
aborting SWI/coprocessor stubs.

Reproduce the seed manifest and config:

```bash
/c/msys64/ucrt64/bin/python.exe tools/ctr016/collect_arm9_symbols.py --check
/c/msys64/ucrt64/bin/python.exe tools/ctr016/gen_wide_bank.py
```

Regeneration is deterministic; the config is written with LF endings on every
host. The generated bank keeps the name `arm9_block` because
`tools/ctr016/harness.cpp` resolves that dispatch table. `TARGET_MIN` is 24 so
a symbol-map refresh fails visibly only when several candidates vanish.

## Gate result

Command:

```bash
DQIX_ARM9_BIN=/tmp/ctr016/arm9.bin \
  bash tools/ctr016/check_exact_size_boundary.sh \
  --config tools/ctr016/arm9_wide.toml --expected-functions 27
```

Observed:

```text
[finder] functions=27 (arm=27 thumb=0) indirect=42 undefined=0
[finder] indirect outcomes (non-return): resolved=1 ... unknown=1 ...
[emit] bank 'arm9_block': 27 functions (1 body shard)

== host comparison ==
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
dispatch: table=308 entries=1 ... bad=0 misses=0
normal: dispatch=PASS
injected: exit 1, misses=1, dispatch=FAIL

== 32-bit host comparison ==
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
dispatch: table=308 entries=1 ... bad=0 misses=0

== ARMv6K compile ==
   text     data    bss     dec     hex filename
 223674      192      0  223866   36a7a arm9_block_armv6k.o
   4932        0      0    4932    1344 arm9_block_dispatch_armv6k.o
Tag_CPU_arch: v6K
forbidden instruction scan: clean

CTR-016 exact-size boundary: PASS
```

The original two-function gate still passes with unchanged `.text` 21,784 B /
dispatch 436 B. The 27-function gate passes without defensive SWI/coprocessor
stubs, and a rerun of the post-return tail audit reports `selected=27
candidates=0`.

## Remaining unsupported boundaries

One non-return indirect remains unresolved:

```text
[indirect] pc=0x0208DA34 arm op=5 UNKNOWN rd=15 rn=15 rm=0
```

It is inside `func_0208da18`, is not a data tail, and is not executed by the
current harness. Only the known start function has runtime comparison evidence;
the other 26 functions are emitted, linked and ARMv6K-compiled but not executed.
The gate's `entries=1` result is the known-start result, not per-function
coverage.

One symbol-map overlap exists outside this window: `func_020C0E9C` overlaps
`Mat2x2_ApplyScale` at `0x020C1128`. It is excluded by the window and must be
rejected if the bank is widened later.

## Verdict

The 27-function code-only scale probe passes emission, host-state comparison at
both widths, dispatch-miss regression and ARMv6K compilation. It does **not**
close general-bank acceptance or whole-ARM9 claims: the unknown indirect,
missing per-unit delinks and the lack of per-function runtime evidence remain.
The next boundary step is to resolve the `0x0208DA34` indirect and then widen
the audited window.
