# Owner actions

Only actions that need the owner. Everything else proceeds autonomously.
Marked resolved only when evidence exists in the repository.

---

## OA-001 — Provide your own Dragon Quest IX dump (resolved; unblocks M2)

- **ID / status:** OA-001 / **resolved** (2026-12-02; updated 2026-12-03).
- **2026-12-03:** all three dumps now sit in this project's ignored `roms/`
  folder: USA `YDQE` SHA-1
  `c7c3014c237900c8281289b8bc76a781969b6278` (the pinned reference), EUR
  `YDQP` `ff761d349709f329c8ac4bd0023fdce21861e8a1`, JPN `YDQJ`
  `4b219246c06343ad56cedfb183ea3bd737776eda`; 268,435,456 B each. `roms/`
  and `savs/` were added to `.gitignore`, so they stay local and are never
  committed or uploaded. The inventory tools now run here directly.
- **Reason:** The game runtime cannot be built or validated without the ROM.
  No copyrighted data may be fetched from third parties or committed.
- **Exact minimum steps:**
  1. Dump your own cartridge to a `.nds` file (any of: USA `YDQE`, Europe
     `YDQP`, Japan `YDQJ`).
  2. Keep it outside the repository (e.g. `~/roms/dq9.nds`). Do **not** attach
     it to chat and do not commit it.
  3. Run the identifier and send back only its **text output** (no ROM):
     ```bash
     python3 tools/dqixrom.py ~/roms/dq9.nds
     ```
     If that is not possible, state the region and the SHA-1 only.
- **Estimated burden:** one dump plus one command.
- **Expected output:** game code, region, SHA-1, ARM9/ARM7 offsets, overlay
  presence.
- **Parallel work meanwhile:** platform layer (M1), format tooling, oracle
  protocol, CI hardening, documentation.

---

## OA-002 — Run the M1 test build on your console (resolved; unblocks CTR-013)

- **ID / status:** OA-002 / **resolved** (2026-12-02). The CIA was installed
  via FBI QR and passed the 60 Hz gate (build `e3626a3`, 100% on time). The
  owner has no Old 3DS/2DS hardware, so that tier is deferred (ADR-009) rather
  than pending.
- **Reason:** No console is attached to this environment. Framebuffer
  orientation, NDSP playback, the measured clock mode and the SD report can
  only be confirmed on real hardware.
- **Exact minimum steps:**
  1. Follow [INSTALL.md](INSTALL.md): copy `dist/dqix3ds.3dsx` to
     `sdmc:/3ds/dqix3ds.3dsx` and launch it from the Homebrew Launcher.
  2. Wait for it to exit (about 20 seconds; START aborts early).
  3. Send `sdmc:/3ds/dqix3ds/dqix3ds-report.json` and, if easy, one photo of
     the two screens.
- **Optional, only if you want to rebuild yourself:** install devkitPro
  (`devkitARM` + `3ds-dev`), then `./scripts/build_target.sh` and report the
  last 30 lines. The prebuilt file above needs no compiler.
- **Estimated burden:** one file copy, one launch, one file sent back.
- **Expected output:** model / region / memory / measured clock / speedup
  fields, frame pacing, display and audio status; confirmation of the rotation.
- **No ROM is needed for this step.**
- **What this unlocked:** CTR-013 (hardware boot) and the M1 60 Hz gate
  (build `e3626a3`, 100% on time). OA-001 is resolved as well, so M2 entry now
  rests on CTR-016 and measured memory budgets, not on owner actions.

---

## OA-003 — GitHub Actions will not start on this account (deferred 2026-12-04)

- **ID / status:** OA-003 / **deferred by owner** (2026-12-04): CI is not
  pursued for now. The local gate (`make -f Makefile.host check`, the ARM
  compile/instruction audit and hardware packets) is the verification path,
  so this page no longer blocks any task. Reopen it by clearing the billing
  issue below.
- **History of the attempt (2026-12-04):** one billing action, no git and no
  terminal was needed; the owner chose to rely on local testing instead.
- **Repository (2026-12-04):** the code now lives in a new private
  repository, <https://github.com/ojsaucer/DQIX-3DS>. `origin` points at it
  and the old URL is kept as `upstream`. Pushes work: this PC's credential
  helper is the Copilot `gh` binary signed in as `ojsaucer`, and `main` is at
  `fbef92d` — the history up to `a6e4457`, the sync commit `ca3f7b2` (which
  carries the calibrated touch mapping, the rebuilt `dist/` and the current
  records), the temporary probe `0f239fa` and its removal.
- **What still fails:** every push ends as `startup_failure` in 0 seconds —
  runs 47236014526, 47236269972 and 47236419494. Actions is enabled for the
  repository (`allowed_actions: all`), the `ci` workflow is `active`, and all
  three pinned action commits resolve, so the workflow file is not the cause.
  A throwaway one-job workflow containing nothing from this project
  (`smoke.yml`, commit `0f239fa`, removed in `fbef92d`) failed identically,
  which makes this account-level.
- **What I could not read:** the billing endpoint
  (`users/ojsaucer/settings/billing/actions`) needs the `user` token scope,
  which the local `gh` token does not have, so the lock is inferred from the
  behaviour above and from the 2026-12-02 record, not read directly.
- **Exact minimum step:** open <https://github.com/settings/billing> for the
  `ojsaucer` account and clear the payment issue (or add a payment method).
  No repository, workflow or code change can fix a startup failure of this
  kind. Reply when it is done and I push a commit to re-check.
- **If you would rather not touch billing:** say "make it public" and I
  switch the repository to public, where Actions minutes are free. That is a
  visibility change, so it needs your word; making the old repository public
  did not lift the lock on 2026-12-03, so it may not help.
- **Unused duplicate:** an empty private repository
  `ojsauceboss/DQIX-3DS` was created first, before the working account was
  identified. It holds no commits and can be deleted in its Settings.
- **Parallel work meanwhile:** local builds and
  `make -f Makefile.host check`; no push is treated as CI evidence.
- **Resolved only when** a real workflow run starts.
- **History (2026-12-02):** GitHub rejected every Actions job before its first
  step ("locked due to a billing issue") on the old repository;
  [run 46888529622](https://github.com/ojsaucer/DQ9-Modern-3DS/actions/runs/46888529622)
  completed as a failure in about three seconds with zero steps.

---

## OA-004 — One hardware test session per milestone (open; blocks every measured gate)

- **ID / status:** OA-004 / **open, M2 presentation session received**
  (2026-12-05). Recurring: one session per gate-bearing milestone (memory
  budget, NDSP, touch, save round-trip, LAN multiplayer, M3). The M2
  presentation numbers are in CTR-094: 600/600 frames on time, p50 16.75 ms,
  audio 0 underruns, New 3DS XL, CIA launch, 804 MHz; the build installed
  from the SD card and exited cleanly.
- **Page status (2026-12-03):** the install page is deployed and published
  at <https://dqix-3ds-test-install-80nx6c-preview.freebuff.site>, with the
  CIA and QR served byte-identically. A SafeBrowse filter on this network
  redirects `*.freebuff.site` to `www.safebrowse.io`, so the page could not
  be fetched from here; on your side use cellular data, allow the domain in
  the router filter, or install Route A/B from the SD card, which needs no
  network. None of that replaces a console session.
- **Reason:** the contract says measurements only count on hardware and that
  emulator timings never satisfy a gate. No console is attached to this
  workspace, so every frame-time, memory, audio-underrun, touch and save
  result is `implemented-unverified` until you run it.
- **Exact minimum steps:**
  1. Copy the prebuilt `dist/dqix3ds.3dsx` (or the newer build I give you) to
     `sdmc:/3ds/dqix3ds.3dsx` and launch it from the Homebrew Launcher.
  2. Let the test app run its scenes to completion (it writes one JSON and
     exits); START aborts early.
  3. Send `sdmc:/3ds/dqix3ds/dqix3ds-report.json` back. One photo of both
     screens is welcome but optional.
- **Estimated burden:** one file copy, one launch, one file sent back per
  milestone; no ROM needed.
- **Expected output:** device, launch type (3dsx/cia), memory mode, measured
  clock, frame times, audio underrun count, touch coordinates, save status.
- **Parallel work meanwhile:** everything host-side and the next recompilation
  bank; results are labelled `implemented-unverified`, never inferred.

---

## OA-005 — Official ARM toolchain (resolved 2026-12-04)

- **Found:** devkitARM 16.1.0 + libctru + `3dsxtool`/`smdhtool` are installed
  on this PC at `C:\devkitPro` (separate from the stale `/opt/devkitpro`
  paths in the environment). The Makefile now re-derives every path from
  `TOPDIR`, passes the toolchain to the sub-make explicitly, and points TMP at
  `build/tmp` (Windows hosts hand the sandbox a read-only `C:\WINDOWS`).
- **Working:** configure + compile of every source and object succeeds here.
- **Resolved here (2026-12-04):** the link no longer fails in this
  workspace. The `Cannot create temporary file in C:\WINDOWS: Permission
  denied` error came from the linker's temp directory being absent (the
  makefile keeps `TMPDIR` inside `build/ctr/`), so the tools fell back to
  the read-only Windows temp. With that directory present, a forced relink
  succeeds here: `make -j2` (after `touch src/ctr/main.c`) writes
  `dqix3ds.elf` (1,367,908 B) and `dqix3ds.3dsx` (186,444 B), and
  `scripts/check_elf_audit.sh dqix3ds.elf` reports `0 finding(s)`,
  `verdict: PASS`. Artifacts therefore no longer have to be built on your
  side; only the console run is still yours (OA-004). If the error ever
  returns, recreate `build/ctr/tmp` (or run
  `make DEVKITARM=C:/devkitPro/devkitARM DEVKITPRO=C:/devkitPro` on your
  PC).

