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
