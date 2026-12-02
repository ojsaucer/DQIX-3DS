# Tasks

Statuses: queued, in progress, blocked, implemented-unverified, verified-host,
verified-emulator, verified-hardware, accepted, rejected.

## Completed / verified this session

### CTR-001 — Project initialisation and records
- Owner: coordinator. Status: **accepted**. Depends: none.
- Goal: repository, build loop, mandatory records.
- Evidence: this tree; `git log`; `make -f Makefile.host check` (192,336
  assertions, 0 failures); Python tooling tests (6 passed).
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
- Evidence: 12 core objects compile `-march=armv6k -mfloat-abi=hard`; ELF tags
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
- Status: **implemented-unverified** (never executed remotely).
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

### CTR-038 — Script opcode inventory and semantics
- Owner: RE. Status: **in progress**. Depends: CTR-037.
- Implementation: `tools/dqixscript.py` records every instruction's type
  signature and owns the shared file/directory/ROM loader; `tools/dqixopcodes.py`
  aggregates per (family, tag) and names it from the recorded evidence.
  Unknown tags stay `unknown`.
- Evidence (2026-12-02, full extract): 43,395 scripts, 0 failures; 42,305 talk
  tables, 920 `dbg_quest` tables, 135 `message_bank` files, 35
  `message_entries` files. Named from the wiki's USA-code handlers:
  `0x0001`/`0x0002`/`0x0004`/`0x0005` talk lines; inferred from the Accolades
  tag table: `0x0064` version, `0x0065` date.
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
- Remaining: `0x64`/`0x65` remain inferred; whether `questmsg`'s
  `value10` slot has another caller.
- Record: `docs/re/SCRIPT_OPCODES.md`.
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
- Owner: QA/RE. Status: queued. Depends: CTR-020 (emulator oracle), owner ROM.
- Goal: determine whether DQIX simulates at ~59.83 Hz or a divided rate, from
  observed state boundaries rather than presentation FPS.
- Acceptance: recorded method, frames, tick counts and uncertainty; no
  hard-coded cadence before this exists.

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
- Owner: recompiler engineer. Status: queued. Depends: ndsrecomp checkout,
  owner ROM, CTR-006.
- Goal: compile one bounded ARM9 bank from ndsrecomp C output for ARMv6K and
  run it on host (as 32-bit C) with matching register/memory state against a
  reference.
- Non-goals: full game boot; PICA rendering.
- Acceptance: deterministic state hash match on the bounded region; object
  size and dispatch overhead measured; ARM32-specific hazards listed.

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
- Owner: RE. Status: **blocked — no evidence**. 33 scenario files use `SB2\0`,
  but no public spec exists for this container (the documented Level-5 `.stb` is
  a different engine's bytecode; `Script::FileHeader` has no such magic).
- Shipped instead: `dqixprobe.py --ext stb`, so a local probe run provides
  size, alignment and header-field classes. A parser is written from that, not
  before.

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
- Status: **accepted** for actions; devkitARM image digest still open.
- Done: checkout/devkitpro actions pinned by commit
  (`11d5960a…`, `a26af69b…`, `ea165f8d…`); token permissions `contents: read`;
  xpack archive verified by sha256 in the workflow.
- Remaining: pin the identified image digest in CI and confirm one real
  Actions run (the workflow has still never executed remotely).
- Evidence: `.github/workflows/ci.yml` (never executed remotely).

## Record maintenance

### CTR-026 — Resolve libctru license provenance
- Owner: coordinator. Status: queued.
- Issue: the pinned libctru checkout has no LICENSE file at repository root or
  `libctru/`; upstream documentation states zlib. A binary that links libctru
  must carry its license text.
- Acceptance: license text recorded in REUSE_MATRIX.md with the exact upstream
  path/commit, and included in any distribution.

### CTR-027 — Record primary ARM architecture references
- Owner: RE. Status: queued.
- Goal: replace the 3dbrew placeholder rows in HARDWARE_CONSTRAINTS.md with
  primary Arm ARM11 MPCore / ARMv6K / VFPv2 manual revisions, including the
  exact sections used for ABI and instruction-support claims.
- Non-goal: citing Cortex-A57/AArch64 manuals as ARM11 guidance.

### CTR-028 — Overlay table parser validated on the owner dump
- Owner: RE/recompiler. Status: queued. Depends: OA-001 (resolved).
- Goal: parse the 32-byte overlay entries referenced by header offset `0x50`,
  validate bounds/`sinit` ranges, and reconcile the 35-vs-31 count discrepancy
  in docs/re/FUNCTION_MAP.md.
- Why not written yet: the format is public, but the port would be acting on
  unvalidated assumptions about this specific release. It must be checked
  against the owner's dump rather than guessed.
- Acceptance: synthetic parser tests plus a verified inventory (counts and
  hashes only) from the owner's dump; no game data committed.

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
- Owner: toolchain. Status: queued.
- Finding: our objects, `crt0.o` and every libctru member are tagged `v6K`, but
  a minimal hello-world link and the M1 ELF both merge to
  `Tag_CPU_arch: v7` / `Thumb-2`. devkitARM 16.1's libgcc multilib contains
  v7-tagged members such as `_sync_dmb.o`.
- Evidence that the binary is nonetheless ARM11-safe: disassembly of the final
  ELF contains no `movw/movt/sdiv/udiv/dmb/dsb/isb/clrex/ubfx/sbfx/bfi/bfc/rbit`
  and no Thumb-2 `it` blocks.
- Goal: identify the exact linked member(s), test whether building libctru and
  libgcc from pinned sources yields a `v6K` merge, and document the finding.
  Keep the instruction scan as the gate regardless.

## Blocked

### CTR-013 — Hardware boot verification
- Status: **verified-hardware (New 3DS XL)**. Old 3DS/2DS deferred by the
  owner, who has no such hardware (ADR-009); this must be revisited before
  release certification.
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
