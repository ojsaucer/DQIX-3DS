# M2 runtime boundary

Status: **first bridge implemented, host-replayed, and given target-side
storage** (2026-12-02). Sections 1-2 remain the ABI analysis; sections 2.9-2.11
record what was built, the per-function replay coverage, the target storage
decision and the static reset-path decode, and what they do not prove. This
document does not claim game boot or target execution. No generated game code
or extracted data is checked in.

Related records:

- `tools/ctr016/harness.cpp` — the executed host harness.
- `docs/re/CTR016_WIDE_BANK.md` — the 27-function bank and gate evidence.
- `include/dqix3ds/memory.h`, `src/core/memory.c` — bounded guest bus.
- `include/dqix3ds/ds_mmio.h`, `src/core/ds_mmio.c` — DS I/O registers the
  reset path touches (CTR-048).
- `tools/m2/reset_probe.c`, `scripts/check_m2_reset.sh` — reset-path bus
  preflight (CTR-048).
- `include/dqix3ds/guest_cpu.h`, `src/core/guest_cpu.c` — ARM9 state container.
- `include/dqix3ds/generated_runtime.h`, `src/core/generated_runtime.c` — the
  implemented bridge (dispatch, return stack, faults, ARM helpers).
- `tools/m2/replay.cpp`, `scripts/check_m2_replay.sh` — host replay against the
  reference interpreter, now every emitted function.
- `include/dqix3ds/game_runtime.h`, `src/core/game_runtime.c` — target-side
  `g_cpu`, 4 MiB main RAM, bus and runtime storage (CTR-044).
- `tools/dqixboot.py`, `docs/re/ARM9_ENTRY.md` — static reset-path decode
  (CTR-046).
- `references/ndsrecomp/recompiler/armv4t/runtime_arm.h` — generated-code C ABI.
- `references/ndsrecomp/external/arm-recomp-core/common/runtime_arm_types.h` —
  `ArmCpuState` and trace types.

## 1. Proven harness facts

These are observed or directly checked, not proposals.

1. **Generated entry ABI.** A generated function is entered as
   `void fn(void)`. It reads and writes the global `ArmCpuState g_cpu` and calls
   runtime helpers; it does not receive a context pointer or a guest register
   argument list.
2. **Dispatch table shape.** The generated table symbol is
   `const NdsDispatchEntry g_dispatch_arm9_block[]`, with length
   `g_dispatch_arm9_block_len`. `NdsDispatchEntry` is
   `{ uint32_t addr; uint8_t thumb; void (*fn)(void); const
   NdsStaticValidation *validation; }`.
3. **No hard-coded generated targets.** `call_generated_at()` in the harness
   resolves a PC through the emitted table; the generated body's direct C calls
   remain direct, and all other transfers go through the emitted dispatch
   helpers. The fixture PC and synthetic memory addresses are test inputs, not
   production addresses.
4. **Table size and coverage proven so far.** The wide bank emits 308 dispatch
   rows for 27 functions. The known-start run has `entries=1`, `bad=0`,
   `misses=0`; the nested `func_0208da18` switch executes selectors 0..8 with
   matching R0-R15, CPSR, memory and dispatch health at 64- and 32-bit host
   widths. This is bounded execution coverage, not whole-ARM9 coverage.
5. **Call/return model.** Generated `BL`/`BLX` sites push a guest return PC via
   `runtime_call_push_return()`. A return idiom becomes a C return only when
   `runtime_call_should_return()` matches the top entry; otherwise it is a real
   guest branch. `runtime_call_cancel_return()` removes the speculative entry
   when the transfer did not return to it. The reference runtime uses a
   16,384-entry return stack.
6. **Dispatch mode exchange.** The reference runtime ABI's
   `runtime_dispatch_with_exchange()` sets or clears `CPSR.T` from PC bit 0
   before resolving the target, and `runtime_dispatch()` resolves through the
   table and calls `runtime_dispatch_miss()` when no row matches. The CTR-016
   harness's minimal shim only strips the low bit for its table lookup and does
   **not** update `CPSR.T` on exchange; the target must use the reference
   semantics, not copy that omission.
7. **Harness memory is a test convenience.** The harness allocates a 16 MiB
   `kMainSize = 0x01000000` array with a power-of-two mirror mask, copies the
   ARM9 image into it, and uses synthetic fixtures at `0x0210_0000` and above.
   The target's DS main RAM is 4 MiB at `0x0200_0000`; the 16 MiB harness array
   must not be mistaken for the target memory map.
