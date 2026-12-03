# CTR-050 — reset path past `0x02000970`

Status: **verified-host** for the whole reset path up to the first static
initializer. Host/execution evidence only; no target or hardware claim.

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

## Evidence: the gate passes up to that boundary

```
DQIX_ARM9_BIN=<arm9.bin> tools/ctr016/check_exact_size_boundary.sh \
  --config build/ctr016-reset/arm9_reset.toml \
  --expected-functions 10 --no-32 \
  --start 0x02000800 --stop 0x020E5920 --keep
...
[finder] ...
[emit] bank 'arm9_block': 10 functions (1 body shard)
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS (526132/526132)
CTR-016 exact-size boundary: PASS
```

Both sides execute and stop at the same guest PC `0x020E5920`, so the
comparison covers **the whole reset path**: the IME write, VCOUNT wait,
`func_02000954` stack/palette/OAM clears, the LZ77 call at `0x02000970`
(null input in the harness fixture, so both sides take the decompressor's own
null guard), `func_02000A1C` region init, the BSS clear and cache
maintenance by range, the mapper writes at `0x027FFF9C`/`0x027E3FFC`, the
`0x0200D890`/`0x02000B98` stubs, and the `__do_global_ctors` walk itself
(`0x02000EDC8`) up to its first `blx`.

The `--stop` address is the walk loop's `blx` target, not a fake return
address: the generated side's `runtime_dispatch_with_exchange` hit a
non-banked row and the harness stops there by design, and the interpreter is
stopped at the same PC before executing it. No comparison was weakened: the
step budget, the null-LZ fixture, the bank contents and the per-instruction
state compare are unchanged.

## Remaining closure

To pass the constructor walk, the bank must contain the 42 static initializers
at `0x020EEB18` (`0x020E5920` … `0x020E68F4`) and everything they call.
Those are game C++ constructors and their allocator/string/memory helpers, not
startup code: they are the first real game-module entry points and need their
own decoded range and seed entries (symbol names at
`references/dqix-decomp/config/usa/arm9/symbols.txt` start at line 6168). Until
then `--stop 0x020E5920` is the correct gate for the reset path, and the
next closure target is `__sinit_020e5920` itself.

`check_tail_exclusions.py` still passes 2/2 for the reset manifest; the wide
bank and its 20 exclusions are untouched.
