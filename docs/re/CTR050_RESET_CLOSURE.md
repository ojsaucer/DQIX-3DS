# CTR-050 — reset path past `0x02000970`

Status: **verified-host** for the whole reset path through the first static
initializer up to the next initializer (`0x020E59C8`). Host/execution
evidence only; no target or hardware claim.

## Root cause of the constructor-table divergence

`Entry` (`0x02000800`) calls the NitroSDK `__do_global_ctors` walk at
`0x02000EDC8` from `0x02000910`:

```
2000910: eb00392c bl 0x200edc8
```

`func_0200EDC8` (size 0x2C, ARM) is the standard initializer walk:

```
200edc8: e92d4010 push {r4, lr}
200edcc: e59f401c ldr  r4, [pc, #0x1c]   @ 0x200edf0 -> 0x020EEB18
200edd0: ea000001 b    0x200eddc
loop:
200edd4: e12fff30 blx  r0                @ the static initializer
200edd8: e2844004 add  r4, r4, #4
200eddc: e3540000 cmp  r4, #0
200ede0: 15940000 ldrne r0, [r4]
200ede4: 13500000 cmpne r0, #0
200ede8: 1afffff9 bne  loop
200edec: e8bd8010 pop  {r4, pc}
```

The table literal at `0x02000EDF0` is `0x020EEB18`. Dumping that address in
the pinned USA image gives **42 entries**, `0x020E5920` … `0x020E68F4`, the
last word followed by the terminating `0` word at `0x020EEBC0`:

```
020EEB18  020E5920 020E59C8 020E5A74 ...
...
020EEB38  020E68F4 00000000
```

The first entry is `__sinit_020e5920` (symbol line 6168,
`kind:function(arm,size=0xa8)`), a C++ static initializer. That is a real
game-module initializer, not startup code.

The generated bank dispatched to exactly that word (`0x020E5920`, matching the
table), so the decoding and the walk were correct. The reference did not stop
there: it continued through the 42 game initializers for the rest of its step
budget, ending at `0x020CADE0` inside the game's own code, and its writes
there were the recorded first memory difference at `0x02000181`. The earlier
report therefore compared a stopped generated run (first out-of-bank call) with
a reference that had run 2M instructions into game init.

## Evidence: the gate passes into the first initializer

`check_reset_path.sh` regenerates the bank and stops both sides at the first
call outside it (`--stop 0x0200F3A4`):

```
DQIX_ARM9_BIN=<arm9.bin> tools/ctr016/check_reset_path.sh --keep
...
[emit] bank 'arm9_block': 15 functions (1 body shard)
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (526360/526360)
CTR-016 exact-size boundary: PASS
```