## OA-005 legacy record — Official ARM toolchain reachable from this workspace

- **ID / status:** OA-005 / **blocked on owner** (2026-12-03).
- **Reason:** the workspace cannot reach devkitPro package hosts, so per
  amendment A2 verification is limited to pinned-compiler compile and
  instruction audits. I cannot produce a `.3dsx` or CIA here, so every
  artifact you test is built on your PC.
- **Exact minimum steps (either one, the first preferred):**
  1. Allow this workspace network access to `pkg.devkitpro.org` (or a mirror),
     then I install `devkitARM` + `3ds-dev` and record the toolchain hash in
     `TOOLCHAIN.lock`.
  2. Or on your PC run `pacman -S devkitARM 3ds-dev`, `./scripts/build_target.sh`
     and send the last 30 lines plus the SHA-256 of `dist/dqix3ds.3dsx`.
- **Estimated burden:** one network allowance or one local build.
- **Expected output:** a linked artifact produced and hashed under the official
  toolchain, not just a compile audit.
- **Parallel work meanwhile:** compile audits, host tests, records.

---

## OA-006 — Save files at progression points (received 2026-12-03; in progress)

- **Received:** 85 legitimate saves (65,536 B each, header `DRAGON QUEST IX`,
  `saveNNN` slot tag and checksum bytes) from the owner-provided
  `playinful/dq9-tools` tree, kept locally in the ignored `testdata/` folder.
  Coverage runs from the Observatory to post-game and DLC-tagged slots.
- **Next:** reverse the slot/checksum layout against the corpus and validate
  round-trip; DLC quest extraction is deferred (owner said it may wait) until
  the slot map is proven.

## OA-006 legacy record — Save files at progression points

- **ID / status:** OA-006 / **blocked on owner** (2026-12-03).
- **Reason:** the save format, checksum, event/quest flags and DLC unlock
  state can only be validated against legitimate saves. I cannot fabricate
  them, and I will not patch a save to make a test pass.
- **Exact minimum steps:**
  1. Copy your own `.sav` files (no ROM) to an ignored folder in the
     workspace, e.g. `testdata/saves/` (add to `.gitignore`; never commit).
  2. Best set: a fresh start, a mid-game save, a post-game save, and one with
     DLC/quest state.
  3. Send the file sizes and SHA-1s only, so I can match them; the files stay
     local.
- **Estimated burden:** one folder copy.
- **Expected output:** our reader parses every used field; our writer
  reproduces the image byte-for-byte except the intended progress data.
- **Parallel work meanwhile:** save-format spec work from the decompiler.

---

## OA-007 — ARM7 identification (resolved 2026-12-03; unblocks the HLE oracle)

- **Resolved:** all three dumps now run locally from ignored `roms/`. The
  ARM7 image is byte-identical in USA/EUR/JPN (`a662d5c6…`, 167,876 B,
  `0x28FC4`): the shared SDK runtime, not game code — see
  `docs/re/ARM7_IMAGE.md`. Nothing in ARM7 is recompiled; HLE contracts can
  target the documented SDK services.
- **Overlay table (2026-12-03):** all three regions have 35 entries in the
  same order with the same file ids; USA/EUR share RAM size and BSS. EUR
  differs in 28 stored sizes by 20 B (compression padding), and JPN relocates
  every RAM address by `+0x1780` and 26 RAM sizes. Region-stable in
  structure, not byte-identical. See CTR-057 and
  `docs/re/ROM_INVENTORY.md`.

## OA-013 — Confirm the reproducible CIA still installs (resolved 2026-12-04)

- **ID / status:** OA-013 / **resolved by owner** (2026-12-04).
- **Answer:** "installed cia: yes". A package built through
  `scripts/normalize_cia.py` installs and runs — the returned report says
  `launch: "cia"` — so zeroing makerom's volatile signature fields does not
  break installation; CTR-056 is accepted for the packaging pipeline on
  that evidence.
- **Caveat, recorded rather than asked again:** the returned packet carries
  a `smoke` object, so the package that ran was
  `dist/dqix3ds-smoke.cia` (`6b214e6d…c552989`), not the tracked M1
  `dist/dqix3ds.cia` (then `63a495d3…8894f3`, rebuilt 2026-12-04 as
  `e247930e…508670b`). Both come from the same source, build id and
  normalization gate, and CTR-047 already recorded the smoke install. If you
  ever want the M1 hash named in a report, install that one and send the
  usual report.
- **2026-12-03 (history):** the install page was deployed and published
  again, but a SafeBrowse filter on this network blocks `*.freebuff.site`, so
  the install above happened by another route (SD card or Remote Install).
- **Reason it needed you:** CTR-056 makes `dist/dqix3ds.cia` byte-identical
  by zeroing the signature metadata makerom fills randomly; only a console
  can show that such a package still installs.

---

## OA-014 — A controlled save pair for the semantic field map (closed 2026-12-03)

- **ID / status:** OA-014 / **answered by the owner** (2026-12-03); CTR-052's
  semantic decode is unblocked, host-side only.
- **What the owner supplied:** one 4,591-byte zip holding three saves taken
  from the same baseline (`016 - Arrival in Coffinwell`), one change each — a
  shop purchase, an item moved into the bag, and a level-up battle. Copied
  into the ignored `testdata/save-pairs/{gold,item,level}/` tree (`1.sav` the
  baseline, `2.sav` after the change). All six images pass `--verify`; they
  are local only and are never committed.
- **Result:** the character record documented by `references/wiki/Party.md` is
  confirmed in the save — thirteen `0x23C` records at the data block, the
  current vocation's level byte at `+0x02+v` and experience word at `+0x1C+4v`,
  the name at `+0x140` (the four fixed text runs), the pool at `+0xF4`; gold is
  a 3-byte value at `+0x2C30` that the shop pair lowers by 40; an item entry
  is 2 bytes at `+0x1D14` (character) and `+0x1D68` onward (bag), `0xFFFF`
  empty. Full offsets and what stays undecoded: `docs/re/SAVE_FORMAT.md`.
- **Not answered:** the item numbering behind an entry, the records'
  per-vocation sub-record and per-stat fields, and the quest-flag and
  story-progress layouts.
