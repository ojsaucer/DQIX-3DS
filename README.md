# DQIX-3DS

A native Nintendo 3DS (CTR) port of *Dragon Quest IX: Sentinels of the Starry
Skies*. The game's own ARM9/ARM7 code is statically recompiled to native ARM11
code and the DS hardware it depends on is rebuilt around it. This is not an
emulator and not an NDS executable running in TWL mode.

**No game data lives in this repository.** You supply a dump of your own
cartridge; extraction and code generation happen locally and stay git-ignored.

## Status

| Area | State |
|---|---|
| M0 audit, baseline decision, records | Complete |
| M1 platform foundation (host + ARMv6K compile) | Verified on host and by cross-compile |
| M1 linked `.3dsx` | **Built and booted** with devkitARM 16.1; instruction-audited |
| M1 hardware boot | **Verified on New 3DS XL**; 60 Hz gate passed (build `e3626a3`). Old/2DS gates deferred until after the first public release |
| M1 QR/CIA install | **Verified** — FBI QR install booted and wrote the report |
| M2 game baseline (recompiled ARM9 + memory bus) | ROM identified (USA `YDQE`); inventory tooling verified on host |
| Native PICA renderer, audio, saves, network | Not started |

The current binary is a platform-layer benchmark, not a playable game. It
probes the device, presents a native RGB565 bottom screen, runs a scripted
600-frame presentation benchmark and writes a report to the SD card. See
[PROJECT_STATE.md](PROJECT_STATE.md) for exactly what has and has not been
proven.

## Get the source

```bash
git clone https://github.com/ojsaucer/DQ9-Modern-3DS.git
git clone https://github.com/ojsaucer/DQ9-Modern-3DS.git dqix3ds
```

Then follow [LOCAL_SETUP.md](LOCAL_SETUP.md) for the devkitPro install, the
build, identifying your own dump and installing from the SD card. No ROM or
game data is in this repository.

## Build

Host tests need only a C compiler and Python 3:

```bash
make -f Makefile.host check        # 192k assertions + Python tooling tests
bash scripts/check_elf_audit.sh     # compiled VFP fixture must be rejected
./scripts/check_arm.sh             # ARMv6K compile + instruction audit
```

The 3DS build needs official devkitARM with `3ds-dev` (see
[TOOLCHAIN.lock](TOOLCHAIN.lock)):

```bash
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=$DEVKITPRO/devkitARM
./scripts/build_target.sh          # -> dqix3ds.3dsx, dqix3ds.elf
```

A prebuilt M1 test build is in [`dist/`](dist). See [INSTALL.md](INSTALL.md)
for plain-language steps (no compiler needed) and for what the tiny test app
does. It is installed by copying `dqix3ds.3dsx` to `sdmc:/3ds/` and launching
it from the Homebrew Launcher; the report is written to
`sdmc:/3ds/dqix3ds/dqix3ds-report.json`. There is also a CIA and a QR code for
FBI's Remote Install ([dist/qr-install.png](dist/qr-install.png)); see
INSTALL.md for the caveats. Neither route includes game data.

To compile, identify a dump and install entirely on your own PC with no cloud
service or QR code, follow [LOCAL_SETUP.md](LOCAL_SETUP.md).

## Layout

```
include/dqix3ds/      public interfaces (libctru-free core + ctr/ platform)
src/core/             host-testable modules: arena, frame clock, JSON report,
                      asset package, ROM header, input mapping, timing
src/ctr/              libctru platform layer: boot, display, input, NDSP, SD
tools/                dqixrom.py (ROM identity), dqixfs.py (NitroFS/overlay
                      inventory), dqixextract.py (byte-exact extraction),
                      dqixprobe.py (structure-only format probe),
                      dqixgpc.py + l5compress.py (GPC2 archives and their
                      compression), dqixnarc.py (NARC archives), dqixnat.py
                      (NAT string lists), dqixscript.py (script bytecode),
                      dqixopcodes.py (tag inventory), dqixoverlay.py (overlay
                      table), elfattr_audit.py (ARM ELF attributes),
                      dqixpack.py (.dqx3 packages)
tests/                host test suite and synthetic fixtures (no game data)
scripts/              toolchain bootstrap, ARM audit, target build
docs/re/              reverse-engineering records
docs/architecture/    GPU, memory and threading design
benchmarks/           measurement protocol and report schema
```

## Design in one paragraph

The baseline is the `ndsrecomp` static-recompilation approach used by
DQ9Recompiled: guest ARM code becomes C at build time, compiled for ARMv6K with
devkitARM. DQIX-3DS supplies its own CTR runtime — memory bus, scheduler,
PICA200 rendering, NDSP audio, platform services — instead of sharing the
desktop/SDL runtime. Function names and boundaries come from the public-domain
`dqix-decomp`; the CTR platform patterns are informed by `sm64ds-3ds`. No
Switch (AArch64/deko3d) code or assumptions enter this tree. Details and
rationale: [ARCHITECTURE.md](ARCHITECTURE.md), [DECISIONS.md](DECISIONS.md).

## Legal

*Dragon Quest IX: Sentinels of the Starry Skies* is © Square Enix / Level-5 /
Armor Project / Bird Studio / Koichi Sugiyama. This project is not affiliated
with or endorsed by Square Enix or Nintendo. It ships no ROM, BIOS, firmware,
extracted assets, generated game code or saves. See
[PROVENANCE.md](PROVENANCE.md) and [REUSE_MATRIX.md](REUSE_MATRIX.md).
