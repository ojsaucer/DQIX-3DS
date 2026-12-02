# CTR-016 — multi-basic-block and whole-function banks

Status: **verified-host** (2026-12-02). Both a no-size five-body bank and an
authoritative exact-size two-function bank for `func_0208d994` plus its caller
`func_0208d9e8` match the recompiler's IR interpreter on x86-64 and 32-bit
hosts: R0-R15, CPSR and all 16 MiB of main RAM agree.

## Scope

This is the follow-up to the straight-line leaf result in
[CTR016_RECOMPILER_SPIKE.md](CTR016_RECOMPILER_SPIKE.md). The previous spike
found that an exact-size seed ended `func_0208d994` at its conditional `poplt`
return. This first test omits exact sizes and lets the finder emit every
reachable basic block:

```text
0x0208D994  find_quest_message
0x0208D9A4  block at mov r4,#0
0x0208D9B0  loop body
0x0208D9C8  increment
0x0208D9D4  count check
0x0208D9E8  quest_message_field_4 (caller)
0x0208D9F0  caller tail after the BL
```

The bank has seven generated functions (one body shard) and a 27-entry dispatch
table. The input is
a four-record `QuestMessage` list with quest numbers 1-4 and fields
`0x10, 0x20, 0x30, 0x40`; the caller is entered with `R1 = 3`, so it must return
the third record's `unknown_4_` value `0x30`.

## Result

Both host builds produced:

```text
R0=0x00000030 R1=0x00000003 R13=0x022FFF00
R14=0x00000030 R15=0xDEADBEEE CPSR=0x20000030
generated instructions=46  interpreter steps=46
16 MiB FNV-1a=0xE28F4B59
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
```

`R14` is `0x30` because the callee uses `mul lr, r4, r3` as scratch and the
caller restores only `r3` and `pc` from the stack. That is the original code's
behaviour, not a harness artifact.

The run exercised the conditional return at `0x0208D9C4` (the matching record
returns through `ldmeq r13!,{r4,r15}`), not only the straight-line path.

## Whole-function exact-size result

`tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch` fixes the
finder's exact-size walk (see the spike record). With the patch applied and
`tools/ctr016/arm9_boundary.toml` (`authoritative_entry_points = true`, sizes
`0x18` and `0x54`), the same fixture produces one body per function:

```text
generated: r0=0x00000030 r1=0x00000003 r13=0x022FFF00
           r14=0x00000030 r15=0xDEADBEEE cpsr=0x20000030 insns=46 mem=E28F4B59
dispatch: table=27 entries=1 link=0 branch=0 fallthrough=0 exchange=0
          sentinel=1 return_checks=2 returns=1 pushes=1 bad=0 misses=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
```

Both x86-64 and 32-bit hosts pass, including the injected dispatch-miss
gate. The table still has 27 records because it maps every instruction address;
the run resolved only the initial entry. All internal control flow stayed
inside the generated bodies as direct calls/`goto`, eliminating the five
body-shard boundaries and six runtime fall-through lookups of the no-size bank.

ARMv6K object: bank `.text` **21,784 B**, dispatch `.rodata` **436 B** (same 27
records), `Tag_CPU_arch v6K`, `Tag_ARM_ISA_use Yes`, `Tag_THUMB_ISA_use Thumb-1`,
and no forbidden mnemonic. This is 676 B smaller than the no-size bank text and
is one function body per guest function.

## Dispatch measurement

The harness has no per-function switch. The start address and every runtime
entry are resolved by looking up `(pc, thumb)` in the generated
`g_dispatch_arm9_block[]` table and calling the table's `fn`.

```text
table entries: 27
table lookups: 7  (1 initial + 6 runtime fall-through entries)
link calls: 0
branch dispatches: 0
fall-through dispatches: 6
exchange dispatches: 0
terminal sentinel: 1
return checks: 2
returns: 1
call-return pushes: 1
bad entries: 0
dispatch misses: 0
```

Important codegen detail: direct known transfers are emitted as direct C calls,
not table lookups. The generated source contains three direct-call sites:

```text
0x0208D9AC  b   0x0208D9D4
0x0208D9DC  blt 0x0208D9B0
0x0208D9EC  bl  0x0208D994
```

At runtime those are five direct generated calls (one `b`, three taken `blt`
iterations, one `bl`). Only fall-through continuation points and unknown
targets use `runtime_link_*`/`runtime_dispatch_with_exchange`. This is why the
link and branch dispatch counters are zero even though the bank executes
multi-block control flow.

## ARMv6K size

Compiled with `arm-none-eabi-gcc` 16.2.0:
`-std=c11 -O2 -march=armv6k -marm -mfloat-abi=soft`.

| Section | Size |
|---|---:|
| Bank `.text` | **22,460 B** |
| Bank `.data` (four link slots) | 64 B |
| Bank `.rodata` | 60 B |
| Dispatch table `.rodata` | **436 B** (27 records + length) |
| Bank + dispatch | **23,020 B** |
| Original guest code (24 B caller + 84 B callee) | 108 B |
| Growth, bank text only | 207.96× |
| Growth, bank + dispatch | 213.15× |

Attributes: `Tag_CPU_arch: v6K`, `Tag_ARM_ISA_use: Yes`,
`Tag_THUMB_ISA_use: Thumb-1`. The instruction scan found no `movw`, `movt`,
`sdiv`, `udiv`, `dmb`, `dsb`, `isb`, `clrex`, `ubfx`, `sbfx`, `bfi`, `bfc`,
`rbit` or `it` instructions. (An earlier grep matched a local label named
`bfc`; the corrected mnemonic-only scan is clean.)

## Reproduction

The supported clean-tree gate is:

```sh
DQIX_ARM9_BIN=/path/to/decompressed/arm9.bin \
  tools/ctr016/check_exact_size_boundary.sh
```

It checks the pinned recompiler/`arm-recomp-core` commits, patch SHA-256 and
ARM9 SHA-1; extracts committed sources to a temp tree; applies the patch there;
builds `nds_recompile`; runs the exact bank on 64-bit and 32-bit hosts with the
injected-dispatch-miss gate; and compiles/audits the ARMv6K objects. Pass
`--no-32` only for a 64-bit-only check and `--keep` to retain the temp tree.
The reference checkout is never modified.

The script writes only to a temp directory; generated C, objects, binaries and
the ARM9 image stay outside the repository. It also runs
`check_dispatch_regression.sh` on both host builds, so a normal harness run must
report `dispatch=PASS` and the injected-miss run must exit nonzero with
`misses=1` and `dispatch=FAIL`.

## Limitations

- Host verification only; no ARMv6K hardware or on-device runner.
- The bus/timing stubs return fixed costs; this proves architectural state,
  not scheduler or cycle accuracy.
- Only one input (quest 3) and one early-return pair are tested. It exercises
  the `poplt` path and the later `ldmeq` early return, but not every path.
- The no-size bank is block-split; its measured table dispatch count is not the
  total cost of all control transfers. The exact-size bank removes those
  boundaries, but its table still records every instruction address.
- The 21,784/22,460-byte `.text` figures include inlined runtime and bus
  helpers, not just the guest bodies.

## Verdict

The game-function banks are semantically faithful on the host and the generated
dispatch table resolves every runtime entry without a harness hard-coded
switch. The exact-size finder fix closes the conditional-return/branch
boundary blocker for bounded functions when authoritative sizes are supplied.
The remaining scale question is boundary coverage: the next step is to ingest
real symbol/delink boundaries and test a wider set of functions before making
whole-ARM9 size or CPU claims. The finder patch is carried in the repository
and applied only to a disposable copy; it is not upstreamed.
