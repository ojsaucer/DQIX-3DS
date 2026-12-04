# Tasks

Statuses: queued, in progress, blocked, implemented-unverified, verified-host,
verified-emulator, verified-hardware, accepted, rejected.

## Completed / verified this session

### CTR-051 — ARM7 image identification
- Owner: RE. Status: **verified-host**. Depends: CTR-015.
- Goal: decide whether the ARM7 image carries game code, since HLE contracts
  keep it as the oracle.
- Evidence: all three dumps now run locally from ignored `roms/`
  (2026-12-03): USA `YDQE` SHA-1 `c7c3014c…` (the pinned reference), EUR
  `YDQP` `ff761d34…`, JPN `YDQJ` `4b219246…`, each 268,435,456 B. Their ARM7
  images are byte-identical — `a662d5c6…`, 167,876 B (`0x28FC4`), entries all
  `0x02380000`; JPN file offset `0x001D9E00` vs `0x001E2400` follows the
  different ARM9 size. It is the shared SDK runtime; ARM9 sizes differ, so
  this is not a shared build. See `docs/re/ARM7_IMAGE.md`.
- Consequence: nothing in ARM7 is recompiled; HLE targets the documented SDK
  service set. The EUR/JPN overlay-table comparison also completed
  (CTR-057).

### CTR-052 — Save corpus and slot map
- Owner: runtime. Status: **verified-host** for the container, the checksum
  geometry, the structural field map and the named semantic fields
  (2026-12-03); the item numbering and the remaining layouts are not
  decoded. Depends: CTR-015.
- Goal: prove the 64 KiB EEPROM save format against legitimate saves.
- Evidence: 85 saves, all 65,536 B, kept locally in ignored `testdata/`
  (owner-provided, not committed). Coverage spans the whole game.
- Container proven on 85/85, both slots: two 32,768-byte slots; the marker
  `DRAGON QUEST IX` at `+0x00` identifies the current slot (85/85 slot 0;
  0/85 slot 1, whose 16 bytes are `0xFF`); CRC-32 (zlib, little-endian) at
  `+0x10` over `+0x14..+0x24` and at `+0x84` over `+0x88..+0x6FE4`; the
  `+0x24` window matches 85/85 but is **inferred** (its 92-byte block is zero
  everywhere); trailer `0x6FE4..0x6FF4` zero and `0x6FF4..0x8000` `0xFF`
  85/85. Slot 1 verifies by all three CRCs yet carries no marker; 53/85 copy
  slot 0 exactly and 32/85 differ, so previous-vs-next stays unproven.
- `tools/dqixsave.py` prints structure only, `--verify` gates the proven
  windows, `--copy`/`--reseal` write a separate image (byte-identical round
  trip; input untouched; repository paths refused); 58 synthetic tests plus
  an 8-test pair regression (`tools/tests/test_save_pairs.py`, which skips
  without the local pairs); record `docs/re/SAVE_FORMAT.md`.
- Pair diff (2026-12-03, `--pair BASE CHANGE`): the hand analysis of OA-014
  is repeatable — both images must parse, carry the marker and pass the two
  proven CRC windows, and the differing runs print as data-block-relative
  offsets with length and, for 8 B or fewer, the value and signed delta; a
  text-style run shows no value. 9 tests. On the three pairs it reports the
  level byte `+0x06BC +1`, the experience word `+0x06E8 +1,050`, gold
  `+0x2C30 -40` and the item entry at `+0x1D14`/`+0x1D70`.
- Field map (2026-12-03, `--map DIR`): 53 distinct data blocks in 85 images;
  9,833 of the 28,508 data bytes vary in 1,560 runs and 18,675 never vary
  (204 single-value runs of 8 B or more; longest 2,860 B of `0x00` at
  `+0x11E0`, 408 B of `0xFF` at `+0x1FB8`); 68 text-style runs sit inside a
  31-symbol alphabet confined to `0x20..0x3F` (so neither ASCII nor UTF-16),
  and four of them are at fixed offsets in 84/85 images (`+0x013F` 6 B,
  `+0x037B` 9 B, `+0x05B9` 7 B, `+0x07F7` 2 B; 2 distinct values each);
  37,920 of 228,064 bits vary, 26,286 clear-then-set in file-name order and
  24,969 of those never clear again. **Inferred**: the four fixed runs are
  character-name slots of a four-member party, and the monotone bits are
  progressive unlock/seen bits. Text runs print as offsets only, never text.
- Host gate `scripts/check_save_corpus.sh`: `--verify` on 85/85, `--copy` and
  `--copy --reseal` byte-identical to the input on 85/85 (`cmp`), input
  SHA-256 and mtime unchanged, 0 failures; a missing corpus prints SKIPPED and
  exits 0 rather than counting as a pass. It writes only into a temp directory
  outside the repository.
- Header record `+0x14`: `0x0100` in all files; `+0x16` (5 values) and
  `+0x20` (26 float-like values) stay unknown, `+0x18` is one constant tag.
- Named from a controlled pair (2026-12-03, OA-014): three saves taken from
  `016 - Arrival in Coffinwell`, one change each (a shop purchase, an item
  moved into the bag, a level-up battle), all six `--verify`, local only in
  ignored `testdata/save-pairs/`. Thirteen character records of `0x23C` at
  the data block (layout from `references/wiki/Party.md`): thirteen level
  bytes at `+0x02`, thirteen experience words at `+0x1C`, the current
  vocation at `+0x50` and its held bit at `+0x54`, the name at `+0x140` (the
  four fixed text runs are these names, cut at a glyph code outside
  `0x20..0x3F`). Gold: 3 bytes at `+0x2C30` (the shop pair lowers it by 40,
  the other two leave it). Item entry: 2 bytes, `0xFFFF` empty, at `+0x1D14`
  in the character list and `+0x1D68` onward in the bag. Level pair: level
  +1, experience +1,050, the pool spent into two tree points. `+0x16` and
  `+0x20` change between sessions. See `docs/re/SAVE_FORMAT.md`.
- Item-list structure (2026-12-03, 90 images: 84 corpus + the 6 pair files):
  a three-`u16` header at `+0x1D0C`; list A of 8 two-byte entries at
  `+0x1D12..+0x1D21` (live + `0xFFFF` tail = 8 always; 0-6 live); zeros to
  `+0x1D66`; the bag, 152 entries from `+0x1D68..+0x1E96` (tail = 152 in
  every image, 0-12 live; every bag value high byte `0x56`). The pairs move
  an entry between list A and the bag's first free slot. `woodus_393hrs.sav`
  has a different layout (`+0x1C84`) and is excluded.
- Item numbering **not decoded**: an additive offset is plausible from the
  values alone, but no single offset lands a documented item number on an
  observed entry (each candidate fits one and misses another), and the
  documented numbers are actions, not ids. See OA-015.
- Not decoded: the item numbering and list A's owner, the `+0x1D0C` header,
  the records' per-vocation sub-record (and its stats/equipment blocks), and
  the quest-flag and story-progress layouts.
- Next: the item numbering (OA-015 supplies the item table locally), then
  the region overlay-table diff. DLC quest extraction is deferred by the
  owner.

### CTR-053 — Windows toolchain discovery and build fixes
- Owner: coordinator. Status: **verified-host**. Depends: CTR-030.
- Goal: `make`, run plainly from Git Bash, links the application.
- Evidence: devkitARM 16.1.0 + libctru at `C:\devkitPro`; plain `make`
  finds them, compiles 24 sources, links `dqix3ds.elf` (1,219,576 B), and
  writes `dqix3ds.smdh` (14,016 B) and `dqix3ds.3dsx` (170,432 B) at the
  repository root (sizes as of that build; superseded by the 2026-12-04
  relink: 1,227,004 B and 170,672 B). `scripts/check_elf_audit.sh dqix3ds.elf` reports 0
  instruction findings, `verdict: PASS`.
- Causes fixed, all in `Makefile`:
  1. a plain Git Bash window does not export `DEVKITARM`; the makefile now
     falls back to `$(DEVKITPRO)/devkitARM` and to `C:/devkitPro/devkitARM`
     and only errors when none exists.
  2. the compiler's temporaries came from a POSIX TMP (`/tmp`), so the
     devkitARM tools fell back to the read-only `C:\WINDOWS` and the link
     failed with "Cannot create temporary file in C:\WINDOWS".
  3. `INCLUDE` was defined after `CFLAGS`, so the `-I` flags expanded empty
     and `3ds.h`/`dqix3ds/*.h` were not found.
  4. paths were derived from `$(CURDIR)`, whose spelling differs between
     devkitPro's make and the shell that runs the tools, and the sub-make was
     reached with `-C`, which make resolves in its own view only.
- Shape now: the sub-make runs as `cd $(BUILD) && make -f "$(pwd)/../../Makefile"`;
  every path is relative to the invocation (`ROOTDIR` is `.` at the top level
  and `../..` in the sub-make), and nothing uses `$(CURDIR)`.
- Temp directory: **one mechanism** — `TMPDIR := tmp` (inside `build/ctr`),
  placed in front of `CC`/`LD` themselves (`TOOLENV`). The directory is an
  order-only prerequisite of the ELF. No exported variable and no separate
  top-level prefix remain.
- Packaging: `scripts/build_cia.sh` finds devkitPro the same way the
  makefile does (its own `${DEVKITARM}/3ds_rules`, then `/c/devkitPro`), so
  `smdhtool` resolves from a plain Git Bash window where the shell has no
  (or a stale) `DEVKITPRO`. Built through that script alone:
  `dist/dqix3ds.cia` (149,440 B, sha256 `63a495d3…aac48894f3`; superseded
  by the 2026-12-04 rebuild, `e247930e…508670b`),
  `dist/SHA256SUMS` refreshed, preview redeployed (state `succeeded`).
- The script now also owns the QR: it writes `dist/qr-install.png` (QR v5/
  ECC-M, 70 chars) and copies it, the `.cia` and the `.3dsx` into
  `site/public/`; `INSTALL_URL` overrides the base URL if the page moves.
- Reproducible: the `.cia` and the `.3dsx` are byte-identical from run to
  run (`63a495d3…aac48894f3`, `9f155a92…3384cd66`, superseded by the
  2026-12-04 rebuild `e247930e…508670b` and `87638d63…e00676d`); CTR-056
  normalizes makerom's volatile signature fields and the script builds twice
  to prove it.
- Limitation: the smoke build (`SMOKE_BANK=`) was not rebuilt (no generated
  bank here); its path now uses `EXTRA_SOURCES`/`EXTRA_INCLUDE` and is not
  tested by this result.

### CTR-056 — Reproducible CIA packaging
- Owner: coordinator. Status: **accepted** (2026-12-04) for the packaging
  pipeline; the install was of the smoke variant (last bullet).
  Depends: CTR-053.
- Goal: make `dist/dqix3ds.cia` byte-identical from run to run, so
  `dist/SHA256SUMS` and the hashes recorded in `INSTALL.md`,
  `PROJECT_STATE.md` and here stay valid after a rebuild.
- Cause: makerom 0.19 signs the ticket and the TMD with a freshly generated
  RSA key each run and fills the ticket identity fields and two TMD records
  with random values (its generator is seeded from the wall clock). Two
  builds from identical inputs differed in 598 bytes: the ticket signature
  (`+0x24`, 256 B), three ticket identity runs (`+0x1DF`, 16 B; `+0x1F2`,
  4 B; `+0x1F7`, 1 B), the TMD signature (`+0x54`, 256 B), two 32-byte TMD
  records (`+0x234`, `+0x258`) and one 4-byte meta field (`+0x20`), relative
  to each section. Every size, offset, title ID and content byte was
  identical, and two builds started in the same second matched exactly.
- Fix: `scripts/normalize_cia.py` parses the container, verifies the pinned
  section sizes and the printable issuer strings, then zeroes exactly those
  fields. `scripts/build_cia.sh` builds twice one second apart and refuses
  to publish unless both normalize to the same bytes, so a makerom update
  that moves or adds a field fails the build instead of silently producing
  a package that changes between runs.
- Why zeroing is safe: the zeroed fields are signature metadata. makerom's
  throwaway-key signatures never verify against the Test certs either
  (Luma3DS signature patches are required to install this package either
  way), and no content hash, title ID, size or offset is touched.
- Evidence: three invocations of `scripts/build_cia.sh` wrote the same
  `dist/dqix3ds.cia` (149,440 B, sha256
  `63a495d3fffa86037a7b3f4aec95defdc7ed1566282be0dde360afaac48894f3`),
  and the `.3dsx` stayed `9f155a92…3384cd66`. The 2026-12-04 rebuild
  after the calibrated touch mapping wrote `dist/dqix3ds.cia` (149,440 B,
  sha256 `e247930e…508670b`) and `dist/dqix3ds.3dsx` (170,672 B, sha256
  `87638d63…e00676d`) through the same two-build gate, so the package is
  still reproducible after a content change. makerom converts the
  normalized package to CCI without complaint (`-ciatocci`, exit 0, the
  same as an unnormalized build).
