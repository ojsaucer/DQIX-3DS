# Project state

Updated: 2026-12-02. Branch `main`, fresh local history starting at `593f9cb`;
the old `freebuff/710e3da86c73d0f2ad8b4a7a` history was not transferred and was
deliberately not recreated. A private GitHub remote exists, but every CI job is
blocked before it starts by an account billing lock (OA-003); further work
stays local until that is resolved. A preview install page was deployed
earlier from the hosted workspace (see "What exists").

## Environment

Local rows were measured here this session; the toolchain and network rows
describe the earlier hosted Linux workspace and were not re-verified on this
machine.

| Item | Value |
|---|---|
| Host | local Windows PC (Git Bash); the project now runs here, not on the hosted VM |
| Python | 3.14 (MSYS2, host suite) and 3.11.9 (direct shell) |
| Host C compiler | clang/LLVM and devkitARM 16.1 available; host C suite passes via `Makefile.host`; ARMv6K probes compiled locally |
| devkitARM (target link) | GCC 16.1.0, from `devkitpro/devkitarm:latest` on Docker Hub, image digest `sha256:15b79ce7…f0761b`, exported with crane 0.22.1 |
| libctru / 3ds tools (target link) | as shipped in that image (`libctru.a`, `3dsxtool`, `smdhtool`) |
| ARM compiler (independent audit) | xpack arm-none-eabi-gcc 15.2.1, sha256 `da6a49ad…1ff6` |
| Network | github.com and Docker Hub reachable; `pkg/downloads/apt.devkitpro.org` and ghcr.io return 403 |

## Verified results

The Python tools, overlay/ELF audits, recompiler host harness and the host C
suite were executed on this machine. The host suite now runs under Git Bash
through MSYS2 Python and LLVM clang.

```
$ make -f Makefile.host test
192351 checks, 0 failures

$ python3 -m unittest discover -s tools/tests
Ran 110 tests ... OK  # + overlay, opcode, ELF-attribute, block-bank coverage

$ python3 tools/dqixscript.py --dir <extracted data/scenario>
scripts      43395 (0 failed)
instructions 206545   opcodes distinct 8
string refs  231790   null 9040   data bytes 72593796

$ python3 tools/dqixscript.py --dir <extracted> --strings <temp outside project>
refs         222750  null 9040
strings      190422 unique per script, 40054 distinct
length       min 4  median 244  max 2375
bytes        72403374
# 43,395 files + manifest, all 43,395 hashes re-verified, 0 mismatches

$ python3 tools/dqixopcodes.py --dir <extracted data/scenario>
scripts      43395 (0 failed)
families     message_bank 135  message_entries 35  talk 42305  talk_debug_quest 920
# 0x0067 = message.entry (cmt/questmsg code-read); 0x0066 = count in banks, bookshelf entry otherwise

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

A **current-source local** build (2026-12-02, not the shipped dist artifact) is
1,212,008 B with sha256 `10be748f…557c`; its map is 409,565 B with sha256
`48f7cfa2…5433`. `scripts/check_elf_audit.sh` passed with 0 instruction
findings. It contains four `clrex`, one allowed `udf #0`, and the known
v7/Thumb-2 attribute merge; the map shows `_sync_dmb.o` with `.text 0x0/0x8`
and zero `.data`/`.bss`. The shipped `dist` ELF is still absent.

The previously recorded dist-ELF disassembly contains zero `movw`, `movt`,
`sdiv`, `udiv`, `dmb`, `dsb`, `isb`, `clrex`, `ubfx`, `sbfx`, `bfi`, `bfc`,
`rbit` instructions and no Thumb-2 `it` blocks. The same-source CTR-030
reproduction has four `clrex` (ARMv6K) and no v7-only instruction; CI now
checks the compiled VFP fixture in the host job and the linked ELF in the
target job with `scripts/check_elf_audit.sh`. The **current-source** link also
passes (0 instruction findings), but the shipped `dist` ELF itself is absent
here, so its exact instruction set remains unverified.
**Caveat:** the merged ELF attribute reports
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
closed on New 3DS XL. Old/2DS device gates are deferred until after the first
public release.

Not verified here: an emulator run, NDSP playback under sustained load, SD card
write on Old models, the `.3dsx` memory mode (CTR-040), Old/2DS hardware, and
any game reproduction (M2). Old/2DS device gates are deferred until after the
first public release; the third packet did confirm upright orientation and the
fixed build's pacing on New 3DS XL.

## What exists

- `src/core/` (12 modules) — host-tested, ARMv6K-clean.
- `src/ctr/` — boot, display, input, NDSP bootstrap, environment probe, report
  writer; now linked into a `.3dsx`.
- `tools/` — ROM identity, `.dqx3` pack/verify/list, GPC2/NARC/NAT/Script
  readers, local script-string extraction, the tag/parameter inventory, the
  overlay-table validator (`dqixoverlay.py`) and the ARM ELF-attribute audit
  (`elfattr_audit.py`), validated on the owner's dump where applicable.
- `tools/ctr016/` — host harness, bank configs, pinned finder patch and
  clean-tree exact-boundary gate for the bounded recompiler probes; generated
  code stays in `/tmp`, never in the repository.
