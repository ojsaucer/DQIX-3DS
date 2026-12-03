# Owner actions

Only actions that need the owner. Everything else proceeds autonomously.
Marked resolved only when evidence exists in the repository.

---

## OA-001 — Provide your own Dragon Quest IX dump (resolved; unblocks M2)

- **ID / status:** OA-001 / **resolved** (2026-12-02). The owner's USA dump
  was identified locally as `YDQE`, SHA-1
  `c7c3014c237900c8281289b8bc76a781969b6278`, matching the pinned USA reference
  in PROVENANCE.md. The ROM stayed on the owner's PC; only the text output was
  shared. What remains is running the new inventory tool on that dump
  (`tools/dqixfs.py --summary`), tracked as CTR-015, not a supply blocker.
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

## OA-003 — Restore GitHub Actions billing (open; blocks CI)

- **ID / status:** OA-003 / **blocked on owner** (2026-12-02).
- **Reason:** GitHub rejects every Actions job before its first step:
  "The job was not started because your account is locked due to a billing
  issue." Making the repository public bound the real `ci` workflow and created
  both jobs, but did not lift the lock; the repository is private again. No
  workflow, runner, or code change can fix this.
- **Evidence:** [run 46888529622](https://github.com/ojsaucer/DQ9-Modern-3DS/actions/runs/46888529622);
  both jobs completed as failures in about three seconds with zero steps.
  Earlier pushes only produced synthetic `BuildFailed` runs.
- **Exact minimum steps:**
  1. Open <https://github.com/settings/billing> (or the billing page for the
     `ojsaucer` account).
  2. Resolve the failed payment or add a valid payment method and clear the
     account lock. Check the Actions spending limit and included minutes.
  3. Reply here; then push a new commit or re-run the workflow.
- **Estimated burden:** one billing-page action.
- **Expected output:** the `ci` jobs start and produce step logs. No game data
  or credentials are needed.
- **Parallel work meanwhile:** local builds and
  `make -f Makefile.host check`; no push is treated as evidence. Resolved only
  when a real run starts.

---

## OA-004 — One hardware test session per milestone (open; blocks every measured gate)

- **ID / status:** OA-004 / **blocked on owner** (2026-12-03). Recurring: one
  session per gate-bearing milestone (M2 entry, memory budget, NDSP, touch,
  save round-trip, LAN multiplayer, M3).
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

- **Resolved:** owner supplied JPN and EUR dumps; the ARM7 image is
  byte-identical in USA/EUR/JPN (`a662d5c6…`, 167,876 B). It is the shared
  SDK runtime, not game code — see `docs/re/ARM7_IMAGE.md`. HLE contracts can
  target the documented SDK services; nothing in ARM7 is recompiled.
- **Still open (small):** a EUR/JPN overlay-table diff against USA, to confirm
  the 35-entry table is region-stable; CTR-052 tracks it.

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

## OA-008 — Original-baseline frame times (open; blocks the "no slower than original" claim)

- **ID / status:** OA-008 / **blocked on owner** (2026-12-03).
- **Reason:** the performance gate is "no slower than the original", and the
  original can only be timed on real DS/DSi hardware. An emulator baseline
  never satisfies the gate.
- **Exact minimum steps:**
  1. Record one field scene and one battle on your DS/DSi with a capture card
     (or use a known-good capture you own) at 60 fps.
  2. Send the raw capture (or the frame timestamps) plus the measurement
     method: device, capture device, region, scene name.
- **Estimated burden:** one capture session.
- **Expected output:** frame-time distribution for the original, against
  which our M2 gate compares.
- **Parallel work meanwhile:** the native timing harness measured against the
  contract, clearly labelled unverified.

---

## OA-009 — Touch calibration from your console (open; blocks touch mapping)

- **ID / status:** OA-009 / **blocked on owner** (2026-12-03).
- **Reason:** the ADC-to-DS-coordinate mapping uses per-console NVRAM touch
  calibration. Without real values, the touch path cannot be validated.
- **Exact minimum steps:**
  1. On your console, run a public homebrew that prints touch calibration
     (e.g. 3DSident) or a tiny reader I will provide in `tools/`.
  2. Send the raw calibration lines only (no ROM, no save).
- **Estimated burden:** one homebrew launch.
- **Expected output:** calibration values that make our mapping exact.
- **Parallel work meanwhile:** the mapping function already has host tests
  with documented defaults.

---

## OA-010 — DLC and Wi-Fi preservation scope (open; consequential decision)

- **ID / status:** OA-010 / **blocked on owner decision** (2026-12-03).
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
