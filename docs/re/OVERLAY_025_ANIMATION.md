# Overlay 025 — what it is, and why its animation-speed hook is not presentation-only

Status: **analysis plus an implemented, disabled prototype** (static, on the
owner's USA images). The hook in §7 exists in `src/core/anim_speed.{c,h}` and
is off; no factor has been run, there is no runtime verification and no
measurement. The §4–§6 finding stands — the animation clock is a different
field from the simulation clock — but the stronger claim that scaling it is
presentation-only is **refuted** in §10: animation completion is derived from
this clock and battle actor states advance on it. Treat every claim below as
"verified from the image bytes and the decompilation references" unless a
section says otherwise.

Scope: the queued prototype *battle acceleration through overlay 025 and
per-object animation speed*. This record answers three questions with
evidence: what overlay 25 contains, where animation time is actually advanced,
and which knob can be scaled without changing simulation. The answer to the
third is that none of the candidate knobs is proven not to change it (§10).

## 1. Overlay identity

| Field | Value |
|---|---|
| Table id | 25 (`ov025.bin`, FAT file_id 25, compressed) |
| Load base | `0x021D8A40` |
| `code_size` | 93,984 B (`0x16F20`) |
| `bss_size` | 128 B |
| Ctor range | `0x021EF398..0x021EF3A8` |
| Functions (decomp symbol map) | 304, all named `func_ov025_*` — no semantic names |
| Sections (decomp `delinks.txt`) | `.text 0x021D8A40..0x021EEEA0`, `.rodata ..0x021EF200`, `.init ..0x021EF398`, `.ctor ..0x021EF3A8`, `.data 0x021EF3C0..0x021EF960`, `.bss 0x021EF960..0x021EF9E0` |

The base address is not unique: table entry 23 also loads at `0x021D8A40`, so
overlays 23 and 25 are mutually exclusive residents of one slot. Nothing here
examines overlay 23.

## 2. What overlay 25 is (evidence from its call profile)

Disassembling the raw image at its load base and resolving every `bl`/`blx`
target against `config/usa/arm9/symbols.txt` gives **2,711 direct calls to 562
targets**. The call profile is not ambiguous about the overlay's role:

| Callee | Calls | What it implies |
|---|---:|---|
| `GameState::GetInstance` | 109 | shared game state |
| `GameState::GetCombatantByIndex` | 83 | **combatants**, not map objects |
| `GameState::GetGameObjectByIndex` | 44 | scene objects |
| `Object3D::GetRadius` / `GetHeight` | 39 / 25 | actor placement against the floor |
| `Object3D::MaybeSetRegularAnimation` | 22 | per-actor animation selection |
| `GameState::GetEffectiveDeltaTime` | 20 | per-frame movement/pacing |
| `Object3D::SetCurrentAnimationTime` | 3 | animation seeking |
| `Object3D::HasAnimationStopped` | 3 | waiting for an animation |
| `Object3D::SetAnimationPlaybackSpeed` | 2 | per-actor speed (always `0x1000`, see §6) |
| `Object3D::HasAnimationReachedEnd` | 2 | waiting for an animation |
| `Object3D::IsTransitioningAnimations` | 1 | waiting for a blend |

It also calls into two co-resident slots (`0x0215FD90..0x02160F20`, the
`0x021536E0` region = overlays 0–6; and `0x021820BC`, `0x0218B5B0`, the
`0x0218B5A0` region = overlays 17/20), so it is one layer of a multi-overlay
scene rather than self-contained.

**Conclusion.** Overlay 25 is the battle scene's *actor choreography*: it
picks animations, positions actors, and polls completion. It is not the
animation kernel, and it is not where combat arithmetic happens — the
decompilation places the latter in the main image and overlay 24
(`src/Combat/Main/*`, `src/Combat/Overlay_24/GetAttackBaseDamage.cpp`, with
`src/Combat/Overlay_0` present as well).

The premise that overlay 25 "holds battle animation logic" therefore needs
narrowing: it holds *animation selection and waiting*, not the advance.

## 3. Where animation time comes from (instruction-level)

`GameState::CalculateDeltaTime(uint64_t)` — `0x02010150`, 0xB8 bytes — is the
single producer of every clock the game uses. Decoded from the image:

| Address | Instruction (decoded) | Field written |
|---|---|---|
| `0x02010168`/`0x02010174` | `ldr`/`str` at `+0x3C8`→`+0x3C4` | `numTicks_ = currentNumTicks_` |
| `0x02010178`/`0x0201017C` | clear `+0x3C8` | `currentNumTicks_ = 0` |
| `0x02010188..0x02010190` | `cmp #3` / `movhi` / `strhi` | `numTicks_` clamped to 3 |
| `0x020101A0` | `bl` `0x0200CEDC` with divisor `#1000` | `trueDeltaTime_ (+0x3B8)` at `0x020101A4` |
| `0x020101A8..0x020101D4` | `_fflt`/`ldrsh +0x3BC`/`_fdiv 4096.0f`/`_fmul`/`_ffix` | `effectiveDeltaTime_ (+0x3B4)` at `0x020101D4` |
| `0x020101D8..0x020101F4` | `_fflt`/`_fdiv 17.0f`/`_fmul 4096.0f`/`_ffix` | `animationDeltaTime_ (+0x3C0)` at `0x020101F4` |

Float literals: `4096.0f = 0x45800000` (pool at `0x02010200`), `17.0f =
0x41880000` (pool at `0x02010204`), microsecond cap `50000 = 0x0000C350`
(pool at `0x020101FC`).

Accessors are one-liners, and they are the named interface to these fields:

| Function | Address | Body |
|---|---|---|
| `GetEffectiveDeltaTime` | `0x02010208` | `ldr r0,[r0,#0x3B4]; bx lr` |
| `GetTrueDeltaTime` | `0x02010210` | `ldr r0,[r0,#0x3B8]; bx lr` |
| **`GetAnimationDeltaTime`** | **`0x02010218`** | `ldr r0,[r0,#0x3C0]; bx lr` |
| `GetTickCount` | `0x02010220` | `ldr r0,[r0,#0x3C4]; bx lr` |
| `SetGameSpeed` | `0x02010228` | `strh r1,[r0,#0x3BC]; bx lr` |
| `GetGameSpeed` | `0x02010234` | `ldrsh r0,[r0,#0x3BC]; bx lr` |

Two details worth recording because they contradict the decompiled header:
`gameSpeed_` at `+0x3BC` is stored and loaded as a **signed halfword**
(`0x1000` = 1.0 with 12 fractional bits, so ~8.0 max), while
`GameState.h` declares it `fix32_t`; and the "clone" `_v0`/`_v1` advance
functions both consume `GetAnimationDeltaTime`, not `GetEffectiveDeltaTime`.

`animationDeltaTime_` has **two writers**, both inside `GameState`'s timing
group and both visible in the image:

| Writer | Address | Value written |
|---|---|---|
| default initializer `func_02010124` | `0x02010148` (`str r1,[r0,#0x3C0]`) | `0x2000` (0.5 in fix4.12), alongside `effective/true = 33 ms`, `gameSpeed_ = 0x1000`, `numTicks_ = 2` |
| `CalculateDeltaTime` | `0x020101F4` (`str r0,[r4,#0x3C0]`) | `4096 * effective / 17`, every frame |

Only one reader is a call target: the getter at `0x02010218`. A word-encoding
scan (ARM `LDR`/`STR` immediate, offset `0x3C0`, byte transfers excluded) over
the whole main image finds exactly three real field accesses — the two stores
(`0x02010148`, `0x020101F4`) and the getter load (`0x02010218`); the other
matches are PC-relative literal loads (`Rn=15`) or stack slots (`Rn=13`), and
the `0x020160A8` site this record previously listed is `ldrne r1,[pc,#0x3C0]`,
not a field read. Overlays 12 and 31 do have nine accesses through other base
registers (ov12: two stores, four loads; ov31: two stores, one load). Offset
equality cannot establish that those bases point at `GameState`: ov31 writes
`+0x3B4`, `+0x3B8`, `+0x3BC`, `+0x3C0` and `+0x3C4` in one run, which looks
like a *different* timing structure with the same layout. The consumer counts
below are call-graph counts; direct field reads are recorded as unproven, not
as absent.

## 4. Where animation is actually advanced

The advance lives in the main image, not in any overlay:

`Object3D::AdvanceEffects` (`0x02034D20`) → `Object3D::AdvanceAnimations`
(`0x02034E38`) → `object3DsData.advanceProcs[animationType]`, i.e.
`AdvanceAnimations_v0` (`0x02034E90`) or `_v1` (`0x02035178`).

`_v0` computes, per animation record, a step of

```
step = FIX32_MULTIPLY(FIX32_MULTIPLY(record->frameRate, animationDeltaTime),
                      animationPlaybackSpeed_)
```

and then advances or retreats `animationTime_` by it, wrapping at
`record->startTime`/`endTime` and setting `animationEnded_` /
`animationReachedEnd_`. `AdvanceEffects` also runs the playback-speed
transition (`animationPlaybackSpeed_` → `targetAnimationPlaybackSpeed_` over
`animationPlaybackSpeedTransitionRemainingTicks_`), driven by
`GetEffectiveDeltaTime`, before calling `AdvanceAnimations`.

Direct callers: **12 call sites for `AdvanceEffects`, all in the main image**
(`0x02016FF4`, `0x0203347C`, `0x02035F34`, `0x02040F2C`, `0x020412B4`,
`0x020470D8`, `0x020470E4`, `0x02052B10`, `0x02059A1C`, `0x02059E84`,
`0x0205A0C8`, `0x0208F560`), and three for `AdvanceAnimations`
(`0x02034E28` inside `AdvanceEffects` itself, `0x02038744`, `0x0203875C`).

A byte scan of every `bl` encoding in the main image and in all 35 overlay
images found **zero** calls to `0x02034D20` or `0x02034E38` from any overlay —
and overlay 25 on its own was fully disassembled and resolved (2,711 calls,
no target in that set). So the battle overlay never advances animation itself;
the shared per-frame update does, using the delta the game state publishes.

## 5. Blast radius of each clock (consumer counts)

| Clock | Main image | Overlays | Reading |
|---|---:|---|---|
| `GetEffectiveDeltaTime` (`0x02010208`) | 29 | 52 calls: ov000 1, ov001 1, ov002 1, ov003 6, ov006 1, ov017 17, ov020 2, ov023 3, ov025 20 | the simulation/pacing clock: movement, AI pacing, alpha/no-texture timers, playback-speed transitions |
| `GetAnimationDeltaTime` (`0x02010218`) | 4 | 0 | animation advance — and the completion flags battle states wait on (§10) |
| `SetGameSpeed` (`0x02010228`) | 0 | 4: ov000 3, ov025 1 | the game's own global speed knob |

The asymmetry is real but it is not a presentational guarantee:
`animationDeltaTime_` is served by one getter with four callers, all in the
main image (two `Object3D` advance paths, `Animation3D::AdvanceTimer` and an
actor locomotion blend — §10), while the effective-delta clock is read from 81
sites in the image and nine overlays.

## 6. The knobs, and which are presentational

| Knob | Location | Unit / default | Consumers | Presentational? |
|---|---|---|---|---|
| `gameSpeed_` | `+0x3BC`, `SetGameSpeed 0x02010228` | fix4.12 in int16, `0x1000` = 1.0 | multiplies `effectiveDeltaTime_` → **every** effective-delta consumer, in every overlay | **No.** Changes turn/action pacing, timers, AI cadence with animation |
| `animationDeltaTime_` | `+0x3C0`, written by the frame clock at `0x020101F4` (plus the default initializer) | fix4.12, `4096 * effective / 17` | `Object3D::AdvanceAnimations_v0/v1`, `Animation3D::AdvanceTimer`, actor locomotion blend | **No (§10).** Moves animation time *and* the completion flags the battle state machine advances on |
| `Object3D::animationPlaybackSpeed_` | `Object3D` field, `SetAnimationPlaybackSpeed 0x02037620` | fix4.12, `0x1000` = 1.0, plus target + transition-ticks fields | per-object animation step (§4) | **Yes**, per actor |
| `Animation3D::playbackSpeed_` | decompiled wrapper, `AdvanceTimer` | fix32, `1<<12` = 1.0 | standalone model animations using the `Animation3D` wrapper, not the BCFG character path | Yes, but a different path |

Evidence that the per-object knob is a plain multiplier the game itself
treats as state, not simulation: overlay 25 calls
`Object3D::SetAnimationPlaybackSpeed` twice, at `0x021DCAB4` and
`0x021E2A88`, both with `r1 = 0x1000` and `r2 = 0` — i.e. it *resets* the
actor to 1.0× with no transition at specific state changes. `SetGameSpeed`
is likewise called by overlay 25 at `0x021DB438` with `0x1000`
(`0x021DB43C`), i.e. battle entry sets the global speed back to 1.0.

## 7. Prototype (implemented, disabled)

**Hook A — scale the animation clock where it is stored.** Implemented in
`src/core/anim_speed.{c,h}`, configured with a zero address at start-up and
never given a factor; §10 is why. Scale the value `CalculateDeltaTime` writes at `0x020101F4`:
`animationDeltaTime_ = (raw * factor + 0x800) >> 12`, with `factor = 0x1000`
as the identity default held in one place (config constant / build-time
define). Justification: this field is written only by the frame clock and the
one-time default initializer, and every consumer of it is animation advance;
nothing in `CalculateDeltaTime`'s other stores changes, so
`effectiveDeltaTime_` — read from 29 call sites in the image and 52 in nine
overlays — is untouched.

Scaling at the write rather than at `GetAnimationDeltaTime` is deliberate:
the getter has only four call sites, but §3 could not rule out a direct
`+0x3C0` read from another base register, and a getter-only hook would miss
it. Scaling the stored value covers both access paths by construction. If
the port later proves (by base-register tracking or by covering every
`GameState` accessor in its HLE layer) that nothing reads the field directly,
the cheaper getter hook is equivalent — but that proof is a precondition, not
an assumption.

Implementation notes:
- keep the multiply in 64-bit and saturate to `int32_t`; fix4.12 values here
  are ~`0x0F00` at 16 ms, so 3× is far from overflow, but a clamp costs
  nothing and keeps a bad factor from wrapping animation time backwards;
- factor `1.0` must be bit-identical to the unpatched game (the identity
  path has to be the default, so a regression cannot be blamed on the hook);
- the hook assumes `+0x3C0` is animation time everywhere it is read. That is
  established for the getter path (four call sites, all `Object3D`), not for
  the unexplained direct accesses in §9; if those turn out to belong to a
  different structure, they are unaffected by definition, and if they are
  `GameState` reads they are exactly what this hook is meant to scale — but
  the identity path must still be proven bit-identical against an unpatched
  run before the factor is turned up.

**Hook B — per-object speed, for opt-in granularity.**
Wrap `SetAnimationPlaybackSpeed` (`0x02037620`) and multiply the requested
speed. Because overlay 25 resets actors to `0x1000` in two places (§6), a
*global* multiplier applied at the setter would be undone at exactly those
resets; use Hook A for a global factor, and Hook B only where a specific
actor or clip should be faster (for example excluding a hit-reaction clip).

**Do not use `gameSpeed_`.** It is tempting because `SetGameSpeed` exists and
is already called in battle, but it scales the clock that the whole game
paces itself by; that is a simulation change, not a presentation one, and it
would also invalidate any timing comparison the port later makes.

## 8. Verification plan for the prototype

1. **Static preconditions** (re-check at implementation time, since §3 leaves
   one open question): the two writers of `+0x3C0` are both inside the frame
   clock; no proven direct reader outside the getter path; identity factor
   bit-identical; and the default value written by `func_02010124` is not
   left scaled in a way that changes the first frame of a scene.
2. **Host unit tests** for the scale helper in the project's existing style:
   identity (`0x1000` in, same out), 1.5× and 3× rounding, saturation at
   `INT32_MAX`, and a negative/zero factor rejected rather than producing
   backwards animation.
3. **Guest-level equivalence**: run the same scripted battle in the ctr016
   harness twice, identity vs 2×, and compare state **at action boundaries** —
   combatant HP/MP, damage values, turn order, RNG state, tick counts — not at
   frame counts, because faster animation necessarily changes how many frames
   elapse. Only the animation fields and wall-clock duration may differ. This
   step is the precondition for enabling Hook A and has not been run; §10 now
   predicts that state durations will differ, so it must show the differences
   stop at presentation.
4. **Hardware**: measure time-to-action-complete on the console with the
   device, launch type, memory/clock mode and build ID recorded. An emulator
   run never satisfies the performance gate; it can only show that the hook
   does not break behaviour.

## 9. What is not established

- **Whether damage is applied at action start or at animation end.** No longer
  needed for the decision: §10 shows the animation clock produces the
  completion flags and overlay 025's state handlers return "done" on them, so
  a factor changes state duration either way. The application point remains
  untraced.
- **Per-frame RNG draws.** The decompiled combat code resolves damage per
  action (`src/Combat/Main/*`), which argues against per-frame draws, but the
  decompilation covers a small part of the image, so this is not proof.
- **Direct field accesses of `+0x3C0`.** The main image has none outside the
  two writers and the getter; overlays 12 and 31 have nine through other base
  registers (six loads, three stores), and whether any of those bases is
  `GameState` is not established (§3, §10). The chosen hook does not depend on
  the answer the way a getter-only hook would, but the count of animation-time
  consumers is a lower bound in the overlays.
- **A per-animation exception exists** that a global factor will also apply:
  `AdvanceAnimations_v0` refuses to advance some clips when
  `OBJECT3D_FLAG_18` is set unless the active record's name matches the
  hit-reaction clip (the `record->name` string comparison in the decompiled
  source). Any "fight looks identical" check must include a hit reaction.
- No runtime measurement of any kind, no per-battle object list, and overlay
  23 (the other resident of `0x021D8A40`) is not examined.

## 10. Settled (2026-12-07): the animation clock drives the completion flags battle states wait on

The earlier version of §9 left this open. The decompiled `Object3D` paths and
three handlers in overlay 025 answer it: a factor on `+0x3C0` is **not**
presentation-only.

**Consumer census.** A word-encoding scan (ARM `LDR`/`STR` immediate, offset
`0x3C0`, byte transfers excluded) over the main image finds exactly three real
field accesses:

| Address | Instruction | Where |
|---|---|---|
| `0x02010148` | `str r1,[r0,#0x3C0]` | `func_02010124`, default initializer (`0x2000`) |
| `0x020101F4` | `str r0,[r4,#0x3C0]` | `GameState::CalculateDeltaTime`, once per frame |
| `0x02010218` | `ldr r0,[r0,#0x3C0]` | `GameState::GetAnimationDeltaTime` |

The getter has four callers, all in the main image and none in any overlay:

| Call site | Containing function | Consumer |
|---|---|---|
| `0x02034E9C` | `Object3D::AdvanceAnimations_v0` | advances `animationTime_` by `frameRate × delta × playbackSpeed`; sets `animationReachedEnd_`/`animationEnded_` at the clip end |
| `0x02035188` | `Object3D::AdvanceAnimations_v1` | same, for the `Animation3D`-backed path |
| `0x0201557C` | `func_02015554` | passes the delta to `Animation3D::AdvanceTimer` (`0x0207E168`) for two animation objects in a 0x70-byte record |
| `0x02048FA4` | `func_02048f64` | scales it by 204/4096 into an actor's playback-speed blend accumulator (`[sub+0x38]`) and clamps the value passed to `SetAnimationPlaybackSpeed` to `0xC00..0x1400` |

**Completion clock.** `HasAnimationStopped` (`0x02037170`) and
`HasAnimationReachedEnd` (`0x02037180`) are one-line returns of
`animationEnded_` / `animationReachedEnd_`. Both flags are cleared at the top
of each `AdvanceAnimations_v0/v1` call and set only in that call, after the
scaled step is added to the timer and compared with the record's end time.
Animation completion is therefore derived from `animationDeltaTime_`; it is not
a separate clock. (`IsTransitioningAnimations`, `0x020377D4`, is separate: it
reports `priorAnimationBlend_.blendTimeRemaining`, which
`AdvanceAnimations_v1` decrements with `GetEffectiveDeltaTime`, so that one
predicate is unaffected by the hook.)

**The wait.** Overlay 025 runs a per-actor state machine: `[actor+4]` is the
current state node, its first word is the state id, and
`0x021E984C`/`0x021E9860` (and `0x021E9884`/`0x021E9890` on the other branch)
load `table[id]` from `0x021EF538` and `blx` it. A nonzero return advances the
actor to the state's `next` pointer; zero stays put. Three handlers in that
table compute their result from the completion flags:

| Table entry | Handler | Returns nonzero when |
|---|---|---|
| `0x021EF548` | `func_ov025_021e2c34` | `HasAnimationStopped()` (`0x021E2C78`) or `GetOffset40Bit1()` |
| `0x021EF5A0` | `func_ov025_021e4868` | `HasAnimationStopped()` (`0x021E492C`) or `HasAnimationReachedEnd()` (`0x021E493C`) |
| `0x021EF68C` | `func_ov025_021e6f44` | `HasAnimationStopped()` (`0x021E6FC8`) or `HasAnimationReachedEnd()` (`0x021E6FD8`) |

So those battle states end when an animation ends; a 2× animation delta makes
the same state end in roughly half the frames. That is a state-duration and
pacing change even if the damage arithmetic is untouched. Whether damage is
applied at action start or at animation end is still untraced, and §9 no longer
needs it.

**Verdict.** Not presentation-only. Identity remains the only enabled mode;
enabling a factor requires the action-boundary A/B test in §8 step 3, which has
not been run. Still unproven: whether damage application and turn resolution
have their own additional dependence on animation completion, and whether RNG
draws happen per frame.

## 11. Battle-acceleration decision (2026-12-07): the waits are pose fractions, not wall-clock deadlines

**Verdict: keep the hook disabled.** Scaling the stored animation delta (Hook A
in §7) is the only candidate that preserves what these states actually wait
for — a fraction of the current clip — and it should be enabled only after the
action-boundary A/B in §8 step 3 shows identical state. Forcing completion is
worse, not better, because it skips the poses the handlers explicitly wait on.

### 11.1 Correction: both overlay-25 callees live in overlay 0

§2 gave the second callee's slot as `0x0218B5A0` (overlays 17/20). The address
`0x021820BC` is *below* that base, so that is impossible. It is
`func_ov000_021820bc` at offset `0x2E9DC` (size `0x40`), and `0x02160094` is
`func_ov000_02160094` at offset `0xC9B4`. Only overlay 0's code size
(`0x30B40`) covers offset `0x2E9DC`, and overlay 0 shares the `0x021536E0` slot
with overlays 1–6 — a different slot from overlay 25's `0x021D8A40`, so both
can be resident together. The first function is a child-list lookup
(`ldrb r2,[r0,#8]` count, list at `+0x10`, next at `+0x30`); the second is a
58-entry (`0…57`) accessor dispatcher through the table at `0x0218409C`
(`ldr ip,[ip,r2,lsl #2]` / `blx ip` at `0x021820DC`/`0x021820F0`).

### 11.2 What a handler's "done" means

The state machine drains a node chain: `0x021E98BC` reloads `[sm+4]`, the node
id is its first word, the handler is `table[id]` from `0x021EF538` (266
pointers; entries 0–2 are null), called as `(node, r9, r8, [sm+0xC])`
(`0x021E984C`/`0x021E9860`, the second pairs `0x021E9884`/`0x021E9890`).
A **nonzero return** stores `[[sm+4]+4]` back to `[sm+4]` and repeats the loop
(`0x021E9894..0x021E98B8`), so consecutive completed states are consumed in one
frame, in order. Table entries 4, 26 and 85 are the three handlers of §10:
`0x021E2C34`, `0x021E4868`, `0x021E6F44`. "Done" therefore means *advance the
actor's state node*; no handler performs a combat action.

### 11.3 The three predicates, instruction by instruction

| Entry | Handler | Returns nonzero when |
|---|---|---|
| 4 | `0x021E2C34` (`0x70` B) | a global flags word (pointer at `0x021EF988`, `+0x1C`, bit 4) is clear **and** (`HasAnimationStopped(obj)` or `GetOffset40Bit1(obj)`); `obj` comes from `func_ov000_02160094(actor, 0)` then `GetGameObjectByIndex` |
| 26 | `0x021E4868` (`0x178` B) | see below |
| 85 | `0x021E6F44` (`0xB4` B) | dispatch index 23 returns an object index in 0…3 **and** `[obj+0x24] >= 0xB33`, or otherwise `HasAnimationStopped(obj)` / `HasAnimationReachedEnd(obj)` |

Entry 26 detail: the node byte at `+0x08` is a type (25 takes a special path
through `0x020100BC` / bit `0x10` of `0x0202E09C` / `0x0204A438`); otherwise
the type indexes `func_ov000_021820bc`. The node's signed halfword at `+0x0A`
is a threshold: when it is below `0x1000`, the handler returns 1 exactly when
`[obj+0x24] >= threshold` (`0x021E4914`). When it is `>= 0x1000` the handler
returns 1 on stopped, reached-end, `GetFlag(0x40000)` (= `OBJECT3D_FLAG_18`,
`0x021E4958`), or when the active record's name equals one of the eight
strings at `0x021EEF58`: `stand`, `stand_battle`, `guard`, `sleep`, `slip`,
`smile`, `dance`, `tenchi` (`strcmp` loop at `0x021E49A4…0x021E49C8`).

**The field at `+0x24` is not animation time.** The image settles it:
`SetCurrentAnimationTime` (`0x020371A0`) copies `[r0,#0x1C]` to `[r0,#0x20]`
and stores the argument at `[r0,#0x1C]`, so `animationTime_` is `+0x1C`,
`prevFrameAnimationTime_` is `+0x20`, and `normalizedAnimationTime_` is
`+0x24` — the fix32 0…`0x1000` fraction computed at the end of each advance.
`HasAnimationStopped` (`0x02037170`), `HasAnimationReachedEnd` (`0x02037180`)
and `GetOffset40Bit1` (`0x02037190`) are bit 0, bit 2 and bit 1 of the byte at
`+0x40`. So the two fraction waits compare **normalized progress**, not time:
`0xB33` is 0.70 of the clip, and entry 26's `< 0x1000` values are per-state
fractions in the same units (`0x800` would be 0.5).

No arithmetic is involved in the resolved callees. Resolving all 561 direct
call targets in overlay 25 against the symbol maps finds
`GameState::GetCombatantByIndex` (83 calls) and `strcmp`, but **no damage,
attack, turn or result function**. Overlay 24, where §2 places the combat
arithmetic, shares overlay 25's slot (`0x021D8A40`) and cannot be resident, so
combat results must be read here rather than computed here. 54 call targets
remain unresolved (they fall in the other resident slot, overlays 15–21, whose
identity depends on the scene) and are **unknown**, not assumed benign.

### 11.4 (b) Is any consumer using this clock as a wall-clock deadline?

Not in these waits. Four couplings exist, and only the third is not a pure
compression:

1. **Pose fractions** (`+0x24` against a constant or a node field): independent
   of the clock's speed — the same pose is reached, in fewer frames.
2. **Animation-delta-proportional accumulators**: `func_02048f64`
   (`0x02048FA4`) truncates `GetAnimationDeltaTime` to 16 bits and adds
   `delta × 204 / 4096` per frame to `[r4+0x38]` while that value is negative —
   a duration measured in animation-delta units, so it compresses
   proportionally to the factor.
3. **Effective-delta-paced transitions**: `Object3D::AdvanceEffects`
   (`0x02034D20`) ramps `animationPlaybackSpeed_` toward its target using
   `GetEffectiveDeltaTime`, and `AdvanceAnimations_v1` decrements
   `priorAnimationBlend_.blendTimeRemaining` the same way. A factor leaves both
   in real time while the step grows, so during a blend the *speed curve* is
   not a simple compression — the blend is finished at a different pose than
   at identity.
4. **Clip events**: the sound-trigger loop fires on
   `prevNormalized < trigger <= normalized`, so every trigger still fires once
   and in list order, but several can land in the same frame.

No comparison of `animationTime_` against a frame count or real-time deadline
was found. The decompiled sources touch `animationTime_` only inside
`Object3D.cpp` (17 references); direct `+0x1C` reads through other base
registers remain unproven, exactly as §9 records. **Unknown**, not absent.

### 11.5 (c) Consumed once or polled?

Polled. Both advance paths clear `animationEnded_` and `animationReachedEnd_`
at the top of the call and set them when the timer crosses the record's end;
a non-looping clip clamps the timer to the end, so the flags are re-derived on
every following advance. The getters are one-line reads with no side effects,
and the machine samples every frame (and drains the chain), so a completion is
never consumed by observation and is not lost by a missed sample — except
`animationReachedEnd_` for a **looping** clip, which exists only on the wrap
frame and is seen because the machine runs every frame. Faster animation
changes how many frames elapse before the sample sees the same condition, not
whether it is seen.

### 11.6 Mechanism ranking

| Mechanism | Effect on these waits | Verdict |
|---|---|---|
| **Hook A** — scale the stored delta at `0x020101F4` | same pose fractions, same event order, fewer frames; blend curves compressed unevenly (§11.4 item 3) | **recommended, gated** |
| Force completion per actor (set the flags or the timer directly) | skips the 0.5/0.7 poses the handlers wait on and collapses all clip events into one frame | rejected |
| Scale the thresholds | changes *which pose* the state waits for — a semantic change, not a speed change | rejected |
| `gameSpeed_` (`SetGameSpeed`) | scales the simulation clock every overlay paces itself by | rejected (§7) |
| Hook B — per-object playback speed | equivalent per actor, but overlay 25 resets it to `0x1000` at `0x021DCAB4` and `0x021E2A88`; only useful for clip exceptions | secondary |

Hook A keeps the invariant that matters here: every state still leaves at the
same normalized pose it waited for, so the state graph, the clip selection and
the event order are unchanged; only the frame count and the wall-clock duration
change. That is exactly the property §10 could not confirm from the flags
alone.

### 11.7 What the A/B must produce before enabling

1. The ordered per-actor state-id trace is identical at action boundaries, and
   for each transition out of entries 4/26/85 the observed `[obj+0x24]` at the
   frame it crossed equals the identity run (within one advance step, since the
   sample can land one frame later).
2. Combatant state at every action boundary is identical: HP/MP, damage values,
   turn order, buffs, RNG state. Since §11.3 shows overlay 25 computes none of
   it, this checks that nothing in the arithmetic waits on the choreography.
3. The sound-event count per clip is identical (`func_0203ac40` calls), with no
   trigger skipped or doubled.
4. The eight name exemptions (`stand`, `guard`, `sleep`, …), the
   `OBJECT3D_FLAG_18` path and a `damage` clip are all exercised — these are the
   paths that bypass or freeze the timer, and a factor must not change them.
5. Time-to-action on the console, with device, launch type, clock/memory mode
   and build ID recorded. Emulator A/B can only show equivalence, never the
   performance gate.

Open, and to be answered by that run rather than by more static reading:
whether any state node's fraction is a design *minimum* pause rather than a
pose gate (a factor would shorten it below that intent), whether any of the 54
unresolved overlay-25 call targets reaches combat code, and whether any direct
`+0x1C` reader exists outside the getter path.

## Reproduce

```sh
# identity of the overlay (table, not contents)
sed -n '/- id: 25/,/^- id: 26/p' build/tmp/extract-usa/arm9_overlays/overlays.yaml

# disassembly at the load base
arm-none-eabi-objdump -D -b binary -marm --adjust-vma=0x021d8a40 \
    build/tmp/extract-usa/arm9_overlays/ov025.bin > build/tmp/ov025.dis

# call resolution against the decomp symbol maps
py -3 build/tmp/analyze_ov025.py        # scratch helper, not tracked
```

Symbols and section ranges come from `references/dqix-decomp/config/usa/`
(`arm9/symbols.txt`, `arm9/overlays/ov025/{symbols,delinks}.txt`); the
decompiled `src/GameState/GameTime.cpp`, `src/World/Object3D.cpp` and
`src/Graphics/Animation3D.cpp` were used to name the formulas, which the
instruction decode above then confirmed in the owner's image.