- `tests/` — 192k assertions, synthetic fixtures only.
- `dist/` — prebuilt `.3dsx` and `.cia` plus the FBI QR code, for the owner.
- `site/` — the preview install page and its static assets
  (`site/public/*.cia`/`*.3dsx` are copied from `dist/` at package time and
  git-ignored; `index.html` is tracked). It was deployed earlier from the
  hosted workspace at
  `https://dqix-3ds-test-install-80nx6c-preview.freebuff.site` (preview only,
  not production). It is not required by the build, its status was not
  re-checked from this machine, and it can be taken down on request.
- `INSTALL.md` — plain-language install and report-return steps.
- CI definition, toolchain scripts, mandatory records.

## Blockers

1. **Owner ROM and extractions are local** → the workspace now runs on the
   owner's PC, so the readers run here directly without a manual shell step.
   Game data still never leaves the machine: only counts, hashes and type
   statistics enter tracked docs. Extracted trees live outside the repository
   at `C:\Users\johnn\dqix-gp2` / `dqix-extract`; the ROM path is unknown here
   and is not needed by the current readers.
2. **No console attached now** → new hardware evidence needs the owner; OA-002
   was resolved once on a New 3DS XL (2026-12-02). Impact: any new build's
   New 3DS gate; Old/2DS gates are deferred until after the first public
   release. Mitigation: prebuilt artifacts plus the report schema the owner can
   return.
3. **libctru is image-provided, not the pinned commit** → artifact reproducible
   only by image digest. Impact: CTR-025/CTR-030.
4. **Reference checkouts are read-only inputs** → `references/` is present
   locally (retrieved 2026-12-02) and git-ignored; commit/licence evidence is
   recorded in REFERENCES.md. The recompiler's exact-size boundary fix is
   carried as
   `tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch`; the
   clean-tree gate extracts and patches a disposable copy, never the checkout.
   Impact: research reuse decisions (CTR-003, CTR-026); the shipping build has
   no dependency on the checkouts, but the CTR-016 gate requires the pinned
   checkout and its toml++ header.
5. **GitHub Actions account billing lock** → making the repository public bound
   the real `ci` workflow and created both jobs, but no runner started. Every
   job carries: "The job was not started because your account is locked due to
   a billing issue." Impact: CI cannot validate pushes; local host builds and
   tests are the current gate. Resolution: OA-003. Until then work stays local
   and no push is treated as evidence.

## Exact next commands

The paths below are the earlier hosted-Linux form. Locally, follow
[LOCAL_SETUP.md](LOCAL_SETUP.md) with devkitPro/MSYS2; the Python tooling needs
no toolchain.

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
references. Script reading (CTR-037) and local string extraction (CTR-039) are done:
43,395/43,395 scripts parse, and the extracted strings' 43,395 manifest hashes
re-verified with 0 mismatches. CTR-038 is in progress: tags `0x0001`-`0x0005`
are named from the wiki's USA-code handlers; `0x0064`/`0x0065` are inferred.
The 170 message files split into 135 `message_bank` files, where the single-int
`0x0066` equals the `0x67` record count in every file, and 35
`message_entries` (`htana*`) bookshelf files. `0x67` is named
`message.entry`: `(quest, message_id, text)` in `btl_qmes` (overlay 23's
loader names `data/scenario/btl_qmes.gp2`; its quest-battle end path filters
on the quest and looks up by the message id), `(id, male_text,
female_text)` in
`cmt*` (3,180/3,855 identical, 675 mostly gendered substitutions; the loader
reads the first string for sex 0 and the second for sex 1), `(page, text)` in
`str_ol` (the Story So Far's progress number), and `(quest, name, offer,
progress1..progress7, value10, clear, hint)` in `questmsg` (confirmed by the
quest accessors; the 0-7 log field leaves the `value10` slot unreached).
Bookshelf `0x66` records are `map, bookcase, book_type, recipe_book, text0,
text1, text2` plus recipes;
all 525 seven-word records are plain books, and the 290 longer records are
recipe books. The 33 `SB2` files still have no public spec (probe `--ext stb`
collects evidence).

2026-12-02 orchestration batch: CTR-028 is verified-host (35 overlay entries,
four 0x20-byte units explain the “31” subset); CTR-038 now has code evidence
that `btl_qmes` treats `0x64`/`0x65` as no-ops, while their names stay inferred,
and slot 9 has no second caller; CTR-030's audit tool is verified-host but the
shipped ELF is absent, so v7 removal remains open; CTR-016's multi-block bank
matched the IR interpreter with 7 functions and a 27-entry dispatch table, and
the exact-size boundary fix now emits the same guest code as two whole
functions with one runtime dispatch on both 64- and 32-bit hosts. A 44-function
wide bank (6,112 entry bytes) now emits, links, matches both host widths and
compiles for ARMv6K with `.text` 949,982 B and dispatch 24,452 B; the three
known link-breaking data-in-code extents are excluded, so the gate needs no
SWI/coprocessor stubs. A tail audit still flags 17 selected data-like tails
and one unknown indirect, and only the known start function executes. See
`docs/re/CTR016_WIDE_BANK.md`.