8. **Harness start state is a fixture.** The normal fixture sets
   `R[0]=0x02100000`, `R[1]=3`, `R[13]=0x022FFF00`,
   `R[14]=0xDEADBEEF`, `R[15]=0x0208D9E8` and `CPSR=0x10`. The switch fixture
   uses different synthetic pointers. None of these is a game reset state.
9. **Sentinel is test-only.** The harness uses `0xDEADBEEF` in LR to detect a
   returned fixture and counts a sentinel dispatch. A target runtime must not
   reserve that value as a production stop mechanism or as a guest address.
10. **Harness bus fast path is not the target design.** The harness exports
    `g_busf_main` and leaves `g_runtime_deep_trace=0`, so generated inline bus
    helpers can use the mirror window. The runtime record must not present that
    as a validated target fast path.
11. **Timing helpers are stubs in the probe.** The harness returns constant
    cycle values and accumulates `runtime_tick_slow()`; this proves the ABI
    calls are satisfied, not that ARM9 cycle timing is modeled.
12. **Target compile evidence is separate.** The 27-function objects compile
    ARMv6K/VFPv2 and the current target application links with the local
    barrier, but no generated bank has been executed inside the CTR
    application. Host execution and ARM compile/link are different tiers.

## 2. Smallest concrete bridge

The first bridge should be deliberately narrow: one generated bank, one 4 MiB
main-RAM window, no MMIO devices, no overlay loading, and no claim of game
boot. It should fail visibly at the first unsupported access or dispatch rather
than fall back to an interpreter or silently skip work.

### 2.1 Ownership

Proposed owner: a new libctru-free runtime module, for example
`src/core/generated_runtime.c` plus
`include/dqix3ds/generated_runtime.h`. It owns:

- the generated-code-visible `ArmCpuState g_cpu` (or an ABI-compatible alias);
- one `dq_bus` and its 4 MiB main-RAM backing array;
- one generated `NdsDispatchEntry` table and length;
- the bounded call-return stack;
- fault, stop and trace state;
- the generated-code helper implementations listed in section 2.2.

The module must not allocate guest RAM per frame or alias guest addresses to
host pointers. The RAM backing is a single explicit array (or a caller-owned
buffer) with the bus's base/size invariants.

### 2.2 Generated-code ABI surface

The target must satisfy the symbols generated bodies call. The first bridge
needs at least this surface, grouped by purpose:

| Group | Symbols / data | First-bridge behavior |
|---|---|---|
| CPU | `ArmCpuState g_cpu`, `NdsCpu g_nds_active`, `g_insn_count[2]` | `g_cpu` is authoritative; `g_nds_active=NDS_ARM9`; instruction count is diagnostic |
| Dispatch | `runtime_dispatch`, `runtime_dispatch_with_exchange`, `runtime_dispatch_literal_branch/call/fallthrough`, `runtime_dispatch_miss` | table lookup; miss records a fault and stops; no interpreter fallback |
| Direct links | `runtime_link_call/branch/fallthrough`, `runtime_inline_leaf_admit` | route to the same dispatcher; slots stay unresolved; never hard-code a target |
| Returns | `runtime_call_push_return`, `runtime_call_should_return`, `runtime_call_cancel_return` | bounded 16,384-entry stack; overflow is a visible fault |
| Bus | `bus_read_u8/u16/u32_slow`, `bus_write_u8/u16/u32_slow` | delegate to `dq_bus`; an access failure records `{pc,address,width}` and stops |
| Flags | `arm_set_nz`, `arm_set_nzc_logic`, `arm_set_nzcv_add/adc/sub/sbc`, `arm_cond_passes_i`, `arm_shift_*`, `runtime_clz` | deterministic integer/CPSR helpers; tested against fixtures |
| Timing | `runtime_tick`, `runtime_tick_slow`, `runtime_should_yield`, `runtime_unwinding`, `runtime_slice_yield`, cycle helpers | explicit "not modeled" counters; no hardware/performance claim |
| Trace | `runtime_trace_event`, `runtime_trace_event_slow`, `runtime_set_deep_trace`, `runtime_live_transfer*` | bounded optional ring or no-op; never required for correctness |
| Control | `runtime_swi`, `runtime_irq`, `runtime_mrs_cpsr/spsr`, `runtime_msr_cpsr/spsr`, user-register and coprocessor helpers | fail as unimplemented in the first bridge; do not stub as success |
| Lifecycle | `runtime_init`, `runtime_shutdown`, `runtime_unimplemented_op` | init/reset bridge state; unimplemented op records a visible fault |

The exact emitted symbol set must be audited from the generated bank rather
than assumed from this table. The table is a minimum, not a complete ABI
specification.