- **Parallel work meanwhile:** the container, checksums, the name records,
  the unlock bits and the whole-corpus writer gate stay host-verified;
  nothing here is hardware evidence.

---

## OA-015 — The item table, so an item entry can be named (open; blocks CTR-052's item ids)

- **ID / status:** OA-015 / **resolved 2026-12-03 — no owner file needed**.
- **Resolution:** all three dumps are local in ignored `roms/`, and the dump's
  `data/prm/` already holds the item data: `itemdt*.gp2` (base plus ten
  lettered variants), `itemname.gp2`, `iteminfo_<de|en|es|fr|it>.gp2`,
  `item_tmn.gp2`, `itembtlprm.nat`, `item_fn_div.nat`, `itemsort.gp2`,
  `itemexpl.gp2` (60 files). Decoding it and matching ids against the save
  entries is tracked as CTR-060; no owner-supplied table is requested.
- **Original reason (historical):** a save's item entry is named as an entry — 2 bytes, `0xFFFF`
  empty, in an 8-slot list A and a 152-slot bag — but not as an item. The
  three controlled pairs give only two item values 14 apart, and no additive
  offset lands a documented item number on an observed entry (each candidate
  fits one number and misses another); those documented numbers are the
  items' actions, not their ids. The item table the reference wiki reads
  would settle the base and the id space; it is game data, so it can only be
  read locally and never enters a tracked file.
- **Exact minimum steps:** place that item table file (one record per item,
  with a price, a rarity and two action numbers) in the ignored `testdata/`
  tree, e.g. `testdata/prm/item.bin`, or say which path of the local
  extraction already holds it and that reading that path is allowed.
- **Estimated burden:** one file copy, or one path approval.
- **Expected output:** the entry's base and id space confirmed against
  several documented items, or a statement that the entry is not an item id.
- **Parallel work meanwhile:** `--pair` and the pair regression keep the
  decoded offsets honest; the corpus gate stays green; nothing here is
  hardware evidence.

---

## OA-007 legacy record — Second retail dump for ARM7 identification

- **ID / status:** OA-007 / **blocked on owner** (2026-12-03).
- **Reason:** `HLE_CONTRACTS.md` makes the original ARM7 runtime the oracle
  for sound, touch, IPC, timers and Wi-Fi, but a single dump cannot tell
  whether DQIX's ARM7 image is the standard SDK image or carries game code.
  A second legally obtained dump settles it; I cannot fetch copyrighted data.
- **Exact minimum steps:**
  1. Run `python3 tools/dqixrom.py` on a second cartridge you own: ideally
     DQIX EUR `YDQP` or JPN `YDQJ`, or any other NDS title (any SDK game
     gives the ARM7 image hash).
  2. Send the text output only (region, SHA-1, ARM7/ARM9 offsets and sizes).
     A EUR/JPN DQIX dump also validates the overlay table across revisions.
- **Estimated burden:** one more dump plus one command.
- **Expected output:** ARM7 image hash comparison and overlay-table agreement,
  which either confirms the standard-SDK assumption or shows game code that
  must be reimplemented.
- **Parallel work meanwhile:** contract tests for the two or three safest
  commands only.

---

## OA-008 — Original-baseline frame times (resolved 2026-12-03; assumption accepted)

- **ID / status:** OA-008 / **resolved by owner decision** (2026-12-03). No
  capture will be provided: the owner has no way to record gameplay.
- **Decision:** the documented baseline stands as an **owner-accepted
  assumption**, not a measurement: the original is capped at 30 fps
  (33.33 ms), dropping into the 20s (about 50 ms) with four party members on
  screen. `PERFORMANCE.md` and CTR-014 record it as an assumption, and "no
  slower than the original" is evaluated against it. A real capture would
  upgrade the assumption but is not required.
- **What this does not allow:** quoting the assumption as a measured result,
  or labelling an emulator timing as hardware.

---

## OA-009 — Touch calibration from your console (resolved 2026-12-04)

- **ID / status:** OA-009 / **resolved by owner** (2026-12-04).
- **What you supplied:** the raw 3DSident touch range on the New 3DS XL,
  (005,005) to (314,234). That is the usable panel area — 309x229 of the
  nominal 320x240 — so the outer border never reports and the whole-screen
  assumption was slightly wrong at the edges.
- **What it closed:** CTR-061 now scales only that usable range onto the DS
  256x192 grid (raw 5 -> 0, 314 -> 255, 234 -> 191) and saturates the dead
  border. The corners, the centre, the degenerate range and the full-panel
  fallback are pinned by host tests; the local gate reports 193,244 checks,
  0 failures.
- **Still unproven:** that the crosshair reaches all four DS corners and the
  centre under a real stylus. That is one on-device check in OA-004's touch
  session, not a new action.
- **Note:** libctru's HID layer already applies the console's stored NVRAM
  calibration to `touchPosition`, so these values are the reachable area
  after that correction, not raw ADC counts.

---

## OA-010 — DLC and Wi-Fi preservation scope (resolved 2026-12-03)

- **ID / status:** OA-010 / **resolved by owner decision** (2026-12-03).
- **Decision:** keep both. (a) Activate the 64 DLC quests and 23 special
  guests locally from the owner's own cartridge data: the data ships on the
  cartridge and WFC only enabled it in the save, so this is a save-flag edit
  tested against real saves. (b) Preserve local wireless multiplayer and
  offer online play as an optional modern feature (direct/relay), never as
  Nintendo WFC. Recorded in DECISIONS ADR-012; tracked as CTR-058 and
  CTR-059. Two public DQIX recompilations report the same cartridge-DLC and
  LAN/online approach (`birabittoh/DQ9Recompiled`, `sackchief/dqix-enhanced`),
  and we verify it on our own dump before implementing.
- **Reason:** Nintendo WFC is discontinued, so DQVC and multiplayer
  preservation is a product decision, and any DLC content is your data. It
  must not change simulation semantics by accident, and only you can decide.
- **Exact minimum steps:**
  1. Pick one: (a) offline substitution from DLC data you obtained yourself,
     (b) preserve local/LAN multiplayer only, (c) document as unsupported.
  2. If (a), copy the DLC files from your own console's SD card into an
     ignored folder and send sizes and hashes only.
  3. Record the decision in `DECISIONS.md`; I will implement exactly that.
- **Estimated burden:** one decision, optionally one folder copy.
- **Expected output:** an ADR plus data hooks that pass the save/DLC tests.
- **Parallel work meanwhile:** the Wi-Fi row stays `queued`, not guessed.

---

---

## OA-012 — Hardware notification standing rule (acknowledged)

- **Rule:** whenever a milestone needs a 3DS hardware test for meaningful
  progress, I say so explicitly and include the QR for the install page.
- **Current QR target:** <https://dqix-3ds-test-install-80nx6c-preview.freebuff.site>
  (page and CIA both answer HTTP 200 on 2026-12-03). The QR images are
  `dist/qr-install.png` (CIA) and `dist/qr-smoke.png` (M2 smoke build). If the
  page is ever unreachable, the fallback is copying `dist/dqix3ds.3dsx` to
  `sdmc:/3ds/` — that needs no network at all.

---

## OA-016 — Supply the reset-path ARM9 image (needed to replay CTR-050 here)

- **2026-12-05 re-supply not needed:** the real decompressed USA ARM9 is
  still here at `build/tmp/extract-usa/arm9/arm9.bin` (994,912 B, SHA-1
  `c7bd3a50…`) and reproduced CTR-077 exactly (`tails=2482
  assumed_data=0`, known 20/20, both gates PASS). `build/tmp/arm9/arm9.bin`
  is the ROM's stored ARM9 region (638,196 B), a different file — the
  earlier note that the image was gone was wrong. Nothing is needed from
  you for M2-110.
- **ID / status:** OA-016 / **resolved** (2026-12-04) — the image is
  reproducible here with `dsd` and needs no BIOS. You have also supplied
  the ARM7 BIOS (`roms/bios7.bin`, 16,384 B, SHA-1 `24f67bde…`), which is
  exactly the file the decomp's CI pins.