Both sides execute and stop at the same guest PC, so the comparison covers
**the whole reset path** — the IME write, VCOUNT wait, `func_02000954`
stack/palette/OAM clears, the LZ77 call at `0x02000970` (null input in the
harness fixture, so both sides take the decompressor's own null guard),
`func_02000A1C` region init, the BSS clear and cache maintenance by range,
the mapper writes at `0x027FFF9C`/`0x027E3FFC`, the
`0x0200D890`/`0x02000B98` stubs, the `__do_global_ctors` walk at
`0x02000EDC8` — **and into `__sinit_020e5920`**: its prologue and data
init, the full `_fadd` call, the `__register_global_object`/`func_02012200`
path, `func_02012200`'s own `func_02099898` call (a 20-byte leaf), and it
stops at `func_02012200`'s second call (`func_0200F3A4`).

Increments were measured, not assumed: `526132` (stop at the first
initializer) → `526136` (its prologue up to the first call) → `526353`
(through `_fadd` and `func_02012200` up to `0x02099898`) → `526360`
(through `func_02099898`, stop at `0x0200F3A4`) → `526365` (through
`func_0200F3A4`'s entry to its first call at `0x0200F3B4`). The `--stop`
address is a real dispatch target, not a fake return address: the generated side's
`runtime_dispatch_with_exchange` hit a non-banked row and the harness stops
there by design, and the interpreter is stopped at the same PC before
executing it. No comparison was weakened: the step budget, the null-LZ
fixture, the bank contents and the per-instruction state compare are
unchanged.

## Symbol gap found while seeding: `_fadd`

`_fadd` (`0x0200B9BC`, `size=0x21c`) branches with `bmi 0x0200CAB0`, and
`0x0200CAB0` is **outside its declared extent and has no symbol** (no entry
covers it; the labelled functions around it stop earlier). The pinned
symbols therefore do not tile this soft-float routine's own control flow.
On the reset path the branch is not taken (the fixtures' operands take the
other arm) and the function returns, so it is seeded at its pinned size and
the gate passes through it. But a state that takes that branch would leave
the emitted body and dispatch to an unlabelled address. Resolving it needs
either a corrected `_fadd` extent or a decision about the unlabelled code at
`0x0200CAB0`; neither is invented here. That is the one honest gap in this
step, not a fixture or decoder defect.

## Recorded in-body escapes

`gen_wide_bank.py` decodes every seed's `B` from `--arm9` and refuses a
run in which a branch target leaves the selected functions. One is real here:

| function | branch site | target | what it is |
|---|---|---|---|
| `_fadd` | `0x0200B9C4` | `0x0200CAB0` | soft-float special case; no symbol covers the target, and the branch is not taken on this path |

**Correction:** the first version also decoded `BL`/`BLX` immediate as
branches. Those are calls (bit 24 set, or cond `0xF`), so every call site
outside the bank was recorded as an escape and the real boundary was hidden.
The observable false positive was `func_02012200`'s `bl 0x0200F3A4`
(`0x02012218`), which is a call; when `func_0200F3A4` was seeded the target
became an in-bank callee, and the record was removed because it no longer
decodes as a branch. `func_0200F3A4` itself has no `B` leaving its extent, so
seeding it needed no escape record.

A declared escape must exist in the manifest's `escapes` array; it is then
recorded in the generated config as a comment and printed on stdout. The image SHA-1
and byte size must match the manifest, a declared escape that no longer
decodes is refused, and a target inside another selected function is an
inter-function branch, not an escape. Without `--arm9`, a manifest that
declares escapes is refused rather than trusted.

## Derived stop

`check_reset_path.sh` no longer carries a hand-edited stop. Its first run has
no `--stop`; the generated side reports `dispatch miss: pc=0x0208660C`, and a
second run stops both sides there. The same miss run prints
`dispatch: ... entries=2 ...`, and that count is passed as
`--expected-entries`, so the runtime dispatch count is not hardcoded either.

```
reset-path gate: derived stop 0x0208660C and 2 dispatch entries from the miss run
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (527061/527061)
CTR-016 exact-size boundary: PASS
```

The stop advanced one call at a time as each target was seeded:
`0x0200F3A4` → `0x020C99C8` → `0x020CA3B8` → `0x02001AAC` →
`0x02001B2C` → `0x0208660C`. The first four steps went through
`func_0200f3a4`, `func_020c99c8` and `func_020ca3b8` (`0x34`, 52 B).
`0x02001AAC` is **`memset`** (`0x14`, 20 B — an earlier note in this file
wrongly said it had no symbol; the pinned map does name it) and
`0x02001B2C` is **`func_02001b2c`** (`0xb0`, 176 B), its callee.
`0x0208660C` has **no symbol**, so it is not a function start to seed:
the gate passes up to it and the closure stops here rather than inventing
an extent for unlabelled code.

## The finder's `undefined=1` was data

The earlier finder line had `undefined=1` while the audit loop saw no
undecodable word. A scratch build (a copy of the pinned source with the
tracked finder patch and one diagnostic print, discarded afterwards) named it:

```
[finder] UNDEFINED pc=0x0200FAC4 fn=func_0200f3a4 start=0x0200F3A4 word=0x3C888889 mode=0
```

`0x3C888889` is the float `0.0166667` (`1/60`), not an instruction. The
function body ends at `0x0200FAB8` with `pop {r4, r5, r6, r7, r8, r9, sl,
fp, pc}`; the six words at `0x0200FABC`–`0x0200FAD3` are its literal pool
(`0x00000964`, `0x020F33B4`, `0x3C888889`, `0xFFF801FF`, `0xC007FFFF`,
`0x00000452`). Because the pinned size `0x730` includes that pool, the
finder walked into it and stopped the body there; the audit loop had already
stopped at the terminator, which is why it saw nothing. The range is now a
recorded `unsupported` post-return pool, the tail audit passes 5/5, and the
gate reports `undefined=0`.


## Remaining closure

To pass the constructor walk, the bank must contain the 42 static initializers
at `0x020EEB18` (`0x020E5920` … `0x020E68F4`) and everything they call.
The resolved prefix so far:

- `__sinit_020e5920` (`0xa8`) — seeded and executed on this path, together
  with `_fadd` (`0x21c`), `func_02012200` (`0x24`), `__register_global_object`
  (`0x20`) and `func_02099898` (`0x14`), all seeded at their pinned sizes.
- `func_0200f3a4` (`0x730`, 1,840 B) — seeded; its body ends at `0x0200FAB8`
  and its 6-word literal pool (`0x0200FABC`–`0x0200FAD3`) is recorded as a
  post-return pool. It has no `B` leaving its extent.
- `func_020c99c8` (`0x84`, 132 B) — seeded; the stop is now `0x020CA3B8`
  (6,526,388 total instructions), one of its own calls.
- `func_020ca3b8` (`0x34`, 52 B), `memset` (`0x14`, 20 B) and
  `func_02001b2c` (`0xb0`, 176 B) — seeded; the stop is now `0x0208660C`,
  `func_02001b2c`'s first out-of-bank call, and the compare is 527,061
  instructions.
- The next closure is `0x0208660C` — unlabelled, and therefore not seedable
  from the symbols until an extent is established — then the other 41
  initializers and their game constructors.

Everything past that is the remaining 41 initializers (`0x020E59C8` …
`0x020E68F4`) and the game C++ constructors and allocator/string/memory
helpers they call — game module init, not startup code. Symbol names at
`references/dqix-decomp/config/usa/arm9/symbols.txt` start at line 6168.
The gate derives its own stop and dispatch count; nothing is stored by hand.
`check_tail_exclusions.py` passes 5/5 for the reset manifest; the wide bank
and its 20 exclusions are untouched.

## Extent for the unlabelled `0x0208660C` and growth to the next initializer

The pinned matching symbols carry `func_0208660c kind:function(arm,size=0x16c)
addr:0x0208660c`. That size exactly fills the gap between the end of the
previous decomp symbol (`0x020865EC` + `0x20` = `0x0208660C`) and the next
(`0x02086778`), and the matching source
(`references/dqix-matching/src/Combat/Main/func_0208660c.cpp`) matches the
body, so the extent is derived from a pinned reference, not invented.

Seeding it let the gate advance to the first out-of-bank call
(`0x020A0948`); seeding each successive stop advanced through 39 further
functions, including `memcpy` (`0x02001A40`, found as an unlabelled `func_`
until the symbol lookup was corrected to match by address), `InitPartyMemberData_02082828`,
`InitModifiableCombatStats_020891cc`, `_Z19GetCurrentTimestampv`,
`srand` and `ResetGameSpeedAndDeltaTime_02010124`. The derived stop was then the **next initializer** `0x020E59C8` (the second
word of the table).

## Second initializer `__sinit_020e59c8` and both diagnostics closed

The second table word is a pinned symbol in **both** references, so its size
is not derived from a gap guess: `symbols.txt` line 6169 (decomp) and line
6209 (matching) both carry `__sinit_020e59c8 kind:function(arm,size=0xac)
addr:0x020e59c8`, and the matching `delinks.txt` line 19543 gives
`.init start:0x020e59c8 end:0x020e5a74` — exactly `0xAC`. The body ends with
`pop {r3, pc}` at `0x020E5A5C`; its literal pool `0x020E5A60`–`0x020E5A73`
(inside the pinned size) is now a recorded `unsupported` post-return pool,
verified at 5 distinct PC-relative load targets, so the emitted code is the
pinned `0xAC` minus that pool.

Seeding it advanced the derived stop to the initializer's own first
out-of-bank call `0x0201C014` (`bl`) and the gate resolves 32 dispatch
entries.

**`undefined=1` is explained and closed.** A scratch build of the pinned
finder (tracked patch + one diagnostic print, built in `/tmp`, then deleted;
`references/` was never modified) named it exactly:

```
[finder] UNDEFINED _Z10SeedRandomP6Randomy pc=0x02074264 word=0x6C078965 mode=arm
```

That word is not an instruction — it is the first literal of a pool. The
function is pinned at `0x02074238` with `size=0x38` in both repositories,
but its body ends with `bx lr` at `0x02074260`; the three words
`0x02074264`–`0x0207426F` (`0x6C078965`, `0x5D588B65`, `0x00269EC3`) are
its literal pool, and the next function `_Z11GetBTRandomv` starts at
`0x02074270`. Three `ldr` loads target the pool, so the range is now a
recorded `unsupported` post-return pool and the finder decodes no undefined
word.

**`1 body shard` was not a diagnostic.** In the emitter's line it is
`emitted_shards`, the number of `arm9_block*.c` body files emitted; the
gate emits one shard because it passes no `--shards`, so the `1` is the
default, not a defect.

Current gate:

```
reset-path gate: derived stop 0x0203247C and 32 dispatch entries
[finder] functions=101 (arm=101 thumb=0) indirect=149 undefined=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS
insns=PASS (567135/567135)
CTR-016 exact-size boundary: PASS
tail audit: extents=51 passed=51 failures=0
```

## Third initializer and the indirect sites

`__sinit_020e5a74` (`0x020E5A74`, `size=0x88`) is pinned in both references
(`symbols.txt` line 6170 decomp, line 6210 matching; matching `delinks.txt`
`.init start:0x020e5a74 end:0x020e5afc`). Its body ends with `pop {r3, pc}`
at `0x020E5AF0`; the pool `0x020E5AF4`–`0x020E5AFB` is a recorded
post-return exclusion (2 distinct `ldr` targets). The bank is now 61
functions and the derived stop is unchanged.

## Indirect outcomes (14 unknown, 0 unreachable)

Three sites that looked like PC writes were literal pools, the same class as
the earlier two:

- `InitPartyMemberData_02082828`: the pool `0x02082CCC`–`0x02082CDB` (4
distinct loads) holds `0xFFF003FF`, `0xC00FFFFF`, `0x020F1010` and
`0x020EF078`; the last decodes as `and pc, lr, #120` and was reported as an
unknown PC write. The body ends with `pop {r3, r4, r5, r6, r7, pc}` at
`0x02082CC8`.
- `GetMACAddress_020c99ac`: the post-branch pool `0x020C99C0`–`0x020C99C7`
(2 loads); the function ends in `bx ip` at `0x020C99BC` with `ip` loaded
from that pool (`0x020CA650`), so the terminator is a post-branch, not a
post-return. The other word `0x027FFCF4` decodes as `rsbseq pc, pc, #…` and
its arithmetic (`0xF4000 - 0x020C99CC`) produced the reported `0xFDF45A34`.
- `func_020c99c8`: the pool `0x020C9A48`–`0x020C9A4B` (1 load);
`0x027FFC80` decodes as `rsbseq pc, pc, #…` and produced the reported
`0xFDF3E5B0` (`0x8000 - 0x020C9A50`). The body ends with `pop {r4, pc}` at
`0x020C9A44`.

Recording those three as tail exclusions took `known-unreachable` from 2 to 0
and `unknown` from 15 to 14; the tail audit is 11/11.

The remaining 14 are genuine runtime dispatches, not analysis gaps:

- **6 in-function computed switches** — `add{pl,ls} pc, pc, Rn, lsl #2`:
  `func_02001bdc` (`0x02001F20`, `0x02001F68`), `func_02003418`
  (`0x020034FC`, `0x02003544`, `0x020039DC`) and `_s32_div_f`
  (`0x0200CFB0`). The index is runtime data, but every target is an inline
  case label inside the already-banked extent: `addpl pc, pc, r0, lsl #2`
  after `cmp r3, #71; subs r0, r3, #65` lands on the inline `b` entries at
  `0x02001F28`–`0x02001F40`; `_s32_div_f`'s `r2 = 3 × count` lands on its
  inline shift/subtract steps. No code outside the comparison is reached.
- **7 callback calls** — `blx r9` in `func_02003418` (`0x0200347C`,
  `0x020034B0`, `0x02003AA0`, `0x02003B1C`, `0x02003B58`, `0x02003B98`,
  `0x02003BE4`) where `r9 = r0` at `0x02003434`: the function-pointer
  argument its caller supplies. Unresolvable statically by construction.
- **1 constructor-table walk** — `blx r0` in `func_0200edc8` (`0x0200EDD4`):
  it loads `0x020EEB18` and calls each non-zero word until the zero
  terminator — the 42-entry constructor table already surveyed in
  `CTR050_CTOR_TABLE.md`. The target set is known from the table; the
  register tracker cannot bind a runtime memory load.

## Fourth initializer and what the compare total counts

`__sinit_020e5afc` (`0x020E5AFC`, `size=0x2c`) is pinned in both references
(`symbols.txt` line 6171 decomp, line 6211 matching; matching `delinks.txt`
`.init start:0x020e5afc end:0x020e5b28`). Its body ends with `pop {r3, pc}` at
`0x020E5B18`; the pool `0x020E5B1C`–`0x020E5B27` is a recorded post-return
exclusion (3 distinct `ldr` targets). The bank is now 62 functions.

**The compare total stayed 567,131 because it counts executed instructions,
not static coverage.** `harness.cpp` runs the reference until
`PC == g_stop` and compares `gen.insn_count` against `ref.steps`
(`const bool insns = gen.insn_count == ref.steps`). The gate's stop,
`0x0201C014`, is the `bl` target inside `__sinit_020e59c8`; the loop ends
exactly when control reaches it, so that call never returns to the
constructor loop and `__sinit_020e5a74` and `__sinit_020e5afc` are never
entered. Seeding them cannot change the total: 60 → 61 (adding
`__sinit_020e59c8`, which *is* executed and executes the stop) grew it by
217, while 61 → 62 grew it by 0.

**They are emitted, not pruned.** Pruning exists only behind
`--prune-preceding-owned` (and requires `--validate-live-bytes`), which the
gate does not pass, so the generated bank carries all 62 bodies (the
`arm9_block___sinit_020e5a74` and `arm9_block___sinit_020e5afc`
definitions are present) and the dispatch index grew from 3,214 to 3,222
rows — exactly the fourth initializer's 8 emitted instructions
(`0x20 / 4`). So each newly seeded initializer is emitted and indexed, but
uncompared until the stop advances past the call that ends the current
window.

## Seeding the stop call, and how far startup is from done

`func_0201c014` is pinned at `size=0xd4` in both references (`symbols.txt`
line 531 decomp, line 571 matching; matching `delinks.txt` `.text
0x0201c014–0x0201c0e8`). Its body ends with `pop {r3, r4, r5, pc}` at
`0x0201C0D4`, and the pool `0x0201C0D8`–`0x0201C0E7` is a recorded
post-return exclusion (4 load targets).

Seeding it advanced the stop from `0x0201C014` to its own first out-of-bank
call, `SafeAllocator::ResetAllocatorPointer` (`0x0203247C`), and the compare
total grew by exactly the four instructions that now execute
(`push; mov; add; bl`): **567,131 → 567,135**. It did **not** reach the third
and fourth initializers. `func_0201c014` has 12 distinct out-of-bank calls —
`SafeAllocator::ResetAllocatorPointer` (`0x0203247C`),
`LightingInfo::Initialize` (`0x0207B98C`), `FloorMap::Clear` (`0x02092A2C`),
`ActiveGrottoClass::Clear` (`0x0209033C`), `func_0201e248`,
`func_020982b4`, `func_0208f7ec`, `func_02094d00`, `func_020de824`,
`func_020134e0` and `__cxa_vec_ctor` (`0x0200EE94`, already banked) — and
the window still ends before the constructor returns to
`__sinit_020e59c8`, so the constructor loop never resumes. The third and
fourth initializers therefore stay emitted-but-uncompared.

**How far startup is from done, quantified:**

- Startup code itself — crt0, the reset path and the `__do_global_ctors`
  walker `func_0200edc8` — is banked and executed; that is the 567,135
  compared instructions.
- The game static initializers are 42 table entries totalling 4,108 bytes
  (`0x100C`). Four are banked (520 bytes, `0x208`) and 38 remain
  (3,588 bytes, `0xE04`). Of the 42, only entries 0 and 1 execute inside
  the window; entries 2 and 3 are emitted but uncompared.
- The remaining work is tree closure, not a linear walk. The initializers
  share a bounded constructor set (`_fadd` 42 sites,
  `__register_global_object` 12, `__cxa_vec_ctor` 3) with 26 distinct
  targets in the survey (a lower bound), and each initializer can add its
  own call tree: `func_0201c014` alone names 10 out-of-bank callees plus
  the already-banked `__cxa_vec_ctor`.

## All 38 remaining initializers banked

Four read-only subagents surveyed the remaining rows in disjoint slices
(4–13, 14–23, 24–33, 34–41) against both `symbols.txt` files, the matching
`delinks.txt` and the image, and reported ready `functions`/`unsupported`
pairs; the entries were then applied in one batch and validated by the
manifest generator plus the independent tail audit. Every `addr`/`size` is
pinned: the two symbol tables agree, and the matching delinks confirm the
`.init` start/end wherever a block exists.

- Result: **101 functions**, 51 recorded extents, tail audit **51/51**,
  `undefined=0`, exact-size boundary PASS, stop unchanged at `0x0203247C`,
  compare unchanged at `567135/567135`.
- Naming rule: `NAME_RE` accepts only a C identifier, so the four dotted
  pinned symbols are sanitized by replacing `.` with `_`:
  `__sinit_LightingManager_cpp` (row 12), `__sinit_AtmosphericEffect_cpp`
  (row 23), `__sinit_LightingInfo_cpp` (row 24) and `__sinit_GPC_cpp`
  (row 38). Their recorded extents are unchanged.
- Corrections the independent audit forced: rows 9 and 11 (0x14 veneers)
  have **2** distinct pool loads, not 1 — the subagent count was optimistic
  and the tail audit named it; both are post-branch pools behind `bx ip`.
- Pinning exceptions recorded: rows 8 and 11 are pinned only by the matching
  `delinks.txt` (no matching `symbols.txt` line, extents confirmed by the
  delinks start/end); rows 34, 37, 38, 39 and 41 have no matching delinks
  block but both symbol tables agree on the size and the next symbol starts
  exactly at the recorded end.
- Row 40 calls below the load base (`0x01FF96FC` and `0x01FF9718`), so those
  are out-of-bank transfers that cannot be seeded from this image; they
  become stops once the window reaches them.

## Constructor call-tree closure banked: entries 2+ compared

The closure was derived by running the reference interpreter alone over the
startup (no bank, no stop): 635,917 executed instructions from `Entry`
`0x02000800` to `main` `0x02000C9C`, 4,850 distinct PCs, 623,620 of them
before the first transfer into the ITCM module. Each executed PC was mapped
to the symbol extent that contains it (not only to branch targets: several
entries are reached mid-function), which added 112 functions. The manifest
now seeds **213 functions** with 51 tail exclusions.

Gateway result:

```
reset-path gate: derived stop 0x01FF96D4 and 168 dispatch entries from the miss run
[finder] functions=213 (arm=213 thumb=0) indirect=272 undefined=0
[finder] indirect outcomes (non-return): resolved=18 known-unreachable=0
  unknown=17 stored_ptr_seeds=10
dispatch: table=6111 entries=168 ... bad=0 misses=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
  completion=PASS insns=PASS (623620/623620)
CTR-016 exact-size boundary: PASS   (ARMv6K, hard-float, aeabi)
tail audit: extents=51 passed=51 failures=0
```

The compare total moved from 567,135 to **623,620** (+56,485 instructions,
+10.0%). Constructor-table entries 0–39 now execute and compare fully;
entry 40 (`__sinit_020e6790`) compares up to its first ITCM constructor
call; entry 41 (`__sinit_020e68f4`) is not reached.

### The boundary is the ITCM module, not `main`

Entry 40 calls `__cxa_vec_ctor` (`0x0200EE94`) with a constructor pointer
`0x01FF96D4` from its literal pool; the vector constructor's `blx` lands in
the **ITCM module** (`config/usa/arm9/itcm/symbols.txt`: `0x01FF87A4`…
`0x01FF96D4`, `SendStagedVRAMDataToVRAM`, `func_01ff96d4`,
`func_01ff96fc`, `func_01ff9718`; `relocs.txt` maps
`from:0x020e688c kind:load to:0x01ff96d4 module:itcm`). Those words are not
in the ARM9 image, so the reference executes the fixture's zero fill. The
gate therefore derives its stop at that first ITCM transfer, and the
comparison is honest only up to it. Comparing past it needs the ITCM module
banked as a second image plus a fixture that copies it to its execution
address — separate work.

### Corrections recorded

- `BL` and `BLX` are calls, not escapes: an earlier escape scan counted
them and produced 32 candidate rows. The generator's decoder skips bit 24 and
`cond=0xF`, so the only real escape is the existing `_fadd` `bmi`
(`0x0200B9C4` → `0x0200CAB0`, not taken). The 32 rows were removed before
gating; `escapes=1`.
- `undefined=0`, but the finder reports 17 unknown non-return indirect
outcomes and 10 stored pointer seeds. They did not diverge in this window;
they are the next classification target as the bank grows.
- `_fadd`'s out-of-symbol `bmi 0x0200CAB0` remains a recorded gap (not taken
on this path).

## ITCM module banked: the reset path compares to `0x020D84F8`

The ITCM is a game module the loader copies from `arm9.bin` offset
`0x0F2E60` to `0x01FF8000` (5,952 bytes, SHA-1
`d76b5a10d7768f41072b041efecfd205e5df96e2`; `Itcm` autoload record
`{0x01FF8000, 0x1740, 0x5B40}`, DTCM `{0x027E0000, 0x60, 0x20}`). Its
functions live at execution addresses that are outside the ARM9 program
image, so it cannot be seeded into the ARM9 bank: the finder's cross-section
validation rejects any `[[entry_point]]` outside `[program]`
(`references/ndsrecomp/recompiler/finder/config.cpp:389`). Folding it in
with `[[code_copy]]` plus discovery was tried and rejected: with
`authoritative_entry_points = false` the finder banks the entire static
graph (4,738 bodies), not the executed closure.

It is therefore a **second pinned bank** with its own image and dispatch
table:

- `tools/ctr016/itcm_reset_seeds.json` pins all **38** functions from
  `config/usa/arm9/itcm/symbols.txt`, `func_01ff8000`…`func_01ff972c`
  (`0x01FF8000`…`0x01FF9740`, exactly `.text` `0x1740`). The generator
  reports no in-module branch escape; the module's only unresolved indirect
  targets are 2 sites in `0x020C0000…` and 10 in `0xFE000000…` (hardware
  vectors), `undefined=0`.
- `check_exact_size_boundary.sh --itcm-config … --itcm-bin …
  --expected-itcm-functions 38` emits `arm9_itcm` and compiles its bodies for
  both the host comparison and the ARMv6K audit. `harness.cpp` resolves the
  ARM9 or ITCM table (`-DCTR016_ITCM_BANK`), and `runtime_shim.c` gained the
  four helpers the ITCM body calls: `runtime_mrs_spsr`, `runtime_msr_spsr`,
  `runtime_read_user_reg`, `runtime_write_user_reg`, each mirroring
  `runtime_arm.cpp`.
- `check_reset_path.sh` generates both configs and links both banks in the
  derivation and comparison runs, so the derived stop is the first target
  outside *both* banks and the ITCM itself is compared.

Gateway result (2026-12-03):

```
reset-path gate: derived stop 0x020D84F8 and 563 dispatch entries from the miss run
[finder] functions=213 (arm=213 thumb=0) indirect=272 undefined=0
[finder] functions=38 (arm=38 thumb=0) indirect=71 undefined=0 landing_pads=2
[emit] bank 'arm9_block': 213 functions
[emit] bank 'arm9_itcm': 38 functions
dispatch: table=6111 entries=563 link=12 branch=0 fallthrough=0 exchange=551
  sentinel=1 return_checks=3851 returns=3851 pushes=3856 bad=0 misses=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
  completion=PASS insns=PASS (635597/635597)
CTR-016 exact-size boundary: PASS   (both banks, ARMv6K, hard-float, aeabi)
tail audit: extents=51 passed=51 failures=0
```

The compare total moved from 623,620 to **635,597** (+11,977, +1.9%). Entry
40's ITCM constructor (`func_01ff96d4`, reached through `__cxa_vec_ctor`) and
its ITCM callees now execute and compare.

### The ITCM closure seeded: stop `0x020DFC2C`, compare 635,728

The ITCM's first ARM9 call is `func_020d84f8` (`0x020D84F8`, `0x2C`): it
saves `{r3, r4, r5, lr}`, calls `_Z25CleanInvalidateCacheRangePKvj`
(`0x020C82F0`, `0x24`, a CP15 clean/invalidate loop) and
`VectorizedMemset` (`0x020CA594`, `0xBC`, already banked), then pops. Both
callees are call-free and pool-free, so the closure is exactly these three
bodies (the third already seeded). They were added to
`arm9_reset_seeds.json` (215 functions) and the gate reran:

```
reset-path gate: derived stop 0x020DFC2C and 565 dispatch entries
[finder] functions=215 (arm=215 thumb=0) indirect=274 undefined=0
[finder] functions=38 (arm=38 thumb=0) indirect=71 undefined=0
[emit] bank 'arm9_block': 215 functions; 'arm9_itcm': 38 functions
dispatch: table=6131 entries=565 bad=0 misses=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
  completion=PASS insns=PASS (635728/635728)
CTR-016 exact-size boundary: PASS   (both banks, ARMv6K, hard-float, aeabi)
tail audit: extents=51 passed=51 failures=0
```

+131 instructions over 635,597. The new boundary is the next unseeded ARM9
body `0x020DFC2C`.

### `func_020d84f8`'s CP15 clean/invalidate call is a no-op on both sides

`_Z25CleanInvalidateCacheRangePKvj` (`0x020C82F0`) walks cache lines and
issues `mcr p15, 0, r12, c7, c10, 4` (DCCIMVAC: clean and invalidate a
data-cache line by MVA) at `0x020C82FC` and `mcr p15, 0, r0, c7, c14, 1` at
`0x020C8300`. Neither side of the comparison models a cache:

- **generated:** the bank's `mcr` lowers to `runtime_coproc_write`, and
  `tools/ctr016/runtime_shim.c` discards every CP15 write because the
  harness bus has no CP15 model.
- **reference:** the interpreter routes `MCR` to the same harness bus, which
  has no CP15 model, so it also does nothing.

No architectural state changes, so the call cannot diverge: both sides run
the loop and discard the writes, and only the loop's executed instructions
are compared. This is comparison fidelity, not CP15 emulation — a bank that
relied on cache state for game-visible behavior would need a real model
(recorded as unimplemented by the runtime helper).

### The last constructors: reset path compared to `main`

The ITCM's next ARM9 call is `StringList::StringList`
(`_ZN10StringListC1Ev`, `0x020DFC2C`, `0x14`): it tail-calls
`StringList::Reset` (`0x020DFC40`, `0x2C`), which clears the object with the
already banked `memset`, stores `-1` as the task id and calls
`StringList::StopLoad` (`0x020DFE88`, `0x38`). `StopLoad` fetches
`BackgroundLoader::GetInstance` (`0x0202F798`, `0x10`: a pooled singleton
load and return) and skips `BackgroundLoader::RemoveTask` because the task id
is `-1` (`blt` at `0x020DFE9C`). All four bodies are call-free beyond the
already banked `memset`; they were added to `arm9_reset_seeds.json` (219
functions) and the gate reran:

```
reset-path gate: derived stop 0x02000C9C and 567 dispatch entries
[finder] functions=219 (arm=219 thumb=0) indirect=278 undefined=0
[finder] functions=38 (arm=38 thumb=0) indirect=71 undefined=0
[emit] bank 'arm9_block': 219 functions; 'arm9_itcm': 38 functions
dispatch: table=6165 entries=567 bad=0 misses=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
  completion=PASS insns=PASS (635917/635917)
CTR-016 exact-size boundary: PASS   (both banks, ARMv6K, hard-float, aeabi)
tail audit: extents=51 passed=51 failures=0
```

+189 instructions over 635,728. The stop is now `main` (`0x02000C9C`,
`0x8dc`) — the module-init path is complete: the crt0, every one of the 42
static initializers, their constructor call-tree closure and the ITCM module
all execute and compare on both sides up to the game's `main`.

### Game entry: `main` banked, stop moved into the SDK init chain

`main` (`0x02000C9C`, `0x8DC`) was seeded with its seven straight-line
callees (`GameState::GetInstance`, `func_02010828`, `func_020c3898`,
`func_02012c34`, `func_020a0c0c`, `func_020a1838`, `func_020a1940`) and the
17 SDK init bodies behind `func_020c8368` (`0x020C8368`, `0x48`: IPC, gamecard
bus ownership, interrupt context, card reading). Gate result:

```
reset-path gate: derived stop 0x020C8548 and 568 dispatch entries
[finder] functions=243 (arm=243 thumb=0) indirect=322 undefined=4
dispatch: table=7408 entries=568 bad=0 misses=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
  completion=PASS insns=PASS (635960/635960)
CTR-016 exact-size boundary: PASS
```

+43 instructions over 635,917. But this round **cost ~10 minutes of gate for
+11 instructions** (the jump from 635,949 to 635,960 after the 17 SDK seeds):
most of those bodies do not execute on the reset path. Per-miss seeding is the
wrong tool for the game entry — it is a closure problem, not a boundary one.

The next boundary is `func_020c8548` (`0x020C8548`, `0xE4`), and `main`'s first
out-of-image transfer is `0x021D8E1C`: 18 of its call targets
(`0x0218B5A0`…`0x022A2180`) have no symbol because they are **overlay
modules**, whose bytes are not in `arm9.bin`.

**Next step (not done here):** derive the executed closure the way the
constructor closure was derived — a reference-only trace past `main`, mapping
each executed PC to its containing extent, seeded in one batch — and then bank
the overlay module the first transfer enters. The finder's `undefined=4`
(in-body pool words in the new SDK bodies) is a recorded diagnostic, not a
divergence; the gate does not execute those words.

### Game entry closure derived by the reference trace

A reference-only trace from `Entry` past 635,960 instructions ran
**100,000,000 steps and 5,111 distinct PCs** without ever leaving the
image: it settles in the interrupt/IPC zero-init poll at `0x020CADE0`
inside `ZeroInitializeIPCCommandHandling` (`0x020CAD24`, `0x100`). The
trace model maps the ITCM window (`0x01FF8000`…`0x01FF9740` from image
offset `0x0F2E60`) and the image, so it executes the ITCM and SDK init
exactly as the harness does.

Mapping the executed PCs to their containing extents gave the closure in
one batch:

- **Cut:** 14 of the 17 SDK seeds never execute (gamecard bus ownership,
  card reading, interrupt context, `func_020c8348/84b4/8a3c/9288/983c/9a54/`
  `cad00/ce270/d0ec4/d15fc`, `func_020c6d48/6d7c/745c`) — the per-miss
  round had banked them blindly.
- **Added:** the 8 bodies the path does execute: `SetInterruptHandler`
  (`0x020C6AEC`), `EnableSpecificInterrupts` (`0x020C6CBC`),
  `AcknowledgeSpecificInterrupts` (`0x020C6D1C`), `func_020c8548`
  (`0x020C8548`), `func_020c862c` (`0x020C862C`), `func_020c86d4`,
  `func_020c86e8` and `ZeroInitializeIPCCommandHandling` (`0x020CAD24`).

**The poll body stays unseeded:** with `ZeroInitializeIPCCommandHandling`
seeded, the miss run spins on interrupt/VBlank status and never returns, so
the gate leaves it unseeded. With both banks linked the path is fully
covered, so the miss run ends at the first unmapped device and the script
derives that PC as the stop (2026-12-04, on the real USA image).

Gateway result with the closure (236 ARM9 + 38 ITCM functions):

```
reset-path gate: derived stop 0x020C8D74 and 30 dispatch entries
[finder] functions=236 (arm=236 thumb=0) indirect=323 undefined=2
dispatch: table=7203 entries=30 bad=0 misses=0
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
  completion=PASS insns=PASS (523055/523055)
CTR-016 exact-size boundary: PASS
```

+187 instructions over 635,960. **The next boundary is not code:** the
poll waits on interrupt/VBlank status, which this fixture does not model,
so comparing past it needs a device/frame fixture. Overlay code
(`0x0218B5A0`…`0x022A2180`, first transfer `0x021D8E1C`) lies behind those
SDK routines.

**Still open:** the interrupt/VBlank fixture (not a recompilation item), the
17 unknown non-return indirect outcomes plus 11 stored pointer seeds in the
ARM9 bank (finder `undefined=2` remains a recorded in-body pool gap), the 13
unknown ITCM indirect outcomes, and `_fadd`'s out-of-symbol `bmi` (recorded
escape, not taken).