- Install evidence (2026-12-04), scoped to what it shows: the owner
  installed a package from this pipeline and answered "installed cia:
  yes" (`launch: "cia"`), so zeroing the volatile signature fields does
  not break installation and the normalizer keeps a loadable container
  (OA-013 closed). The returned packet carries a `smoke` object, so the
  file that actually ran was `dist/dqix3ds-smoke.cia`, which
  `scripts/build_cia.sh dqix3ds-smoke` produces through the same makerom +
  `normalize_cia.py` steps. It does **not** show that the tracked
  `dist/dqix3ds.cia` itself was installed: that hash has never been on a
  console. M1 acceptance therefore rests on the reproducibility gate (two
  builds normalize identically) plus the shared pipeline installing; only
  an install of the M1 hash would strengthen it. makerom 0.19 has no fixed
  signing key, so the normalization is tied to its layout; `TOOLCHAIN.lock`
  pins the version and the build-time comparison fails loudly if it changes.

### CTR-001 — Project initialisation and records
- Owner: coordinator. Status: **accepted**. Depends: none.
- Goal: repository, build loop, mandatory records.
- Evidence: this tree; `git log`; `make -f Makefile.host check` (193,244
  assertions, 0 failures); Python tooling suite (current: 197 passed).
- Non-goals: publishing, remote creation, ROM handling.

### CTR-002 — Baseline selection
- Owner: coordinator/RE. Status: **accepted**. Depends: CTR-003.
- Candidates: dqix-enhanced (GPL-3.0, Windows-first, melonDS-derived GPU),
  DQ9Recompiled + ndsrecomp (MIT source, C emission, cross-platform),
  dqix-decomp (public domain, matching decomp), sm64ds-3ds (CTR precedent).
- Decision: ndsrecomp approach + own CTR runtime; dqix-decomp for names;
  sm64ds-3ds for platform patterns. See DECISIONS.md ADR-001.
- Evidence: pinned checkouts, README/architecture inspection, ROM layout
  recorded in `game.toml` (ARM9 entry 0x02000800, 35 overlays, EEPROM 64 KiB).

### CTR-003 — Reference pinning
- Status: **accepted**. 10 checkouts pinned by commit in REFERENCES.md.
- Limitation: `devkitPro/buildtools` could not be fetched (404 on GitHub);
  `devkitPro/libctru` has no top-level LICENSE file at the pinned commit.

### CTR-004 — Host-testable core
- Status: **verified-host**. Files: `src/core/*`, `include/dqix3ds/*`.
- Covers: arena accounting, fixed-step clock with drop accounting, JSON report,
  CRC-32/FNV-1a/SHA-1, DS ROM header, `.dqx3` package reader, input mapping,
  frame-time histogram, diagnostics ring, portrait framebuffer mapping.
- Acceptance: `make -f Makefile.host test` exits 0. Met.

### CTR-005 — ARMv6K verification pipeline
- Status: **verified-host** (compile/audit only). Script: `scripts/check_arm.sh`.
- Evidence: 15 core objects compile `-march=armv6k -mfloat-abi=hard`; ELF tags
  `v6K`, `VFPv2`, `VFP registers`; no NEON/Thumb-2/divide instructions found.

### CTR-006 — libctru compatibility
- Status: **verified-host** (compiled and linked). All five `src/ctr/*.c`
  compile against libctru headers, and the target now links against the
  devkitARM image's `libctru.a`.
- Limitation: the image's libctru is not the pinned commit `0347d0da`; see
  TOOLCHAIN.lock and CTR-030.

### CTR-007 — Device report and owner packet format
- Status: **verified-host** for serialisation; on-device write unverified.
- Output: `sdmc:/3ds/dqix3ds/dqix3ds-report.json`, previous run preserved as
  `.prev.json`. Schema documented in benchmarks/PROTOCOL.md.

### CTR-008 — Asset container `.dqx3`
- Status: **verified-host**. Python writer (`tools/dqx3.py`) and C reader
  (`src/core/assetpack.c`) cross-validated by tests, including corruption,
  bounds, alignment and wrong-magic rejection.
- Limitation: extraction from a real ROM is not implemented (CTR-021).

### CTR-009 — ROM identification tool
- Status: **accepted**. Verified against synthetic fixtures and against the
  owner's USA dump (`YDQE`, SHA-1 `c7c3014c…278`, matching the pinned
  reference).
- Output: title, game code, region, SHA-1, ARM9/ARM7 layout, known-revision
  match. Rejects implausible headers.

### CTR-010 — ROM-free CI definition
- Status: **implemented-unverified**. `.github/workflows/ci.yml` is pushed
  with the project to the new repository `ojsaucer/DQIX-3DS` (`main` at
  `fbef92d`, 2026-12-04). Actions is enabled and the workflow is `active`,
  and the three pinned action commits resolve, but every push ends as
  `startup_failure` in 0 s; a throwaway one-job workflow failed the same
  way, so the block is account-level (OA-003), not this file.
- Deferred by owner (2026-12-04): CI is not pursued for now, so this stays
  `implemented-unverified` while the local gate is the verification path.
- Jobs: host tests, Python tests, ARM audit, devkitARM container build.
- Limitation: devkitARM image digest is not pinned; see CTR-025.

### CTR-011 — Framebuffer rotation derivation
- Status: **verified-host** (mapping is a bijection); hardware orientation
  unverified.
- Derivation: portrait 240-wide framebuffer, scanned rotated 90° CCW; landscape
  (x,y) → index `x*240 + (239-y)`. Tested for 320x240 and 400x240.

### CTR-012 — Linked target build
- Status: **verified-host** (linked and statically audited). Hardware boot is
  CTR-013.
- Evidence: `make` with devkitARM 16.1.0 produces `dqix3ds.elf` (1,211,904 B)
  and `dqix3ds.3dsx` (169,472 B; `3DSX` magic, header `0x2C`). Four undefined
  symbols remain, all weak (`__register_frame_info`,
  `__deregister_frame_info`, `userAppInit`, `userAppExit`).
- Instruction audit of the final ELF: no ARMv7-only mnemonics and no Thumb-2
  `it` blocks (the merged v7 attribute is tracked in CTR-030).
- Method: official `devkitpro/devkitarm:latest` image exported from Docker Hub
  with crane (`scripts/fetch_image_toolchain.sh`); devkitPro package hosts are
  403 here. Digest recorded in TOOLCHAIN.lock.
- Artifact shipped for the owner at `dist/dqix3ds.3dsx`.

## Next (unblocked)

### CTR-054 — Opt-in battle speed
- Owner: gameplay/runtime. Status: queued (owner intent recorded 2026-12-03).
  Depends: CTR-014 (cadence assumption), M10 fixed-step clock.
- Goal: a modernized option that shortens battle pacing without changing the
  simulation result.
- Design: scale battle animation and message pacing through the fixed-step
  clock only; RNG draws, damage/experience arithmetic, turn order, item and
  gold consumption, and the save format stay bit-identical. Never skip
  simulation steps to "fast-forward". Default off; the faithful baseline
  stays the default (DECISIONS ADR-010).
- Acceptance: an A/B scripted battle (same seed, same command inputs)
  reproduces the same party state, RNG stream, damage totals and save bytes
  at 1x and at the faster setting; the faster setting is disabled in
  multiplayer; measured on New 3DS XL with build ID and workload recorded.
- Non-goals: auto-battle AI, changing battle balance or drop rates.

### CTR-055 — 60 fps presentation (opt-in, experimental)
- Owner: runtime/renderer. Status: queued (owner intent recorded
  2026-12-03). Depends: M10, CTR-014, CTR-016.
- Goal: present 60 frames per second while the game keeps its original
  simulation cadence.
- Design: interpolate presented frames between simulation ticks (Q16.16,
  ADR-006); no extra simulation steps, no change to input/touch polling,
  timers, RNG or save data. Default off; the faithful baseline stays the
  default (DECISIONS ADR-010).
- Acceptance: the 60 Hz histogram shows >= 99% on-time frames with the
  simulation step count unchanged versus the 30 fps run; measured on New 3DS
  XL (p50/p95/p99/max, device, launch type, clock mode, build ID); an A/B
  comparison shows identical simulation state. Until then the label is
  `experimental`, never "faithful" or a performance result.
- Risk recorded: the original is capped at 30 fps (PERFORMANCE.md), so 60 fps
  is a presentation choice, not a matching of the original.

### CTR-038 — Script opcode inventory and semantics
- Owner: RE. Status: **verified-host for the static questions**
  (2026-12-03); data-side semantics remain open. Depends: CTR-037.
- Implementation: `tools/dqixscript.py` records every instruction's type
  signature and owns the shared file/directory/ROM loader; `tools/dqixopcodes.py`
  aggregates per (family, tag) and names it from the recorded evidence.
  Unknown tags stay `unknown`.
- Evidence (2026-12-02, full extract): 43,395 scripts, 0 failures; 42,305 talk
  tables, 920 `dbg_quest` tables, 135 `message_bank` files, 35
  `message_entries` files. Named from the wiki's USA-code handlers:
  `0x0001`/`0x0002`/`0x0004`/`0x0005` talk lines. `0x0064`/`0x0065` are
  `metadata.field_64`/`metadata.field_65`: their values are date-like, but the
  known loaders ignore them and no fixed version/date meaning is proven.
- Found on real data: tag `0x0002` carries an extra map-id string in the 920
  `dbg_quest` tables, so parameters are family-scoped; the tool falls back to
  `valueN` when a signature does not match.
- Message tables: in all 135 `message_bank` files the single-int `0x0066`
  equals the `0x67` record count (0 mismatches), so `0x66` is the count and
  `0x67` holds entries: `quest, message_id, text` in `btl_qmes`,
  `id, male_text, female_text` in `cmt*` (3,180/3,855 identical, 675 mostly
  gendered substitutions), `page, text` in `str_ol`, and `quest, name, offer,
  progress1..progress7, value10, clear, hint` in `questmsg`. Overlay 23's
  loader names `btl_qmes` directly (`data/scenario/btl_qmes.gp2` ›
  `btl_qmes_<LG>.bin`); its quest-battle end path (`func_ov023_021f2e6c` →
  `func_020d7870`) confirms the field roles: `func_020d7754` filters on the
  first integer (the accepted quest) and `func_020d794c` looks up by the
  second (the message id). `str_ol`'s page is the story progress passed to
  `FindStringInList` in `func_ov004_0216aaec`. The `cmt*` order is confirmed by
  `func_ov008_02185dc0`, which calls `LoadStringById_02072928(..., sex)` and
  so reads the first string for sex 0 (male) and the second for sex 1
  (female). The `questmsg` slot roles are confirmed by the accessors
  `func_0208d9e8/da00/da18/dac4/dadc`; the 0-7 log field leaves the last
  progress slot unreached. The 35 `message_entries` (`htana*`)
  files carry bookshelf `0x66` records: `map, bookcase, book_type (1 recipe/
  0 plain), recipe_book, text0, text1, text2, recipes...` (wiki Bookshelves).
  All 525 seven-word records are plain books; the 290 longer records are
  recipe books whose tails are recipe ids 1-470.
- Code evidence (2026-12-02): two message-bank loaders install no-op tables:
  `data_020f121c` (installed by `func_0208d860` at `0x0208d8e8`) maps
  `0x64 -> func_0208d540`, `0x65 -> func_0208d548`, and `btl_qmes`'s
  `func_020d7870` installs `0x020f2308` with `0x64 -> func_020d773c`, `0x65 ->
  func_020d7744`. All four handlers are `mov r0,#1; bx lr`. An audit of all 170
  message files found one 6-digit YYMMDD value and one 19-character timestamp
  per file; 165 files use `0x64` for the short date, while the 5 `questmsg`
  files reverse the order. That refutes a fixed version/date role, so the names
  stay neutral. No `htana` loader or `htana` string was identified.
- `questmsg` slot 9: the USA relocation tables have one `func_0208da18`
  call, from `func_0208bf78` at `0x0208c3d4`; its index comes from
  `func_0209618c`, which returns a 3-bit field (0-7), and the argument mapping
  leaves slot 9 unreachable on that path. No other caller or address-load
  reference was found.
- Resolved from the pinned matching source and the image (2026-12-03): the
  numeric tag is a per-table `Script::OpcodeLookupEntry` opcode, so `0x64`/
  `0x65` have **no global meaning** (four banks give those numbers different
  handlers; the two message-bank entries are ordinary opcode tables whose
  entries happen to be stubs). `questmsg` **slot 9 is unreachable**: its only
  accessor switches cases 1-8 with `default: return 0`, and the sole producer
  returns a 3-bit field (0-7). The bookshelf's real name is **`hondana`**, not
  `htana`: the ARM9 holds `bin/hondana/` at `0x020EF896`, the generic builder
  `func_0202F760` formats `"data/" + table[byte+51] + name`, and
  `data/scenario/htana<L>.gp2` holds `htanaC_{de,en,es,fr,it}.bin`. The USA FNT
  has no `data/bin/hondana/` entry, so that category maps to files elsewhere.
