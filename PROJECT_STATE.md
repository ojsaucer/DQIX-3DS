# Project state

Updated: 2026-12-02. Branch: `freebuff/710e3da86c73d0f2ad8b4a7a`.
Repository is local only; nothing has been published or pushed.

## Environment verified this session

| Item | Value |
|---|---|
| Host | Ubuntu 24.04.5, x86_64, 2 cores, 8 GB free disk |
| Host compiler | gcc 13.3.0 |
| Python | 3.12.3 |
| devkitARM (target link) | GCC 16.1.0, from `devkitpro/devkitarm:latest` on Docker Hub, image digest `sha256:15b79ce7…f0761b`, exported with crane 0.22.1 |
| libctru / 3ds tools (target link) | as shipped in that image (`libctru.a`, `3dsxtool`, `smdhtool`) |
| ARM compiler (independent audit) | xpack arm-none-eabi-gcc 15.2.1, sha256 `da6a49ad…1ff6` |
| Network | github.com and Docker Hub reachable; `pkg/downloads/apt.devkitpro.org` and ghcr.io return 403 |

## Verified results

```
$ make -f Makefile.host test
192337 checks, 0 failures

$ python3 -m unittest discover -s tools/tests
Ran 6 tests ... OK

$ ./scripts/check_arm.sh
core: 12 objects; Tag_CPU_arch v6K; Tag_FP_arch VFPv2; VFP args
forbidden instruction scan: clean

$ make              # devkitARM 16.1.0
built ... dqix3ds.smdh
linking dqix3ds.elf
built ... dqix3ds.3dsx
```

| Artifact | Size | Notes |
|---|---|---|
| `dist/dqix3ds.3dsx` | 169,176 B | magic `3DSX`, header size `0x2C`; sha256 `750185a4ea85c4f9f7bd47725747f134fd2829625347dea4dc41fcaae8457d71` |
| `dist/dqix3ds.cia` | 147,904 B | makerom 0.19.0, title `0x000400000F093300`; sha256 `a59a72677dbea75775b51600ac4cd9773c01d4383b69e20136e0ccd1d434b3e6` |
| `dist/qr-install.png` | 745 B | QR v5/ECC-M of the hosted CIA URL |
| `dqix3ds.elf` | 1,211,904 B | 4 undefined symbols, all weak (`__register_frame_info`, `__deregister_frame_info`, `userAppInit`, `userAppExit`) |
| `.text` / `.data` / `.bss` | 145,988 / 7,600 / 708,776 B | |

Final-ELF disassembly contains zero `movw`, `movt`, `sdiv`, `udiv`, `dmb`,
`dsb`, `isb`, `clrex`, `ubfx`, `sbfx`, `bfi`, `bfc`, `rbit` instructions and no
Thumb-2 `it` blocks. **Caveat:** the merged ELF attribute reports
`Tag_CPU_arch: v7` / `Thumb-2` even for a minimal hello-world link. Our
objects, `crt0.o` and every libctru member are `v6K`; devkitARM 16.1's libgcc
multilib ships v7-tagged members (e.g. `_sync_dmb.o`). The instruction scan,
not the merged tag, is the execution gate. Tracked as CTR-030.

Owner-reported hardware observation (chat, 2026-12-02): on a **New 3DS XL**
the bottom-screen RGB565 test pattern was visible with the progress bar moving.
Install route (CIA/QR or `.3dsx`) was not stated. This confirms the display
path and pacing loop ran, but it is not yet the machine-readable packet and is
not recorded as a passed gate.

Not verified: emulator run, the report JSON itself, upright orientation on the
panel, NDSP playback, SD card write and report retrieval.

## What exists

- `src/core/` (12 modules) — host-tested, ARMv6K-clean.
- `src/ctr/` — boot, display, input, NDSP bootstrap, environment probe, report
  writer; now linked into a `.3dsx`.
- `tools/` — ROM identity, `.dqx3` pack/verify/list.
- `tests/` — 192k assertions, synthetic fixtures only.
- `dist/` — prebuilt `.3dsx` and `.cia` plus the FBI QR code, for the owner.
- `site/` — the public preview install page and its static assets
  (`site/public/*.cia`/`*.3dsx` are copied from `dist/` at package time and
  git-ignored; `index.html` is tracked). Hosted at
  `https://dqix-3ds-test-install-80nx6c-preview.freebuff.site` (preview only,
  not production).
- `INSTALL.md` — plain-language install and report-return steps.
- CI definition, toolchain scripts, mandatory records.

## Blockers

1. **No owner ROM** → no extraction, no recompiler output, no oracle. Impact:
   M2 blocked (OA-001). Mitigation: synthetic fixtures, format tooling,
   platform layer.
2. **No console** → no hardware evidence. Impact: M1 gate and CTR-013
   incomplete (OA-002). Mitigation: prebuilt `.3dsx` and a report schema the
   owner can return.
3. **libctru is image-provided, not the pinned commit** → artifact reproducible
   only by image digest. Impact: CTR-025/CTR-030.

## Exact next commands

```bash
# rebuild the prebuilt app from the container toolchain
scripts/fetch_image_toolchain.sh
export DEVKITPRO=$HOME/devkitpro DEVKITARM=$HOME/devkitpro/devkitARM
export PATH=$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH
make

# regression baseline
make -f Makefile.host check
ARM_GCC=$HOME/toolchains/xpack-arm-none-eabi-gcc-15.2.1-1.1/bin/arm-none-eabi-gcc \
  ./scripts/check_arm.sh
```

## Next action

The owner runs the M1 packet ([INSTALL.md](INSTALL.md)) and returns
`dqix3ds-report.json`. In parallel, CTR-016 (recompiler retarget spike) is the
highest-value unblocked design task but still requires the owner dump (OA-001).