### 2.3 Dispatch and bank registration

Proposed interface (names illustrative; not yet implemented):

```c
typedef struct dq_generated_bank {
    const NdsDispatchEntry *entries;
    unsigned count;
    const char *id;
} dq_generated_bank;

bool dq_runtime_register_bank(dq_runtime *rt, const dq_generated_bank *bank);
void dq_runtime_unregister_bank(dq_runtime *rt);
bool dq_runtime_enter(dq_runtime *rt, uint32_t guest_pc);
```

For the first bridge there is exactly one bank. Registration receives the
emitted table pointer/length; it must not contain a table of hard-coded
function addresses. A later multi-bank registry needs generation/epoch rules
and overlap rejection, but that is outside this slice.

`runtime_dispatch()` should:

1. strip PC bit 0 for lookup and use `CPSR.T`/the row's `thumb` bit;
2. search the registered table (linear is acceptable for the first bridge);
3. reject a row whose `validation` is non-null unless a target-side validator
   is implemented (the first bridge can use immutable generated rows with
   `validation == NULL`);
4. on a miss, call `runtime_dispatch_miss()`, record the source/target PC and
   stop; never jump to an unmapped guest address;
5. call the row's `fn()` only after the state/table checks pass.

The generated table's `fn` pointers and any `validation` pointers are target
relocations. They must be linked into the target image; no host pointer may
survive into a guest-visible structure.

### 2.4 Entry, reset and stop

Do not reuse the harness fixture as game reset state.

Proposed first bridge:

- `dq_runtime_reset()` initializes `g_cpu` to the guest reset contract
  (Supervisor/ARM, IRQ/FIQ disabled) and clears the call-return stack, fault
  state and trace ring. It does **not** invent a stack pointer or a game entry
  PC.
- The caller supplies the initial guest PC and initial register state from the
  real reset/loader path or from a test fixture. A target boot entry such as
  `0x02000800` is a recorded lead, not an accepted bridge input.
- The first host test may call `dq_runtime_enter()` at a known bank entry such
  as the CTR-016 start. That is a bank probe, not game boot.
- `runtime_should_yield()` returns true when a host-configured instruction or
  slice budget is exhausted, when a fault/stop is requested, or when the
  scheduler asks for a frame boundary. The harness's `0xDEADBEEF` sentinel is
  not part of this contract.
- A return to a host-selected stop PC is a test-only convenience. It must be
  represented as an explicit stop request, not as a guest address that can be
  dispatched accidentally.

### 2.5 Initial memory image

For the first bridge:

- main RAM is a single 4 MiB backing at `0x0200_0000` (DS main RAM);
- the approved local ARM9 image is copied into the start of that window, with
  its SHA-1 checked against the generated-bank manifest;
- all bytes outside the copied image and the explicit stack/test fixtures are
  zero-filled; no ROM or extracted asset content is committed;
- any address outside the 4 MiB window, or any MMIO access, faults in this
  stage;
- the 16 MiB harness mirror and its `0x0210_0000` fixtures are replaced by
  explicit, caller-supplied test fixtures inside the mapped window.

The ARM9 image size and load address are recorded facts/leads in
`ARCHITECTURE.md`; the bridge must validate its own input rather than assume
them. The target stack location and initial SP remain open (section 4).

### 2.6 Bus and MMIO

The minimal bridge should set `g_runtime_deep_trace = 1` so generated inline
bus helpers take the slow ABI path, and implement the slow helpers over
`dq_bus`. This avoids pretending the harness's 16 MiB fast window is a target
memory map.

- `g_busf_main`, `g_busf_wram_*`, `g_busf_itcm` and `g_busf_dtcm` are present
  for link compatibility but have `data == NULL` (or otherwise never admit a
  fast hit) until a target fast path is measured.
- `dq_bus` has one RAM region at `0x0200_0000`, size 4 MiB. MMIO regions are
  attached only when their device model and alignment contract exist.
- Aligned-only MMIO is the current bus contract. Unaligned MMIO must fault,
  not be passed to a device callback.
- A failed bus access increments the fault counter and records the guest PC
  (from `g_cpu.R[15]` at the call site), address, width and direction. The
  runtime then stops the slice with a diagnostic; it must not return a
  fabricated zero as if the access succeeded.

### 2.7 Fault and trace hooks

Proposed bounded runtime diagnostics:

```c
typedef enum {
    DQ_RUNTIME_FAULT_NONE = 0,
    DQ_RUNTIME_FAULT_BUS,
    DQ_RUNTIME_FAULT_DISPATCH,
    DQ_RUNTIME_FAULT_UNIMPLEMENTED,
    DQ_RUNTIME_FAULT_RETURN_STACK,
    DQ_RUNTIME_FAULT_STOP
} dq_runtime_fault;
```