- Resolved (2026-12-03): the 0x44-byte record is
  `BackgroundLoader::Task`; `+0x33` is `containerDirectoryIndex_` selecting the
  table entry (`21` = `scenario/`), and `GetFullFilename` (`func_0202F760`)
  builds `"data/" + table[+0x33] + outerFilename_`. A shelf task is therefore
  `outerFilename_ = "htana<L>.gp2"`, `+0x33 = 21`, with
  `"htana<L>_<LG>.bin"` as the inner name. `0x0202FF34`
  (`GetLoadedFileByName`, `0xA4`) is the by-name lookup; `0x0202FFD8` and
  `0x020303D4` are the archive and by-ID forms. The record has no map field
  (`+0x30` is a task ID), and no literal builds the `htana`/`scenario/%s`
  name in the pinned ARM9 (0 hits), so the queueing caller that chooses the
  letter is outside the pinned image (overlay or runtime data). **Bounded,
  not unresolved by omission.**
- Shapes measured (2026-12-03, `--shapes`): every one of the 135
  `message_bank` files holds one `0x66` = a single int, equal to its `0x67`
  count (135/135, values 8..203); the `0x67` shape has no within-family
  variance - `iis` 975 (`btl_qmes`), `iss` 3,855 (`cmt*`), `is` 740
  (`str_ol`), `issssssssssss` 1,015 (`questmsg`), 6,585 records. `questmsg`
  is 13 params (1 int 0..255, 186 distinct; 12 strings; index 8 null in all
  1,015; index 9 set in only 5; no 14-param record), so the extra slot in
  the 0-7 log field does not exist in the data. The bookshelf carries 815
  `iiiisss` records (525 plain, 290 recipe with 3..12 ids, all 1..470).
- Remaining: the queueing call site and which `questmsg` string is which.
  The call site is bounded-open: `htana` has 0 hits in the pinned ARM9
  image (1,000,984 B) and in the matched sources, so the name is composed
  at runtime; the 35 overlay binaries are not in this workspace.
- Record: `docs/re/MESSAGE_ENTRIES.md`.
- Record: `docs/re/SCRIPT_OPCODES.md`; regression coverage in
  `tools/tests/test_opcodes.py`.
- Non-goals: executing opcodes, dialogue text.

### CTR-039 — Local string extraction from script data sections
- Owner: RE. Status: **verified-host** on the full extracted tree.
  Depends: CTR-037.
- Implementation: `tools/dqixscript.py --strings DIR` resolves every string
  parameter, deduplicates repeated offsets within a script, and writes
  `DIR/<archive>/<script>.json` with each string as lowercase hex plus a
  SHA-256 manifest (`manifest.json`). It refuses an output directory inside
  the project tree, and `--json` excludes payloads.
- No encoding is assumed: 95 strings of this dump are not valid UTF-8 (they
  look like Shift-JIS), so bytes stay hex until a separate evidence-based
  decode step.
- Evidence (2026-12-02): 43,395 scripts; 222,750 non-null references plus
  9,040 nulls; 190,422 strings unique per script, 40,054 distinct; 72,403,374
  string bytes (lengths 4-2,375, median 244); 43,395 JSON files plus the
  manifest (247 MB on disk), and all 43,395 manifest hashes re-verified with
  0 mismatches. The CLI summary prints only counts and lengths.
- Output is temporary/local only, never inside the repository: the string
  text is game data.
- Non-goals: committing text, translation work.
- Remaining: opcode semantics (CTR-038) to give the strings context.

### CTR-040 — Measure the `.3dsx` (Homebrew Launcher) memory mode
- Owner: coordinator/QA. Status: queued. Depends: OA-002 (resolved).
- Goal: record the application memory region for the `.3dsx` launch path; the
  CIA path is measured at 124 MB, the Homebrew Launcher path is not.
- Acceptance: a hardware report with device, launch type, memory mode, clock
  mode, build ID and workload recorded.
- Note: ROADMAP M1 previously mislabelled this item as CTR-014, which is the
  simulation-cadence task.

### CTR-014 — Measure original simulation cadence
- Owner: QA/RE. Status: **accepted as an owner-recorded assumption**
  (2026-12-03; OA-008 closed). Depends: CTR-020 (emulator oracle), owner
  ROM.
- Goal: determine whether DQIX simulates at ~59.83 Hz or a divided rate, from
  observed state boundaries rather than presentation FPS.
- Acceptance: recorded method, frames, tick counts and uncertainty; no
  hard-coded cadence before this exists.
- Owner decision (2026-12-03, OA-008 closed without a capture): the
  original is capped at 30 fps (33.33 ms), and four party members on screen
  in the overworld can drop it into the 20s (about 50 ms). The port adopts
  that cap as its baseline instead of chasing 60 fps. The owner cannot
  record the original, so this is an **owner-accepted assumption** recorded
  in PERFORMANCE.md, not a measurement: no cadence is hard-coded in code
  from it, and the 30 Hz Old 3DS profile in the target table stands.

### CTR-015 — Overlay and NitroFS inventory
- Owner: RE. Status: **in progress**. Depends: OA-001 (resolved).
- Goal: enumerate FAT/FNT and 35 overlays from the owner dump; validate overlay
  identity and invalidation rules.
- Progress: first owner run (2026-12-02) parsed the real dump: 7,481 files in
  23 directories, 35/35 compressed overlays, fingerprint `670ab88c…f614`.
  Recorded in `docs/re/ROM_INVENTORY.md`; the dump stayed local.
- Resolved: second owner run showed `0x0` overlapped, exactly 35 unnamed FAT
  entries and 62 files past a stale `total_used` (max end `0xf5f7c3c` < 256 MiB).
  Extents are disjoint and in-image, so extraction is unblocked.
- Extraction: `tools/dqixextract.py` writes byte-exactly with a SHA-256 manifest
  bound to the dump hash (host-tested; owner-side only).
- Acceptance: generated inventory stays local; only counts/hashes in docs.

### CTR-016 — Recompiler retarget spike
- Owner: recompiler engineer. Status: **verified-host** for one bounded leaf,
  one multi-basic-block bank, one authoritative whole-function bank and a
  27-function exact-size wide bank (2026-12-02). All 20 confirmed data-in-code
  extents are excluded; the remaining finder diagnostic is a bounded PC-relative
  switch, and general-bank acceptance remains open. Depends: ndsrecomp checkout,
  owner ROM, CTR-006.
- Goal: compile bounded ARM9 banks from ndsrecomp C output for ARMv6K and run
  them on host with matching register/memory state against a reference.
- Non-goals: full game boot; PICA rendering.
- Leaf evidence: USA `GameState::SetGameSpeed` at `0x02010228` (3 ARM
  instructions, 12 B) recompiled from ndsrecomp `60f6652e815a`. Generated C ran
  against the IR interpreter on x86-64 and 32-bit hosts with exact R0-R15/CPSR
  match and 16 MiB RAM FNV-1a `0x691A53C9`. ARMv6K object: `.text` 2096 B,
  dispatch table 52 B, `Tag_CPU_arch v6K`, no forbidden instructions. Zero
  guest dispatches for the leaf. Record: `docs/re/CTR016_RECOMPILER_SPIKE.md`.
- Block-bank evidence (2026-12-02): no-size seeds for caller `0x0208d9e8` and
  `0x0208d994` emitted 7 functions (one body shard) and a 27-entry table; the harness resolved
  every runtime entry through that table and matched R0-R15, CPSR, dispatch
  health and 16 MiB RAM on x86-64 and 32-bit hosts (`mem=E28F4B59`). ARMv6K bank `.text`
  22,460 B + dispatch 436 B; `Tag_CPU_arch v6K`; no forbidden instructions.
  Record: `docs/re/CTR016_BLOCK_BANK.md`; the harness now exits nonzero on
  an injected dispatch miss and `tools/ctr016/check_dispatch_regression.sh`
  checks both the normal PASS and the injected FAIL path.
- Exact-boundary evidence (2026-12-02): the tracked
  `tools/ctr016/patches/ndsrecomp-60f6652-exact-size-boundaries.patch` fixes
  `FunctionFinder::discover_one` so an exact-size seed keeps decoding through
  conditional returns and in-body branches. With
  `tools/ctr016/arm9_boundary.toml`, `0x0208d994` and `0x0208d9e8` emit as two
  whole functions and match the IR interpreter on x86-64 and 32-bit hosts
  (`mem=E28F4B59`, `dispatch=PASS`); only the initial entry is dispatched at
  runtime instead of seven entries. ARMv6K bank `.text` 21,784 B + dispatch
  436 B, `Tag_CPU_arch v6K`, no forbidden mnemonic.
- The clean-tree gate is `tools/ctr016/check_exact_size_boundary.sh`: it pins
  the source commits and hashes, extracts committed sources to a temp tree,
  applies the patch there, builds the recompiler, and runs the host, 32-bit
  and ARMv6K checks. `references/` is never modified; `--config` and
  `--expected-functions` select the wider bank.
- Wide-bank evidence (2026-12-02): 27 USA exact-size ARM functions, 1,232
  entry bytes, range `0x0208CF98`-`0x0208E824`; finder emitted 27/27, one body
  shard, no undefined or dispatch misses. 64- and 32-bit comparisons passed;
  ARMv6K `.text` 223,674 B, `.data` 192 B, dispatch 4,932 B, `v6K`, clean
  mnemonic scan. All 20 post-return data-tail extents are excluded and recorded
  in the seed manifest; the gate passes without aborting SWI/coprocessor stubs.
  `tools/ctr016/check_tail_exclusions.py --arm9 …` now independently re-decodes
  each exclusion (return before tail, literal-load targets, no direct branch
  into tail) and reports 20/20 passed; `--tail-audit` runs it after the gate.
  The remaining finder diagnostic at `0x0208DA34` is `ADDLS PC, PC, R5, LSL #2`:
  its nine bounded targets are inside `func_0208da18` and are present in the
  generated dispatch; it is a resolver gap, not a missing runtime target.
  Targeted execution now covers the start function, all nine
  `func_0208da18` switch selectors (0..8), and the bounded `func_0208d540`
  leaf against the IR interpreter, with matching R0-R15, CPSR, RAM, completion
  and step counts at both host widths. Record: `docs/re/CTR016_WIDE_BANK.md`.
- Remaining scale work: add per-function runtime evidence for the other
  emitted functions and widen beyond this window before whole-ARM9 claims. The
  patch is not upstreamed.
- Acceptance met for the bounded probes and the 27-function code-only wide
  bank; general bank acceptance remains open.

### CTR-041 — Guest memory bus foundation
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-004.
- Goal: begin M2 with a bounded guest address space that never aliases host
  memory and keeps MMIO/VRAM accesses explicit.
- Implementation: `include/dqix3ds/memory.h` and `src/core/memory.c` provide
  one caller-owned RAM window, up to eight non-overlapping MMIO regions with
  read/write callbacks, little-endian 8/16/32-bit accesses, fault counters,
  bytewise unaligned RAM access, and aligned-only MMIO access. The first target
  is DS 4 MiB main RAM at `0x02000000`; VRAM/DMA/paged overlays are not yet
  mapped.
- Evidence: `tests/test_memory.c` covers init/bounds, endian and unaligned
  access, overlap/table rejection, MMIO direction faults, counters and
  attach-before-init; `make -f Makefile.host test` reports 192,914 checks, 0
  failures; `scripts/check_arm.sh` compiles 15 core objects with clean
  ARMv6K/VFPv2 tags. Record: `ARCHITECTURE.md` and
  `docs/architecture/MEMORY_BUDGET.md`.
- Non-goals: guest CPU execution, DMA timing, VRAM, overlay paging, thread
  safety. Register/CPSR state is CTR-042.

### CTR-042 — ARM9 guest CPU state container
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-004.
- Goal: model ARM9 architectural state before adding instruction execution.
- Implementation: `include/dqix3ds/guest_cpu.h` and `src/core/guest_cpu.c`
  provide r0-r15, CPSR NZCVQ/T/I/F/mode, User/System shared bank, FIQ/IRQ/
  Supervisor/Abort/Undefined banked SP/LR and FIQ r8-r12, SPSR for exception
  modes, Supervisor/ARM reset, validated mode/CPSR changes, checked register
  access, and ARM condition-code evaluation. No bus access, instruction decode,
  exception entry/return or timing is included.
- ABI decision (2026-12-02): `dq_guest_cpu` is now byte-for-byte the generated
  `ArmCpuState` — 45 contiguous words, 180 bytes, fields at 0x00/0x40/0x44/
  0x5c/0x74/0x8c/0xa0. The leading `initialized` flag was **removed**, not
  moved: generated code writes CPSR directly and never calls `dq_cpu_init`, and
  mode 0 is already an illegal ARM mode, so a zeroed struct is still rejected.
  This is a shared layout rather than an adapter, so there is no
  synchronization boundary and no stale-register window between dispatch
  points. `include/dqix3ds/cpu_abi.h` (`DQ_CPU_ABI_ASSERT`) turns any drift into
  a build error, `dq_cpu_bind()` is the only sanctioned cast point, and
  `scripts/check_cpu_abi.sh` compiles that proof against the real
  `references/ndsrecomp/.../runtime_arm_types.h`.
