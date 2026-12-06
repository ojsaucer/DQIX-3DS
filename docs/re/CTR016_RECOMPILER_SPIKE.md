# CTR-016 — ndsrecomp ARM9 retarget spike

Status: **verified-host** for one bounded straight-line leaf and for bounded
whole-function banks with authoritative exact sizes. The exact-size boundary
truncation is fixed by
`tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch` (see
"Boundary blocker and fix" below); general ARM9 banking still needs ingested
function boundaries and wider testing.

## Inputs

| Item | Value |
|---|---|
| ROM | USA `YDQE`, SHA-1 `c7c3014c237900c8281289b8bc76a781969b6278` |
| ARM9 | decompressed size `0x000f2e60`, load `0x02000000`, SHA-1 `c7bd3a50bb95fcd0f4b8469d509718c549ffabc1` |
| ndsrecomp | `mstan/ndsrecomp` at `60f6652e815a` |
| arm-recomp-core | `90b6c510a7471c9c7146c0e8c8f5d9e6d7b13e57` |
| Recompiler build | Visual Studio 2022 + Clang 23.1.4 (`clang++`, Ninja), Release |
| Generated C compiler | `arm-none-eabi-gcc` 16.2.0, `-O2 -march=armv6k -marm -mfloat-abi=soft` |
| Host compiler | Clang 23.1.4, x86-64 and `-m32` (PE32) |

The ROM image, decompressed ARM9, generated C and host harness were kept in
`/tmp/ctr016` and are not tracked. Only counts, hashes and the configuration
described here belong in the repository.

## Bounded bank

`GameState::SetGameSpeed(int)` at USA `0x02010228`, size `0xC`, three ARM
instructions:

```text
02010228  add  r0, r0, #0x300
0201022C  strh r1, [r0, #0xbc]
02010230  bx   lr
```

Config seed:

```toml
[program]
name = "DQ9 USA ARM9 CTR-016 setter"
id = "dq9_ydqe_ctr016_arm9_setter"
cpu = "arm9"
isa = "armv5te"
load_address = 0x02000000
size = 0x000f2e60
entry_pc = 0x02010228
authoritative_entry_points = true

[identity]
sha1 = "c7bd3a50bb95fcd0f4b8469d509718c549ffabc1"

[[entry_point]]
addr = 0x02010228
mode = "arm"
size = 0xc
name = "game_state_set_game_speed"
```

Emission:

```sh
NDSRECOMP_NO_RELOC_SCAN=1 nds_recompile \
  --config /tmp/ctr016/arm9_setter.toml \
  --bin /tmp/ctr016/arm9.bin \
  --out /tmp/ctr016/gen_setter \
  --bank arm9_setter
```

Result: one generated function, one body shard, one ARM9 entry.

## State comparison

The host harness ran the generated bank and the recompiler's IR interpreter
over identical state: a 16 MiB main-RAM image containing the decompressed ARM9
and an initial `GameState` word, `R0 = 0x02100000`, `R1 = 0x1234`,
`R13 = 0x022FFF00`, `R14 = 0xDEADBEEF`, CPSR user mode `0x10`.

Both runs converged to:

```text
R0=0x02100300 R1=0x00001234 R13=0x022FFF00 R14=0xDEADBEEF
R15=0xDEADBEEE CPSR=0x00000030 stored=0x1234
generated instructions=3  interpreter steps=3
16 MiB FNV-1a=0x691A53C9
```

`compare: registers=PASS cpsr=PASS memory=PASS` on both the x86-64 and 32-bit
host builds. The stored halfword is at guest `0x021003BC`; the full RAM hash
also covers the stack, code image and every untouched byte.

## Size and dispatch

| Measurement | Value |
|---|---:|
| Original guest function | 12 B |
| ARMv6K generated bank `.text` | **2096 B** (function symbol `0x830`) |
| ARMv6K dispatch table `.rodata` | **52 B**, 3 entries |
| Bank + table | 2148 B |
| Growth vs original (bank only) | 174.7× |
| Growth vs original (bank + table) | 179.0× |
| 32-bit host generated bank `.text` | 1713 B |
| Runtime link calls (generated) | **0** |
| Guest exchange dispatches | **0** |
| Per-bank dispatch table entries | 3 (one per instruction address) |