The bridge records at least the fault kind, guest PC, fault address (if any),
and a small recent-PC/trace ring. `runtime_trace_event()` may be a no-op when
tracing is off; enabling it must not change guest register/memory results.
`runtime_dispatch_miss()` and `runtime_unimplemented_op()` must produce a
visible fault record and a stopped slice, not a silent C return.

### 2.8 CPU state ownership and layout

`ArmCpuState` (reference) is:

```c
uint32_t R[16];
uint32_t cpsr;
uint32_t banked_sp[6];
uint32_t banked_lr[6];
uint32_t banked_spsr[6];
uint32_t r8_12_user[5];
uint32_t r8_12_fiq[5];
```

**Decided and implemented (2026-12-02): shared layout, no adapter.**
`dq_guest_cpu` is now byte-for-byte `ArmCpuState`: the same 45 words in the same
order at 0x00/0x40/0x44/0x5c/0x74/0x8c/0xa0, total 180 bytes, alignment 4 and
no padding.

The leading `bool initialized` was removed rather than relocated. Two facts
forced that: generated code writes CPSR directly and never calls `dq_cpu_init`,
so any init flag would have to be maintained outside the guest-visible object;
and CPSR mode 0 is not a legal ARM mode, so a zeroed struct is already rejected
by the same validity test that the flag provided. Validity is therefore derived
from the mode bits, and the struct carries no bookkeeping field.

A shared layout was chosen over the sync-at-boundary alternative because
synchronizing two structs leaves a window where a bank's register writes are
not visible to the runtime, and every dispatch point would need a correct
import/export pair. With one layout there is no boundary to get wrong.

Enforcement:

- `include/dqix3ds/cpu_abi.h` defines `DQ_CPU_ABI_ASSERT(TYPE)`, which asserts
  size and every field offset against an external type.
- `tools/m2/abi_check.c` invokes it against the real reference
  `runtime_arm_types.h`; `scripts/check_cpu_abi.sh` builds and runs it (and
  skips cleanly when `references/` is absent).
- `dq_cpu_bind(void *)` is the only sanctioned cast point and returns NULL for
  a NULL pointer or an illegal CPSR mode.
- `tests/test_cpu_abi.c` checks the layout at compile time and proves byte
  correspondence in both directions with `memcpy`, avoiding pointer type
  punning.

### 2.9 Implemented first bridge (2026-12-02)

What exists now:

- `dq_runtime_init()` takes a caller-owned `dq_guest_cpu *` and `dq_bus *`. The
  replay driver defines `ArmCpuState g_cpu`, binds it once with
  `dq_cpu_bind(&g_cpu)`, and hands that pointer in. There is exactly one CPU
  object, owned by the generated-code view, and the runtime never copies or
  synchronizes it. This settles open question 1 completely: no alias hack, no
  duplicate struct, no dispatch-boundary import/export.
- A bank is registered as `{id, lookup callback, context, count}` rather than a
  raw `NdsDispatchEntry *`, so the core module never includes a generated
  header and stays libctru-free. The callback in `tools/m2/replay.cpp` resolves
  rows from `g_dispatch_arm9_block` and refuses any row whose `validation` is
  non-null (open question 3, answered conservatively).
- Dispatch applies the reference exchange semantics: PC bit 0 sets or clears
  `CPSR.T` before lookup. A miss records `{pc}` and stops the slice; it never
  jumps to an unmapped address or returns silently.
- The return stack is 16,384 entries; overflow is a visible fault and the slice
  stops. A separate 512-frame dispatch-depth guard turns host-stack recursion
  into a fault instead of a crash.
- Bus accesses go through `dq_bus` on a 4 MiB window at `0x02000000`. A failed
  access records `{pc, address, width, direction}` and stops; it does not
  fabricate a zero. The replay keeps `g_runtime_deep_trace = 1` and leaves every
  `g_busf_*` window with `data == NULL`, so no harness fast path is implied
  (open question 7, first answer).
- The stop request is explicit. The `0xDEADBEEF` sentinel is recognized only in
  the host driver, never in the core (open question 6, partially).

Evidence: the emitted 27-function / 308-row CTR-016 bank runs the start case and
all nine switch selectors through the bridge and through the reference IR
interpreter, comparing R0-R15, CPSR, a 4 MiB memory hash and the instruction
count. All ten cases match (start 46/46; selectors 51-54). The undefined-symbol
set was audited from the object with `llvm-nm -u` — 56 symbols — and only those
are implemented.

