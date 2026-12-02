# ARM attributes and the v7 ELF merge (CTR-030)

Status: **verified-host** for `tools/elfattr_audit.py`; the **current-source**
v7 merge is fixed and the linked ELF now reports `v6K`/`Thumb-1` and audits
clean. The exact shipped `dist/dqix3ds.elf` is still absent, so only that
artifact remains unverified. The original same-source reproduction below
identifies the merge source.

## Result

The isolated reproduction links to `Tag_CPU_arch: v7` / `Thumb-2` while the
project objects and libctru are `v6K`. The only v7-tagged input available to
that link is:

```text
C:/devkitPro/devkitARM/lib/gcc/arm-none-eabi/16.1.0/armv6k/fpu/libgcc.a(_sync_dmb.o)
```

The link map pulls it for `__sync_synchronize_dmb`:

```text
libgcc.a(_sync_dmb.o)
  (__sync_synchronize_dmb)
...
.text  0x00000000  0x8  libgcc.a(_sync_dmb.o)
...
__sync_synchronize = __sync_synchronize_dmb
```

Its `.text` contains `dmb sy`; that section is discarded from the final image
by section garbage collection (its map address/size is `0x0`/`0x8`, and the
symbol is an absolute `0x0` alias). The final ELF therefore merged the member's
attributes while containing no `dmb`. This is exactly why the attribute is not
a safe proxy for ISA use.

The cause is in the toolchain specs, not a source caller. `3dsx.specs`
contains `%include <sync-dmb.specs>`; `sync-dmb.specs` adds
`--defsym=__sync_synchronize=__sync_synchronize_dmb` whenever the standard
library is linked. That definition is enough to pull `_sync_dmb.o` even though
nothing calls the barrier.

## Fix (2026-12-02)

The current source defines the symbol the spec expects in
`src/ctr/sync_armv6k.c`:

```c
__attribute__((noinline, used))
void __sync_synchronize_dmb(void)
{
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 5" : : "r"(0) : "memory");
}
```

This is the ARMv6K CP15 DMB form used by libgcc's own
`_sync_cp15dmb.o`. The Makefile adds
`-Wl,--undefined=__sync_synchronize_dmb` to keep the function against
`--gc-sections`; the default spec then resolves its alias to this local
function instead of pulling the v7 archive member. No optimization or barrier
semantics change for callers: a full barrier remains a full barrier.

The fix is current-source only. No shipped artifact was rebuilt or replaced.

## Why `dist/dqix3ds.elf` could not be audited

`dist/` contains only `dqix3ds.3dsx`, `dqix3ds.cia`, `dqix3ds-source.zip`,
`SHA256SUMS` and `qr-install.png`. There is no `dqix3ds.elf`:

```text
$ ls -l dist
-rw-r--r-- ... dqix3ds-source.zip
-rw-r--r-- ... dqix3ds.3dsx
-rw-r--r-- ... dqix3ds.cia
-rw-r--r-- ... qr-install.png
```

The `.3dsx` is not an ELF and does not carry the `.ARM.attributes` section.
Without the shipped ELF or its link map, the exact dist link cannot be proven
from this checkout. The bounded reproduction below uses the same source and
devkitARM 16.1.0/libctru image, in `/tmp`, and does not touch `dist`.

## Pre-fix reproduction (historical)

Before the fix, run in an isolated copy so `dist` is untouched:

```sh
mkdir -p /tmp/ctr030-build
tar --exclude=.git --exclude=references --exclude=dist \
    --exclude=build --exclude=site/public -cf - . | \
  (cd /tmp/ctr030-build && tar xf -)
cd /tmp/ctr030-build
CC=/c/devkitPro/devkitARM/bin/arm-none-eabi-gcc
FLAGS="-g -O2 -std=gnu11 -mword-relocations -ffunction-sections -fdata-sections \
  -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -mtp=soft \
  -Iinclude -I/c/devkitPro/libctru/include -Ibuild/ctr -D__3DS__"
for src in src/core/*.c src/ctr/*.c; do
  "$CC" $FLAGS -c "$src" -o "build/ctr/$(basename "${src%.c}").o"
done
"$CC" -specs=3dsx.specs $FLAGS build/ctr/*.o \
  -L/c/devkitPro/libctru/lib -lctru -lm \
  -o dqix3ds_repro.elf -Wl,-Map,dqix3ds_repro.map
```

Results:

| Item | Result |
|---|---|
| Reproduced ELF | 1,209,904 bytes |
| `Tag_CPU_arch` | `v7` |
| `Tag_CPU_arch_profile` | `Application` |
| `Tag_THUMB_ISA_use` | `Thumb-2` |
| `Tag_FP_arch` | `VFPv2` |
| `Tag_ABI_VFP_args` | `VFP registers` |
| `.ARM.attributes` | offset `0x0a8f82`, size `0x2f` (47 bytes) |
| instruction scan | 0 unsafe findings |
| v7 input | `libgcc.a(_sync_dmb.o)` only |

`readelf -A` over the selected `armv6k/fpu/libgcc.a` found 1,768 `v6K`
members and exactly one `v7` member; `libctru.a` has 153 `v6K` members. No
other linked archive contains a v7 member.

The reproduced ELF is not byte-identical to the documented dist artifact
(1,211,904 bytes in `TASKS.md`); it was not substituted for it.

## Current-source linked build

On 2026-12-02 the current working tree was built with the local devkitARM
16.1.0 toolchain through the intended devkitPro shell:

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=/opt/devkitpro/devkitARM
make clean && make -j2
bash scripts/check_elf_audit.sh dqix3ds.elf
```

| Item | Result |
|---|---|
| `dqix3ds.elf` | 1,212,008 B, sha256 `10be748f…557c` |
| Link map | 409,565 B, sha256 `48f7cfa2…5433` |
| `.ARM.attributes` | offset `0x0a97bb`, size `0x2f` |
| `Tag_CPU_arch` / profile | `v7` / `Application` |
| `Tag_THUMB_ISA_use` / `Tag_FP_arch` | `Thumb-2` / `VFPv2` |
| `Tag_ABI_VFP_args` | `VFP registers` |
| instruction scan | 0 findings; PASS |
| `clrex` / `udf #0` | 4 / 1 (ARMv6K / allowed trap) |
| `_sync_dmb.o` map entry | `.text 0x0/0x8`; `.data`/`.bss` zero |

This proves the merge behavior on the pre-fix current source and the new CI
checker against a real target link. It is not the shipped `dist` artifact: the
root `dqix3ds.elf` and `build/ctr/dqix3ds.map` are ignored build outputs and
were copied only to `/tmp/ctr030-current-evidence` for inspection.

## Current-source fixed build

A clean build through the actual project Makefile, run in the devkitPro MSYS
shell, used all `src/core/*.c` and `src/ctr/*.c` including
`src/ctr/sync_armv6k.c`:

```sh
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=/opt/devkitpro/devkitARM
make clean && make -j2
bash scripts/check_elf_audit.sh dqix3ds.elf
```

The resulting ELF is 1,212,616 B (`sha256 061902…6b769b`; `.text` 146,292 B,
`.data` 7,600 B, `.bss` 862,384 B; map 408,934 B). The 3DSX is 169,488 B.

| Item | Result |
|---|---|
| `Tag_CPU_name` | `MPCore` |
| `Tag_CPU_arch` | `v6K` |
| `Tag_THUMB_ISA_use` | `Thumb-1` |
| `Tag_FP_arch` | `VFPv2` |
| v7 input | none; no `_sync_dmb.o` / `_sync_cp15dmb.o` map entry |
| local barrier | `__sync_synchronize_dmb` at `0x001035c4`; `mcr 15, 0, r3, cr7, cr10, {5}` |
| instruction scan | 0 findings; PASS |
| `scripts/check_elf_audit.sh` | PASS |

The same fix was also linked in an isolated object directory (1,210,412 B,
sha256 `c708b454…b5bf`); it produced the same `v6K`/`Thumb-1` attributes and
zero instruction findings. The actual Makefile build is the authoritative
result because it exercises the project source list and link flags together.

The map resolves `__sync_synchronize = __sync_synchronize_dmb` to the nonzero
local function; there is no absolute-0 alias. The function is retained
explicitly by the linker flag, so removing the flag is a visible regression
rather than a silent fallback to libgcc.

## Tool

`tools/elfattr_audit.py` parses `readelf -A/-h/-S` and scans `objdump -d`:

```sh
python tools/elfattr_audit.py /tmp/ctr030-build/dqix3ds_repro.elf \
  --readelf /c/devkitPro/devkitARM/bin/arm-none-eabi-readelf \
  --objdump /c/devkitPro/devkitARM/bin/arm-none-eabi-objdump
```

It reports the `.ARM.attributes` section offset/size, every archive member's
`Tag_CPU_arch`/`Tag_FP_arch`/`Tag_THUMB_ISA_use`/`Tag_ABI_VFP_args`, and the
instruction findings. Exit codes:

- `0`: safe (the known v7/Thumb-2 merge is a warning, not a failure);
- `1`: genuinely unsafe attributes or instructions;
- `2`: missing file/tool or read failure.

The policy deliberately accepts `v7` only as the known merge, accepts
`VFPv2`, and accepts ARMv6K's `clrex`. The instruction gate is now a
default-deny ARMv6K/VFPv2 allowlist: any mnemonic outside it fails, including
`movw`, `movt`, `sdiv`, `udiv`, `addw`, `subw`, `pldw`, `dmb`, `dsb`, `isb`,
`ubfx`, `sbfx`, `bfi`, `bfc`, `rbit`, Thumb-2 `it`/`cbz`/`cbnz`/`tbb`/`tbh`,
and every `.w` wide form. It also rejects NEON attributes and NEON vector data types (`.8`/`.16`/`.32`/`.64` and `.i`/`.s`/`.u` forms), VFPv3
or later and any unknown FP architecture, a non-VFP `Tag_ABI_VFP_args`, and an
allowed hardware divide. `clrex` is ARMv6K, not ARMv7-only. VFP operands using `q0`-`q15` or
`d16`-`d31` fail as VFPv3/NEON even when the mnemonic itself is VFPv2, while
comments and literal pools are not treated as operands. `udf` is accepted
because GNU as accepts `udf #0` with `-march=armv6k`; the reproduced ELF
contains one such trap. Undecoded `.inst` records fail rather than being
silently skipped, while
literal-pool directives (`.word`, `.byte`, etc.) are ignored. The audit also
rejects non-ELF/non-ARM/non-ELF32 input and any nonzero `readelf`/`objdump`
exit (exit 2) instead of reporting a vacuous PASS.

## Automatic checks

CI checks both ends with `scripts/check_elf_audit.sh`:

- the **host** job audits the compiled fixture and requires exit `1` with exactly
  the two operand findings (`q0` and `d16`);
- the **target** job audits the linked `dqix3ds.elf` and requires exit `0`.

For the fixed current-source ELF:

```sh
PYTHON=/c/msys64/ucrt64/bin/python.exe \
  bash scripts/check_elf_audit.sh /tmp/ctr030-links/full-fixed.elf
```

The fixture regeneration steps are in
`tools/tests/fixtures/README.md`. Do not hand-write the captured objdump text.

## Tests

```sh
python -m unittest discover -s tools/tests -p 'test_elfattr_audit.py' -v
```

20 tests pass: archive member splitting, section/header parsing, v7 merge as a
warning, NEON/VFP/ABI/divide rejection (including unknown FP), allowlist
acceptance of common ARMv6K forms, unknown-mnemonic and `.inst` rejection,
`.w`/no-raw objdump parsing, `addw`/`subw`/`pldw` Thumb-2 forms, NEON data-type
forms, VFP q-register/high-D rejection, compiled-object fixture validation,
VFP non-false-positive, `clrex`/`udf` acceptance, non-ELF/missing-file exit,
and formatting. The compiled fixture is a 624-byte synthetic ARM relocatable
object (`vfp_operand_fixture.bin`) built with
`arm-none-eabi-as -march=armv7-a -mfpu=neon` from
`vfp_operand_fixture.s`; `vfp_operand_fixture.objdump.txt` is its captured
real `arm-none-eabi-objdump -d` output.

## Remaining blocker

The exact shipped ELF/map is absent, so the dist artifact's member list remains
inferred from the reproduction rather than proven. The current source no longer
contains the v7 member, but this is a local link result, not a re-audit of
`dist`. A pinned-source rebuild of libctru/libgcc is also blocked: no pinned
checkout is present locally and the package hosts return 403. Preserve the
**shipped** `dqix3ds.elf` and its link map with the release evidence, then run:

```sh
python tools/elfattr_audit.py dist/dqix3ds.elf --json
```

A clean result closes the attribute question. If the shipped ELF contains
`dmb`/`movw`/`movt`/`sdiv`/`udiv` or one of the known Thumb-2/v7 forms checked
by the tool, it exits `1` even though the merged attribute is v7; the
instruction gate remains authoritative.

## References

- Arm assembler reference, CLREX: "This ARM instruction is available in ARMv6K
  and above." <https://support.arm.com/documentation/dui0489/i/arm-and-thumb-instructions/clrex>
- Arm synchronization primitives: CLREX was introduced by ARMv6K.
  <https://documentation-service.arm.com/static/5e9415a4c8052b1608762858>
