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
Ran 46 tests ... OK   # NitroFS, extraction, probe, GPC2, NARC, NAT, Script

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
| `dist/dqix3ds.3dsx` | 169,472 B | build `e3626a3`; sha256 `ddcc39fd9333d6d658b969bcc0e33b5fb8ae3a67e2628756f0c2db438f247671` |
| `dist/dqix3ds.cia` | 148,416 B | build `e3626a3`, makerom 0.19.0, title `0x000400000F093300`; sha256 `d0a26e8d20867fb287f9eb00c2ed30e0125d89e610f21b9a23179c2b4c293139` |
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

Hardware packet received (2026-12-02, New 3DS XL, launch `cia`, build
`b78f805`): the app booted, probed the device, presented the bottom screen,
ran the loop and wrote the report. It **failed the 60 Hz gate**: p50 33.5 ms,
0% on time, 599/600 missed, 30 Hz effective. The frame body was overrunning
16.7 ms (per-pixel 64-bit divides in the blit plus a full pattern rebuild), and
the speedup check compared tick rates even though the tick is fixed at
~268 MHz. Details and fixes: PERFORMANCE.md.

Second packet (build `de3b9c3`): pacing fixed. Mean 16.683 ms, p50 16.750 ms,
804 MHz measured on, audio underruns 0; still `fail` because the budget was
16.667 ms while the panel interval is 16.715 ms.

Third packet (build `e3626a3`): **PASS**. 600/600 frames, missed 0, on-time
100.00%, mean 16.707 ms, max 16.718 ms, budget 16750 us, 804 MHz, 0 underruns,
0 dropped steps. The owner also confirmed the app returned to the Home Menu by
itself and the bottom-screen pattern was upright. M1's presentation gate is
closed on New 3DS XL; Old/2DS remain untested.

Not verified: emulator run, upright orientation on the panel, NDSP playback
under sustained load, SD card write on Old models, and the fixed build's
pacing.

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

1. **Owner ROM is local-only** → extraction runs on the owner's PC; only text
   output crosses the boundary. Impact: no server-side ROM reads, so each
   extraction step is a tool the owner runs. Mitigation: metadata-only tools
   (`dqixrom.py`, `dqixfs.py`) whose summary output is safe to share.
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

The owner's dump is identified (`YDQE`, SHA-1 `c7c3014c…278`) and its tree is
measured: 7,481 files, 23 directories, 35/35 compressed overlays, zero
overlapping extents (`docs/re/ROM_INVENTORY.md`). The header's `total_used` is
stale on this dump; `max end 0xf5f7c3c` is the real boundary.

Extraction is available locally (`dqixextract.py`, byte-exact with a SHA-256
manifest). `data/scenario` turned out to be 791 GPC2 archives, 76 NARCs and 33
SB2 files, so `tools/dqixgpc.py` + `tools/l5compress.py` now read GPC2 headers,
entry tables and compression methods. All 791 archives parse and `--verify` decoded 43,510
entries with 0 failures, so LZ10, RLE and Huffman8 are validated on real data.
Two 0x1C-byte archives are legitimately empty. Entries can be extracted locally
(`--extract`) with a SHA-256 manifest. `tools/dqixnarc.py` reads the 76
NARCs, and the decoded entries turn out to be 43,395 Script `.bin` files plus
115 NAT `.nat` string lists — the dialogue/script surface. `tools/dqixnat.py` now
reads the NAT files (3,495 entries, 352 KB — supplementary), and
`tools/dqixscript.py` reads the 43,395 scripts' instructions and string
references. Next: aggregate the script run, then opcode semantics and local
string extraction. The 33 `SB2` files still have no public spec (probe `--ext
stb` collects evidence).
