# Project state

Updated: 2026-12-03. Branch `main`, fresh local history starting at `593f9cb`;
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
193011 checks, 0 failures

$ python3 -m unittest discover -s tools/tests
Ran 197 tests ... OK  # + overlay, opcode, ELF-attribute, block-bank, boot, SB2 models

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
core: 16 objects; Tag_CPU_arch v6K; Tag_FP_arch VFPv2; VFP args
forbidden instruction scan: clean

$ make              # devkitARM 16.1.0
built ... dqix3ds.smdh
linking dqix3ds.elf
built ... dqix3ds.3dsx

$ DQIX_ARM9_BIN=<arm9.bin> DQIX_ITCM_BIN=<itcm.bin> tools/ctr016/check_reset_path.sh
# I/O model per docs/re/ARM9_ENTRY.md §4: VCOUNT + IME only, every other
# address recorded as unmapped. The IPC init is compared exactly (561,027
# instructions, all checks PASS) through its poll to the first undocumented
# device 0x04000100 at 0x020C8D74; the IRQ delivery/IPCSYNC fixtures are
# removed and the poll stays unseeded (docs/re/CTR050_IO_FIXTURE.md).
reset-path gate: derived stop 0x020C8D74 (first unmapped device)
[finder] functions=213 (arm=213 thumb=0) indirect=272 undefined=0
[finder] functions=38 (arm=38 thumb=0) indirect=71 undefined=0
unmapped io: addr=0x04000100 pc=0x020C8D74
compare: registers=PASS cpsr=PASS memory=PASS dispatch=PASS
completion=PASS insns=PASS (561027/561027)
CTR-016 exact-size boundary: PASS
tail audit: extents=51 passed=51 failures=0
# reset path through the unlabelled 0x0208660C (extent 0x16c from the
# matching symbols), entry 1's constructor func_0201c014 (0xd4), all 42
# constructor-table initializers 0x020E5920...0x020E68F4, the constructor
# call-tree closure they execute, and the ITCM module that closure calls,
# each pinned in both references; 213 ARM9 functions plus 38 ITCM functions
# (251 banked bodies), 51 unsupported extents, tail audit 51/51.
# The ARM9 and ITCM are separate programs with separate dispatch tables; the
# harness resolves either. The ITCM's ARM9 calls, func_020d84f8 (0x2c, whose
# CP15 clean/invalidate is a no-op on both sides) and the StringList
# constructor closure (StringList::StringList/Reset/StopLoad plus
# BackgroundLoader::GetInstance) execute and compare; main is banked and
# the trace-derived closure is banked too (236 functions: 14 SDK seeds
# that never execute were cut and the 8 executed bodies added). The stop
# is the instruction after the first unmapped I/O access (0x04000100 at
# 0x020C8D74); the IPC zero-init poll body is not a bank seed because the
# poll is a timing wait on the IPC peer (queued). Finder undefined=2.
# Constructor survey in
# docs/re/CTR050_CTOR_TABLE.md, closure in CTR050_RESET_CLOSURE.md
```

| Artifact | Size | Notes |
|---|---|---|
| `dist/dqix3ds.3dsx` | 170,672 B | linked 2026-12-04 (source `a6e4457` plus the calibrated touch mapping; build id `a6e4457-dirty`); sha256 `87638d63e0d366308ea1aff6709ebb7da224f5272cb171e89e9054656e00676d` |
| `dist/dqix3ds.cia` | 149,440 B | packaged by `scripts/build_cia.sh` on 2026-12-04, makerom 0.19.0, title `0x000400000F093300`; sha256 `e247930e1e89409c054fc81e714e96d61807e945a6a40cccbc6c1d040508670b`; `scripts/normalize_cia.py` zeroes makerom's volatile signature fields and the script builds twice to prove the package is byte-identical (CTR-056) |
| `dist/qr-install.png` | 530 B | QR v5/ECC-M (70 chars) of the hosted CIA URL, regenerated 2026-12-04; the URL did not move, so it still points at the same file name |
| `dist/dqix3ds-source.zip` | 162,383 B | source archive; **stale** (built 2026-12-02): `scripts/make_source_zip.sh` needs `zip`, which is not installed on this PC, so it predates the calibrated touch mapping |
| `dqix3ds.elf` | 1,227,004 B | linked 2026-12-04 (build id `a6e4457-dirty`), sha256 `231d7da2…f635ad6`; 4 undefined symbols, all weak (`__register_frame_info`, `__deregister_frame_info`, `userAppInit`, `userAppExit`) |
| `.text` / `.data` / `.bss` | 147,468 / 7,600 / 862,400 B | |
| `dist/dqix3ds-smoke.cia` | 268,736 B | M2 smoke build, title `0x000400000F093300`; sha256 `6b214e6d20867fb2…c552989`; installed on New 3DS XL, digest matched host |

The **current-source link** (2026-12-04, plain `make` from Git Bash, with the
calibrated touch mapping) is `dqix3ds.elf` 1,227,004 B with sha256
`231d7da2…f635ad6`; `.text`/`.data`/`.bss` are 147,468/7,600/862,400 B and
the 3DSX is 170,672 B. It contains the local ARMv6K CP15 DMB barrier, merges
to `Tag_CPU_arch: v6K` / `Thumb-1` / VFPv2 (`VFP registers`), has no
`_sync_dmb.o` map member, and `scripts/check_elf_audit.sh` reports 0
instruction findings and `verdict: PASS` (`linked ELF passed`). Earlier local
links (1,219,576 B, `38dbc40e…68a1e67`; 1,221,648 B, `92a471e3…d80e7e3`;
1,212,616 B, `668e9e…3f2e`; 1,212,008 B, `10be748f…557c`) were not
preserved.

The previously recorded dist-ELF disassembly contains zero `movw`, `movt`,
`sdiv`, `udiv`, `dmb`, `dsb`, `isb`, `clrex`, `ubfx`, `sbfx`, `bfi`, `bfc`,
`rbit` instructions and no Thumb-2 `it` blocks. The same-source CTR-030
reproduction has four `clrex` (ARMv6K) and no v7-only instruction; CI now
checks the compiled VFP fixture in the host job and the linked ELF in the
target job with `scripts/check_elf_audit.sh`. The **linked** ELF also passes (0
instruction findings) and its signature is unchanged: four undefined symbols,
all weak.
**Caveat:** before the CTR-030 fix, the merged ELF attribute reported
`Tag_CPU_arch: v7` / `Thumb-2` even for a minimal hello-world link. Our objects,
`crt0.o` and every libctru member are `v6K`; devkitARM 16.1's libgcc multilib
ships v7-tagged members (e.g. `_sync_dmb.o`). `src/ctr/sync_armv6k.c` now
supplies the ARMv6K CP15 DMB symbol and the current-source link merges as
`v6K`/`Thumb-1`; the instruction scan remains the execution gate. The linked
ELF carries that tag (2026-12-03). Tracked as CTR-030.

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

2026-12-04: the same `5fc3bf5-dirty` packet came back with "installed cia:
 yes" and every field unchanged, so the report reproduces across sends and the
normalized package installs (OA-013 closed, CTR-056 accepted). The owner also
supplied the panel's raw touch range from 3DSident, (005,005)-(314,234):
CTR-061 now maps only that usable area onto the DS 256x192 grid, host-tested
(193,244 checks, 0 failures). The on-device stylus/crosshair check is still
pending (OA-009 closed; TEST_MATRIX tier 4, "Touch").

## What exists

- `src/core/` (16 modules) — host-tested, ARMv6K-clean; includes the bounded
  guest memory bus (`memory.c`), the ARM9 guest CPU state container
  (`guest_cpu.c`), the generated-bank bridge (`generated_runtime.c`) and the
  target-side storage that defines the `g_cpu` symbol, 4 MiB main RAM and one
  bound runtime (`game_runtime.c`).
- `src/m2/` + `include/dqix3ds/smoke.h` — the generated-code ABI glue for the
  optional target smoke build (`make SMOKE_BANK=<gen>`), which runs one
  recompiled ARM9 function on the console and records its digest in the report.
  Normal builds report `not-built` and their document is unchanged.
- `src/ctr/` — boot, display, input, NDSP bootstrap, environment probe, report
  writer; now linked into a `.3dsx`.
- `tools/` — ROM identity, `.dqx3` pack/verify/list, GPC2/NARC/NAT/Script
  readers, local script-string extraction, the tag/parameter inventory, the
  `hondana`/message-entry evidence (`docs/re/MESSAGE_ENTRIES.md`), the save
  container reader and data-block field map (`tools/dqixsave.py`, 85/85 corpus
  CRC sweep and writer round trip, `scripts/check_save_corpus.sh`,
  `docs/re/SAVE_FORMAT.md`), the overlay-table validator (`dqixoverlay.py`) and the ARM ELF-attribute audit
  (`elfattr_audit.py`), validated on the owner's dump where applicable.
- `tools/ctr016/` — host harness, bank configs, pinned finder patch,
  clean-tree exact-boundary gate, reset-path gate and tail audit for the
  bounded recompiler probes; generated
  code stays in `/tmp`, never in the repository.
- `tests/` — 192k assertions, synthetic fixtures only.
- `dist/` — prebuilt `.3dsx` and `.cia` plus the FBI QR code, for the owner.
- `site/` — the preview install page and its static assets
  (`site/public/*.cia`/`*.3dsx` are copied from `dist/` at package time and
  git-ignored; `index.html` is tracked). It was re-deployed and is published
  at `https://dqix-3ds-test-install-80nx6c-preview.freebuff.site` (preview;
  production is not deployed). This network's SafeBrowse filter redirects
  `*.freebuff.site` to `www.safebrowse.io`, so the page could not be fetched
  from here; it needs cellular data or an allow-list entry. It is not
  required by the build, and it can be taken down on request.
- `INSTALL.md` — plain-language install and report-return steps.
- CI definition, toolchain scripts, mandatory records.

## Blockers

1. **Owner ROM and extractions are local** → all three dumps now sit in the
   ignored `roms/` folder and the readers run here directly (2026-12-03).
   Game data still never leaves the machine: only counts, hashes and type
   statistics enter tracked docs. Extracted trees stay outside the repository;
   `roms/` and `savs/` are git-ignored.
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
5. **GitHub Actions startup failure on the new repository** → the code is
   pushed to the new private repository `ojsaucer/DQIX-3DS` (2026-12-04,
   `main` at `fbef92d`; `origin` points at it, the old URL is `upstream`).
   Every push, including a throwaway one-job workflow, ends as
   `startup_failure` in 0 s, so the block is account-level rather than the
   workflow file; the billing endpoint needs the `user` scope and cannot be
   read from here. Impact: no CI run yet; local host builds and tests remain
   the gate. **Deferred by owner (2026-12-04):** CI is not pursued for now and
   the local gate is authoritative; OA-003 is parked and one billing action
   would reopen it.

2026-12-03 orchestration batch: the save container is proven host-side.
`tools/dqixsave.py` reads the 64 KiB image as two 32,768-byte slots and
verifies the marker and both CRC-32 windows on all 85 corpus saves (85/85,
both slots); the third window is inferred (its block is zero everywhere),
`--copy`/`--reseal` write a separate image only (byte-identical round trip,
input never modified), and 19 synthetic tests cover it. CTR-052's next step is
the field map. Message-table shapes are measured (`--shapes`): every one of
the 135 `message_bank` files holds one `0x66` count equal to its `0x67` record
count (135/135), the `0x67` signature has no within-family variance (6,585
records), `questmsg` is 13 params (12 strings; index 8 always null, index 9
set in 5, no 14-param record), and the bookshelf is 815 `iiiisss` records
(525 plain + 290 recipe). The queueing call site stays bounded-open: `htana`
has 0 hits in the pinned ARM9 and the matched sources compose the name at
runtime. Local gate: `make -f Makefile.host check` reports 231 tests OK.

2026-12-03 second orchestration batch: the save data block now has a
structural field map (`tools/dqixsave.py --map DIR`, over all 85 images): 53
distinct data blocks, 9,833 varying bytes in 1,560 runs, four fixed
character-name slots (inferred), 68 text-style runs from a 31-symbol alphabet,
and 24,969 bit positions that become set along story order and never clear
(inferred progressive unlock bits). No item, inventory, gold, party-stat or
progress layout is named — that needs a save pair differing in one datum
(OA-014). `scripts/check_save_corpus.sh` proves the writer over the whole
corpus: 85/85 `--verify`, 85/85 `--copy` and `--reseal` byte-identical, input
hash and mtime unchanged, 0 failures, SKIPPED when the corpus is absent.
Local gate: `make -f Makefile.host check` reports 261 tests OK.

2026-12-03 third orchestration batch: OA-014's controlled pairs arrived and
the save data block now has named fields. Three saves were taken from the 016
baseline with one change each (a shop purchase, one item moved into the bag,
a level-up battle), all six images verify, and they stay local in the ignored
`testdata/save-pairs/` tree. The character record of
`references/wiki/Party.md` is confirmed in the save: thirteen `0x23C` records
at the data block, thirteen level bytes at `+0x02`, thirteen experience words
at `+0x1C`, the current vocation at `+0x50` with its held bit at `+0x54`, the
name at `+0x140` — the field map's four fixed text runs are these names. The
level pair moves the level byte by 1 and the experience word by 1,050; the
shop pair lowers the 3-byte gold at `+0x2C30` by 40; the item pair moves a
2-byte entry from `+0x1D14` to the bag's first free slot at `+0x1D70`
(`0xFFFF` empty). Still not decoded: the item numbering, the per-vocation
sub-record, the per-stat and equipment blocks, quest flags and story
progress. Record: `docs/re/SAVE_FORMAT.md`. Local gate:
`make -f Makefile.host check` reports 261 tests OK.

2026-12-03 fourth orchestration batch: the OA-014 analysis is now
repeatable and the item lists are mapped. `tools/dqixsave.py --pair BASE
CHANGE` diffs the data block of two images and prints only the differing
runs (offsets relative to the data block, length, and for 8 B or fewer the
value and signed delta, never a text run's bytes) after both images parse,
carry the marker and pass the two proven CRC windows; 9 tests.
`tools/tests/test_save_pairs.py` locks the decoded offsets (level +1,
experience +1,050, gold −40, the entry moving from `+0x1D14` to the bag's
first free slot `+0x1D70`) and skips with `skipUnless` when the local pairs
are absent, so CI never sees a false pass; 8 tests. The item tables are
fixed-size: a three-`u16` header at `+0x1D0C`, list A of 8 entries at
`+0x1D12..+0x1D21`, zeros to `+0x1D66`, and the bag of 152 entries at
`+0x1D68..+0x1E96` (`0xFFFF` empty; live + tail always fills the size; all
bag values high byte `0x56`). The entry numbering stays undecoded: no
additive offset lands a documented item number on an observed entry, and
those documented numbers are actions, not ids — OA-015 asks for the item
table locally. `woodus_393hrs.sav` has a different layout and is excluded.
Local gate: `make -f Makefile.host check` reports 278 tests OK; the corpus
gate still passes 85/85.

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
are named from the wiki's USA-code handlers. `0x0064`/`0x0065` are neutral
`metadata.field_64`/`metadata.field_65`: the values are date-like, but both
known loaders ignore them and no fixed version/date role is proven.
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
recipe books. The 33 `SB2` files still have no public bytecode spec; their container is now
read structurally by `tools/dqixsb2.py` (33/33 files, 140 entries, 0 failures).

2026-12-02 orchestration batch: CTR-028 is verified-host (35 overlay entries,
four 0x20-byte units explain the “31” subset); CTR-038 now has two loader
tables showing `0x64`/`0x65` are no-ops, the six-digit/timestamp values swap
order in `questmsg`, no `htana` loader exists, and slot 9 has no second caller;
CTR-030 now has a current-source fix: `src/ctr/sync_armv6k.c` + the Makefile
keep libgcc's v7 `_sync_dmb.o` out, and the same-flags ELF merges as
`v6K`/`Thumb-1` and audits clean (the shipped dist ELF is still absent);
CTR-016's multi-block bank matched the IR interpreter with 7 functions and a
27-entry dispatch table, and the exact-size boundary fix now emits the same
guest code as two whole functions with one runtime dispatch on both 64- and
32-bit hosts. The wide bank is now 27 code-only functions (1,232 entry bytes):
all 20 post-return data-tail extents are excluded and now independently
re-decoded by `tools/ctr016/check_tail_exclusions.py` (20/20 passed), and the
64/32-bit + ARMv6K gate passes with `.text` 223,674 B and dispatch 4,932 B. The
remaining finder diagnostic at
`0x0208DA34` is a bounded `ADDLS PC, PC, R5, LSL #2` switch whose nine targets
are inside `func_0208da18`; all nine selectors now match the IR interpreter at
both host widths, while most other emitted functions still lack per-function
runtime evidence. The M2 foundation now has a host-tested guest bus (one RAM
window, eight MMIO regions, 193,244 checks), an ARM9 register/CPSR state
container (16 core objects), a generated-bank bridge that replays the CTR-016
start and switch selectors on the host, and a measured budget plan. Targeted execution
now covers the switch plus one additional bounded leaf; the SB2 container
parser is tested on synthetic fixtures and 33 local files, while its bytecode
remains unknown. See `docs/re/CTR016_WIDE_BANK.md`,
`docs/architecture/MEMORY_BUDGET.md`, `docs/architecture/M2_RUNTIME.md` and
`docs/re/SB2_PROBE.md`.

2026-12-02 orchestration batch: the target-side storage question is settled —
`src/core/game_runtime.c` defines the `g_cpu` symbol generated code expects
(180 B, ABI-identical), a 4 MiB main-RAM window, one bus and one bound runtime,
with 97 new host checks and 16 core objects on the ARM audit; the replay now
covers all 27 emitted functions (`cases=64 functions=27 full=23 partial=4
executed=37 faultparity=19 skipped=8 failed=0 result=PASS`) and records that
post-fault registers are not fault-point state; the ARM9 reset path is decoded
statically (`docs/re/ARM9_ENTRY.md`) and shows the CTR-016 bank is **not** on
it — the direct closure saturates at 28 functions and the only in-window hit is
an excluded extent; and the SB2 record boundary is now enumerated by a
14-word-prefix fingerprint with 173/173 coverage, 0 false matches and 0
unexplained gaps, while the body encoding stays unknown.

2026-12-02 target smoke build (CTR-047): `make SMOKE_BANK=<gen>` links one
generated bank into the app and produces `dqix3ds-smoke.3dsx` (407,040 B;
`.text` 381,332 B, `.data` 7,800 B, `.bss` 5,253,960 B) with a single `g_cpu`
and the emitted dispatch table. The host twin (`scripts/check_m2_smoke.sh`)
prints the digest the device must reproduce: `state=returned
entry=0x0208D9E8 insns=46 dispatches=1 pushes=1 returns=1 cpsr=0x200000D3
mem_hash=0xB2B50AD4`, and the 46 instructions match the recorded CTR-016 start
case. The linked ELF passes `scripts/check_elf_audit.sh` with 0 instruction
findings. Target execution is **verified-hardware**: on 2026-12-02 the owner
installed `dist/dqix3ds-smoke.cia` on a New 3DS XL and the returned report
reproduced the host digest exactly — `state=returned`, `insns=46`,
`dispatches=1`, `returns=1`, `cpsr=536871123`, `mem_hash=2998209236`, and the
same R0-R3/R13-R15. That is the first recompiled DQ9 ARM9 code to run on
hardware, through the shared `g_cpu` and the 4 MiB bus. It is one function
with a synthetic fixture, not game boot. The same build re-passed the M1 gate:
600/600 frames, 0 missed, 100.00% on time, 804 MHz, 0 audio underruns.

2026-12-02 reset-path bus map (CTR-048, CTR-049): the guest bus gained RAM
aliases, so `0x02400000` are windows onto the one
4 MiB array; `src/core/ds_mmio.c` models just the two registers the entry uses
(VCOUNT reads 0 and ignores writes, IME keeps bit 0), with every other offset in
`0x04000000-0x04000FFF` faulting; and `src/core/ds_vram.c` maps palette RAM
(`0x05000000`) and OAM (`0x07000000`) as 1 KiB stores with their `+0x400`
mirror. `tools/m2/reset_probe.c` drives the decoded crt0 body's accesses through
that bus and reports `ok=10 fault=0 first_unmapped=none state=preflight`: the
stack word written at `0x027E3FFC` reads back at `0x023E3FFC`, both clears land
in storage, and entering `0x02000800` records a dispatch fault at that PC rather
than a bus fault. With `--arm9`, the entry word `0xE3A0C301` decodes to
`mov ip, #0x04000000`. Host suite 193,200 checks / 0 failures; the target ELF
builds and audits clean (v6K/VFPv2, 0 findings) and the smoke twin still prints
`mem_hash=0xB2B50AD4`. No address in the entry body is unmapped; a generated
body for the startup is the remaining step.

The reset-path bank now links and runs. `Entry`'s literal pool is an entry in
the seed manifest's `unsupported` list, so the generator renders the function
at its code-only `0x130` and the emitter stops at `0x02000930` instead of
decoding pool words. The ndsrecomp ABI helpers the bank calls are implemented
in the runtime (bank-switching MSR, CP15 CRn 7 as a documented no-op, any other
CP15 access as a recorded fault, CPSR-from-SPSR exception return), with
`tools/ctr016/runtime_shim.c` for the comparison host. `--start`/`--stop` in
the CTR-016 gate select and bound the bank; the reset bank compares equal to
the interpreter for 18,536 instructions (`insns=PASS (18536/18536)`) and passes
the ARMv6K attribute and mnemonic checks. The wide bank is unchanged: 27
functions, tail audit 20/20, gate PASS.

`func_02000ab0`'s pool is excluded the same way as `Entry`'s: it returns at
`0x02000B64` and its 12-target literal pool (`0x02000B68-0x02000B97`) is now
a data-in-code extent, so the emitted code ends at `0x02000B68` (code size
`0xB8`). `check_tail_exclusions.py` audits both terminator forms: a return,
and a BX whose target register is loaded from a PC-relative load from the tail
and points outside the function. Reset audit 2/2, wide audit 20/20, reset
manifest records 2 pools. The reset gate passes again (`compare: …
insns=PASS (18536/18536)`, ARMv6K PASS), and the emitted bank now has no
`runtime_exception_return` at all.

The reset gate now runs past `0x02000970`. The reset bank grew to 10
functions (`Entry`, `func_02000954`, `func_02000970`, `func_02000a1c`,
`func_02000ab0`, `AutoloadCallback`, `func_02000b98`, `func_02000b9c`,
`func_0200d890`, `func_0200edc8`), and the harness fixture hands the crt0 a
null LZ union input at `0x02000BB4` so the BIOS decompressor takes its null
guard (both sides run the same 2M-step-bounded path instead of decompressing
an arbitrary image word). The run covers the whole crt0 body — clears, CP15
writes, module/region init, stubs — and reaches the constructor walk at
`0x02000EDC8`. It still needs a closure for the constructor table at
`0x020EEB18`: the generated side dispatches to `0x020E5920`, the interpreter
runs `0x020CADE0`, and the first memory difference is at `0x02000181`, so the
two do not yet agree on the iteration and no shared `--stop` passes yet. The
constructor closure is game module init, not startup code, so CTR-050 stays in
progress rather than complete.
