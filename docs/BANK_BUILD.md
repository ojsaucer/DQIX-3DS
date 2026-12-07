# Building the 3DS package with a generated bank

`make` builds the port as it always has: the guest runs on the interpreter in
`src/core`, and nothing generated is compiled in. A second build links one
generated bank so a recompiled guest function runs as native ARM11 code on the
device instead of being interpreted.

That bank is derived from the owner's ARM9 image, so it is game-derived code
and never enters git. This file describes the local, reproducible path from the
owner's image to a package.

## 1. Emit the bank (once per image)

```sh
scripts/emit_target_bank.sh --arm9 <dump>/arm9.bin            # profile wide
scripts/emit_target_bank.sh --arm9 <dump>/arm9.bin --profile reset \
    [--itcm <dump>/itcm.bin]
```

The script writes to `build/bank/<profile>/` (ignored):

| file | purpose |
| --- | --- |
| `arm9_block.c`, `arm9_block.h` | the generated function bodies |
| `arm9_block_dispatch.c` | the bank's dispatch table (`g_dispatch_arm9_block`) |
| `manifest.txt` | profile, input SHA-1, config hash, function count, recompiler pins |
| `emit_arm9_block.log` | the emitter's own report (finder counts, bank size) |

It refuses to run unless the inputs match the recorded pins:

- ARM9 SHA-1 `c7bd3a50bb95fcd0f4b8469d509718c549ffabc1`,
- ndsrecomp `60f6652e815a5b07e5ba63457ec951e65ffcb75d`, its
  `arm-recomp-core` submodule `90b6c510a7471c9c7146c0e8c8f5d9e6d7b13e57`,
- the tracked exact-size finder patch (`...-exact-size-boundaries.patch`),
  whose SHA-256 is pinned in the script.

The recompiler itself is built once into `build/tools/` from a `git archive` of
the pinned checkout plus that patch, and cached with a stamp that names the ref,
the submodule and the host compiler. `--force` rebuilds it. The reference tree
is read-only here: the script never edits it.

### Profiles

- **wide** (default) — the tracked `tools/ctr016/arm9_wide.toml` bank, entry
  `0x0208D9E8`. That entry reads a synthetic fixture the driver writes into
  guest RAM and returns; it needs no image bytes, so it is the one that can run
  on a device. This is the profile linked below.
- **reset** — the reset-path bank compared by
  `tools/ctr016/check_reset_path.sh`. Its TOML is regenerated from
  `tools/ctr016/arm9_reset_seeds.json` for entry `0x02000800`; with `--itcm`, a
  second bank `arm9_itcm` is emitted for the loader-copied module at
  `0x01FF8000` (313 + 38 functions for the recorded USA image).
  Its entry runs the game's crt0, which reads the loaded image, so it is not an
  on-device run. It also does not link yet: the bank calls `runtime_swi`, a hook
  the CTR-016 harness supplies for the BIOS call at `0x020001C0`, and the
  target-side ABI glue (`src/m2/`) has no implementation of that service. The
  link stops with `undefined reference to 'runtime_swi'`. Wiring a BIOS service
  boundary into the target glue is separate work; until then only the **wide**
  profile links.

## 2. Link it

```sh
make bank                              # uses build/bank/wide
make BANK=build/bank/reset             # a specific emitted bank
```

`make bank` fails with a message (not a build error) when the bank has not been
emitted. `make BANK=` is the same build as the older `make SMOKE_BANK=<gen>`
(which still works and is unchanged); it produces:

- `dqix3ds-bank.elf` and `dqix3ds-bank.3dsx`,
- in `build/ctr-bank/`, separate from the ordinary `build/ctr/`.

Only in that build is `src/m2` compiled: it supplies the generated code's ABI
symbols (`g_cpu`, the slow bus helpers, the dispatch/link hooks) on top of the
port's own runtime, and `include/dqix3ds/smoke.h`. With no bank, an empty
`src/ctr/smoke.c` reports `smoke   not-built`, so the ordinary package's report
gains no claim it did not have.

## 3. What runs

`src/ctr/main.c` calls `dq_smoke_run()` during startup and prints one line:

```
smoke   returned entry=0x0208D9E8 insns=… disp=… fault=… hash=0x……
```

The driver registers the bank with the runtime
(`dq_game_runtime_register_bank`), resets the guest, writes the synthetic
fixture, and enters the bank entry with `dq_game_runtime_enter()`. A dispatch
miss is a recorded fault, not a silent fallthrough; the interpreter is not used
as a fallback, and the bank's own returns are what stop the run when the entry
returns to its caller marker.

Because the fixture is synthetic and the address window is the same, the
device's line is expected to match the host twin (`tools/m2/smoke_host.c`):
`returned`, the same instruction count, and the same memory digest. Equality is
the evidence that generated guest code executed correctly on ARM11.

## What is not verified

- I could not run the package on hardware. Building and linking here proves the
  bank compiles for ARMv6K and that its symbols resolve into the ELF; it does
  not prove the device's digest matches the host twin.
- The **reset** bank links but its run is unverified: its BIOS-call hook,
  `runtime_swi`, now exists on the target in `src/m2/smoke_bank.c` — it builds a
  `dq_bios_mem` over the application bus, calls the port's `dq_bios_swi` and
  resumes the bank at `R15` with the THUMB rule (the emitted dispatch table has
  both `0x020001C0` and `0x020001C2` rows for the thunk), recording a named gap
  for an unmodelled SWI. That path has never executed on hardware; only its
  symbols and dispatch rows are verified. The bank's entry still needs the
  owner's image loaded into guest RAM at run time.
- The checkout under `references/` must be clean; the script fails rather than
  building from modified reference sources.