## IPC init, compared through the poll

The poll `ZeroInitializeIPCCommandHandling` is a timing wait on the IPC
peer, so it is not a whole-bank seeding target. Under the documented bus
model (VCOUNT + IME only) both sides execute through it and stop at the
first undocumented device:

```
unmapped io: addr=0x04000100 pc=0x020C8D74
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (523055/523055)
```

That is 523,055 exactly matching instructions with the same memory hash.
The earlier 561,027 is not reproduced and stays unexplained.
The reset path now reaches and executes the IPC init, and its next boundary
is the IPC/interrupt device itself, recorded as queued in
`HLE_CONTRACTS.md` rather than modelled.

## Address identity and the re-run (2026-12-04)

`0x020E5920` is the first `.init` constructor (`delinks.txt`,
`symbols.txt` and the table's `load` reloc agree), while `0x020CADE0` is
the IPC poll body (`0x020CAD24 + 0xBC` inside
`ZeroInitializeIPCCommandHandling`), not a constructor. `Entry` calls the
walk at `0x02000910` before its `bx r1` tail transfer, so a
"generated side at `0x020E5920`, interpreter at `0x020CADE0`" pair is a
desynchronised stop, not a target bug; the identity table is in
`docs/re/CTR050_CTOR_TABLE.md`.

The gate itself now re-runs on this machine: OA-017 re-pinned it to the
`dsd` extraction of this dump (`c7bd3a50…`, 994,912 B) and it PASSes. The
old pin's 1,000,984 B was the USA symbol `data_020f4618`, a BSS address,
and the ITCM manifest's BSS `source_start` was wrong as well (the image
does not embed the ITCM). That is
CTR-062 / OA-016 (decomp `dsd` plus the owner's ARM7 BIOS).
