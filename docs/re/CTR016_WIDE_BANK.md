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
  --config tools/ctr016/arm9_wide.toml --expected-functions 27 \
  --switch-check --function-check --tail-audit
```

Observed:

```text
[finder] functions=27 (arm=27 thumb=0) indirect=42 undefined=0
[finder] indirect outcomes (non-return): resolved=1 ... unknown=1 ...
[emit] bank 'arm9_block': 27 functions (1 body shard)

== host comparison ==
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS
dispatch: table=308 entries=1 ... bad=0 misses=0
switch[0]: ... regs=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (51/51)
switch[1]: ... regs=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (54/54)
...
switch[8]: ... regs=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (53/53)
switch: selectors=9 result=PASS
function[0x0208D540]: r0=0x00000001 ref_r0=0x00000001 regs=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (2/2)
normal: dispatch=PASS
injected: exit 1, misses=1, dispatch=FAIL

== 32-bit host comparison ==
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS
dispatch: table=308 entries=1 ... bad=0 misses=0

== ARMv6K compile ==
   text     data    bss     dec     hex filename
 223674      192      0  223866   36a7a arm9_block_armv6k.o
   4932        0      0    4932    1344 arm9_block_dispatch_armv6k.o
Tag_CPU_arch: v6K
forbidden instruction scan: clean

== tail-exclusion audit ==
tail audit: extents=20 passed=20 failures=0

CTR-016 exact-size boundary: PASS
```

The original two-function gate still passes with unchanged `.text` 21,784 B /
dispatch 436 B. The 27-function gate passes without defensive SWI/coprocessor
stubs. `--function-check` adds a second bounded leaf, `func_0208D540`
(`mov r0,#1; bx lr`), through the dispatcher with exact state, completion and
`2/2` instruction/step counts. `--tail-audit` independently re-decodes all 20
exclusions and reports
20/20 passed: each has a return immediately before its literal pool, at least
one PC-relative load into the stated range, no direct B/BL/BLX target into the
tail (inside the function or elsewhere in the image), and no unresolved
register branch other than `BX LR`. This is static evidence only; computed
branches and Thumb targets are outside its scope.

## Remaining boundary diagnostics

One finder diagnostic remains, at `0x0208DA34` in `func_0208da18`:

```text
[indirect] pc=0x0208DA34 arm op=5 UNKNOWN rd=15 rn=15 rm=0
```

This is not a data tail or an unresolved external branch. The instruction is
`0x908FF105`:

```text
0208DA30  cmp   r5, #8
0208DA34  addls pc, pc, r5, lsl #2
0208DA38  b     0x0208DABC          ; r5 > 8 fallback
0208DA3C  b     0x0208DABC          ; r5 = 0
0208DA40  b     0x0208DA60          ; r5 = 1
...
0208DA5C  b     0x0208DAB4          ; r5 = 8
```

`ADDLS` uses the ARM PC value `0x0208DA34 + 8 = 0x0208DA3C` plus `r5 * 4`.
The unsigned-lower-or-same guard limits the in-range table to nine slots
(`0x0208DA3C`-`0x0208DA5C`); the fall-through at `0x0208DA38` handles r5 > 8.
All nine table slots and all nine unique branch destinations
(`0x0208DA60`-`0x0208DABC`) lie inside `func_0208da18`
(`0x0208DA18`-`0x0208DAC4`).
The generated dispatch table contains entries for every table slot and the
function's entry switch contains cases for every target, so runtime dispatch
would not miss a target if this function were executed. The USA symbol map has
one direct caller at `0x0208C3D4`; its selector comes from `func_0209618c`,
which returns a 3-bit field (0-7), inside the guarded range.

The finder reports `UNKNOWN` because its plain-register PC-write resolver does
not fold a **shifted-register ADD to PC**; it is a static-resolution diagnostic,
not a missing dispatch entry. No exact-size patch change is needed. A manual
`[[jump_table]]` is not a safe fix here: the current config expansion reads each
32-bit slot as an absolute target regardless of the declared `format`, so a
`pcrel_arm` declaration over these branch instructions would seed branch words
(`0xEA...`) as addresses. The harness now covers the path with the targeted
execution test below, without touching the boundary patch; finder support for
PC-relative branch tables remains a future improvement.

Targeted execution coverage (2026-12-02): the harness option
`--check-switch` builds a synthetic 24-byte record table at `0x02110000`, a
matching record at index 12, and eight distinct values. It executes
`func_0208da18` for selectors 0 through 8 against the IR interpreter using the
same generated dispatch table. All nine rows match R0-R15, CPSR, 16 MiB RAM and
dispatch health; selector 0 returns 0, while selectors 1-8 return the eight
distinct synthetic values. The check is enabled explicitly with
`--switch-check` because the two-function config does not contain
`func_0208da18`.

A bounded second leaf is also covered explicitly: `--check-function` starts
`func_0208D540` (`mov r0,#1; bx lr`, 8 bytes) with the normal stack/sentinel
state. It matches the IR interpreter exactly (R0=1, 2/2 instructions, no memory
writes, clean dispatch), enabled only with that flag. This is one additional
exact-size function, not broad per-function coverage; the other 25 emitted
functions remain emitted, linked and ARMv6K-compiled without execution. The
gate's `entries=1` result is the known-start result, not per-function coverage.

One symbol-map overlap exists outside this window: `func_020C0E9C` overlaps
`Mat2x2_ApplyScale` at `0x020C1128`. It is excluded by the window and must be
rejected if the bank is widened later.

## Verdict

The 27-function code-only scale probe passes emission, host-state comparison at
both widths, all nine switch selectors, dispatch-miss regression and ARMv6K
compilation. It does **not** close general-bank acceptance or whole-ARM9
claims: the finder's `ADD-to-PC` diagnostic remains a static-resolution gap,
per-unit delinks are absent, and most functions still lack runtime evidence.
The next boundary step is broader per-function execution coverage, then
widening the audited window.