- Evidence: `tests/test_guest_cpu.c` covers reset, every bank, FIQ extras, SPSR
  isolation, CPSR preservation, invalid modes and all 16 conditions;
  `tests/test_cpu_abi.c` adds 46 checks (compile-time layout, read-through,
  write-through, mode-switch visibility, `dq_cpu_bind` rejection);
  `make -f Makefile.host test` reports 192,914 checks, 0 failures;
  `scripts/check_cpu_abi.sh` passes against the reference header;
  `scripts/check_arm.sh` reports 15 core objects, v6K/VFPv2, clean.
- Next boundary (design only, not accepted): `docs/architecture/M2_RUNTIME.md`
  separates the harness ABI facts from the smallest target bridge and lists the
  remaining registration/reset/stop questions. No generated bank runs inside
  the CTR application yet.

### CTR-043 — M2 generated-bank bridge (host replay)
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-016,
  CTR-041, CTR-042.
- Goal: run one emitted ndsrecomp bank through a libctru-free CTR runtime on
  the shared `ArmCpuState` storage, with no adapter and no register copy.
- Implementation: `include/dqix3ds/generated_runtime.h` and
  `src/core/generated_runtime.c` provide bank registration as a lookup
  callback, dispatch with the reference `runtime_dispatch_with_exchange()`
  semantics (CPSR.T from PC bit 0), a 16,384-entry return stack with visible
  overflow, a 512-frame dispatch-depth guard, bus and dispatch fault records,
  an instruction budget, an explicit stop request, and the ARM flag/shift
  helpers generated code calls. The CPU is caller-supplied and bound with
  `dq_cpu_bind()`, so the runtime operates on the generated `ArmCpuState`
  object itself; the module contains no generated types and no libctru.
- Generated-code surface: audited from the emitted bank with `llvm-nm -u`
  (56 undefined symbols), not assumed from the design table. A dispatch row
  with `validation != NULL` is refused, never trusted.
- Evidence: `tools/m2/replay.cpp` links the emitted 27-function/308-row bank
  and runs the CTR-016 start plus all nine switch selectors twice — through the
  bridge on a 4 MiB `dq_bus`, and through the reference IR interpreter — then
  compares R0-R15, CPSR, a 4 MiB memory hash and the instruction count. All 10
  cases pass (start 46/46 instructions, selectors 51-54 each).
  `scripts/check_m2_replay.sh` rebuilds and runs it; `tests/test_generated_runtime.c`
  adds 119 host checks. Host suite 192,914 checks, 0 failures;
  `scripts/check_arm.sh` compiles 15 core objects, v6K/VFPv2, clean.
- Not claimed: game boot, interrupts/timing, MMIO devices, overlay paging, a
  target-side run of the bank, or any performance figure. The stop sentinel is
  a host-driver convenience, not a runtime contract.

### CTR-044 — Target-side CPU storage and ARM build
- Owner: runtime. Status: **verified-host** for the storage and ARM-compile
  tier (2026-12-02). Depends: CTR-042, CTR-043.
- Goal: settle the remainder of open question 1 — who defines the
  generated-code-visible `ArmCpuState g_cpu` on target.
- Decision: the bridge owns the storage. `src/core/game_runtime.c` defines one
  `dq_guest_cpu g_cpu` (exported symbol `g_cpu`, 180 B, ABI-identical to
  `ArmCpuState`), one 4 MiB static main-RAM array at `0x02000000`, one `dq_bus`
  with no MMIO regions, and one `dq_runtime` bound with `dq_cpu_bind()`. A
  driver that supplies its own `ArmCpuState g_cpu` (as `tools/m2/replay.cpp`
  does) must not also link this module: two definitions are a duplicate-symbol
  error by design, not a weak fallback that could pick the wrong storage.
- API (`include/dqix3ds/game_runtime.h`): `init`, `is_ready`, `reset`,
  `register_bank`, `unregister_bank`, `load_image(bytes, size)` and `enter(pc)`,
  plus borrowed `bus`/`cpu`/`state` getters. Every entry point rejects calls
  before init; `load_image` rejects NULL, zero and oversize input without
  touching the window. No dynamic allocation, no per-frame allocation, no file
  or ROM access, no libctru.
- Evidence: `tests/test_game_runtime.c` adds 97 checks (single-object identity
  `cpu() == &g_cpu == dq_cpu_bind(&g_cpu)`, 180-byte size and all seven ABI
  offsets on the definition, reset to CPSR `0x000000D3`, RAM read-back and
  `0x01FFFFFF`/past-window faults with no fabricated value, image-load
  rejection and exact copy, synthetic two-row bank entry, dispatch miss). Host
  suite 193,244 checks, 0 failures; `scripts/check_arm.sh` now compiles 16 core
  objects, v6K/VFPv2, forbidden scan clean, 224 K.
- Cost, measured not estimated: the module adds 4,060,288 B of `.bss` (4 MiB
  RAM + 180 B CPU + runtime) to any image that links it. `Makefile` globs
  `src/core`, so the current CTR application carries that storage although
  nothing calls it yet; the target link was not rebuilt here.
- Not claimed: target execution, MMIO devices, overlay paging, or a measured
  memory budget for the storage.

### CTR-045 — Per-function bank coverage in the M2 replay
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-043.
- Goal: extend replay evidence from the start plus nine switch selectors to
  every emitted function in the 27-function bank.
- Implementation: `tools/m2/replay.cpp` discovers function entries from the
  emitted dispatch table itself (requiring exactly 27 distinct bodies, so a
  different bank cannot be reported as full coverage), runs two uniform
  fixtures per function (`base`: R0=list, R1=3; `zero`: argument registers
  zero), and compares R0-R15, CPSR, a 4 MiB hash and the instruction count
  against the reference IR interpreter. The reference bus now rejects
  out-of-window addresses instead of mirroring them, so a bridge bus fault is
  compared with a reference stop at the same instruction. A negative control
  perturbs the reference and requires the comparator to reject it, so a PASS
  cannot be vacuous.
- Evidence: `replay: cases=64 functions=27 full=23 partial=4 executed=37
  faultparity=19 bounded=0 skipped=8 failed=0 mismatched=0 result=PASS`. The 10
  recorded cases are unchanged (start 46/46; selectors 51-54). 23 functions are
  fully compared under both fixtures and 4 partially; 19 cases are fault
  parity (same fault PC and state, delta of one instruction) and are labelled
  contract agreement, not body correctness. 8 cases (4 functions) are skipped
  with a named resolved address: `func_0208D854` → `0x0208D82C`,
  `func_0208DF94` → `0x02032544`, `func_0208E4BC` → `0x02001AAC` (all inside the
  image, outside the bank) and `func_0208E4F8` → `0x0218B5B0` (outside the
  image).
- Finding for the runtime contract: after a bus fault a generated body keeps
  running to its next yield point, so a stopped slice's R0-R15 are post-fault
  values. Anything that inspects state after a fault must use `fault_pc` and
  `fault_addr`; the header now says so.
- Not claimed: whole-ARM9 coverage, target execution, or that a fault-parity
  case exercises a function body.

### CTR-046 — ARM9 entry and reset path (static decode)
- Owner: RE. Status: **verified-host, static decode only** (2026-12-02).
  Depends: CTR-021, CTR-016.
- Implementation: `tools/dqixboot.py` — dependency-free ARM decoder and bounded
  direct-branch tracer with optional literal-edge following, `--watch LO:HI`,
  and `--rom` entry/load resolution from header fields `0x24`/`0x28`; it prints
  structural facts only. `tools/tests/test_boot.py` has 18 synthetic tests, and
  the decoder was cross-checked against `arm-none-eabi-objdump` on the image.
- Evidence on the local image (1,000,984 B = `0xF4618`, load `0x02000000`,
  entry `0x02000800`): the entry is a NitroSDK crt0 — MMIO write to
  `0x04000208`, VCOUNT wait, `bl` to CP15 setup, SVC/IRQ/System stacks, 16
  KiB/palette/OAM clears, BSS clear `0x020F2E60`-`0x021536E0` with cache
  maintenance by range, constructor walk, then `bx r1`. The direct-branch
  closure saturates at 28 functions / 1,865 instructions and never enters the
  bank window at any depth, because the only exit is the indirect `bx r1` at
  `0x0200092C` (pool `0x0200094C` = `0x02000C9C`). Following literal edges
  reaches the window at depth 6 at `0x0208E0A8`, which is one of the 20 excluded
  data-tail extents, so the bank has no row for it. At depth 12: 0/27 emitted
  functions reached, 1/20 excluded extents, 0 literal values inside the window.
  Stack contract: SVC `0x027E3FC0`, IRQ `0x027E3F7C`, System `0x027E3B7C`, all
  in the uncached main-RAM mirror; tail `lr` is `0xFFFF0000`.
- Consequences recorded: "start at the reset vector and reach the bank" is not
  a valid next step with this bank; the bus must map the `0x02400000` mirror
  before the startup passes its first stack write; MMIO `0x04000208` and
  `0x04000006` must exist before any code runs; a return-based stop cannot be
  used because the tail `lr` is not a RAM address.
- Not claimed: execution, BIOS/loader handoff, exhaustive reachability (17
  targets remain unfollowed at depth 12), other regions/dumps, or a proven
  `main` symbol. Record: `docs/re/ARM9_ENTRY.md`.

### CTR-047 — Target smoke run of a generated bank
- Owner: runtime. Status: **verified-hardware** (New 3DS XL, 2026-12-02);
  host twin **verified-host**. Depends: CTR-043, CTR-044.
- Goal: first execution of recompiled guest code on ARM11, with a digest the
  owner returns. This is a smoke test, not game boot.
- Implementation: `src/m2/smoke_bank.c` supplies exactly the 56 symbols
  `arm-none-eabi-nm -u` reports undefined for the emitted bank, minus `g_cpu`
  (owned by `game_runtime.c`) and the two flag helpers the bridge implements,
  all over `dq_game_runtime` so the run uses the application's real bus, CPU
  storage and dispatch path. It enters `0x0208D9E8` (the CTR-016 start
  function) with a synthetic list/records fixture in the zero-filled 4 MiB
  window and a 200,000-instruction budget, and stops through an explicit
  caller-return request on `0xFFFF0000` (the startup's own non-RAM `lr`, not a
  reserved guest address, and not the harness sentinel).
  `include/dqix3ds/smoke.h` is the libctru-free result type; `src/ctr/smoke.c`
  reports `not-built` in normal builds so the M1 report is byte-identical;
  `tools/m2/smoke_host.c` + `scripts/check_m2_smoke.sh` are the host twin;
  `make SMOKE_BANK=<gen>` links the bank into a separate `dqix3ds-smoke` build
  (BUILD `build/ctr-smoke`) that prints and reports the digest.
  Packaging: `scripts/build_cia.sh dqix3ds-smoke` produces
  `dist/dqix3ds-smoke.cia` (268,736 B) for FBI installation from the SD card,
  using makerom 0.19.0 from `scripts/fetch_makerom.sh`. It reuses the M1 title
  ID `0x000400000F093300`, so installing it replaces that Home Menu entry; the
  tracked M1 `dist/dqix3ds.cia` and `SHA256SUMS` are not touched.
  QR install: `scripts/make_qr.py` (segno, error correction M) writes
  `dist/qr-smoke.png` (QR v5, 76 chars) for the preview URL, and the install
  page shows it. Verified over HTTPS: page 200 with both links, package 200
  `application/octet-stream` byte-identical to `dist/dqix3ds-smoke.cia`
  (sha256 `6b214e6d…c552989`), QR PNG byte-identical, M1 package still the
  recorded `d0a26e8d…3139`. The preview is public (anyone with the link); the
  QR encodes only the URL and contains no game data.
- Host evidence: `state=returned entry=0x0208D9E8 budget=200000 insns=46
  dispatches=1 pushes=1 returns=1 misses=0 fault_pc=0xFFFF0000
  cpsr=0x200000D3 mem_hash=0xB2B50AD4`. The 46 instructions match the recorded
  CTR-016 start case, so the glue reproduces the replay's semantics without the
  reference interpreter. The glue compiles standalone under
  `-Wall -Wextra -Werror` for ARMv6K; the linked ELF (`.text` 381,332 B,
  `.data` 7,800 B, `.bss` 5,253,960 B) passes `scripts/check_elf_audit.sh`
  with 0 instruction findings and exports one `g_cpu` plus the emitted table.