Resolved since: the target-side storage question and full-bank replay coverage
(section 2.10), and the reset path (section 2.11). Still open: interrupts,
timers and MMIO; overlay epochs; and any performance claim.

### 2.10 Target-side storage and full-bank replay (2026-12-02)

**Ownership — decided: the bridge defines `g_cpu`.** `src/core/game_runtime.c`
defines one `dq_guest_cpu g_cpu` whose exported symbol is `g_cpu` (180 bytes,
ABI-identical to `ArmCpuState`), one static 4 MiB main-RAM array at
`0x02000000`, one `dq_bus` with no MMIO regions, and one `dq_runtime` bound with
`dq_cpu_bind()`. A generated bank's `extern ArmCpuState g_cpu;` therefore
resolves to the same object the runtime and the application read: no copy, no
alias cast, no weak fallback that could pick the wrong storage. A driver that
supplies its own `ArmCpuState g_cpu` — as `tools/m2/replay.cpp` does — must not
also link the module; two definitions are a duplicate-symbol error by design.

The API is `init`/`is_ready`/`reset`/`register_bank`/`unregister_bank`/
`load_image`/`enter` plus borrowed `bus`/`cpu`/`state` getters. It allocates
nothing beyond static storage, reads no file or ROM, and depends on no libctru
symbol. `load_image` bounds-checks into the 4 MiB window and rejects
NULL/zero/oversize input without touching memory. Cost, measured: 4,060,288 B
of `.bss` in any image that links it, and the current CTR application carries
that storage although nothing calls it yet.

**Replay coverage — every emitted function.** `tools/m2/replay.cpp` discovers
the 27 function entries from the emitted table itself, requires exactly 27
distinct bodies, and runs two uniform fixtures per function through both the
bridge and the reference interpreter:
`cases=64 functions=27 full=23 partial=4 executed=37 faultparity=19 skipped=8
failed=0 mismatched=0 result=PASS`. The ten originally recorded cases are
unchanged. Fault-parity cases agree on fault PC, registers, CPSR and memory
with an instruction delta of one (the bridge counts the faulting instruction);
they are contract evidence, not body evidence. The eight skips are four
functions whose fixture resolves a target outside the bank, each printed with
its address — the documented consequence of having no interpreter fallback, not
a divergence. The comparator runs a negative control first, so a PASS cannot be
vacuous.

**Fault-point state.** A generated body keeps running after a failed bus access
until it reaches its next yield point, so R0-R15 after a fault are post-fault
values, not the fault-point registers. Diagnostics must read `fault_pc` and
`fault_addr`; `generated_runtime.h` states this next to the fault fields.

### 2.11 Reset path — this bank is not on it (2026-12-02)

`tools/dqixboot.py` decodes the real ARM9 image statically; nothing is
executed. `0x02000800` is a NitroSDK crt0 at the secure-area boundary and is
consistent with load `0x02000000`: MMIO write to `0x04000208`, VCOUNT wait,
`bl` to CP15 setup, SVC/IRQ/System stacks, clears of 16 KiB/palette/OAM, BSS
clear `0x020F2E60`-`0x021536E0` with cache maintenance by range, a constructor
walk, then an indirect `bx r1` to `0x02000C9C`.

Direct-branch reachability saturates at 28 functions / 1,865 instructions and
never enters the bank window at any depth. Following the literal-loaded tail
transfer reaches the window at depth 6 at `0x0208E0A8` — one of the 20 excluded
data-tail extents, so the bank has no dispatch row for it. At depth 12, 0 of 27
emitted functions and 1 of 20 excluded extents are reached, and no literal-pool
value points into the window.

Three consequences for this bridge:

1. "Enter at the reset vector and reach the bank" is not a valid next step with
   this bank. It needs a fixture entry (as the replay uses) or a bank selected
   from the startup's own call tree.
2. The startup's stacks live in the uncached main-RAM mirror
   (`0x027E3FC0`/`0x027E3F7C`/`0x027E3B7C`), outside the current `0x02000000`
   window. A reset-path run faults on its first stack write until that mirror is
   mapped.
3. The MMIO write to `0x04000208` and the read of `0x04000006` precede all code,
   and the tail `lr` is `0xFFFF0000`, so a return-based stop cannot be used for
   this entry.

### 2.12 Target smoke run (2026-12-02)

The first execution of recompiled guest code on ARM11, and deliberately not a
game boot.

