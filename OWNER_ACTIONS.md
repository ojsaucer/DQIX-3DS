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

- **ID / status:** OA-004 / **blocked on owner** (2026-12-03). Recurring: one
  session per gate-bearing milestone (M2 entry, memory budget, NDSP, touch,
  save round-trip, LAN multiplayer, M3).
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

## OA-005 — Official ARM toolchain (partially resolved 2026-12-03)

- **Found:** devkitARM 16.1.0 + libctru + `3dsxtool`/`smdhtool` are installed
  on this PC at `C:\devkitPro` (separate from the stale `/opt/devkitpro`
  paths in the environment). The Makefile now re-derives every path from
  `TOPDIR`, passes the toolchain to the sub-make explicitly, and points TMP at
  `build/tmp` (Windows hosts hand the sandbox a read-only `C:\WINDOWS`).
- **Working:** configure + compile of every source and object succeeds here.
- **Still blocked:** the link step fails with "Cannot create temporary file in
  C:\WINDOWS: Permission denied" from the linker inside this sandbox. Your PC
  can run it without that restriction:
  `make DEVKITARM=C:/devkitPro/devkitARM DEVKITPRO=C:/devkitPro`.
  Until then, artifacts stay built on your side; I verify hashes and audits.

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