- **Reason:** the CTR-050 reset-path gate pinned its input by SHA-1
  (`cfd424453f10…`, 1,000,984 B). That pin was not an extraction of any
  of these dumps: 1,000,984 B is 0x17B8 inside BSS (`data_020f4618` is a
  BSS symbol in the USA map), so the size had been inferred from a symbol
  address. The real extracted image is 994,912 B, SHA-1 `c7bd3a50…`.
- **Route A — the earlier image still exists:** not needed (Route B worked).
  If the ARM9 image the earlier gate run used were on the old session
  (`/tmp/ctr016/arm9.bin`) or in a backup, a copy in the ignored `build/`
  folder would let you run
  `DQIX_ARM9_BIN=build/arm9.bin tools/ctr016/check_reset_path.sh` (expect
  1,000,984 B, SHA-1 `cfd42445…`).
- **Route B — done, and it needed no BIOS:** `dsd` v0.10.2/v0.12.1
  (`AetiasHax/ds-decomp` releases, in ignored `build/tmp/dsd/`) run
  `dsd rom extract --rom <dump> --output-path <dir>` with no
  `--arm7-bios` argument, because these dumps report `encrypted: false,
  compressed: true` (`arm9/arm9.yaml`). The extracted USA `arm9.bin` is
  994,912 B with SHA-1 `c7bd3a50…`. The ARM7 BIOS the decomp pins is now
  available here (`roms/bios7.bin`), but extraction does not use it.
- Do not attach the dump, the image or the BIOS to chat, commit or upload
  them; only sizes and SHA-1s go into the records.
- **If neither route were available:** the reset path would stay banked as
  CTR-050 `verified-host`; both routes turned out to work.
- **Estimated burden:** route A is one file copy; route B is one BIOS dump
  plus one tool download.
- **Parallel work meanwhile:** done — the item table (CTR-060), the
  bookshelf decode (CTR-063), the differential harness (CTR-064), the
  memory probe (CTR-065) and the closure/audit/coverage tools
  (CTR-066–CTR-068) needed no ARM9 image. **Coverage growth (CTR-069) waited on
  this same image until the extraction:** the stored region decodes as ARM code only in
  its first `0x4000` bytes, so the closure could not be derived there; the
  decompressed image now gives it (586 / 12,896), and new seeds are audited
  against that code.
- **Resolved (2026-12-04) — Route B works with no BIOS and no action
  from you.** `dsd` v0.10.2 and v0.12.1 (GitHub releases, into ignored
  `build/tmp/dsd/`) extract all three dumps here:
  `dsd rom extract --rom <dump> --output-path <dir>`. No `--arm7-bios` is
  needed because these dumps report `encrypted: false, compressed: true`
  (`arm9/arm9.yaml`). Each region gives `arm9/arm9.bin` 994,912 B — USA
  `c7bd3a50…`, EUR `6ffb5099…`, JPN `ec468271…` — plus `itcm.bin`
  5,952 B (`d76b5a10…`, the recorded ITCM hash) and `dtcm.bin` 96 B.
  On the real image the tail audit matches the hand table 20/20 and the
  gate PASSes. (The closure figures quoted here when it was resolved are
  superseded by the 2026-12-04 return fix, the decomp symbol-end clamp
  and the pointer model; the current set — 586 / 12,896, `banked=236
  reachable=586 ratio=40.3% banked-not-reachable=0` — is in
  `docs/architecture/M2_COVERAGE.md`.) **The old pin
  `cfd42445…`/1,000,984 B was not any of them** — OA-017 re-pinned it
  (`c7bd3a50…`, 994,912 B).

---

## OA-017 — Confirm the re-pinned ARM9 identity

- **ID / status:** OA-017 / **resolved** (2026-12-04) — you said "re-pin to
  c7bd3a50", the gate was re-pinned, and it PASSes on the real image.
- **Reason:** the gate hard-checks its input by SHA-1 and size, and the old
  pin (`cfd42445…`, 1,000,984 B) was not an extraction of any of your three
  dumps (OA-016): the real USA image is 994,912 B, SHA-1 `c7bd3a50…`. Gate
  pins are never weakened silently, which is why changing the identity was
  your decision rather than a code edit.
- **Why it changed:** the real image matches the structural records —
  the data-tail audit matches the 20 hand-recorded extents with
  0 differences inside the window they were measured in
  (`0x0208C000-0x0208E800`) and the gate PASSes. (The closure figures quoted here
  are superseded by the 2026-12-04 return fix, the decomp symbol-end
  clamp and the pointer model; the current set is in
  `docs/architecture/M2_COVERAGE.md`.) The old size
  1,000,984 is 0x17B8 inside BSS, because it was read from
  `data_020f4618`, a BSS symbol.
- **Decision taken:** "re-pin to c7bd3a50".
- **Done:** CTR-062's pin, the seed manifests' `arm9_sha1`, the checked-in
  probe configs and the test fixtures are updated to `c7bd3a50…`/994,912 B;
  the gate PASSes (236 ARM9 + 38 ITCM functions, stop `0x020C8D74`, 30
  dispatch entries, 523,055 instructions). The gate's `code_copies` entry
  for the ITCM was wrong — the ARM9 image does not embed the ITCM — and has
  been removed from the seed manifests. CTR-064's differential harness on
  the real image is a separate task and is not done here; CTR-069's ARM9
  coverage growth is now verified-host (586 / 12,896).
- **Not claimed:** the recorded 561,027-instruction count is not reproduced
  by the re-pinned run (523,055 here) and stays unexplained.

---

## OA-018 — Install the repackaged CIA and confirm it still installs (resolved)

- **2026-12-05 report + trace received and gated (CTR-099) — resolved:**
  you sent `dqix3ds-report.json` (928 B, `result: pass`, 600 frames) and
  `dqix3ds-trace.json` (359 B, 600 frames) from one run of the published
  build (`0.1.0-m2`, build id `m2-2026-12-05.1`). The gate prints
  `digests: 1 compared, all equal` / `verdict: consistent`, exit 0 (with
  its own caveat that this is metadata, not gameplay). Nothing is
  outstanding in this task any more.
- **2026-12-05 packaging resolved (CTR-098) — no installs needed:** the
  normalized two-step build (fixed content ID `0` and a fixed test title key)
  **installed**; the published `dist/dqix3ds.cia`
  (`5e95f7f2…b615fa`) is that exact file and two builds normalize
  identically, so reproducibility and installability hold together. The
  "mutually exclusive" conclusion below is superseded; the raw policy is
  history only. The only outstanding item in this task is the fresh
  report/trace from one successful run (see below).
- **2026-12-05 bisect result (CTR-096):** `a-ticket-only` installed,
  `b-tmd-meta-only` refused, `d-tmd-records-only` refused — so AM checks
  the two TMD records, which makerom randomizes every build. Installable and
  byte-reproducible are mutually exclusive here; the raw package stays the
  published artifact, permanently. That closes this bisect; no more installs
  are needed for the packaging question.
- **ID / status:** OA-018 / **resolved** (2026-12-05): the normalized
  package is refused by AM and the raw package installs, so the artifact
  policy changed (CTR-093). Nothing is blocked by this any more.
- **2026-12-05 stale report:** the `dqix3ds-report.json` sent with the
  successful run is from the old smoke build (`version 0.1.0-m1`,
  `build_id 5fc3bf5-dirty`, `test_id m1-presentation`, with a `smoke`
  object), so it predates this install and is not evidence for the M2 build.
  The report for the build that just ran should say `version 0.1.0-m2`,
  `build_id m2-2026-12-05.1`, carry a `digests` object with `render`, and
  have no `smoke` object. That file is the outstanding item.