- Hardware evidence (2026-12-02, New 3DS XL, launch `cia`, build
  `5fc3bf5-dirty`): the owner installed `dist/dqix3ds-smoke.cia` (sha256
  `6b214e6d…c552989`) and returned the report. Its `smoke` object is
  `state=returned entry=34134504 insns=46 dispatches=1 pushes=1 returns=1
  misses=0 fault=5 fault_pc=4294901760 cpsr=536871123 mem_hash=2998209236`
  with `r0=48 r1=3 r2=3 r3=0 r13=36699904 r14=48 r15=4294901760` — every
  field, including CPSR and the 4 MiB memory hash, matches the host twin
  exactly. That is the first execution of recompiled DQ9 ARM9 code on
  hardware, and it validates the shared `g_cpu` (CTR-044), the bridge
  dispatch/return path (CTR-043) and the 4 MiB bus together.
- The same run re-passed the M1 gate on that binary: 600/600 frames, 0 missed,
  100.00% on time, mean 16.707 ms, budget 16.750 ms, 804 MHz, 0 audio
  underruns, `launch: "cia"`. Build id `5fc3bf5-dirty` is what the ELF
  recorded: it was linked before commit `4cc9351`, so the package identity is
  the artifact hash, not the source hash.
- Not claimed: game boot, a second function, interrupts, MMIO, overlay paging,
  rendering, or any performance figure for guest code. No ROM or SD access
  happened in the smoke run.
- 2026-12-04: the owner re-sent the same packet with "installed cia: yes".
  Every field matches the 2026-12-02 run (`build_id` `5fc3bf5-dirty`, 600
  frames, p50/p95/p99 16.750 ms, min 16.685, max 16.731, mean 16.707, 0
  missed, 100.00% on time, 804 MHz, 0 underruns, `smoke.insns` 46,
  `fault_pc` 4294901760, `mem_hash` 2998209236), so this is reproducibility
  of the report, not a second measurement. The packet carries a `smoke`
  object, so the package that ran is the smoke build
  (`6b214e6d…c552989`), not the tracked M1 `dist/dqix3ds.cia`.

### CTR-048 — Reset-path bus map: main-RAM mirrors and DS I/O
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-041,
  CTR-046.
- Goal: make the addresses the real ARM9 crt0 at `0x02000800` touches before
  its first `bl` real on the bus, and record what is still unmapped instead of
  handing guest code a fabricated zero.
- Implementation: `dq_bus` gained RAM aliases (`dq_bus_attach_ram_alias`: one
  backing store, extra guest windows); the IO table stays at 8 regions, which
  covers 2 I/O + 2 VRAM with room for the next device.
  `src/core/game_runtime.c` attaches `0x02400000`
  `0x02400000` as full 4 MiB aliases of the single main-RAM array, so the
  startup's SVC/IRQ/System stacks at `0x027E3FC0`/`0x027E3F7C`/`0x027E3B7C`
  *are* `0x023E*` and cannot diverge. `src/core/ds_mmio.c` models exactly the
  two registers the entry uses — VCOUNT (reads 0, writes counted as ignored)
  and IME (bit 0 only) — and every other offset in `0x04000000-0x04000FFF`
  faults. `src/core/ds_vram.c` maps palette RAM (`0x05000000`) and OAM
  (`0x07000000`) as 1 KiB stores with their `+0x400` mirror inside a 2 KiB
  region: writes read back, the mirror is the same bytes, and unaligned
  accesses fault like any I/O region.
- Evidence: `tests/test_memory.c` (alias read/write, unaligned and offset
  windows, overlap/table rejection in both attach orders),
  `tests/test_ds_mmio.c` (IME masking, VCOUNT polling, nine unmapped offsets
  faulting, duplicate attach), `tests/test_ds_vram.c` (palette/OAM storage,
  mirror as the same bytes, device independence, window bounds, unaligned
  fault) and `tests/test_game_runtime.c` (mirror aliasing, IME write, VCOUNT
  read, palette/OAM clears landing, DISPCNT/timer/LCDC faults, I/O and VRAM
  reset). Host suite 193,200 checks / 0 failures; the target ELF builds and
  audits clean (v6K/VFPv2, 0 findings) and the smoke twin still prints
  `mem_hash=0xB2B50AD4`, so the device digest stays comparable.
- Preflight: `tools/m2/reset_probe.c` + `scripts/check_m2_reset.sh` drive the
  decoded entry body's accesses through the real bus:
  `ok=10 fault=0 first_unmapped=none state=preflight`, and the word written at
  `0x027E3FFC` reads back at `0x023E3FFC`. With `--arm9` (Windows path — the
  probe is a native binary) it decodes the entry word `0xE3A0C301` as
  `mov ip, #0x04000000`. Entering `0x02000800` records
  `DQ_RUNTIME_FAULT_DISPATCH` at that PC: the dispatch layer is reached, and no
  bank row covers the reset path.
- Remaining: every address the entry body touches before its first `bl` now
  resolves, so the mapping work is done; nothing executed, because the probe is
  an access-sequence preflight and no generated bank covers the startup's call
  tree (CTR-050). Other VRAM banks (`0x06000000`) and the rest of the I/O page
  stay unmapped until a run needs them.

### CTR-049 — Palette RAM and OAM
- Owner: runtime. Status: **verified-host** (2026-12-02). Depends: CTR-048.
- Goal: map `0x05000000` (palette) and `0x07000000` (OAM) so the crt0's first
  two clears complete into real storage.
- Implementation: `include/dqix3ds/ds_vram.h`, `src/core/ds_vram.c`. Each is a
  1 KiB store inside a 2 KiB region where the second kilobyte mirrors the
  first by address wrap, so `0x05000410` and `0x05000010` are one byte pair and
  a word access that reaches the end of the store continues into the mirror.
  Accesses must be naturally aligned, as for any I/O region.
- Evidence: `tests/test_ds_vram.c` covers storage read-back, halfword entries,
  unaligned access faulting, the mirror in both directions, palette/OAM
  independence, window bounds (including the last mapped byte) and duplicate
  attach. `scripts/check_m2_reset.sh` now reports `ok=10 fault=0`,
  `first_unmapped=none`, so both clears in the entry body land in memory.
- Remaining: the 16-bit access rule is not enforced (byte and word accesses are
  accepted, because the startup uses a word fill), and LCDC VRAM
  (`0x06000000`), bank mapping and display effects are not modeled.

### CTR-050 — Emit a reset-path bank
- Owner: recompilation. Status: **verified-host** for the whole reset path,
  all 42 static initializers, their constructor call-tree closure and the
  ITCM module they call, out to `main` (2026-12-03). Depends: CTR-016
  tooling, CTR-046.
- Goal: give `0x02000800` a generated body so the entry runs instead of
  dispatching to a miss.
- Done: `tools/ctr016/arm9_reset_seeds.json` (4 code-only functions: `Entry`,
  `func_02000954`, `func_02000a1c`, `func_02000ab0`) and `gen_wide_bank.py
  --entry`. Emitter result: `[finder] functions=4 (arm=4 thumb=0) indirect=4`,
  `[emit] bank 'arm9_block': 4 functions (1 body shard)`. Pinned tooling, no
  seed or pointer out of range reported. The `--config` path is now a tool
  input, replacing `HARNESS_START` as the only possible entry.
- **CP15 handling (the question this task asked):** the emitter does not
  refuse coprocessor instructions and does not inline them. It lowers them to
  runtime helpers: **26** `runtime_coproc_write` call sites (`mcr p15` — three
  cache-maintenance ones in `Entry` at `0x020008D4`/`D8`/`DC`, 23 in
  `func_02000ab0` for CR1/CR6/CR7) and **2** `runtime_coproc_read` sites in
  `func_02000ab0`. `msr cpsr` becomes **3** `runtime_msr_cpsr` calls, with a
  same-bank fast path inlined when the target bank is x86-style shared. Because
  the helpers are ndsrecomp runtime symbols, linking the harness fails with
  `undefined symbol: runtime_coproc_write/read`, `runtime_msr_cpsr` — expected,
  the harness supplies none of them.
- **Data-in-code exclusion (done):** the seed manifest records the pool under
  `unsupported`, `gen_wide_bank.py` validates it and renders `Entry` at its
  code-only `0x130` size, and the emitter now stops at `0x02000930`
  (`end = 0x02000930`). `0x02000944` is no longer decoded; the 26
  `runtime_coproc_write` sites are the three real cache writes in `Entry` plus
  23 in `func_02000ab0`, and `msr` still lowers to `runtime_msr_cpsr`.
- **Runtime helpers (done):** `runtime_msr_cpsr` merges the MSR byte mask,
  drops mode bits in User mode and switches banks through the CTR-042 state
  container; `runtime_coproc_write/read` treat CP15 CRn 7 (cache maintenance)
  as a documented no-op, because it cannot change game-visible bytes, and
  record `DQ_RUNTIME_FAULT_UNIMPLEMENTED` for any other CP15 access, which
  would reconfigure a memory map this runtime does not have;
  `runtime_exception_return` restores CPSR from SPSR and sets PC, with the
  User/System form setting PC only. Host tests cover all three.
- **Gate (done):** `tools/ctr016/runtime_shim.c` supplies the ABI on the
  comparison host, `--start`/`--stop` select and bound the bank, and the reset
  bank now links and runs: `compare: registers=PASS cpsr=PASS memory=PASS
  dispatch=PASS completion=PASS insns=PASS (18536/18536)` up to its first
  out-of-bank `bl` (`0x02000970`), ARMv6K attributes included. A `--stop` run
  also needed the DS I/O carve-out (`IME`/`VCOUNT`) in the harness bus.
- **Second pool (done):** `func_02000ab0` ends in `bx lr` at `0x02000B64`
  with a 12-target pool at `0x02000B68-0x02000B97`, so it is excluded the
  same way and emitted through `0x02000B68` (code size `0xB8`). The audit now
  also checks the `post-branch` form: the terminator must be a BX whose
  target register was loaded from the tail and points outside the function.
  Reset audit 2/2; the wide audit is still 20/20.
- **Extended past `0x02000970` (in progress):** the reset bank now also
  contains `func_02000970` (BIOS LZ77), `AutoloadCallback`, `func_02000B98`,
  `func_02000B9C`, `func_0200D890` and `func_0200EDC8` (10 functions).
  The harness fixture hands the crt0 a null LZ block (`0x02000BB4` = 0), so
  the decompressor returns through its own null guard, and the reference
  step bound is 2M. **The divergence was not a decoder or fixture bug:**
  the constructor table at `0x020EEB18` holds 42 game static initializers
  (`0x020E5920`…`0x020E68F4`), the bank dispatched to exactly the first
  word, and the earlier no-stop run compared that stop with an interpreter
  that kept running through game init to `0x020CADE0` (its writes were the
  recorded `0x02000181`   memory difference). Gate (2026-12-03):
  `tools/ctr016/check_reset_path.sh` regenerates the bank from the seeds,
  derives the expected count and stops both sides at the first out-of-bank
  call: 59 functions, `compare: registers=PASS cpsr=PASS memory=PASS
  dispatch=PASS completion=PASS insns=PASS (566914/566914)`. The stop
  (`0x020E59C8`) and the `entries=31` dispatch count are both derived from
  the no-stop run, not stored by hand. The reset path
  and the first initializer `__sinit_020e5920` (`0x020E5920`, 0xA8) run with
  its direct callees `_fadd`, `func_02012200`, `__register_global_object`
  and `func_02099898`; `func_0200f3a4` (`0x730`) and `func_020c99c8`
  (`0x84`) are seeded, so the stop advanced past both entries into the
  latter's calls; `func_020ca3b8` (`0x34`), `memset` (`0x14`) and
  `func_02001b2c` (`0xb0`) then advanced it past `0x0208660C` into game
  init. **Extent for the unlabelled `0x0208660C` (2026-12-03):** the pinned
  matching symbols give `func_0208660c size=0x16c addr=0x0208660c`, exactly
  filling the gap between the previous decomp symbol's end (`0x0208660C`) and
  the next (`0x02086778`); the matching source
  (`src/Combat/Main/func_0208660c.cpp`) confirms the body, so the extent is
  not invented. Seeding it and iterating the first out-of-bank call then
  resolved 39 more functions (`memcpy`, `InitPartyMemberData_02082828`,
  `InitModifiableCombatStats_020891cc`, `_Z19GetCurrentTimestampv`,
  `srand`, `_Z11GetBTRandomv`, `ClearSkillTable_0209a338`,
  `ResetGameSpeedAndDeltaTime_02010124`, …), one gate step per seed, until
  the derived stop was the **next initializer** `0x020E59C8`. Gate
  (2026-12-03): 59 functions, `entries=31`, `compare: registers=PASS
  cpsr=PASS memory=PASS dispatch=PASS completion=PASS insns=PASS
  (566914/566914)`. Honest follow-ups: the finder reports `undefined=1`
  (one literal-pool word inside a newly seeded extent, not a comparison
  failure) and `emit` reports one body shard; both are open diagnostics, not
  claimed clean (both were closed in the next entry).
