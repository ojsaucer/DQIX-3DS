# ARM9 entry and reset path

Status: **verified-host, static decode plus bus preflight** (2026-12-02). One
USA dump, one bounded ARM9 image, no execution. This answers open question 4 in
[M2_RUNTIME.md](../architecture/M2_RUNTIME.md) ("how does the real reset entry
reach a generated bank") as far as static control flow can answer it, records
the stack/register contract the startup establishes, and (CTR-048, §5.1)
records the bus map the entry needs and the first address it still cannot
reach.

Tool: `tools/dqixboot.py` (dependency-free, same style as the other
`tools/dqix*.py` readers). Tests: `tools/tests/test_boot.py` (18 synthetic
cases). The decoder in the tool was cross-checked against
`arm-none-eabi-objdump -D -b binary -m arm` on the same image for every
instruction quoted below.

## 0. Input and how the address window was established

| Item | Value |
|---|---|
| Image | local ARM9 binary extracted by the CTR-016 gate (not committed) |
| Size | 994,912 B = `0xF4618` |
| Recorded decompressed ARM9 size | `0x000f2e60` (matches) |
| Assumed load address | `0x02000000` |
| Entry supplied | `0x02000800` (the recorded lead) |
| Image window | `0x02000000`-`0x020F4617` |
| Entry offset in image | `0x800` |

Three independent facts make load `0x02000000` the only consistent reading:

1. the size equals the recorded decompressed ARM9 size exactly;
2. `0x800` is exactly the DS secure-area boundary, so the entry is the first
   plaintext byte after the encrypted block — not an arbitrary address;
3. the literals the startup loads are absolute addresses that resolve to code
   inside this image (`0x02000954` is a byte-clear loop, `0x02000AB0` is CP15
   setup), which would not happen at any other load address.

**Not proven here:** the ROM header field at `0x24` was not read, because the
dump is not on this machine. The entry was supplied as the recorded lead and
the image is consistent with it. `--rom PATH` implements header-driven
resolution (entry from `0x24`, load from `0x28`) and is covered by synthetic
tests, but has not been run against the real dump.

## 1. What is at the entry

The entry is a NitroSDK-style crt0, not a vector table and not a branch into
game code. Decoded window (`--size 64`), grouped:

### 1.1 Reset prologue and CP15 setup

```text
02000800  mov   ip, #0x4000000
02000804  str   ip, [ip, #0x208]      ; write to 0x04000208
02000808  ldrh  r0, [ip, #0x6]        ; read 0x04000006
0200080c  cmp   r0, #0x0
02000810  bne   0x02000808            ; wait loop on that halfword
02000814  bl    0x02000ab0            ; CP15 setup
```

`0x02000AB0` is cache/MPU/TCM configuration: `mrc/mcr p15` on CR1, plus
invalidate-all (`cr7, cr5`), drain-write-buffer (`cr7, cr10, 4`), and DTCM
setup (`cr6, cr0..cr4`) writes. It returns via `bx lr`.

### 1.2 Stack setup in three modes

```text
02000818  mov   r0, #0x13
0200081c  msr   cpsr_c, r0            ; Supervisor
02000820  ldr   r0, [pc, #0x108]      ; 0x02000930 = 0x027E0000
02000824  add   r0, r0, #0x3fc0
02000828  mov   sp, r0                ; SVC sp = 0x027E3FC0
0200082c  mov   r0, #0x12
02000830  msr   cpsr_c, r0            ; IRQ
02000834  ldr   r0, [pc, #0xf4]       ; 0x02000930 = 0x027E0000
02000838  add   r0, r0, #0x3fc0
0200083c  sub   r0, r0, #0x40
02000840  sub   sp, r0, #0x4          ; IRQ sp = 0x027E3F7C
02000844  tst   sp, #0x4
02000848  beq   0x02000850
0200084c  b     0x02000854
02000850  sub   sp, sp, #0x4          ; (taken only when sp bit 2 is clear)
02000854  ldr   r1, [pc, #0xd8]       ; 0x02000934 = 0x00000400
02000858  sub   r1, r0, r1            ; r1 = 0x027E3B80
0200085c  mov   r0, #0x1f
02000860  msr   cpsr_cxsf, r0         ; System mode, flags cleared
02000864  sub   sp, r1, #0x4          ; System sp = 0x027E3B7C
```

### 1.3 Passive-memory clears, then module/region initialization

```text
02000868  mov   r0, #0x0
0200086c  ldr   r1, [pc, #0xbc]       ; 0x027E0000
02000870  mov   r2, #0x4000
02000874  bl    0x02000954            ; clear 16 KiB at 0x027E0000
02000878  mov   r0, #0x0
0200087c  ldr   r1, [pc, #0xb4]       ; 0x05000000
02000880  mov   r2, #0x400
02000884  bl    0x02000954            ; clear palette RAM
02000888  mov   r0, #0x200
0200088c  ldr   r1, [pc, #0xa8]       ; 0x07000000
02000890  mov   r2, #0x400
02000894  bl    0x02000954            ; clear OAM
02000898  ldr   r1, [pc, #0xa0]       ; 0x02000BA0 (descriptor table)
0200089c  ldr   r0, [r1, #0x14]       ; = 0x0209BCF4
020008a0  bl    0x02000970            ; module/block load
020008a4  bl    0x02000a1c            ; region init
```

`0x02000954` is a word-fill loop (`str r0, [r1], #4` up to `r1 + r2`), so it
uses no stack. That is why the stacks can be pointed at the region this call
clears: the clear happens before anything pushes.

The descriptor table at `0x02000BA0` holds absolute image addresses — including
`0x020F4618`, the ARM9 end — followed by two 4-byte compression magics
(`0x04027539`, `0xDEC00621`). It is **data, not code**; the startup only reads
it through `ldr`.

### 1.4 BSS clear with cache maintenance, markers, stubs, constructors

```text
020008a8  ldr   r0, [pc, #0x90]       ; 0x02000BA0
020008ac  ldr   r1, [r0, #0xc]        ; 0x020F2E60
020008b0  ldr   r2, [r0, #0x10]       ; 0x021536E0
020008b4  mov   r3, r1
020008b8  mov   r0, #0x0
020008bc  cmp   r1, r2
020008c0  bcc   0x020008c8
020008c4  b     0x020008cc
020008c8  str   r0, [r1], #0x4
020008cc  bcc   0x020008bc            ; word clear over [0x020F2E60, 0x021536E0)
020008d0  bic   r1, r3, #0x1f
020008d4  mcr   15, 0, r0, cr7, cr10, {4}
020008d8  mcr   15, 0, r1, cr7, cr5, {1}   ; clean+invalidate D by range
020008dc  mcr   15, 0, r1, cr7, cr14, {1}  ; invalidate I by range
020008e0  add   r1, r1, #0x20
020008e4  cmp   r1, r2
020008e8  blt   0x020008d4
020008ec  ldr   r1, [pc, #0x50]       ; 0x027FFF9C
020008f0  str   r0, [r1, #0x0]        ; store 0 at 0x027FFF9C
020008f4  ldr   r1, [pc, #0x34]       ; 0x027E0000
020008f8  add   r1, r1, #0x3fc0
020008fc  add   r1, r1, #0x3c         ; 0x027E3FFC
02000900  ldr   r0, [pc, #0x40]       ; 0x01FF8000
02000904  str   r0, [r1, #0x0]        ; store 0x01FF8000 at 0x027E3FFC
02000908  bl    0x0200d890            ; body is `bx lr`
0200090c  bl    0x02000b98            ; body is `bx lr`
02000910  bl    0x0200edc8            ; static-constructor walk
02000914  ldr   r1, [pc, #0x30]       ; 0x0200094c = 0x02000C9C
02000918  ldr   lr, [pc, #0x30]       ; 0x02000950 = 0xFFFF0000
0200091c  tst   sp, #0x4
02000920  bne   0x02000928
02000924  b     0x0200092c
02000928  sub   sp, sp, #0x4
0200092c  bx    r1                    ; tail transfer to 0x02000C9C
```

`0x0200EDC8` walks a null-terminated table at `0x020EEB18` and `blx`es each
entry — a static-constructor/init array, i.e. a loop of indirect calls.

### 1.5 Control-flow shape

Straight-line initialization with exactly two intra-body loops (the halfword
wait at `0x02000808`, the clear/cache range loops) and one conditional merge
at `0x02000850`. There is no vector table, no jump table, and **no direct
branch into game code**: the body ends with `bx r1`, where `r1` came from a
literal pool entry.

## 2. Where the reset path goes

`tools/dqixboot.py` follows direct `B`/`BL` targets breadth-first with a depth
bound, de-duplicating bodies already decoded.

| Mode | Depth | Functions | Instructions | Bank window |
|---|---|---|---|---|
| direct only | 0 | 1 | 76 | not reached |
| direct only | 3 | 8 | 220 | not reached |
| direct only | **3+ (saturated)** | **8** | **220** | not reached at any depth |
| direct + literal edges | 6 | 296 | 6,809 | not reached |
| direct + literal edges | 12 | 316 | 8,119 | not reached |

Direct-only saturates at 8 functions: adding depth changes nothing, so the
result is not an artifact of the bound. The reason is structural — the only
transfer out of the startup body is the indirect `bx r1` at `0x0200092C`, so
every function below it is outside a direct-branch closure.

With the decomp's symbol map (`reach_closure.py --symbols`) a body is also
clamped at its own symbol end, so a cold path past the symbol no longer
inflates it: the same direct walk from `0x02000800` is **321 functions /
8,087 instructions** at depth 12 (300 / 6,867 at depth 6), and with the
initializer table **493 / 11,895** (475 / 10,988 at depth 6). The rows above
are the shared decoder without that clamp; the difference is one cold path:
`_fadd`'s `bmi 0x0200CAB0` made it 0x804 B before the clamp and it is the
symbol's own 0x21C B after it.

Following a named function pointer passed in `r0`-`r3` at a `bl`/`blx` (the
`__cxa_vec_ctor` constructor argument and the runtime-installed callback
table) adds **351 / 8,420** for the direct roots and **586 / 12,896** with
the table (`--no-pointers` turns it off). Only a *decomp-named* target is
followed, because without the symbol map an in-image word in `r0`-`r3` can
be data.

These are the 2026-12-04 re-derivation **after** the shared decoder was taught
that `pop {...,pc}` and `ldm ...,{...,pc}` end a body and that `blx rN` is a
call. Before that, a body decoded straight through a function's return into the
next function, so the figures this section used to quote were inflated that
way. The insn counts in the first-hop trace below are from the pre-fix
`explore` run, so only the addresses and stop reasons are re-verified here.

Ordered trace of the first hops in direct-only mode:

```text
d0 02000800  indirect   76 insns   via bx r1, pool 0x0200094c = 0x02000c9c
d1 02000808  indirect   74 insns   (the wait-loop target, same body)
d1 02000ab0  return     46 insns   CP15 setup
d1 02000954  return      7 insns   word fill
d1 02000970  return     43 insns   module/block load
d1 02000a1c  return     36 insns   region init
d1 0200d890  return      1 insn    bx lr stub
d1 02000b98  return      2 insns   bx lr stubs
d1 0200edc8  return      4 insns   constructor walk (its `__cxa_vec_ctor` pointers are literal arguments, now followed)
```

Indirect targets are reported, not invented: the `bx r1` terminator records
`pool 0x0200094C = 0x02000C9C`, and the constructor walk records the table
address `0x020EEB18` as the only way further.

## 3. Is the CTR-016 bank window reachable?

Bank window: `0x0208CF98`-`0x0208E824` (27 emitted functions, 20 excluded
data-tail extents).

**By direct branches: no, at any depth.** The direct closure saturates at 8
functions / 220 instructions and never enters the window.

**By direct branches plus the literal edges: no longer at any depth
(2026-12-04).** The recorded path was

```text
0x02000800  entry
0x02000C9C  startup tail target        (indirect: bx r1, pool 0x0200094C)
0x020AC910
0x020ABB64
0x020A9A50
0x020120D4
0x0208E0A8  first address inside the window
```

and it breaks at `0x020ABB64` -> `0x020A9A50`: its 0x4C-byte body has no such
edge. That hop only decoded because the old `0x020ABB64` body ran past its
return into the next function, so the path is withdrawn with the return fix.
The target `0x0208E0A8` is also one of the 20 extents the CTR-016 gate
excluded (`func_0208e0a8`, 12 B, recorded reason: post-return literal pool
`0x0208E0B0`-`0x0208E0B3`), so it never had a dispatch row either.

Checking the emitted set directly (depth 12, 586 functions, 12,896
instructions with the initializer table and the pointer model; 321 / 8,087
with the direct roots only):

| Set | Reached |
|---|---|
| 27 emitted bank functions | **1 / 27** (`func_0208E4BC`, `0x0208E4BC`) |
| 20 excluded extents | **0 / 20** |
| literal-pool values inside the window | 0 |

So: the window is not on the static reset path within this bound, and
exactly one emitted bank entry is reached by it (`func_0208E4BC`); the other
26 are not. The missing link is not a branch the
tool cannot follow — it is that the CTR-016 bank was selected from the
gate's replay of a code region this startup does not call directly, and the
one recorded path into it depended on a body decoding through its return.

## 4. Initial stack pointer and register contract

The startup does set every stack it uses, explicitly:

| Mode | SP set at | Value | Resolves to |
|---|---|---|---|
| Supervisor (`0x13`) | `0x02000828` `mov sp, r0` | `0x027E3FC0` | mirror of `0x023E3FC0` |
| IRQ (`0x12`) | `0x02000840` `sub sp, r0, #4` | `0x027E3F7C` | mirror of `0x023E3F7C` |
| System (`0x1F`) | `0x02000864` `sub sp, r1, #4` | `0x027E3B7C` | mirror of `0x023E3B7C` |

`0x027E0000` = `0x02400000 + 0x3E0000`. On a DS, `0x02400000`, `0x02800000` and
`0x02C00000` are **uncached mirrors of main RAM**, so `0x027E3FC0` maps to
physical `0x023E3FC0` — the top of the 4 MiB window. The startup deliberately
places its stacks in the uncached mirror, and the 16 KiB clear at `0x027E0000`
(1.3) clears exactly that stack region before first use. No DSi extended-RAM
assumption is needed.

Other contract facts:

- `CPSR` is not preserved: `0x02000860` `msr cpsr_cxsf, #0x1F` clears the flags
  and switches to System mode.
- `r0`-`r3` and `r12` are scratch; no argument registers are set up for the
  tail transfer.
- `lr` at the tail is `0xFFFF0000` (`0x02000918`), i.e. not a RAM address. A
  return from the tail target lands outside main RAM. This is the startup's
  "do not return" marker, and any runtime that treats return-to-LR as a stop
  must special-case it rather than dispatch it.
- The MMIO writes at `0x04000208` and the `0x04000006` read are the only I/O in
  the window; a bridge without MMIO regions faults there first.

## 5. Decision input for the bridge

1. **Entry PC.** `0x02000800` is a real, decodable crt0 entry at the
   secure-area boundary and is consistent with load `0x02000000`. It is a good
   `--entry` value for a startup probe, and the header field at `0x24` should
   be the authority once the ROM is available locally.
2. **The bank is not on the reset path.** No emitted CTR-016 function is
   reachable from reset within depth 12. "Boot the game through the bridge by
   starting at the reset vector" is therefore not a valid next step with this
   bank; the bank needs a fixture entry (as `tools/m2/replay.cpp` already does)
   or a bank selected from the startup's own call tree.
3. **The bus must map the uncached mirror.** *(Resolved, CTR-048.)* The first
   stack write of the real startup targets `0x027E3FC0`, which is outside the
   `0x02000000` window. `dq_bus` now supports RAM aliases, and the game runtime
   attaches `0x02400000` as the one window onto the same
   4 MiB backing store, so `0x027E3FC0` and `0x023E3FC0` are the same bytes and
   cannot diverge. Cache semantics are not modeled: an alias is plain RAM.
4. **Stop semantics.** The tail `bx` to `0x02000C9C` with `lr = 0xFFFF0000`
   means a return-based stop contract cannot be used for this entry; the
   runtime needs an explicit stop request (which `dq_runtime_request_stop()`
   already is) or a dispatch fault.
5. **MMIO before code.** *(Resolved, CTR-048.)* The `0x04000208` write (IME)
   and `0x04000006` read (VCOUNT) now exist as explicit bus regions
   (`src/core/ds_mmio.c`). VCOUNT reads 0, so the startup's wait loop takes its
   exit on the first poll; IME stores bit 0 only, so the `0x04000000` literal
   the crt0 writes leaves interrupts masked. Every other offset in
   `0x04000000-0x04000FFF` stays unmapped and faults.

## 5.1 Bus map of the reset path (CTR-048, CTR-049)

`tools/m2/reset_probe.c` (`scripts/check_m2_reset.sh`) drives the decoded entry
body's accesses through the same `dq_bus` the runtime hands to generated code.
It is an access-sequence preflight, not execution: there is still no
instruction decoder, and the entry attempt itself stops at the dispatch layer.

| Access (pc) | Address | Mapped by | Result |
|---|---|---|---|
| `02000800` write32 | `04000208` IME | `ds_mmio.c` | ok, `ime` bit 0 = 0 |
| `02000808` read16 | `04000006` VCOUNT | `ds_mmio.c` | ok, reads `0x0000` |
| `02000874` write32 | `027E0000` / `027E3FFC` | RAM alias | ok, same bytes as `023E0000` / `023E3FFC` |
| `02000884` write32 | `05000000` ... `050003FC` | `ds_vram.c` | ok, stored; visible at `05000400`+ |
| `02000894` write32 | `07000000` ... `070003FC` | `ds_vram.c` | ok, stored |
| `020008F0` write32 | `027FFF9C` | RAM alias | ok |
| `02000904` write32 | `027E3FFC` | RAM alias | ok, `0x01FF8000` reads back at `023E3FFC` |

No access in the entry body is unmapped any more: the clears land in real
stores, and the stack block is the same bytes as main RAM. What still stops the
startup is not an address but the code the runtime can execute. By default
entering `0x02000800` records `DQ_RUNTIME_FAULT_DISPATCH` at that PC: the
runtime reaches its dispatch layer and finds no generated body for the reset
path — the CTR-016 bank was not selected from this call tree (§3) — and that is
not a bus failure.

With the opt-in interpreted entry (CTR-100, M2-114) the runtime runs the reset
entry instead. Since CTR-101 (M2-115) the interpreter also covers the extra
load/store forms (LDRH/STRH/LDRSB/LDRSH, immediate offset), so on the real image
the entry now runs six instructions and stops at a coprocessor transfer:

| pc | instruction | result |
|---|---|---|
| `0x02000800` | `mov ip,#0x04000000` | ok |
| `0x02000804` | `str ip,[ip,#0x208]` (IME store) | ok |
| `0x02000808` | `ldrh r0,[ip,#6]` (VCOUNT, reads 0) | ok |
| `0x0200080C` | `cmp r0,#0` | ok, Z set |
| `0x02000810` | `bne` back to the poll | ok, not taken |
| `0x02000814` | `bl` to `0x02000AB0` | ok |
| `0x02000AB0` | `0xEE110F10` `mrc p15,…` (CP15 control read) | **refused: coprocessor** |

So the first stop is `0x02000AB0`, `DQ_RUNTIME_FAULT_UNIMPLEMENTED` with
`fault_detail=coprocessor` after 6 executed instructions. CP15 is not modelled:
implementing it needs the register semantics documented, not guessed. What stops
a run after the control-register read is not measured.

Observed preflight output (host, no image):

```text
reset bus ram=0x02000000+0x400000 mirrors=3 io=4
reset entry pc=0x02000800 result=dispatch-fault fault_pc=0x02000800
reset first_unmapped=none
reset ok=10 fault=0
reset state=preflight
```

With `--arm9 <image>` the probe also loads the image and decodes the first word
at the entry. The local dump holds `0xE3A0C301`, i.e. `mov ip, #0x04000000`
through the `{imm8=1, rotate=3}` encoding. The probe checks the decoded
immediate rather than one encoding, because `{imm8=4, rotate=4}` is equally
valid: the first word of the image confirms the decoded instruction without
over-specifying how the assembler spelled it.

## 6. What this does not prove

- The preflight executes nothing. Every statement above §5.1's opt-in paragraph
  is a static decode of one image plus a replay of its access sequence; the
  two-instruction interpreted entry (M2-114) only establishes the first stop,
  not startup behaviour.
- The BIOS/loader handoff is not modeled: nothing here says how the image got
  to `0x02000000` or what `0x04000006` returns at reset.
- One dump only (USA `YDQE`, ARM9 SHA-1
  `c7bd3a50bb95fcd0f4b8469d509718c549ffabc1`). Europe/Japan are not checked.
- Reachability is bounded, not exhaustive. "Not reached at depth 12" is not
  "never called"; the closure still has 17 unfollowed targets at depth 12.
- Indirect transfers are followed only when the target came from an in-image
  PC-relative literal. Computed jumps, tables of function pointers other than
  the constructor array, and Thumb interworking are not resolved.
- `0x02000C9C` is described as "the startup tail target". Calling it `main` is
  an inference from the crt0 shape, not a proven symbol.
- The bus map is a model, not hardware: VCOUNT always reads 0, so no beam
  position or VBlank edge is proven, and cached versus uncached behaviour is
  identical by construction because the mirrors are one array.
- No game boot, no first town, no performance claim.

## 7. Reproduce

```bash
# entry window and direct closure
python3 tools/dqixboot.py --arm9 <arm9.bin> --entry 0x02000800 --size 64

# reachability of the CTR-016 window, direct edges only
python3 tools/dqixboot.py --arm9 <arm9.bin> --entry 0x02000800 \
    --trace-depth 8 --watch 0x0208CF98:0x0208E824

# same, following the literal-loaded tail transfer
python3 tools/dqixboot.py --arm9 <arm9.bin> --entry 0x02000800 \
    --trace-depth 6 --follow-literals --watch 0x0208CF98:0x0208E824

# entry from a ROM header instead of --entry
python3 tools/dqixboot.py --rom <dump.nds> --arm9 <arm9.bin> --json

# regression suite
python3 -m unittest discover -s tools/tests
```

Observed on the local image: `direct only, depth<=6+` → 28 functions, 1,865
instructions, `reachable=false`; `direct+literal, depth<=6` → 1,022 functions,
133,528 instructions, `reachable=true` with the path in section 3.