- **2026-12-05 bisect variants are ready (three installs at most):**
  `scripts/make_install_variants.sh` built seven diagnostic packages (not
  published) in `build/tmp/variants/`: `a-ticket-only`,
  `b-tmd-meta-only`, `c-ticket-id-only`, `d-tmd-records-only`,
  `e-tmd-sig-only`, `f-meta-only`, and `g-raw` (the control that is known
  to install). Copy all seven to the SD card, then:
  1. Install **a**. Refused → install **c** (a refusal names `ticket-id`, an
     install names `ticket-sig`, so you are done). Installed → install **b**.
  2. If **b** is refused → install **d** (refusal names `tmd-records`).
     If **d** installs, install **e** and then **f** (that pins `tmd-sig`
     vs `meta`). If **b** installs, the bisect found nothing single and a
     combination is involved; tell me and I will split further.
  Stop at the first refusal and send the letter plus the AM message.
- **2026-12-05 raw package installed:** installing the raw build
  (`build/tmp/dqix3ds-raw.cia`, 160,192 B, `cfc27e42…`) from the SD card
  **succeeded** and the app ran. The normalized build had failed the same way
  from the SD card, so the network path was never the problem: the
  normalizer is what AM refuses. The published artifact is now raw
  (CTR-093); its hash changes per build by design.
- **2026-12-05 exit crash (fixed, awaiting your retest):** pressing START
  to exit gave a data abort (write, translation - section) at PC
  `0x00105C98` / LR `0x00105C6C`, which addr2line maps to `watchdog_main`
  in `src/ctr/update.c`. That thread was detached and pointed at the
  caller's stack frame; it now signals `exited` and the caller waits before
  the frame goes away (CTR-092). New package: `dist/dqix3ds.cia` 160,192 B
  sha256 `711a29de…` — copy it to the SD card, install, run, and press
  START to exit.
- **2026-12-05 AM install report and the fix:** the report-digest package
  installed through the console's NSA page (`http://10.0.0.194`, plain-HTTP
  transfer from this PC; the download itself is fine, so the TLS problem is
  only about the hosted URL). AM then refused it: *failed to install CIA
  file* — level permanent (27), summary invalid argument (7), module AM
  (32), desc *cert signature or hash check failed* (106). Diffing that file
  against the 2026-12-05 package that installed showed exactly one
  metadata byte: ticket `+0x1F6` was `0x00` (the normalizer had zeroed it)
  where the installing package had `0x1B`; the TMD was byte-identical. The
  normalizer now pins `+0x1F6` to `0x1B` (and still zeroes `+0x1F7`), two
  builds normalize identically, and the republished package is
  `5717d008…` (160,192 B). It was delivered to the console the same way;
  installing it is the open check. If AM still refuses, the next test is
  the same file from the SD card (transit), not another repack.
- **2026-12-05 QR/TLS report:** the FBI QR install failed on the console
  with `0xD8A0A03C` — level permanent (27), summary invalid state (5),
  module `http` (40), *failed to verify TLS certificate* (60). That is the
  console refusing the certificate, not a bad package: this workspace sees
  the same interception (`curl` fails TLS to `*.freebuff.site`). The QR
  itself was re-verified byte-identical to one generated from the URL and
  the hosted bytes were re-hashed. Fall back to the SD-card install above
  (no network), or retry on a network without the filter (mobile hotspot).
  A local `http://` server is not an option: FBI fetches remote installs
  over HTTPS only, and a self-signed certificate would fail the same check.
- **What changed:** `scripts/normalize_cia.py` now also zeroes ticket `+0x1F6`,
  the fifth byte of the counter at `+0x1F2`, so every package was rebuilt
  through it on 2026-12-05:
  - `dist/dqix3ds.cia` — 159,680 B, sha256
    `dda01820bb8af89330c0539452c7f4147f78a8a222da2c1a8605efb151e72fef`
    (was `1e3c0a13…`; M1 package, its report carries no `smoke` object)
  - `dist/dqix3ds.3dsx` — 186,660 B, sha256
    `a2de907bc9f25cd02db620b23370ce238d544ea6ee704c5e7de824276469ca20`
    (rebuilt 2026-12-05 for version `0.1.0-m2`, build id
    `m2-2026-12-05.1`; CTR-083)
  - `dist/dqix3ds-smoke.cia` — 177,088 B, sha256
    `d509fb1ce40b3dab05aee048502daf5f87d9c254bc22b013f7e606502c4f4572`
  - `dist/dqix3ds-smoke.3dsx` — 216,912 B, sha256
    `adfbb3139ee874d10eee7d8d3458680a77b7b87d7a656b4fd36e63b19f8b5365`

  `dist/SHA256SUMS` lists all four and `sha256sum -c` passes on them. Both
  `.cia` files come from the same makerom + `normalize_cia.py` + two-build
  gate.
- **Download path first (CTR-083, 2026-12-05):** the preview site
  publishes `version` `0.1.0-m2` / `build_id` `m2-2026-12-05.1`, and the
  live `update.json` was read back identical to `dist/update.json`. Launch
  the **installed** build and hold **SELECT** while its update check runs
  (the check is after the report, so hold it from before launch): expect
  `update  v0.1.0-m2 available (/3ds/dqix3ds-new.cia)`, then
  `update  verified sha256, written /3ds/dqix3ds-new.cia`. Install that
  downloaded file instead of the copied one below; do **not** install
  `dist/dqix3ds.cia` first, or this build reports `up-to-date` and the
  download path is not exercised.
- **Exact steps:**
  1. Copy `dist/dqix3ds.cia` to the SD card, in a folder FBI can browse.
  2. FBI → **SD** → `dqix3ds.cia` → **Install**. It reuses title
     `0x000400000F093300`, so it replaces the current Home Menu entry.
  3. Launch it, let the M1 benchmark run to its own exit, then send back the
     **text** of `sdmc:/3ds/dqix3ds/dqix3ds-report.json` (no ROM, no game
     screenshots). Expected: `build_id` `m2-2026-12-05.1`, 600/600 frames, and
     **no** `smoke` object — that absence is what proves the M1 package ran
     and not the smoke one.
  4. Please also answer in words: "installed cia: yes".
- **Why it needs you:** the wider zeroing is proven here only by reproducible
  builds and `sha256sum -c`; installation and boot need a console. The last
  install (OA-013, 2026-12-04) was the smoke package built before the fix.
- **If it fails:** keep the previous package on the card and say so — the
  normalizer change is the only difference from the package that installed on
  2026-12-04, so it would be reverted and the wider zeroing reconsidered.

## OA-019 — 3DS-specific CP15 configuration inputs (open; now a data input, not a code blocker)

- **ID / status:** OA-019 / **open**.
- **Update (2026-12-05, CTR-123):** the plumbing exists now. A resolver
  registered with `dq_cp15_register()` answers CP15 reads and writes, and the
  unregistered path still refuses exactly as before — so what is missing is
  only the values below, and this is a data input rather than a blocker for
  the code. No resolver is registered in the app yet, so the stop at
  `0x02000AB0` is unchanged until one is; do not send a run expecting it
  to move.
- **Why it needs you:** ADR-014 models CP15 CRn 7 only and refuses every
  other CP15 access, which is why the reset entry stops at `0x02000AB0` on the
  control-register read `mrc p15,0,r0,c1,c0,0`. The ARM11 MPCore TRM
  (ARM DDI 0360 r2p0) pins the *generic* reset value `0x00054078` (Table 3.2)
  and says its V bit follows the VINITHI input with U/EE from the endian
  inputs (§3.4.7) — but the 3DS's VINITHI level, endian configuration and
  TCM geometry (CR6 `cfg`, sizes) are not documented in anything in this
  repository, and no public source we can reach states them. The TRM settles
  the generic MPCore, not this device, and a read alone would not advance
  `func_02000ab0` (CR1 writes, CRn 7 maintenance and CR6 DTCM follow).