- **`undefined=1` was data, not code (found and recorded):** a scratch
  build of the pinned finder (tracked patch + one diagnostic print, then
  discarded) named it `pc=0x0200FAC4 fn=func_0200f3a4 word=0x3C888889`, the
  float `1/60`. The body ends at `0x0200FAB8` with `pop {…, pc}`, and the six
  words at `0x0200FABC`–`0x0200FAD3` are its literal pool
  (`0x00000964`, `0x020F33B4`, `0x3C888889`, `0xFFF801FF`, `0xC007FFFF`,
  `0x00000452`). The pinned `0x730` size includes that pool, so the finder
  walked into it; the audit loop had already stopped at the terminator. The
  range is now a recorded `unsupported` post-return pool, the tail audit is
  5/5, and the gate reports `undefined=0`. **Honest gap
  recorded:** `_fadd`'s pinned size `0x21C` does not contain its own `bmi
  0x0200CAB0`, and no symbol covers that address; the branch is not taken
  on this path, but a state that takes it would dispatch to unlabelled code.
  The generator enforces this: `gen_wide_bank.py --arm9` decodes every
  seed's `B` and refuses an undeclared in-body escape; `_fadd`
  (`0x0200B9C4` -> `0x0200CAB0`) is the only declared escape and is
  verified against the image (SHA-1 and size). BL/BLX are calls, not escapes:
  an earlier version counted them as escapes and recorded
  `func_02012200`'s `bl 0x0200F3A4` by mistake, which is why that record
  was removed when the target was seeded. The gate also derives its stop and
  runtime entry count from the dispatch-miss run.   **The closure is now banked:** a reference-only startup trace (635,917
  instructions to `main`, 4,850 distinct PCs) mapped executed PCs to their
  containing extents and added 112 functions; gate: 213 functions, tail audit
  51/51, derived stop `0x01FF96D4`, `entries=168`, `table=6111`, compare
  **623620/623620**, `undefined=0`. Entries 0–39 compare fully, entry 40
  (`0x020E6790`) up to its first ITCM call, entry 41 unreached.
- **ITCM module banked (done):** `tools/ctr016/itcm_reset_seeds.json` pins
  the 38 ITCM functions from `config/usa/arm9/itcm/symbols.txt`
  (`0x01FF8000`…`0x01FF9740`, `.text` `0x1740`, no in-module escapes)
  against the extracted autoload image (`itcm.bin`, 5,952 B, SHA-1
  `d76b5a10d7768f41072b041efecfd205e5df96e2`, source offset `0x0F2E60` of
  `arm9.bin`). `check_exact_size_boundary.sh --itcm-config/--itcm-bin` emits
  it as a second bank (`arm9_itcm`) with its own dispatch table;
  `harness.cpp` resolves either table (guarded by `-DCTR016_ITCM_BANK`) and
  `runtime_shim.c` gained the four user-bank/SPSR helpers the ITCM body
  calls. Gate (2026-12-03): derived stop `0x020D84F8`, `entries=563`,
  `[finder] functions=38 (arm=38 thumb=0) indirect=71 undefined=0`,
  compare **635597/635597** (+11,977 over 623,620), ARMv6K/hard-float
  attributes on both banks, tail audit 51/51. Entry 40's ITCM constructor
  and its ITCM callees now execute and compare.
- **ITCM closure seeded (done):** the ITCM's first ARM9 call is
  `func_020d84f8` (`0x020D84F8`, `0x2c`; `bl` to
  `_Z25CleanInvalidateCacheRangePKvj` `0x020C82F0` and to the already
  banked `VectorizedMemset` `0x020CA594`, both call-free and pool-free).
  `check_exact_size_boundary.sh`/`check_reset_path.sh` now document
  `--itcm-config/--itcm-bin/--expected-itcm-functions` and
  `DQIX_ITCM_BIN`. Gate (2026-12-03): 215 ARM9 + 38 ITCM functions,
  derived stop `0x020DFC2C`, `entries=565`, `table=6131`, compare
  **635728/635728** (+131), tail audit 51/51.
- **Last module-init constructors (done):** `StringList::StringList`
  (`_ZN10StringListC1Ev`, `0x020DFC2C`, `0x14`) tail-calls
  `StringList::Reset` (`0x020DFC40`, `0x2C`: `memset`, task id `-1`,
  `StringList::StopLoad`) and `StopLoad` (`0x020DFE88`, `0x38`) calls
  `BackgroundLoader::GetInstance` (`0x0202F798`, `0x10`) but skips
  `RemoveTask` (task id `-1`). `func_020d84f8`'s CP15 clean/invalidate
  is documented as a no-op on both sides in `CTR050_RESET_CLOSURE.md`.
  Gate (2026-12-03): 219 ARM9 + 38 ITCM functions, derived stop
  **`main` `0x02000C9C`**, `entries=567`, `table=6165`, compare
  **635917/635917** (+189), tail audit 51/51. The reset path is complete
  to `main`.
- **Game entry closure derived by trace (done):** a reference trace past
  635,960 instructions ran 100,000,000 steps and 5,111 distinct PCs
  without ever leaving the image: it settles in the interrupt/IPC zero-init
  poll at `0x020CADE0` inside `ZeroInitializeIPCCommandHandling`
  (`0x020CAD24`, `0x100`). Mapping the executed PCs to their containing
  extents cut the **14 SDK seeds that never execute** and added the **8
  functions the path does execute** (`SetInterruptHandler`,
  `EnableSpecificInterrupts`, `AcknowledgeSpecificInterrupts`,
  `func_020c8548`, `func_020c862c`, `func_020c86d4`, `func_020c86e8`,
  `ZeroInitializeIPCCommandHandling`) — 236 ARM9 functions. Seeding the
  poll body itself hangs the miss run (no dispatch miss ever returns;
  measured and killed), so it stays the stop. Gate (2026-12-03): derived
  stop `0x020CAD24`, entries=578, table=7203, compare
  **636147/636147** (+187), finder `undefined=2`. The next boundary is
  the interrupt/VBlank status the poll waits on: a device/frame fixture,
  not seedable code. Overlay code (`0x0218B5A0`…`0x022A2180`, first
  transfer `0x021D8E1C`) remains behind it.
- **I/O model + two sub-boundaries (done, documented):** the harness now
  implements the documented bus model (VCOUNT + IME only; every other I/O
  address recorded as unmapped, per `docs/re/ARM9_ENTRY.md` §4) and no
  longer fabricates IPCSYNC/IE/IF/DISPSTAT or delivers IRQs. The IPC init
  is compared as two exact sub-boundaries: A `0x020CAD24 → 0x020CADA4`
  (loop top, in-bank stop) and B through the poll to the first undocumented
  device — `unmapped io: addr=0x04000100 pc=0x020C8D74`, compare
  **561027/561027**, registers/cpsr/memory/dispatch/completion/insns all
  PASS. The poll is a timing wait on the IPC peer (queued), not seedable.
  Gate script derives the device-boundary stop; its entry-count check still
  needs deriving for that case (`docs/re/CTR050_IO_FIXTURE.md`).
  entries 578).
  The one-bank `[[code_copy]]` route was rejected: the finder's cross-section
  validation refuses entry points outside `[program]` (`config.cpp:389`), and
  discovery (`authoritative_entry_points = false`) banks the entire 4,738-body
  static graph instead of the executed closure.
- **Survey of the closure (read-only):** `docs/re/CTR050_CTOR_TABLE.md`
  records all 42 initializer addresses/sizes, their post-return pools, and
  their first calls. The 41 unbanked entries do not call each other: they are
  41 separate closures sharing `_fadd` (42 sites), `__register_global_object`
  (12) and `__cxa_vec_ctor` (`0x0200EE94`, 3), with 26 distinct targets in
  total (24 outside the bank) and 8 tail-call veneers. The cost is breadth,
  not depth; calls were only scanned in each first 12 instructions, so the
  counts are lower bounds.
  Record: `docs/re/CTR050_RESET_CLOSURE.md`.
- **Second initializer seeded, and both diagnostics closed (2026-12-03):**
  `__sinit_020e59c8` (`0x020E59C8`, `size=0xac`) is pinned in both
  references (`symbols.txt` line 6169 decomp, line 6209 matching; matching
  `delinks.txt` `.init start:0x020e59c8 end:0x020e5a74`), so no extent was
  invented. Its in-extent literal pool `0x020E5A60`–`0x020E5A73` is a
  recorded `unsupported` post-return pool (5 distinct PC-relative loads).
  Gate: 60 functions, derived stop `0x0201C014` (its own `bl`),
  `entries=32`, `compare: ... insns=PASS (567131/567131)`.
  **`undefined=1` finds its cause:** a scratch build of the pinned finder
  (tracked patch + one diagnostic print in `/tmp`, then deleted; the
  reference checkout stayed clean) printed
  `_Z10SeedRandomP6Randomy pc=0x02074264 word=0x6C078965`: the pinned
  `0x38` size includes a 3-word pool at `0x02074264`–`0x0207426F` after
  `bx lr` at `0x02074260` (next function `_Z11GetBTRandomv` at
  `0x02074270`). Recorded as a post-return pool (3 loads), so the finder now
  reports `undefined=0` and the tail audit is 7/7. **Correction:** the
  `1 body shard` in the emit line is `emitted_shards`, the number of emitted
  body C files (one because the gate passes no `--shards`), not a defect.
  Next target: the third initializer `0x020E5A74`.
- **Third initializer seeded and the indirect sites classified
  (2026-12-03):** `__sinit_020e5a74` (`0x020E5A74`, `size=0x88`) is pinned
  in both references (`symbols.txt` lines 6170/6210; matching `delinks.txt`
  `.init start:0x020e5a74 end:0x020e5afc`); its pool
  `0x020E5AF4`–`0x020E5AFB` is a recorded post-return exclusion (2 loads).
  Gate: 61 functions, stop `0x0201C014`, `entries=32`,
  `567131/567131`, `undefined=0`.
  The finder's `known-unreachable=2` were literal pools decoded as PC
  writes: `GetMACAddress_020c99ac`'s post-branch pool
  `0x020C99C0`–`0x020C99C7` (`rsbseq pc, pc, #…` → `0xFDF45A34`) and
  `func_020c99c8`'s `0x020C9A48`–`0x020C9A4B` (→ `0xFDF3E5B0`);
  `InitPartyMemberData_02082828`'s pool `0x02082CCC`–`0x02082CDB` was one of
  the unknowns (`and pc, lr, #120`). All three are recorded exclusions now,
  so `known-unreachable=0`, `unknown=14` and the tail audit is 11/11.
  The 14 are genuine dynamic transfers: six in-function computed switches
  (`add{pl,ls} pc, pc, Rn, lsl #2` in `func_02001bdc`, `func_02003418`,
  `_s32_div_f`) whose targets are inline case labels inside the bank,
  seven `blx r9` callbacks in `func_02003418` (`r9 = r0`, the caller's
  function pointer) and one `blx r0` in `func_0200edc8` walking the
  surveyed constructor table `0x020EEB18`.
  Next: the fourth initializer `0x020E5AFC`.
- **Fourth initializer seeded; the compare total is execution-bounded
  (2026-12-03):** `__sinit_020e5afc` (`0x020E5AFC`, `size=0x2c`) is pinned
  in both references (`symbols.txt` lines 6171/6211; matching `delinks.txt`
  `.init start:0x020e5afc end:0x020e5b28`); its pool
  `0x020E5B1C`–`0x020E5B27` is a recorded post-return exclusion (3 loads).
  Gate: 62 functions, stop `0x0201C014`, `entries=32`,
  `567131/567131`, `undefined=0`, tail audit 12/12.
  **Why 60 → 61 grew the total by 217 and 61 → 62 by 0:** `harness.cpp`
  runs the reference until `PC == g_stop` and compares `gen.insn_count`
  with `ref.steps`, so the total is executed instructions, not static
  coverage. The stop `0x0201C014` is the `bl` target inside
  `__sinit_020e59c8`, which therefore never returns to the constructor
  loop; `__sinit_020e5a74` and `__sinit_020e5afc` are never entered.
  **Emitted, not pruned:** pruning only runs behind
  `--prune-preceding-owned` (plus `--validate-live-bytes`), which the gate
  does not pass. The kept generated bank has both bodies and the dispatch
  index grew 3,214 → 3,222 rows, exactly the fourth initializer's
  `0x20 / 4 = 8` emitted instructions. So the new seeds are emitted and
  indexed but uncompared until the stop passes the call that ends the
  current window.
  Next: the fifth initializer `0x020E5B28`.