- `src/m2/smoke_bank.c` supplies exactly the 56 symbols `arm-none-eabi-nm -u`
  reports undefined for the emitted bank, minus `g_cpu` (owned by
  `game_runtime.c`) and the two flag helpers the bridge implements. Every one
  is defined over `dq_game_runtime`, so the run uses the application's real
  bus, CPU storage and dispatch path. There is no interpreter fallback.
- The run enters `0x0208D9E8` (the CTR-016 start function) with a synthetic
  list/records fixture in the zero-filled 4 MiB window, a 200,000-instruction
  budget, and a caller-return marker of `0xFFFF0000` — the startup's own
  non-RAM `lr`, not a reserved guest address and not the harness sentinel. A
  return to it becomes an explicit stop request, never a dispatch.
- `include/dqix3ds/smoke.h` is the libctru-free result type, and
  `src/ctr/smoke.c` reports `not-built` in a normal build, so the shipping
  report keeps its exact bytes. `make SMOKE_BANK=<gen>` links the bank into a
  separate `dqix3ds-smoke` build (own `build/ctr-smoke` object tree) that
  prints the digest and adds a `smoke` object to the report.
- Host twin: `tools/m2/smoke_host.c` with `scripts/check_m2_smoke.sh` compiles
  the same glue with the host compiler and requires `state=returned`. Observed:
  `entry=0x0208D9E8 insns=46 dispatches=1 pushes=1 returns=1 cpsr=0x200000D3
  mem_hash=0xB2B50AD4`. The 46 instructions match the recorded CTR-016 start
  case, so the glue reproduces the replay's semantics without the harness.
- The linked ARM ELF (`.text` 381,332 B, `.data` 7,800 B, `.bss` 5,253,960 B)
  passes `scripts/check_elf_audit.sh` with 0 instruction findings, and the glue
  compiles standalone under `-Wall -Wextra -Werror` for ARMv6K. The generated
  bank itself is not warning-clean and is compiled with warnings off; that
  exception is scoped to the emitted sources.

Status: **verified-hardware** (New 3DS XL, launch `cia`, build
`5fc3bf5-dirty`, 2026-12-02). The returned `smoke` object reproduced the host
twin exactly — `state=returned`, `insns=46`, `dispatches=1`, `returns=1`,
`cpsr=536871123`, `mem_hash=2998209236`, same R0-R3/R13-R15 — so the generated
body, the shared `g_cpu`, the bridge dispatch and the 4 MiB bus behave
identically on ARM11. It still proves one function with a synthetic fixture,
and nothing about game boot, interrupts, MMIO, rendering or performance.

### 2.13 Reset-path bus map (CTR-048)

The static decode (2.11) ended with two preconditions before `0x02000800` can
be entered at all: the uncached main-RAM mirror and two I/O registers. Both now
exist, and the map is deliberately narrow.

- **Main-RAM mirrors.** `dq_bus` gained aliases: extra guest windows onto the
  one RAM backing store. `game_runtime.c` attaches `0x02400000`, `0x02800000`
  and `0x02400000` at full size with offset 0, so the startup's stacks
  (`0x027E3FC0`, `0x027E3F7C`, `0x027E3B7C`) are literally the bytes at
  `0x023E3FC0`, `0x023E3F7C`, `0x023E3B7C`. A copy would diverge on the first
  push; an alias cannot. Cached and uncached behaviour is identical by
  construction — a model choice, not a measured property.
- **DS I/O block.** `src/core/ds_mmio.c` attaches exactly the two registers
  the entry uses — VCOUNT (reads 0, writes counted as ignored) and IME (bit 0
  only) — with natural alignment and byte lanes. Everything else in the 4 KiB
  window faults, so an unmodeled device is a recorded address rather than a
  fabricated zero. The bus IO table stays at 8 regions: 2 I/O plus 2 VRAM now,
  room for the next device without another resize.
- **Palette RAM and OAM.** `src/core/ds_vram.c` gives each a 1 KiB store inside
  a 2 KiB region whose upper half mirrors it by address wrap, so
  `0x05000410` and `0x05000010` are one byte pair. The startup's two 1 KiB
  clears therefore write real memory that reads back, and an unaligned VRAM
  access faults like any I/O region.
- **Preflight.** `tools/m2/reset_probe.c` (`scripts/check_m2_reset.sh`) runs the
  decoded entry body's access list through the real bus:
  `ok=10 fault=0 first_unmapped=none`, `state=preflight`, and the stack word
  round-trips between the two windows. `dq_game_runtime_enter(0x02000800)`
  records `DQ_RUNTIME_FAULT_DISPATCH` there: the dispatch layer is reached and
  the bank has no reset-path row. This remains an access-sequence test, not
  execution.