- **Concrete request (2026-12-06, CTR-145):** the reset prefix has now run
  far enough off-device that the tools list **every** CP15 access the game
  performs (37,094 writes, grouped per register). These are the values the
  *game itself* asked to read and write, executed through the tools'
  test-configured handlers — they are the game's operands, not this device's
  semantics, and they are the exact set the resolver must answer:

  | access | times | value the game used | what a resolver must answer |
  |---|---|---|---|
  | read CRn=1 c0 op2=0 | 2 | `0x00054078` | CR1 as this console has it: VINITHI, endian, TCM enable and sizes |
  | write CRn=1 c0 op2=0 | 2 | `0x00004078`, then `0x0005707D` | CR1 write semantics (MMU/caches/high vectors/TCM enable, size fields) |
  | write CRn=2 c0 op2=0/1 | 1 each | `0x00000042` | TTBR0/1 base and its attributes |
  | write CRn=3 c0 | 1 | `0x00000002` | DACR domain access |
  | write CRn=5 c0 op2=2 | 1 | `0x15111011` | DFSR? (data fault status): report the faults a real run can take |
  | write CRn=5 c0 op2=3 | 1 | `0x05100011` | IFSR (instruction fault status) |
  | write CRn=6 c0..c7 | 1 each | `0x04000033`, `0x0200002D`, `0x027E0021`, `0x08000035`, `0x027E001B`, `0x0100002F`, `0xFFFF001D`, `0x027FF017` | DTCM/ITCM region base, size and enable — the geometry this device uses |
  | write CRn=9 c1 op2=0/1 | 1 each | `0x027E000A`, `0x00000020` | cache lockdown / TCM region (per the TRM's naming) |
  | write CRn=7 c5, c6, c10 op2=0/4 | 1 each | `0` | architectural cache maintenance: no device data needed |
  | write CRn=7 c5/c14 op2=1 | 12,358 each | by MVA | architectural clean/invalidate by address: no device data needed |

  So the data needed is small and specific: **CR1 (read and write), CR2, CR3,
  CR5, CR6 c0-c7 and CR9 c1**. Two ways to supply it, either is enough:
  1. **Preferred — a console trace:** on a 3DS, run the game and record the
     CP15 reads/writes of the ARM11 MPCore (the same registers in the table)
     with their values. That needs no 3DS documentation and is the ground
     truth this port wants; a report or a `sdmc:` trace file is fine.
  2. The values themselves from a source that names this device's MPCore
     configuration (VINITHI level, endian, TCM base/size/geometry).

  Until either arrives no resolver is registered in the app, so the console
  stop at `0x02000AB0` is unchanged; the host walk with the test handler
  already goes 489,472 instructions past it, which is how the list above was
  obtained. Do not guess these values: a guessed CR1/CR6 would silently move
  the memory map.
- **Exact minimum steps:** provide one source that names those configuration
  inputs for the 3DS's ARM11 MPCore — the VINITHI level (are the high vectors
  selected?), the endian configuration, and the TCM sizes and geometry. A
  public document page, a quote, or your own notes from a console you own are
  all enough. The file can stay in ignored `testdata/`; it is not game data and
  must not be committed if it quotes a paid document.
- **Estimated burden:** one reference or a short note.
- **Expected output:** either the citation, so the CP15 rule is extended to the
  registers it documents under a new decision, or a statement that those inputs
  are not documented and the refusal stands.
- **Parallel work meanwhile:** everything in M2 continues around the stop — the
  interpreter subset, the gate, the oracle capture path and the CTR boot wiring
  do not depend on this.

## OA-020 — The game image on the SD card, so the entry stop appears (done 2026-12-05, closed by CTR-122)

- **ID / status:** OA-020 / **open** — **set up on 2026-12-05**: the image
  and the app were copied to the card over your FTP and verified by
  round-trip hash (`boot/arm9.bin` 994,912 B, SHA-1 `c7bd3a50…`;
  `/3ds/dqix3ds.3dsx` 200,488 B, sha256 `aa0e3857…`), so only the run and
  the report remain.
- **Result (2026-12-05, CTR-122):** done. The rebuilt CIA installed from
  `sdmc:/cias/` with FBI and launched from the Home Menu printed the
  predicted `entry` (`unimplemented` / `coprocessor` / 6 at
  `0x02000AB0`). Nothing further is needed from you for the entry's stop. **First run (2026-12-05, CTR-118):** the image loaded
  and the report carried `entry`, but it was empty
  (`executed=0 fault=none`). The cause was a guard that required a generated
  bank;   fixed in CTR-119 and rebuilt (`07b80790…`), so run it once more —
  the expected `entry` is `unimplemented` / `coprocessor` / 6 at
  `0x02000AB0`. **Launch it from the Homebrew Launcher** (`3ds` →
  `dqix3ds`, the 200,552 B file), **not** the Home Menu icon: on
  2026-12-05 the icon launched the old installed CIA and its report said
  `launch: cia` with no `entry` (CTR-120). If you want the icon gone, FBI →
  Titles → delete title `0x000400000F093300`; that is your call.
  **The Home-Menu route now works (2026-12-05, CTR-121):**
  `dist/dqix3ds.cia` (168,384 B, sha256 `5332ed40…75af76e`) is rebuilt
  from the CTR-119 link, so instead install it with FBI → **SD** → the file
  → **Install**. It reuses title `0x000400000F093300` and replaces the old
  icon, then launch the icon and send the report. **It is now on the card:**
  `sdmc:/cias/dqix3ds.cia` (168,896 B, sha256 `36d682b8…02`, re-uploaded
  and round-trip verified on 2026-12-05 with the CP15 resolver module; the
  168,384 B `5332ed40…` package was the previous copy), so FBI → SD → `cias`
  → that file → **Install**. Note that no resolver is registered in the app,
  so this install still stops at `0x02000AB0` exactly as before. `scripts/build_cia.sh` regenerates it and passes its own
  two-build reproducibility gate.
- **Why it needs you:** the new build runs the interpreted reset entry only
  when it finds the decoded ARM9 image at
  `sdmc:/3ds/dqix3ds/boot/arm9.bin` (the path `src/ctr/main.c` reads).
  Without it the app prints `entry   no-image` and the report has no `entry`,
  exactly what your 2026-12-05 `.3dsx` packet shows (CTR-117). Only the
  console can read its own card.
- **Exact minimum steps:**
  1. Copy your extracted `arm9.bin` (994,912 B, SHA-1 `c7bd3a50…`) to
     `sdmc:/3ds/dqix3ds/boot/arm9.bin` (create the `boot` folder). The app
     refuses a file larger than its 4 MiB window and names the size.
  2. Launch the app and let it finish, then send back the text of
     `sdmc:/3ds/dqix3ds/dqix3ds-report.json`.
  3. Expected: an `entry` object with `pc=0x02000800`, `executed=6`,
     `fault=unimplemented`, `detail=coprocessor`, `fault_pc=0x02000AB0`,
     `ime=0` — the same stop the host twin prints — or a named refusal
     line if the console differs.
- **If it fails:** say which line the console printed (`entry   no-image`,
  `entry   refused (size …)`, `entry   refused (runtime)`) and remove the
  file again so the next packet is unchanged.
- **Never:** upload, commit or copy the image into the repository or into
  tracked docs; the SD copy stays local, and game bytes never enter git.

---

## OA-021 — Decide whether the backup remote should be public (open)

- **ID / status:** OA-021 / **open** (raised 2026-12-07).
- **Finding:** the `origin` remote, `https://github.com/ojsaucer/DQIX-3DS.git`,
  answers `"private": false` / `"visibility": "public"` through the GitHub API
  (checked 2026-12-07). `PROJECT_STATE.md` had recorded a private remote; that
  sentence is corrected. `main` (`0c90efc`) was pushed there on the owner's
  instruction to keep a backup, so the push itself is done.
- **What is exposed while it is public:** the source tree, the records in this
  repository, `docs/`, and the tracked release binaries
  `dist/dqix3ds.3dsx` (213,096 B) and `dist/dqix3ds.cia` (176,576 B). Nothing
  game-derived is tracked: no `roms/`, `savs/`, extracted asset tree, decoded
  ARM9/ARM7 image, overlay data or save file is in the history — `roms/` and
  `savs/` are ignored, and the pushed range was checked path by path before the
  push. A tracked-file scan for credential patterns and for `.env`/key files
  found none.