- **Stop call seeded; window advanced four instructions (2026-12-03):**
  `func_0201c014` is pinned at `0xd4` in both references (matching
  `delinks.txt` `.text 0x0201c014–0x0201c0e8`); its pool
  `0x0201C0D8`–`0x0201C0E7` is a recorded post-return exclusion (4
  loads). Gate: 63 functions, stop `0x0203247C`
  (`SafeAllocator::ResetAllocatorPointer`), `entries=32`,
  `567135/567135` (+4), `undefined=0`, tail audit 13/13. The seed extends
  the window by `push; mov; add; bl` and not to the initializers: the
  constructor has 12 distinct out-of-bank calls and never returns to
  `__sinit_020e59c8`, so entries 2 and 3 stay emitted-but-uncompared.
  **Startup distance:** the 42 initializers total 4,108 bytes (`0x100C`);
  4 are banked (520 bytes) and 38 remain (3,588 bytes, `0xE04`), of which
  only entries 0 and 1 execute in-window. Startup code (crt0, reset path,
  `__do_global_ctors`) is banked and executed; the rest is tree closure
  over the shared constructors (`_fadd` 42 sites,
  `__register_global_object` 12, `__cxa_vec_ctor` 3; 26 distinct targets,
  a lower bound).
- **All 38 remaining initializers banked (2026-12-03):** four read-only
  subagents surveyed rows 4-13, 14-23, 24-33 and 34-41 against both
  reference symbol tables and the matching delinks, then the entries were
  applied in one batch. Gate: **101 functions**, 51 unsupported extents,
  `undefined=0`, exact-size boundary PASS, tail audit **51/51**, stop
  unchanged at `0x0203247C`, compare unchanged at `567135/567135` because
  entries 2+ still aren't reached. Rules and corrections: dotted pinned
  symbols are sanitized by `.` -> `_` (`__sinit_LightingManager_cpp`,
  `__sinit_AtmosphericEffect_cpp`, `__sinit_LightingInfo_cpp`,
  `__sinit_GPC_cpp`); the independent audit caught rows 9 and 11 (0x14
  veneers) as 2 distinct pool loads, not 1; rows 8 and 11 are pinned only
  by the matching delinks (no matching symbol, extents confirmed); rows 34,
  37, 38, 39 and 41 have no matching delinks but both symbols agree on
  the size; row 40 calls below the load base (`0x01FF96FC`,
  `0x01FF9718`), so those stay as stops. All 42 initializers are now
  banked. Still open: comparing them needs the constructor call-tree
  closure past `SafeAllocator::ResetAllocatorPointer`.
- **Constructor call-tree closure banked (2026-12-03):** a reference-only
  startup trace (635,917 instructions to `main`, 4,850 distinct PCs) mapped
  executed PCs to their containing symbol extents and added 112 functions
  (213 total). Gate: **213 functions**, 51 unsupported extents, tail audit
  51/51, derived stop `0x01FF96D4`, `entries=168`, `table=6111`,
  **compare 623620/623620** (from 567,135; entries 0–39 compared fully,
  entry 40 up to its first ITCM constructor call, entry 41 unreached),
  `undefined=0`, indirect `resolved=18 known-unreachable=0 unknown=17
  stored_ptr_seeds=10`, ARMv6K hard-float exact-size boundary PASS.
  Corrections: `BL`/`BLX` are calls, not escapes — 32 mistakenly scanned
  escape rows were removed, leaving `_fadd`'s `bmi 0x0200CAB0` as the only
  real escape. Next: the ITCM module (`config/usa/arm9/itcm`,
  `0x01FF87A4`…`0x01FF9718`) is a separate game image; comparing past
  `0x01FF96D4` needs it banked with a fixture that copies it to its
  execution address.

### CTR-021 — NitroFS/FNT parser validated on the owner dump
- Status: **verified-host** (2026-12-02). Depends: OA-001
  (resolved).
- Implementation: `tools/dqixfs.py` parses the FNT directory tree, FAT extents
  and ARM9 overlay table per GBATEK, rejecting overlapping/out-of-range file
  ids, unknown directory ids, invalid name bytes, cycles and truncated tables.
  `--summary` is safe to share (no names beyond directory level, no contents);
  `--list`/`--json` stay local.
- Evidence: owner runs on the real USA dump parsed the full tree and overlays
  (fingerprint `670ab88c…f614`) and showed zero overlapping extents, so the
  parser is no longer guessing and the extents are trusted.

### CTR-033 — GPC2 archive reader and block decompression
- Owner: RE. Status: **verified-host**. Depends: CTR-032.
- Goal: read the `data/scenario` `.gp2` containers (791 of 983 files) and the
  compression they use, without moving contents.
- Implementation: `tools/l5compress.py` (raw/LZ10/Huffman/RLE from the GBA BIOS
  formats) and `tools/dqixgpc.py` (header, table, names, entry extents, methods;
  `--rom … --only …` aggregates across a ROM subtree). Host tests cover raw and
  block-wrapped archives, LZ10 back-references, RLE runs, rejection and CLI.
- Evidence (owner runs): 791/791 archives, 43,510 entries, 0.46
  stored/expanded; 34,683 LZ10 / 7,044 RLE / 1,783 `huffman8`. `--verify`
  decoded all 43,510 with 0 failures, validating every method on real data.
  The two 0x1C-byte archives are confirmed empty (zero count, empty blocks) and
  are counted as empty, not failed.
- Extraction: `--extract DIR` writes decoded entries under
  `DIR/<archive stem>/<entry name>` with a SHA-256 manifest, locally only.
- Review: dropped the redundant `empty` field (an archive with no entries is
  already empty), the unused longest-name stat and a needless local.

### CTR-037 — Script bytecode reader
- Owner: RE. Status: **verified-host** on the whole real scenario tree.
  Depends: CTR-036.
- Implementation: `tools/dqixscript.py` walks the instruction stream, requires
  the walk to end at or before `dataOffset` (0-12 bytes of `0xFF` padding to a
  16-byte boundary), validates string offsets and NUL terminators, and reports
  instruction/opcode/parameter/string-reference totals. `--dir`/`--rom`
  aggregate, skipping `.nat` files and the extraction `manifest.json`; no
  string is decoded or printed.
- Evidence (2026-12-02, full local aggregate over the extracted tree):
  43,395/43,395 scripts parse with 0 failures; 206,545 instructions (1-206
  per script, median 2); 8 distinct opcodes; 621,955 int / 231,790 string / 0
  float parameters; 231,790 string references and 9,040 null references;
  72,593,796 data bytes.