- **Next blocker.** Every address is mapped, so what remains is a generated
  body for the startup itself (CTR-050).

### 2.14 Reset-path bank emission (CTR-050, first result)

`tools/ctr016/arm9_reset_seeds.json` selects four code-only functions of the
reset path (`Entry`, `func_02000954`, `func_02000a1c`, `func_02000ab0`), and
`gen_wide_bank.py --entry 0x02000800` renders a config for them. The emitter
accepts the bank: `functions=4 (arm=4 thumb=0) indirect=4 undefined=0`, one body
shard, no seed or pointer outside its range.

Coprocessor instructions are lowered, not refused: `mcr p15` becomes
`runtime_coproc_write` (26 sites, three of them the cache-maintenance writes at
`0x020008D4`/`D8`/`DC` in `Entry`), `mrc p15` becomes `runtime_coproc_read`
(2 sites), and `msr cpsr` becomes `runtime_msr_cpsr` (3 sites, with a fast path
inlined for a same-bank mode change). Those were ndsrecomp runtime symbols the CTR bridge did not define; CTR-042
and M2-105 added them, so the reset bank links: under the owner's directive
the MSR becomes a bank switch through the existing state container while the
cache-maintenance calls become documented no-ops.

That pool is now excluded rather than decoded. The reset manifest records it
under `unsupported` (`0x02000930-0x02000953`, eight PC-relative load targets)
and `gen_wide_bank.py` renders `Entry` at its code-only `0x130`; the emitter
stops at `0x02000930`, and the 26 `runtime_coproc_write` sites are the three
real cache writes in `Entry` plus 23 in `func_02000ab0`. The helpers are
implemented: `runtime_msr_cpsr` merges the byte mask and switches banks
through the CTR-042 container, CP15 CRn 7 is a documented no-op and any other
CP15 access records `DQ_RUNTIME_FAULT_UNIMPLEMENTED`, and the exception-return
restores CPSR from SPSR.

That CP15 rule is now settled in ADR-014, and it is deliberately narrow: CRn 7
(cache maintenance, a no-op) is modelled and **every other CP15 access is a
refusal on both sides** — the interpreter and the generated-bank helper refuse
in lockstep, so the CTR-050 interpreter/bank equality cannot be broken by one
side learning a register. The real entry therefore stops at `0x02000AB0` on
`0xEE110F10` (`mrc p15,0,r0,c1,c0,0`, the control-register read) after 6
executed instructions, as `DQ_RUNTIME_FAULT_UNIMPLEMENTED` / `coprocessor`
(CTR-100, CTR-101, CTR-106).

The control register is not modelled even though a public document pins its
encoding: the ARM11 MPCore TRM (DDI 0360 r2p0, Table 3.2) lists
`c1 | 0 | c0 | 0 | Control | R/W | 0x00054078` and §3.4.7 says every defined
bit resets to zero except V, which follows the VINITHI input, plus the U/EE
endian inputs. Those configuration inputs, and the TCM geometry that the same
function configures afterwards, have no reachable 3DS-specific source, so the
TRM settles the generic MPCore, not this device. A read alone would also not
advance the path: `func_02000ab0` follows with CR1 writes, CRn 7 maintenance
and CR6 DTCM setup, all refused by the same rule.

**Owner action OA-019** asks for that one 3DS-specific source (VINITHI, endian,
TCM size); until it arrives the rule stands and the stop is the result. On the comparison host `tools/ctr016/runtime_shim.c`
supplies the same ABI. With `--start 0x02000800 --stop 0x02000970` the reset
bank runs identically to the interpreter for 18,536 instructions up to its
first out-of-bank `bl`, ARMv6K attributes included. `func_02000ab0` is
excluded the same way: it returns at `0x02000B64` and its 12-target pool at
`0x02000B68-0x02000B97` is now data-in-code, so it is emitted through
`0x02000B68`. The audit understands both terminator forms: a return
(`post-return`) and a BX whose target register is loaded from the pool and
points outside the function (`post-branch`); a post-branch claim is rejected
when that register has no tail load or the loaded target stays inside.

## 3. Staged acceptance

The bridge should be accepted in this order:

1. **ABI compile/link.** A host test compiles a synthetic generated bank
   against the bridge shim and resolves every required symbol; no host pointer
   appears in a guest-visible table.
2. **State/table unit tests.** Table lookup rejects wrong thumb/mode and misses;
   `runtime_dispatch_with_exchange` updates `CPSR.T`; return-stack push/pop/
   cancel and overflow are tested.