- **Why it matters:** a public mirror of an in-progress ROM-research project
  attributes and publishes the work continuously; a backup does not need to be
  public, and visibility cannot be undone for copies others have already taken.
- **Exact minimum steps (one setting, about 30 seconds):**
  1. Open `https://github.com/ojsaucer/DQIX-3DS/settings`.
  2. Under "Danger Zone", choose **Change repository visibility** → **Private**,
     and type the repository name to confirm.
  3. Reply "private" so the records can note it; nothing else needs to change.
- **If it must stay public:** reply "keep public" and no code changes; the
  records will note the decision and OA-021 closes.
- **What does not depend on visibility:** the hosted install page and its QR
  point at the Freebuff preview URL, not at GitHub, so making the repository
  private does not break the install path. CI is blocked by OA-003 either way.
- **Never:** make the repository public again without deciding it here first,
  and never add game bytes to it to "back them up"; the ROM and saves stay in
  the ignored local folders.

## OA-022 — Provide a save or savestate for the throughput measurement (open)

- **ID / status:** OA-022 / **open** (raised 2026-12-07).
- **What is needed:** a DQIX save file (`.sav`/`.dsv`) or a melonDS savestate
  (`.mln`) that reaches gameplay, so the throughput probe can measure the
  overworld, a battle, the menu and a loading transition. Without one, the probe
  only reaches boot/title from a fresh boot and reports event counts, not executed
  instructions.
- **Where it goes:** an ignored local path (`savs/`, or anywhere outside the
  repository); nothing game-derived is tracked or pushed.
- **What it unblocks:** M2-215 — the guest instruction-throughput numbers per
  scene, which the queued task asks for. No port code depends on it; it is a
  measurement input only.
- **Do not:** paste save bytes, the ROM or a savestate into the chat or a tracked
  file, and do not upload either to the public backup remote.

## OA-023 — Choose the M3 scope (answered: option 1)

- **ID / status:** OA-023 / **answered 2026-12-07 — option 1**, start M3
  delivery; the IRQ entry primitive and its fixtures precede the IPC peer
  (recorded as M3-001).
- **Why it needs you:** ADR-015 deliberately ended M2 at the IPC boundary and
  assigned the ARM7 peer, exception entry, interrupt sources and guest timing to
  M3. That is a scope decision, not an engineering one, so no agent may start it
  on its own.
- **What M2 now has** (all `verified-host`, none hardware): the reset path
  compared to 601,346 instructions with the owner's ROM and BIOS mapped and both
  sides identical; the interpreter ends its 1,048,576-instruction prefix at the
  documented IPCSYNC poll (`0x020CADD8`); the whole-image census and the device
  census both pass; G4 and G6 are closed.
- **Options:**
  1. **Start M3 delivery** (recommended if the goal is a running game): model
     deterministic IRQ delivery (vector fetch, SPSR/LR_irq, CPSR switch) and an
     ARM7 IPC peer for command `0xD`, then re-run the reset gate. Estimated
     first cycle: the IRQ entry primitive plus its fixture; the peer follows.
  2. **Run the current build on hardware first** (owner console, one CIA/3DSX
     launch) to get the first `verified-hardware` data point before adding M3
     scope.
  3. **Neither yet** — prioritise presentation/performance work instead.
- **Exact minimum step:** reply with the number (1, 2 or 3). Nothing else is
  needed; no ROM or save is involved.
- **Do not:** treat any emulator run as hardware evidence, or have an agent
  fabricate the IPC reply to move the stop — ADR-015 forbids it.

## OA-024 — Rewrite the public history that still contains game-derived binaries

- **ID / status:** OA-024 / **open** (raised 2026-12-07).
- **What you need to decide or do:** CTR-167 withdrew `dist/dqix3ds-smoke.3dsx`
  and `dist/dqix3ds-smoke.cia` from the current tree, because a smoke build is
  linked with `SMOKE_BANK` and therefore embeds recompiled code generated from
  your ROM. `git rm --cached` stops future distribution; it does not remove the
  blobs from history, and this repository is **public** (OA-021). Anyone who
  cloned or forked has them.
- **Options:**
  1. Rewrite history and force-push (`git filter-repo --path
     dist/dqix3ds-smoke.3dsx --path dist/dqix3ds-smoke.cia --invert-paths`),
     accepting that every clone must be re-cloned. Recommended if the repo stays
     public.
  2. Make the repository private (OA-021) and leave history as it is.
  3. Leave both as they are, accepting the distribution.
- **What agents cannot do:** force-push over rewritten history, delete forks, or
  change repository visibility. All three need your GitHub account.

## OA-025 — Install the bank-linked package and launch it once

- **ID / status:** OA-025 / **done** (raised and answered 2026-12-08).
- **What you need to do:** install `/cias/dqix3ds-bank.cia` from the SD card
  (FBI → SD → cias) and launch DQIX-3DS once; let it run to the end of its
  600-frame benchmark, then close it. No photo is needed.
  - Same title ID as the current app (`0x000400000F093300`), so it replaces it.
  - Build stamp `9ae2260`; the console prints `dqix3ds build 9ae2260` and
    `bank    ctr016-wide`.
  - **This package embeds recompiled code generated from your ROM.** Keep it on
    your console/card: do not share it, copy it to a public host, or commit it.
- **What it answers:** whether the frame loop retires guest instructions at
  16.7 ms steps — `guest insns=` on screen and, new in this build, a `guest`
  object in `sdmc:/3ds/dqix3ds/dqix3ds-report.json`. It is the first
  measurement of that question.
- **Then:** the report is collected over the card's FTP server automatically.
- **Result:** the report came back
  (`benchmarks/2026-12-08-dqix3ds-report.cia-9ae2260.json`). The package runs,
  but the frame loop retires **0** guest instructions: the bank's `Entry` body
  ends at `0x0200084C`, the block it branches to (`0x02000854`) is missing, and
  the guest stops on that uncovered PC. A corrected package will need one more
  install + launch — still no photo. See OA-026 for the corrected package.

## OA-026 — Install the corrected bank package and launch it once

- **ID / status:** OA-026 / **done** (raised and answered 2026-12-08).
- **What you need to do:** install `/cias/dqix3ds-bank.cia` from the SD card
  (FBI → SD → cias) and launch DQIX-3DS once; let the 600-frame benchmark
  finish, then close it. No photo is needed.
  - Same title ID (`0x000400000F093300`), so it replaces the previous package.
  - Build stamp `7a43dd0`; the console prints `dqix3ds build 7a43dd0` and
    `bank    ctr016-wide`.
  - **This package embeds recompiled code generated from your ROM.** Keep it on
    your console/card: do not share it, copy it to a public host, or commit it.
- **What changed since OA-025:** the bank now contains the whole `Entry` body
  (`0x02000800`–`0x02000930`, 76 instructions). The previous package's bank
  stopped at `0x0200084C` (`b 0x02000854`, no row there), which is why its
  frame loop retired zero guest instructions.
- **What it answers:** whether the frame loop now retires guest instructions —
  `guest insns=` on screen and the `guest` object in
  `sdmc:/3ds/dqix3ds/dqix3ds-report.json`. The report is collected over the
  card's FTP server automatically.
- **Result:** it does — **385,648 guest instructions**
  (`guest steps=603 executed=1 insns=385648 irq=0`), 585,648 counting the
  entry run, which matches the host gate exactly. The guest then reaches
  `0x01FF96D4`, the first branch target outside the ARM9 bank (ITCM code), and
  the rest of the run idles there. That single slice also took 200 ms of one
  frame (1 missed frame, 8 dropped steps). No further install is needed for
  this task; the ITCM bank is the next engineering step. Follow-up: OA-027.

## OA-030 — Put your ROM on the card and install one package