- Format details only real data revealed: `dataOffset` is 16-byte aligned and
  the 0-12 bytes before it are `0xFF` (the earlier "ends exactly at
  `dataOffset`" rule rejected 35,036 scripts); `0xFFFFFFFF` is the "no string"
  sentinel (75 `Header_*` scripts).
- Remaining: opcode semantics (CTR-038).

### CTR-036 — NAT string-list reader
- Owner: RE. Status: **verified-host**. Depends: CTR-032.
- Implementation: `tools/dqixnat.py` reads the control bitfield, the 8-byte
  table and the NUL-terminated string section, validates the declared size,
  every offset and terminator, and reports counts, lengths, empty strings,
  index range and trailing bytes. `--dir` scans extracted `.nat` files; string
  contents are never printed. Host tests cover parsing, a bad offset and CLI.
- Evidence (owner run): 115 files, 3,495 entries, 352,310 string bytes
  (lengths 0–808, 150 empty, indices 0–10000). Supplementary text only.

### CTR-034 — NARC archive reader
- Owner: RE. Status: **verified-host**. Depends: CTR-032.
- Implementation: `tools/dqixnarc.py` parses the header and BTAF/BTNF/GMIF
  chunks, walks the FNT tree (numeric fallback), validates extents/ids/cycles/
  names, and offers summary, `--list` and `--json`. Host tests cover a synthetic
  archive with a sub-directory, rejection and the CLI.
- Remaining: the aggregate over the 76 NARCs needs the ROM path, which is not
  set on this machine.

### CTR-035 — SB2 (`.stb`) reader
- Owner: RE. Status: **verified-host — container parser only** (2026-12-02);
  bytecode is still blocked. The documented Level-5 `.stb` is a different
  engine's bytecode and `Script::FileHeader` has no such magic, so the 33 files
  cannot be executed or decoded as Script streams yet.
- Evidence (2026-12-02): `docs/re/SB2_PROBE.md` records 33 files, 1,097,248
  bytes, a fixed 0x40 header, `data_offset = 0x40 + 8 * table_count`, 140/140
  absolute table offsets in range, and the one `title_gyalel.stb` entry-offset
  exception. `tools/dqixsb2.py` validates the header, table bounds/alignment,
  duplicate ids and the separate entry offset without exposing payload bytes;
  22 synthetic tests in `tools/tests/test_sb2.py` pass, and a structural scan
  reports 33/33 files, 140 entries, 0 failures.
- Record-boundary test (2026-12-02): `tools/dqixsb2_records.py` enumerates all
  173 records (140 table targets + 33 entry points) and asks whether one
  uniform inline subheader plus a length or count field predicts every span.
  Best coverage is 2/173, so the record-boundary model is **rejected** and
  CTR-035 stays container-only. The run also pinned the prefix rule
  mechanically: word 0 is a **data-region-relative** pointer
  (`start - data_offset + 56`); treating it as a constant 56 matches only the
  32 records at the data base, while the relative rule verifies 173/173. 8
  synthetic tests in `tools/tests/test_sb2_records.py`.
- Record-enumeration model (2026-12-02): a record's boundary is found by its
  own 14-word prefix, not by a length field. For every declared start `s` the
  next record begins at the smallest 4-byte-aligned `o > s` in the same data
  region with `u32(o) == (o - data_offset) + 56`, `u32(o+4) == 0` and
  `u32(o+12..o+52) == 0` (word 2 left free), or at EOF when none exists.
  Coverage: 173/173 declared starts match, 0 matches outside the declared set
  in 1,094,016 data bytes, 140/140 successor predictions land on the declared
  next start, and 33/33 last records have no successor. Both components are
  load-bearing — dropping the zero words yields 1,152 false matches. Verdict:
  **accepted as a record-boundary/enumeration model**, superseding the rejected
  header-length reading (2/173). It also corrects the earlier "793,152 bytes
  precede the first target" claim: that was the byte count outside table-target
  intervals, not a prelude; the chain starts at the data base in 32/33 files
  and only `title_gyalel.stb` has a 69,468-byte prelude. `--model rescan`
  selects it; 6 new synthetic tests keep the rejected model's behavior
  unchanged.
- Remaining: the body encoding is still unknown. CTR-035 does not claim a
  bytecode reader or execution until an intra-record model (for example whether
  the increasing 4-byte values are data-relative offsets that stay inside their
  own record) is established and has a synthetic regression test.

### CTR-032 — Scenario container structure probe
- Owner: RE. Status: **verified-host**. Depends: CTR-021.
- Goal: learn the `data/scenario` container shape without moving content.
- Implementation: `tools/dqixprobe.py` (directory or ROM subtree) reports
  count, size distribution, alignment, 4-byte magic/trailer counts and u32
  field classes; it prints no contents beyond a 4-byte magic. Host tests cover
  aggregation, field classification, ROM filtering and empty input.
- Remaining: the scenario-slice report (field classes) decides the next parser
  step; it can now be run locally over the extracted tree.

### CTR-025 — Pin CI inputs
- Status: **accepted** for actions; execution deferred with OA-003 (2026-12-04);
  devkitARM image digest still open.
- Done: checkout/devkitpro actions pinned by commit
  (`11d5960a…`, `a26af69b…`, `ea165f8d…`); token permissions `contents: read`;
  xpack archive verified by sha256 in the workflow.
- Remaining: pin the identified image digest in CI and confirm a real Actions
  run. GitHub now binds the workflow, but jobs are stopped before their first
  step by the account billing lock; local checks remain the gate until then.
- Evidence: `.github/workflows/ci.yml`; run `46888529622` created both real
  jobs but zero steps, with the billing-lock annotation (OA-003).

## Record maintenance

### CTR-026 — Resolve libctru license provenance
- Owner: coordinator. Status: **accepted** for the pinned source (2026-12-02).
- Finding: libctru commit `0347d0da689131a650edee476022ebc64c6cebba` is Zlib
  licensed; the notice is in `README.md`, not a standalone LICENSE file. The
  full text, evidence URLs and distribution obligation are in
  `docs/re/LIBCTRU_LICENSE.md`; `REUSE_MATRIX.md` records the dependency.
- Remaining: the image-provided libctru has no local README/LICENSE or Git
  revision, so its exact version is still a traceability gap; no different
  terms were found. Ship the upstream notice in third-party credits.

### CTR-027 — Record primary ARM architecture references
- Owner: RE. Status: **accepted** (2026-12-02).
- Finding: `docs/re/ARM_REFERENCES.md` maps the ARM11 MPCore TRM (DDI 0360F
  r2p0), VFP11 TRM (DDI 0274H r1p5), AAPCS32 2026Q3 and ARM DDI 0406C Appendix
  L to the project claims. `HARDWARE_CONSTRAINTS.md` now cites primary sources
  for the architecture/ABI rows and marks 3DS integration values (clock,
  memory sizes, core policy, tick frequency) as unverified platform inputs.
- Remaining: no standalone public ARMv6K architecture manual was found; the
  MPCore TRM plus Appendix L are the pair used. The no-NEON claim is supported
  by the feature list and the project instruction gate, not one explicit
  sentence.

### CTR-028 — Overlay table parser validated on the owner dump
- Owner: RE/recompiler. Status: **verified-host** (2026-12-02).
  Depends: OA-001 (resolved).
- Implementation: `tools/dqixoverlay.py` parses the 32-byte entries referenced
  by header offset `0x50`, validates header/FAT/bounds, duplicate ids, RAM/BSS
  overflow, reserved flags, stored-vs-FAT size, and SInit containment/overlap;
  `--json` emits structural metadata only. `tools/tests/test_overlay.py` has
  16 synthetic tests.
- Evidence: owner USA dump has 35 entries, ids 0-34, all compressed, table
  SHA-256 `01cfc6e0…8007`, structural fingerprint `d440ec01…1309`. Four
  0x20-byte entries (ids 7, 18, 22, 32) explain the `35 - 4 = 31` large-overlay
  subset; 31 is not a second table count. Record: `docs/re/OVERLAY_TABLE.md`;
  `docs/re/FUNCTION_MAP.md` now links the resolved count.
- Acceptance met: parser tests plus real-dump counts/hashes; no game data
  committed.

### CTR-029 — CIA package and QR install path
- Owner: coordinator. Status: **accepted**. Installed via FBI QR and booted on
  a New 3DS XL (`launch: "cia"` in the report, build `e3626a3`).
- Context: the owner asked whether a QR code can install the app. A 3DS QR
  code is only a URL that FBI fetches for a `.cia` file. It cannot install a
  `.3dsx`, cannot add homebrew to an unmodded console, and cannot host files.
- Prerequisites: (1) owner's console already runs FBI/CFW; (2) a CIA built with
  makerom/bannertool (neither ships in the devkitARM image; fetch, pin and
  record their digests); (3) a public HTTPS URL, i.e. a repository and release
  the owner explicitly authorises.
- Non-goals: publishing anything without explicit owner authorisation; putting
  game data in any package.
- Evidence: `dist/dqix3ds.cia` (148,416 B, build `e3626a3`, sha256
  `d0a26e8d…3139`) built by makerom 0.19.0 from the linked ELF with
  `packaging/dqix3ds.rsf`; SMDH icon
  from `packaging/make_icon.py`; QR (version 5, ECC M) at
  `dist/qr-install.png`; hosted preview at
  `https://dqix-3ds-test-install-80nx6c-preview.freebuff.site/dqix3ds.cia`
  (verified byte-identical to `dist/`). Title ID `0x000400000F093300`.
- Install observed via FBI QR on a New 3DS XL (report `launch: "cia"`, build
  `e3626a3`); uninstall path documented in INSTALL.md. Status accepted for the
  test package.
- Banner: deferred to release polish (ADR-009). No maintained banner tool was
  reachable (`Steveice10/bannertool` is gone; no root to build one). Must be
  solved before a release package, not before M2.

### CTR-030 — Explain and, if possible, remove the v7 ELF attribute
- Owner: toolchain. Status: **verified-host** for the current-source fix
  (2026-12-02); the exact shipped `dist` ELF remains absent and unaudited.
- Finding: our objects, `crt0.o` and every libctru member are tagged `v6K`, but
  a minimal hello-world link and the M1 ELF both merge to
  `Tag_CPU_arch: v7` / `Thumb-2`. devkitARM 16.1's libgcc multilib contains
  v7-tagged members such as `_sync_dmb.o`.
- Reproduction (2026-12-02): the shipped `dist/dqix3ds.elf` and link map are
  absent from this checkout (dist has `.3dsx`/`.cia` only), so an isolated
  same-source/devkitARM-16.1 link was audited instead. It merges to v7/Thumb-2;
  the only v7 input is
  `armv6k/fpu/libgcc.a(_sync_dmb.o)`, pulled for
  `__sync_synchronize_dmb`, and its `dmb` section is discarded. The reproduced
  ELF has four `clrex` (ARMv6K) and zero unsafe instruction findings.
- Tool: `tools/elfattr_audit.py` parses `readelf -A/-h/-S` and scans
  `objdump -d`; it warns on the known v7/Thumb-2 merge and uses a default-deny
  ARMv6K/VFPv2 allowlist, so unknown mnemonics, undecoded `.inst`, `.w`,
  `addw`/`subw`/`pldw`, NEON data-type forms, and   `q0`-`q15`/`d16`-`d31`
  operands fail; non-ELF/non-ARM input and nonzero tool exits also fail closed.
  `tools/tests/test_elfattr_audit.py` has 20 tests, including a synthetic
  compiled ARM object and its real `objdump` output. CI runs
  `scripts/check_elf_audit.sh`: the host job requires the fixture to be rejected
  with exactly two operand findings, and the target job requires the linked
  `dqix3ds.elf` to pass. The current-source local link recorded above also
  passes the same checker.
  Record: `docs/re/ARM_ATTRIBUTES.md`.
- Fix (2026-12-02): `3dsx.specs` includes `sync-dmb.specs`, whose
  `--defsym=__sync_synchronize=__sync_synchronize_dmb` pulls the v7-tagged
  libgcc member even when no code calls it. `src/ctr/sync_armv6k.c` now defines
  `__sync_synchronize_dmb` with the ARMv6K CP15 DMB instruction
  (`mcr p15, 0, r0, c7, c10, 5`), and the Makefile keeps it alive with
  `-Wl,--undefined=__sync_synchronize_dmb`. A clean `make` build in the
  devkitPro MSYS shell produced a 1,212,616-byte ELF (sha256 `668e9e…3f2e`)
  that merges to `Tag_CPU_arch: v6K` / `Thumb-1`, has no `_sync_dmb.o` map
  member, and passes `scripts/check_elf_audit.sh` with 0 instruction findings.
  The local function disassembles to `mov r3,#0; mcr 15,0,r3,cr7,cr10,{5};
  bx lr`. An isolated same-flags link (1,210,412 B, sha256 `c708b454…b5bf`)
  produced the same attributes as a cross-check.
- Historical pre-fix build: 1,212,008 B, sha256 `10be748f…557c`, v7/Thumb-2
  merge from `_sync_dmb.o` whose `.text` section was discarded. The exact
  shipped `dist/dqix3ds.elf` remains absent, so that artifact is still not
  audited; the current-source fix does not retroactively prove it.
- Remaining: preserve/link the exact shipped artifact before claiming its tag;
  pinned libctru/libgcc source rebuild remains blocked by absent local checkouts
  and package-host 403s. The instruction scan remains the execution gate.

## Blocked

### CTR-013 — Hardware boot verification
- Status: **verified-hardware (New 3DS XL)**. Old 3DS/2DS gates are deferred
  by the owner until after the first public release; this must be revisited
  then (ADR-009).
- Evidence: `b78f805` booted via CIA/QR (probe, display, audio, SD write all
  worked; 124 MB application region; 0 underruns), then `de3b9c3` fixed the
  30 Hz frame overrun, and **`e3626a3` passed the 60 Hz gate**: 600/600 frames,
  missed 0, on-time 100.00%, mean 16.707 ms, 804 MHz measured, 0 dropped
  steps. Owner confirmed auto-exit to the Home Menu and an upright pattern.
- Budget now comes from the measured VBlank interval, because the panel runs
  at 59.83 Hz rather than 60.00; that was the last remaining "failure".
- Acceptance: boot log + report retrieved from both a New and an Old model;
  report matches the on-screen summary; no crash on exit; on-time >= 99%
  against the model's budget.

### CTR-020 — Emulator oracle harness
- Status: queued/blocked on a lawful ROM and a pinned emulator build.
- Acceptance: scripted input + deterministic state hash extraction documented;
  emulator results labelled as such, never as hardware performance.

### CTR-057 — Overlay table across the three regions
- Owner: RE. Status: **verified-host** (2026-12-03). Depends: CTR-015,
  CTR-051.
- Goal: settle whether the 35-entry overlay table is region-stable before
  trusting one region's offsets.
- Evidence: `tools/dqixoverlay.py` on the local USA/EUR/JPN dumps: 35 entries
  each, same order and file ids; USA/EUR also share RAM size and BSS. EUR
  differs in 28 stored sizes by 20 B (compression padding); JPN shifts every
  RAM address by `+0x1780`, 26 RAM sizes and 4 BSS sizes. Each table is
  1,120 B at `0x09FE00` with a distinct SHA-256. Structural agreement,
  not byte identity. Record: `docs/re/ROM_INVENTORY.md`.
- Consequence: overlay identity can be keyed by entry id, and per-region
  addresses stay data, never constants.

### CTR-058 — DLC quests and guests from the local cartridge
- Owner: gameplay/runtime. Status: queued. Depends: CTR-052 (quest flags),
  CTR-038.
- Goal: activate the 64 DLC quests and 23 special guests in-game without
  Nintendo Wi-Fi Connection.
- Design: the data ships on the cartridge and WFC only enabled it in the
  save, so set the save's quest flags with the verified writer. Never
  download third-party data, never contact Nintendo, and keep a backup and
  restore path. Recorded in DECISIONS ADR-012.
- Acceptance: a real save gains the quests/guests; the unedited save is
  unchanged; the byte diff is only the intended flag bytes; verified on the
  owner's saves.

### CTR-059 — Multiplayer: local wireless and optional online play
- Owner: runtime/network. Status: queued. Depends: CTR-038, M2.
- Goal: preserve the game's local wireless multiplayer (up to four players)
  and offer online play as an optional modern feature.
- Design: local wireless is the faithful path, using the game's own protocol
  between instances. Online is a direct/relay option, off by default, and
  never a claim of Nintendo WFC restoration (ADR-012).
- Acceptance: two instances see each other over LAN; a four-player session
  stays stable; online is labelled modern and never used as evidence of
  faithful WFC behaviour.

### CTR-060 — Item table and item ids from the local dump
- Owner: RE. Status: queued. Depends: CTR-021, CTR-052.
- Goal: name a save's item entry as an item, replacing OA-015's owner file.
- Evidence (2026-12-03): the local dump's `data/prm/` holds the item data:
  `itemdt*.gp2` (base plus ten lettered variants), `itemname.gp2`,
  `iteminfo_<de|en|es|fr|it>.gp2`, `item_tmn.gp2`, `itembtlprm.nat`,
  `item_fn_div.nat`, `itemsort.gp2`, `itemexpl.gp2` — 60 files in total.
  No owner-supplied table is needed.
- Acceptance: decode the record table and match several documented items to
  the save's 2-byte entries; names come from `itemname.gp2` and are never
  committed. `tools/dqixsave.py --pair` keeps the observed entries honest.

### CTR-061 — Calibrated touch mapping over the panel inset
- Owner: runtime. Status: **verified-host**; hardware crosshair check
  pending. Depends: CTR-004, OA-009 (closed 2026-12-04).
- Goal: map the stylus onto DS coordinates using the panel's usable raw
  range instead of assuming the whole 320x240.
- Evidence (owner, 2026-12-04): 3DSident on the New 3DS XL reports raw
  touch from (005,005) to (314,234); the outer border of the panel never
  reports, so 309x229 of the nominal 320x240 is reachable.
- Implementation: `dq_touch_calibration` and `dq_input_touch_to_ds_{x,y}_cal`
  in `include/dqix3ds/input_map.h` / `src/core/input_map.c` scale only the
  usable range onto 0..255 x 0..191, saturating the dead border and a
  degenerate range at the edge. The mapper carries the inset
  (`dq_input_mapper_set_touch_calibration`) and `dq_input_mapper_init`
  installs the full panel, so a caller without calibration keeps the
  documented uniform mapping. `src/ctr/input.c` supplies the measured inset
  and `src/ctr/main.c` applies it before the loop.
- Host: `tests/test_assets.c` pins the corners (raw 5 -> 0, 314 -> 255,
  234 -> 191, 160 -> 128, outside -> edge), the degenerate range and the
  full-panel constructor. `make -f Makefile.host check`: 193,244 checks,
  0 failures.
- Target: `src/ctr/input.c` and `src/ctr/main.c` compile clean under
  devkitARM 16.1.0 with `-O2 -Wall -Wextra -Werror -std=gnu11` for
  `-march=armv6k -mfloat-abi=hard`, and `make` + `scripts/build_cia.sh`
  relinked and repackaged `dist/` on 2026-12-04: `dqix3ds.elf` 1,227,004 B
  (`231d7da2…f635ad6`, build id `a6e4457-dirty`), `.text`/`.data`/`.bss`
  147,468/7,600/862,400 B, `dist/dqix3ds.3dsx` 170,672 B
  (`87638d63…e00676d`) and `dist/dqix3ds.cia` 149,440 B
  (`e247930e…508670b`). `scripts/check_elf_audit.sh` still reports 0
  instruction findings and `verdict: PASS`.
- Not claimed: an on-device stylus check. The crosshair must reach all four
  DS corners and the centre on hardware (TEST_MATRIX tier 4) before this is
  `verified-hardware`; libctru already applies the stored NVRAM calibration
  to `touchPosition`, so these values describe the reachable area after
  that correction.