3. **Memory/fault tests.** 4 MiB bounds, zero fill, image copy/hash, unaligned
   RAM, aligned MMIO, unaligned MMIO fault, and out-of-window access all have
   deterministic results.
4. **Bank execution replay.** Reuse the CTR-016 start and nine switch selectors
   through the target bridge on the host; compare R0-R15/CPSR/RAM against the
   existing IR reference. This is still host evidence.
5. **Target compile/link.** Compile the bridge and one generated bank for
   ARMv6K/VFPv2 and link them into the CTR application without libctru types in
   the core module.
6. **Hardware smoke only after the above.** The first hardware result must be
   labelled a smoke test, with device, launch type, memory mode, clock mode,
   build ID and workload. It does not establish game boot or performance.

M2 game-boot acceptance remains separate and is not met by any step above.

## 4. Unimplemented after this bridge

- Full ARM9/ARM7 instruction coverage beyond the generated bank.
- Interpreter fallback for PCs outside the generated bank.
- Interrupts, IRQ/FIQ entry/return, timers and event scheduling.
- Overlay loading/switching and bank registry epochs.
- DMA, VRAM, shared WRAM, TCM, cache and memory-access timing.
- Full MMIO/device models and their alignment/side-effect contracts.
- Save-state serialization of the guest CPU, call-return stack, bank state and
  pending events.
- Game reset/loader integration and the first-town boot.
- Any performance claim; the harness timing helpers are constants, not a
  model.

## 5. Open ABI questions

1. **CPU layout/ownership — resolved.** `dq_guest_cpu` is an ABI-identical
   view of `ArmCpuState` (no leading flag, no adapter, no sync boundary); see
   section 2.8 and CTR-042. The bridge now defines the object itself
   (`src/core/game_runtime.c`, exported symbol `g_cpu`); see section 2.10 and
   CTR-044. A link contains either that definition or a driver's own, never
   both.
2. **Bank registration — resolved.** `dq_runtime` holds a fixed table of up
   to eight registered banks. Each registration carries its own id and lookup,
   dispatch tries the active bank first and then every other registered bank,
   and a duplicate id is refused by name with the conflicting id; a miss in all
   banks stays one `DQ_RUNTIME_FAULT_DISPATCH`. `g_dispatch_arm9_block` is no
   longer assumed to be the only block (CTR-084/M2-102). The recompiler's own
   per-bank C symbol naming is still unproven: the emitter's `--bank-name` is
   the runtime id only, not a renamed `g_dispatch_arm9_block`.
3. **Validation rows:** Can the first bank use `validation == NULL` for
   immutable generated rows, or must the bridge implement content validation
   before any `validation != NULL` row is accepted? No row should be trusted
   merely because it is present.
4. **Entry path — answered for this bank.** The reset entry is a real crt0, and
   no emitted CTR-016 function is reachable from it within depth 12, directly
   or through literal-pool edges; see section 2.11 and CTR-046. The bank needs
   a fixture entry or a selection from the startup's own call tree. Neither a
   trampoline nor a second bank changes that: the startup does not call into the
   bank's code region at all.
5. **Stack and initial registers — startup known, first bank entry not.** The
   decoded startup sets SVC `0x027E3FC0`, IRQ `0x027E3F7C` and System
   `0x027E3B7C` in the uncached main-RAM mirror and clears the flags at
   `0x02000860` (section 2.11). The register state at the first *generated*
   entry is still open, because that entry is not on the reset path.
6. **Stop/yield contract:** Is a host instruction budget, a scheduler frame
   boundary, or a guest event the authority for stopping a slice? The test
   sentinel must not leak into production dispatch.
7. **Fast bus:** Will the target keep `g_runtime_deep_trace=1` for the first
   bridge, or implement a measured fast-window mirror? If fast, it must prove
   the same bytes/results as `dq_bus` and preserve the write/provenance rules
   generated code expects.
8. **Timing ABI:** Which cycle helpers are semantically required by the first
   bank, and which can be deterministic counters without being mistaken for a
   DS timing model?
9. **Exception ABI:** `runtime_swi`, `runtime_irq`, `runtime_mrs/msr` and
   coprocessor helpers must either be implemented or fail visibly; the first
   bridge must enumerate which of these the selected bank can reach.
10. **C/C++ linkage:** Generated bodies are C++-compiled but expose C linkage
    symbols. The target build must compile the same translation units with
    compatible flags and no C++-only ABI assumptions at the boundary.

## 6. Non-goals for this document

This document does not modify the harness, generate a bank, load a ROM, add a
target runtime source file, or assert that the CTR application executes
generated code. It records the smallest boundary and the evidence needed before
that claim can be made.