The bank object includes the inlined `runtime_*` and bus fast-path helpers,
so 2096 B is the whole generated-bank cost, not three instruction translations.

The leaf has no `BL`/`BLX`/indirect transfer, so there is no guest dispatch
overhead to measure. The generated `bx lr` performs one
`runtime_call_should_return` check; with no host call frame in this standalone
harness it falls through to one terminal sentinel
`runtime_dispatch_with_exchange`. That terminal call is harness scaffolding, not
a guest dispatch.

ARMv6K object attributes: `Tag_CPU_arch: v6K`, `Tag_ARM_ISA_use: Yes`,
`Tag_THUMB_ISA_use: Thumb-1`. The instruction scan found none of `movw`, `movt`,
`sdiv`, `udiv`, `dmb`, `dsb`, `isb`, `clrex`, `ubfx`, `sbfx`, `bfi`, `bfc`,
`rbit`, or `it`.

## Boundary blocker and fix

The first candidate was `func_0208d9e8` (`QuestMessage` field accessor) plus
its callee `func_0208d994`. With an exact `size = 0x54` seed for
`0x0208d994`, the unpatched finder emitted only one body, ending at the
conditional return `poplt {r4, pc}` (`0x0208D9A0`, `end=0x0208D9A4`). The loop
body at `0x0208D9A4..0x0208D9E4` was omitted, and the generated fall-through
call failed with `runtime_dispatch_bad_entry`.

Omitting the exact size found five bodies (`0x0208D994`, `0x0208D9A4`,
`0x0208D9B0`, `0x0208D9C8`, `0x0208D9D4`) for the same 21-instruction
(84-byte) function. That avoided truncation, but every internal branch and
conditional return crossed the runtime dispatch boundary; the bank was no
longer one function body.

The cause was in `FunctionFinder::discover_one`: it stopped at every
return-shaped or indirect instruction and at every unconditional branch, even
when an exact `size` said where the function ended. A conditional return only
ends one path, not the function.
`tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch` makes both
stops apply only to discovery-mode seeds (`exact_size == 0`), so an
authoritative exact-size seed decodes its full declared range. The tracked
`tools/ctr016/check_exact_size_boundary.sh` applies it to a disposable archive
and re-runs the complete comparison from a clean tree.

With that patch applied to the ignored `references/ndsrecomp` checkout at
`60f6652`, `tools/ctr016/arm9_boundary.toml` emits exactly two functions:
`find_quest_message` (84 B) and `quest_message_field_4` (24 B). On both x86-64
and 32-bit hosts the generated bank matches the IR interpreter exactly:

```text
generated: r0=0x00000030 r1=0x00000003 r13=0x022FFF00
           r14=0x00000030 r15=0xDEADBEEE cpsr=0x20000030 insns=46 mem=E28F4B59
dispatch: table=27 entries=1 link=0 branch=0 fallthrough=0 exchange=0
          sentinel=1 return_checks=2 returns=1 pushes=1 bad=0 misses=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
```

The 27 table records are instruction addresses emitted for dispatch; the run
resolved only the initial entry. Internal control flow used direct C calls and
`goto`, not runtime fall-through dispatches. The ARMv6K bank is
`Tag_CPU_arch v6K`, 21,784 B `.text` plus the 436 B dispatch object, with a
clean forbidden-mnemonic scan. See
[CTR016_BLOCK_BANK.md](CTR016_BLOCK_BANK.md) for the full comparison.

## Verdict

The ARMv6K C output is executable and architecturally faithful for the
straight-line leaf: generated and interpreter state match exactly, the object
is `v6K`, and the 32-bit host build passes. The retarget is viable at the
instruction/ABI level.

Whole-function banks are now viable **when exact boundaries are supplied**.
This does not make automatic discovery a whole-function boundary finder:
scaling still needs a symbol/boundary source (such as decomp symbols), the
finder patch carried with the recompiler build, and comparisons over a wider
set of functions before whole-ARM9 claims.