- **ID / status:** OA-030 / **open, reinstall + relaunch** (raised 2026-12-08,
  updated by CTR-241 and CTR-242). **Install is done:** the console's own
  report reads `build_id=32e3bbe`. **`bios9.bin` is done:** uploaded by the
  agent (4,096 B) and the next report shows `bios9:{"present":true,
  "size":4096}`. **The ROM is in place too:** your dump was on the card as
  `Dragon Quest IX - Sentinels of the Starry Skies (USA) (En,Fr,Es).nds`, which
  the build does not read; the agent renamed it in place to
  `/3ds/dqix3ds/rom.nds` over FTP (same 268,435,456 bytes, name only). No ROM
  bytes were uploaded.   **Newest package on the card (CTR-248):** `/cias/dqix3ds-bank.cia`, build
  stamp `97e94da`, 3,323,840 B, sha256 `843a362c…`; the FTP read-back matches
  that hash. The `1e1ef7b` run proved the vram fix on hardware
  (`"runtime":{"init":"ok","register_bank":"ok","reset":"ok","ready":true,
  "banks":2}`) and moved the stop to `0x020CD594` — `func_020cd594`, which the
  bank does not contain (CTR-249). This build adds `card.attached` /
  `bios9.attached` and a `windows card=… bios9=…` line, so the next report says
  whether each ROM window is really on the bus. **Steps left:** reinstall that
  CIA (FBI → SD → cias), launch DQIX-3DS once and let the 600-frame benchmark
  finish, then leave it running for the report collection. OA-029 is superseded
  by this one.
- **Which package:** build `32e3bbe`, sha256
  `474af22e…` (the package the console should end up with — it carries the card
  **and** BIOS9 windows). The console's FTP was unreachable when it was built,
  so this transfer is still pending; if `/cias/dqix3ds-bank.cia` reads back as
  `dce1904c…` it is the older card-only build and the upload needs to happen
  first.
- **Why:** CTR-205 proved the guest's own DMA reads the ROM header at
  `0x08000080` and then waits for it, so a build with no card spins there no
  matter how much bank coverage it has. CTR-207 showed the next stop is the
  BIOS9 read at `0xFFFF0020`. This package serves both from files **you** put on
  the SD card. Nothing ROM-derived is inside the package.
- **What you need to do (two steps, no photo):**
  1. Copy two files from your own dump onto the SD card, at these exact paths
     (the same `SD:/` root the app already reads `3ds/dqix3ds/boot/arm9.bin`
     from):
     - `/3ds/dqix3ds/rom.nds` — your legally obtained USA ROM
     - `/3ds/dqix3ds/bios9.bin` — your ARM9 BIOS dump (4 KiB)

     The names and paths are fixed in this build; a different name reads as
     "none" for that window.
  2. Install `/cias/dqix3ds-bank.cia` (FBI → SD → cias) and launch DQIX-3DS
     once; let the 600-frame benchmark finish, then close it.
- **What the console will print:** `card    <bytes> (/3ds/dqix3ds/rom.nds)`
  and `bios9   4096 bytes (/3ds/dqix3ds/bios9.bin)` when both were found, or
  `card    none (… )` / `bios9   none (…)` naming whichever is missing.
- **What the report adds:** `"card":{"present":true,"size":…,"reads":…,
  "refused":…}` and, in `guest`, the PC/fault/`banks`/`dispatches` fields from
  CTR-201/203. If `present` is true and `guest.insns` climbs past 600k without a
  dispatch fault, the console is executing the same startup the host gate
  already completes; if `refused` is nonzero, the addresses it names are the
  next gap.
- **State measured on 2026-12-08 (CTR-241), build `32e3bbe`:**
  `card={"present":false,"size":0,"reads":0,"refused":0}`,
  `bios9={"present":false,"size":0,…}` (before the upload above), guest
  `bank=itcm-reset pc=0x020CADD8 steps=604 insns=9895936 dispatches=1214 irq=0`,
  frames `600`, `dropped_steps=0`, `missed=4`, `p50=16750 µs`. So the console
  runs the build and the bank, and parks in the IPC echo helper because both
  ROM windows are missing files, not because of a refusal.
- **After you copy the ROM:** launch once more and let the 600-frame benchmark
  finish. The next report should show `"card":{"present":true,"size":…}`
  and a `guest.pc` that is no longer inside `0x020CAD…`; that run is the one
  that answers whether the console startup matches the host gate.

## OA-029 — Install the four-times-slice package and launch it once

- **ID / status:** OA-029 / **superseded by OA-030** (2026-12-08). Supersedes
  the install in OA-028. **Do not install this one; OA-030's package carries
  everything here plus the card window.** Why it was held: CTR-205 proved the console build still spins in the DMA wait at
  `0x020C9D58` because it has no card window, so this package would only report
  the same stall the last three did. The field values it would collect
  (`guest.banks`, `guest.dispatches`, the larger slice's frame numbers) will be
  in OA-030's build, so nothing is lost by waiting.
- **What you need to do:** install `/cias/dqix3ds-bank.cia` (FBI → SD → cias)
  and launch DQIX-3DS once; let the 600-frame benchmark finish, then close it.
  No photo is needed.
  - Build stamp `bad7393`; the console prints `dqix3ds build bad7393`.
  - **This package embeds recompiled code generated from your ROM.** Keep it on
    your console/card: do not share it, copy it to a public host, or commit it.
- **What changed:** one constant. A step now retires up to 16,384 guest
  instructions instead of 4,096, so the guest should show ~9.83 M instructions
  over the run instead of 2.46 M while the frame stays at 60 Hz.
- **What it answers:** whether ~8.2 ms of guest work still fits the frame. If
  the report shows dropped steps or a max above ~16.8 ms, the next build halves
  it; either way the report also carries `guest.banks` and `guest.dispatches`
  from CTR-203.

## OA-028 — Install the counted package and launch it once

- **ID / status:** OA-028 / **superseded by OA-029** (2026-12-08) — the package
  it describes has been replaced by one with the same report fields plus the
  larger slice; installing OA-029's package covers this action.
- **What you need to do:** install `/cias/dqix3ds-bank.cia` (FBI → SD → cias)
  and launch DQIX-3DS once; let the 600-frame benchmark finish, then close it.
  No photo is needed.
  - Build stamp `1b6367d`; the console prints `dqix3ds build 1b6367d`.
  - **This package embeds recompiled code generated from your ROM.** Keep it on
    your console/card: do not share it, copy it to a public host, or commit it.
- **What changed since OA-027:** the report now carries `guest.banks` (each
  registered bank and how many dispatches it answered) and
  `guest.dispatches`. Nothing about the guest workload changed, so the frame
  numbers should match `046dd16`; the new keys are the point.
- **What it answers:** whether both tables really executed (non-zero hits for
  `arm9-reset` and `itcm-reset`), and instructions per block entry
  (`insns / dispatches`) — the number that decides whether the next
  optimisation belongs in the bank lookup or in the emitted code.

## OA-027 — Install the two-bank package and launch it once

- **ID / status:** OA-027 / **done** (2026-12-08; report `046dd16` collected:
  600/600 steps, 2,457,600 instructions, `pc 0x020CADD8`, no fault, 0 dropped
  frames, 2.005 M instructions/s). Recorded in CTR-202; no further action.
- **What you need to do:** install `/cias/dqix3ds-bank.cia` (FBI → SD → cias)
  and launch DQIX-3DS once; let the 600-frame benchmark finish, then close it.
  No photo is needed.
  - Build stamp `046dd16`; the console prints `dqix3ds build 046dd16` and
    `bank    arm9-reset`, and the report's `guest.bank` is `arm9-reset` with the
    ITCM bank registered beside it as `itcm-reset`.
  - **This package embeds recompiled code generated from your ROM.** Keep it on
    your console/card: do not share it, copy it to a public host, or commit it.
- **What changed since OA-026:** the build links the ARM9 *and* ITCM banks and
  registers both, and a step is capped at 4,096 instructions so one slice
  cannot hold a frame for 200 ms. The report's `guest` object now carries the
  guest PC, mode, fault, fault address and the measured slice time.
- **What it answers:** how far the guest runs with both banks (the report's
  `guest.pc`/`fault` name the next blocker), and ARM11 throughput as
  `guest.insns / guest.slice_us`. The report is collected over FTP.
