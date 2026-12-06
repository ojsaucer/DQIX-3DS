# CTR-050 — the constructor table at `0x020EEB18`

Status: **static survey, read-only** (2026-12-03), plus the address identity
and the re-run blocker (2026-12-04). Depends: CTR-050. Names, addresses and
sizes only; no game bytes, no bank changes.

## Address identity (2026-12-04)

The pinned manifests settle what each address is, so the earlier note ("the
generated side dispatches to `0x020E5920`, the interpreter runs
`0x020CADE0`") is not a constructor disagreement:

| address | manifest evidence | what it is |
|---|---|---|
| `0x020E5920` | `delinks.txt` `.init start:0x020e5920`; `symbols.txt` `__sinit_020e5920 kind:function(arm,size=0xa8)`; `relocs.txt` `from:0x020eeb18 kind:load to:0x020e5920` | the **first constructor**, and exactly what the table's first word resolves to |
| `0x020EEB18` | `symbols.txt` `.p__sinit_020e5920 kind:data(word)` | the pointer at the head of the table `Entry` walks |
| `0x020CADE0` | `symbols.txt` `_Z37InitializeInterProcessorCommunicationv` at `0x020cad18` size `0xc`; `relocs.txt` `from:0x020cad20 kind:load to:0x020cad24` | **not a constructor**: `0x020CAD24 + 0xBC`, i.e. inside `ZeroInitializeIPCCommandHandling`, the IPC poll |

`Entry` reaches the walk at `0x02000910` (`bl 0x0200EDC8`) and only then
transfers by `bx r1` to `0x02000C9C` at `0x0200092C`, while the IPC init
sits later in the SDK chain (the gate's own stop once advanced from `main`
into `0x020C8548`). A run that places the generated side at the first
constructor and the interpreter at the poll is therefore describing two
different points of the same path, not two different constructors; the
note is stale relative to the 2026-12-03 stop at `0x020CAD24`
(636,147/636,147 with 578 dispatch entries).

## The gate re-runs on this machine (2026-12-04)

The gate was re-pinned to the real USA image (OA-017, `c7bd3a50…`,
994,912 B) and PASSes here: 236 ARM9 + 38 ITCM banked functions, derived
stop `0x020C8D74`, 30 dispatch entries from the 7,203-word table, and
523,055 instructions compared with all checks PASS. The image comes from
`dsd` v0.12.1 with no BIOS (CTR-070), so the earlier "needs the owner's
ARM7 BIOS" route is withdrawn. The stored ARM9 region (`62bf5719…`) is
still not the gate's input — the gate uses the extracted image — and the
old pin's 1,000,984 B was 0x17B8 inside BSS (`data_020f4618`). The
recorded 561,027 instructions are not reproduced and stay unexplained.

## Method

`Entry` calls the NitroSDK walk at `0x02000EDC8`, which reloads `r4` from
`0x02000EDF0` -> `0x020EEB18` and calls each non-zero word until the zero
terminator. Reading 42 words at `0x020EEB18` gives
`0x020E5920` … `0x020E68F4`, then `0x00000000` at `0x020EEBC0`, matching the
record in `CTR050_RESET_CLOSURE.md`.

Commands (Windows paths via `cygpath -w`, image at `0x02000000`):

```
objdump -D -b binary -m arm --adjust-vma=0x02000000 \
  --start-address=0x0200edc8 --stop-address=0x0200edf4 arm9.bin   # the walk
objdump -D -b binary -m arm --adjust-vma=0x02000000 \
  --start-address=0x020e5900 --stop-address=0x020e6980 arm9.bin   # the bodies
```

Each entry was decoded only up to its first return (`pop {…, pc}`, `bx`, `mov
pc`, `ldm…pc`), and its calls were scanned in that window (at most the first
12 instructions). A literal pool was recorded when an `ldr rX, [pc, #imm]`
target lies after the first return and still inside the pinned size.

## The 42 entries

`bank` is the current 17-function reset bank. "calls" are direct `bl` targets in
the scanned window; a veneer's callee is the first word in its own pool.

All 42 entries are now **banked** in `tools/ctr016/arm9_reset_seeds.json`,
together with entry 1's constructor `func_0201c014` (`0xd4`) and the
constructor call-tree closure they execute. Each entry is pinned at its
recorded size by `symbols.txt` in both references (rows 8 and 11 by the
matching `delinks.txt` instead), and each keeps its in-extent literal pool
as a recorded post-return or post-branch exclusion; the four dotted symbols
are sanitized by `.` -> `_` in the seed names. All 42 entries execute and
compare: entry 40 (`0x020E6790`) passes `func_01ff96d4` (`0x01FF96D4`) to
`__cxa_vec_ctor`, the ITCM module is banked as a second image, and its
constructor and ITCM callees (including the `StringList` constructor closure)
execute and compare. The gate stop is now `main` (`0x02000C9C`, 0x8dc),
the end of module init; `main` is now banked and the stop advanced into
the SDK init chain (`0x020C8548`, 635960/635960). The bank column below
records the survey state (17 functions), not the current seed count (236
ARM9 + 38 ITCM).

| # | entry | symbol | size | bank | first insn | calls / veneer callee | pool (after return) |
|---:|---|---|---:|:--:|---|---|---|
| 0 | `0x020E5920` | `__sinit_020e5920` | `0xa8` | yes | `push {r3, lr}` | `_fadd` ×3 | `0x020E59B4`–`0x020E59C7` |
| 1 | `0x020E59C8` | `__sinit_020e59c8` | `0xac` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E5A60`–`0x020E5A73` |
| 2 | `0x020E5A74` | `__sinit_020e5a74` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E5AF4`–`0x020E5AFB` |
| 3 | `0x020E5AFC` | `__sinit_020e5afc` | `0x2c` | no | `push {r3, lr}` | `func_02028c8c`, `__register_global_object` | `0x020E5B1C`–`0x020E5B27` |
| 4 | `0x020E5B28` | `__sinit_020e5b28` | `0x50` | no | `push {r3, lr}` | `func_0202c794`, `__register_global_object`, `func_0202c7bc` | `0x020E5B60`–`0x020E5B77` |
| 5 | `0x020E5B78` | `__sinit_020e5b78` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E5BF8`–`0x020E5BFF` |
| 6 | `0x020E5C00` | `__sinit_020e5c00` | `0x2c` | no | `push {r3, lr}` | `func_0203a878`, `__register_global_object` | `0x020E5C20`–`0x020E5C2B` |
| 7 | `0x020E5C2C` | `__sinit_020e5c2c` | `0x2c` | no | `push {r3, lr}` | `func_0203c73c`, `__register_global_object` | `0x020E5C4C`–`0x020E5C57` |
| 8 | `0x020E5C58` | `__sinit_020e5c58` | `0x90` | no | `push {r3, lr}` | `_fadd` ×3 | `0x020E5CDC`–`0x020E5CE7` |
| 9 | `0x020E5CE8` | `__sinit_020e5ce8` | `0x14` | no | `ldr ip, [pc, #4]` | veneer -> `func_020404ac` (`0x14`) | `0x020E5CF4`–`0x020E5CFB` |
| 10 | `0x020E5CFC` | `__sinit_020e5cfc` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E5D7C`–`0x020E5D83` |
| 11 | `0x020E5D84` | `__sinit_020e5d84` | `0x14` | no | `ldr ip, [pc, #4]` | veneer -> `func_020466d0` (`0x14`) | `0x020E5D90`–`0x020E5D97` |
| 12 | `0x020E5D98` | `__sinit_LightingManager.cpp` | `0x94` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E5E20`–`0x020E5E2B` |
| 13 | `0x020E5E2C` | `__sinit_020e5e2c` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E5EAC`–`0x020E5EB3` |
| 14 | `0x020E5EB4` | `__sinit_020e5eb4` | `0x2c` | no | `push {r3, lr}` | `func_02058704`, `__register_global_object` | `0x020E5ED4`–`0x020E5EDF` |
| 15 | `0x020E5EE0` | `__sinit_020e5ee0` | `0x2c` | no | `push {r3, lr}` | `func_0205ec2c` (`0x4`), `__register_global_object` | `0x020E5F00`–`0x020E5F0B` |
| 16 | `0x020E5F0C` | `__sinit_020e5f0c` | `0x90` | no | `push {r3, lr}` | `_fadd` ×3 | `0x020E5F90`–`0x020E5F9B` |
| 17 | `0x020E5F9C` | `__sinit_020e5f9c` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E601C`–`0x020E6023` |
| 18 | `0x020E6024` | `__sinit_020e6024` | `0x14` | no | `ldr ip, [pc, #4]` | veneer -> `func_020709b4` (`0x14`) | `0x020E6030`–`0x020E6037` |
| 19 | `0x020E6038` | `__sinit_020e6038` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E60B8`–`0x020E60BF` |
| 20 | `0x020E60C0` | `__sinit_020e60c0` | `0x20` | no | `ldr ip, [pc, #12]` | veneer -> `_Z12CreateRandomP6RandomPKch` (`0x020741DC`, `0x2c`), args `r0=0x02108DDC r1=0x020F0D66 r2=1` | `0x020E60D4`–`0x020E60DF` |
| 21 | `0x020E60E0` | `__sinit_020e60e0` | `0x18` | no | `ldr r0, [pc, #12]` | none (small setter: load, `ldr r1,[r0,#20]`, `add`, `str`, `bx lr`) | `0x020E60F4`–`0x020E60F7` |
| 22 | `0x020E60F8` | `__sinit_020e60f8` | `0x2c` | no | `push {r3, lr}` | `func_02079fc8`, `__register_global_object` | `0x020E6118`–`0x020E6123` |
| 23 | `0x020E6124` | `__sinit_AtmosphericEffect.cpp` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E61A4`–`0x020E61AB` |
| 24 | `0x020E61AC` | `__sinit_LightingInfo.cpp` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E622C`–`0x020E6233` |
| 25 | `0x020E6234` | `__sinit_020e6234` | `0x2c` | no | `push {r3, lr}` | `_ZN24LootableContainerManagerC1Ev`, `__register_global_object` | `0x020E6254`–`0x020E625F` |
| 26 | `0x020E6260` | `__sinit_020e6260` | `0x2c` | no | `push {r3, lr}` | `func_0207ddf0`, `__register_global_object` | `0x020E6280`–`0x020E628B` |
| 27 | `0x020E628C` | `__sinit_020e628c` | `0x14` | no | `ldr ip, [pc, #4]` | veneer -> `func_0208b508` (`0x40`) | `0x020E6298`–`0x020E629F` |
| 28 | `0x020E62A0` | `__sinit_020e62a0` | `0x14` | no | `ldr ip, [pc, #4]` | veneer -> `func_0208e870` (`0x14`) | `0x020E62AC`–`0x020E62B3` |
| 29 | `0x020E62B4` | `__sinit_020e62b4` | `0x2c` | no | `push {r3, lr}` | `func_0208f4bc`, `__register_global_object` | `0x020E62D4`–`0x020E62DF` |
| 30 | `0x020E62E0` | `__sinit_020e62e0` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E6360`–`0x020E6367` |
| 31 | `0x020E6368` | `__sinit_020e6368` | `0xb8` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E6408`–`0x020E641F` |
| 32 | `0x020E6420` | `__sinit_020e6420` | `0xdc` | no | `push {r3, lr}` | `__cxa_vec_ctor` (`0xb0`) | `0x020E64B8`–`0x020E64FB` |
| 33 | `0x020E64FC` | `__sinit_020e64fc` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E657C`–`0x020E6583` |
| 34 | `0x020E6584` | `__sinit_020e6584` | `0x88` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E6604`–`0x020E660B` |
| 35 | `0x020E660C` | `__sinit_020e660c` | `0x94` | no | `push {r3, lr}` | `_fadd` ×2 | `0x020E6698`–`0x020E669F` |
| 36 | `0x020E66A0` | `__sinit_020e66a0` | `0x5c` | no | `push {r3, lr}` | `_ZN10KeyManagerC1Ev`, `__register_global_object`, `_ZN10TouchInputC1Ev` | `0x020E66E0`–`0x020E66FB` |
| 37 | `0x020E66FC` | `__sinit_020e66fc` | `0x14` | no | `ldr ip, [pc, #4]` | veneer -> `func_020d806c` (`0x14`) | `0x020E6708`–`0x020E670F` |
| 38 | `0x020E6710` | `__sinit_GPC.cpp` | `0x6c` | no | `stmfd sp!, {lr}` | `_ZN21VersionedGPCSignatureILi0EEC1Ev`, `_ZN12GPCSignatureC2ERKS_` | `0x020E676C`–`0x020E677B` |
| 39 | `0x020E677C` | `__sinit_020e677c` | `0x14` | no | `ldr ip, [pc, #4]` | veneer -> `func_020dbc48` (`0x14`) | `0x020E6788`–`0x020E678F` |
| 40 | `0x020E6790` | `__sinit_020e6790` | `0x164` | no | `push {r3, lr}` | `__cxa_vec_ctor` (`0xb0`) | `0x020E6888`–`0x020E68F3` |
| 41 | `0x020E68F4` | `__sinit_020e68f4` | `0x38` | no | `push {r3, lr}` | `__cxa_vec_ctor` (`0xb0`), `func_020466d0` (`0x14`) | `0x020E6920`–`0x020E692B` |

## Aggregates

- **42 entries**: 1 banked (`__sinit_020e5920`), **41 unbanked**.
- **18 entries** call only in-bank functions: `_fadd` (bank) and/or
  `__register_global_object` (bank).
- **15 entries** have at least one direct unbanked call.
- **9 entries** have no direct `bl` in the scanned window: **8 tail-call
  veneers** (callee loaded from their own pool) and 1 small setter
  (`__sinit_020e60e0`).
- **Distinct call targets: 19** (direct). **Shared helpers:** `_fadd`
  `0x0200B9BC` (`0x21C`) appears in all 42 entries (42 call sites, banked);
  `__register_global_object` `0x0200EFD0` (`0x20`) 12 sites (banked);
  `__cxa_vec_ctor` `0x0200EE94` (`0xB0`) 3 sites (unbanked).
- **Veneer callees: 8 distinct**, all labelled: `func_020404ac` (`0x14`),
  `func_020466d0` (`0x14`), `func_020709b4` (`0x14`),
  `_Z12CreateRandomP6RandomPKch` (`0x020741DC`, `0x2C`),
  `func_0208b508` (`0x40`), `func_0208e870` (`0x14`),
  `func_020d806c` (`0x14`), `func_020dbc48` (`0x14`).
- **Union of direct and veneer targets: 26**, of which **24 are outside the
  current bank** (`_fadd` and `__register_global_object` are the only banked
  ones; `func_020466d0` appears both as a direct call at 41 and a veneer
  callee at 11).
- **No target is unlabelled**: every direct call and every veneer callee has a
  symbol at its exact address. The unlabelled words in the veneer pools are
  arguments (`0x0210xxxx`, `0x0214xxxx`), i.e. addresses outside this ARM9
  image (overlay RAM), not call targets.
- **Every one of the 42 entries has a post-return literal pool inside its
  pinned size** (column 8). The parent's existing exclusions match three of
  them exactly: `__sinit_020e5920` `0x020E59B4`–`0x020E59C7`,
  `__register_global_object` `0x0200EFEC`–`0x0200EFEF`, and
  `func_0200f3a4`'s `0x0200FABC`–`0x0200FAD3`.

## What this means for planning

The remaining 41 initializers are **not one chain**: they do not call each
other. Each is its own leaf that calls 1–3 constructors, so the closure is
**41 separate closures that share a few helpers**:

- `_fadd` and `__register_global_object` are already banked; 18 entries need
  nothing else for their first-12 window.
- The shared unbanked helper is `__cxa_vec_ctor` (`0xB0`), needed by 3 entries
  (32, 40, 41); it will itself call more code, so it is a small sub-closure.
- The rest are 15 direct constructor/function targets plus 8 veneer callees,
  all labelled and each used 1–2 times. Most are tiny (`0x4`–`0x5C`), so the
  cost is in breadth, not depth.
- The 8 veneers are important for the emitter: they are `ldr ip; …; bx ip`
  bodies whose callee is a *literal* in their own pool. The finder sees the
  `bx ip` as an indirect transfer (`indirect` count), not as a direct call, so
  the bank must either record them as escapes with their pool target or seed
  them so the dispatch resolves. Their pools must also be excluded from code
  like any other post-return tail.

## What this survey did not determine

- **Calls beyond the scanned window.** Direct calls were read only in the first
  12 instructions (or up to the first return). Deeper calls, calls after a
  branch, and calls inside `__cxa_vec_ctor`/constructors were not walked, so
  19/8/26 are **lower bounds** on the closure.
- **Veneer argument semantics.** The second loaded word in each veneer
  (`0x0210xxxx`, `0x0214xxxx`) points outside this ARM9 image; whether it is
  an object address, a string, or another code pointer is not determined here.
- **Pool boundaries.** A pool range is "from the first literal load target
  after the return to the last one seen", not a proven extent: some entries
  may have extra trailing words (`__sinit_020e5920`'s recorded exclusion is
  `0x020E59B4`–`0x020E59C7`, matching this range exactly), and the pinned
  size is what defines the end, not the body.
- **Undefined words and indirect outcomes.** This survey did not decode for
  `is_undefined`; the finder's `undefined`/`indirect` counters remain the
  authority (see `CTR050_RESET_CLOSURE.md`, where
  `func_0200f3a4`'s pool word was the only undefined one).
- **Whether any initializer is unreachable** from the walk's runtime path, and
  the order the game actually registers them; only the table order is known.
