# CTR-016 wide ARM9 bank

Date: 2026-12-02. Scope: widen the exact-size recompiler probe from two
hand-picked functions to a deterministic bank of real USA symbol boundaries.
This is a scale probe, not general whole-ARM9 acceptance.

## Seed selection

- Source: `references/dqix-decomp/config/usa/arm9/symbols.txt`, the read-only
  USA symbol map. ARM9 SHA-1 remains
  `cfd424453f10115736d2a167e41e5c440a57cd98`.
- Window: `0x0208C000`-`0x0208E800`, covering all 47 ARM functions in that
  range. Selected range: `0x0208C9CC`-`0x0208E824`.
- Count: **47 functions**, **7,768 bytes** of exact-size entry extents.
- The known seeds are included exactly: `0x0208D994` size `0x54` and
  `0x0208D9E8` size `0x18`.
- Rejections across the map: 26 Thumb functions, 1,342 data symbols, 348 BSS
  symbols, one label, and 6,132 functions outside the window. No selected
  address overlaps.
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
  --config tools/ctr016/arm9_wide.toml --expected-functions 47
```

Observed:

```text
[finder] functions=47 (arm=47 thumb=0) ... undefined=0
[emit] bank 'arm9_block': 47 functions (1 body shard)

== host comparison ==
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
dispatch: table=1942 entries=1 ... bad=0 misses=0
normal: dispatch=PASS
injected: exit 1, misses=1, dispatch=FAIL

== 32-bit host comparison ==
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
dispatch: table=1942 entries=1 ... bad=0 misses=0

== ARMv6K compile ==
   text     data    bss     dec     hex filename
1189232     4032      0 1193264  123530 arm9_block_armv6k.o
  31076        0      0   31076    7964 arm9_block_dispatch_armv6k.o
Tag_CPU_arch: v6K
# ARMv6K bank also carries .data 4032 B
forbidden instruction scan: clean

CTR-016 exact-size boundary: PASS
```

The original two-function gate still passes with unchanged `.text` 21,784 B /
dispatch 436 B, so the wider path is additive.

## Unsupported boundaries and limits

Three of the 47 exact-size extents contain literal-pool data after a return;
the finder decoded those data words as instructions:

| Function | Data address | Word |
|---|---|---|
| `func_0208ca00` | `0x0208CAF0` | `0x3E99999A` |
| `func_0208ca00` | `0x0208CAF8` | `0x3FE66666` |
| `func_0208cfcc` | `0x0208D338` | `0x3E4CCCCD` |
| `func_0208e0c4` | `0x0208E2B0` | `0xFFFFE00F` |

They pull in `runtime_swi`, `runtime_coproc_read` and `runtime_coproc_cdp`.
The harness now provides aborting, link-only hooks for them; execution would be
a boundary bug, not a supported behavior. These are three unsupported
boundaries, not three guest-code paths.

Runtime coverage is narrower than the emitted bank: the harness starts at
`0x0208D9E8`, so only that function and its reachable callees execute. The
other functions are emitted, linked and ARMv6K-compiled but have no runtime
comparison evidence. The gate's `entries=1` check is the known-start result,
not a per-function result.

One symbol-map overlap exists outside this window: `func_020C0E9C` overlaps
`Mat2x2_ApplyScale` at `0x020C1128`. It is excluded by the window and must be
rejected if the bank is widened later.

## Verdict

The 47-function scale probe passes emission, host-state comparison at both
widths, dispatch-miss regression and ARMv6K compilation. It does **not** close
general-bank acceptance or whole-ARM9 claims. The next boundary work is to
reject or repair data-in-code extents and to add per-function runtime evidence
before widening further.
