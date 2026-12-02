# Owner actions

Only actions that need the owner. Everything else proceeds autonomously.
Marked resolved only when evidence exists in the repository.

---

## OA-001 — Provide your own Dragon Quest IX dump (blocks M2)

- **ID / status:** OA-001 / open.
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

## OA-002 — Toolchain and console for the target gate (blocks CTR-012/013)

- **ID / status:** OA-002 / open.
- **Reason:** This environment cannot reach devkitPro's package hosts (HTTP
  403), so it cannot link a `.3dsx`; only compile/instruction audits are
  possible. Hardware verification also needs a console.
- **Exact minimum steps (choose one):**
  - **A. Local build host (preferred):** install devkitPro with `devkitARM`
    and `3ds-dev` (https://devkitpro.org/wiki/Getting_Started), then run:
    ```bash
    export DEVKITPRO=/opt/devkitpro DEVKITARM=$DEVKITPRO/devkitARM
    ./scripts/build_target.sh
    ```
    Attach or report only the last 30 lines of output plus `dqix3ds.3dsx`
    size.
  - **B. CI:** allow the included GitHub Actions workflow to run on a private
    or local runner with the `devkitpro/devkitarm` image. Report the artifact
    name and build log link; do not upload ROM-derived artifacts.
  - **C. Hardware packet:** copy the resulting `dqix3ds.3dsx` to
    `sdmc:/3ds/dqix3ds/`, launch it once, then send
    `sdmc:/3ds/dqix3ds/dqix3ds-report.json` and one photo of the two screens.
    The benchmark needs no manual timing.
- **Estimated burden:** one toolchain install **or** one CI run; one boot for
  hardware evidence, per model you can test.
- **Expected output:** `.3dsx` + `.elf`, ARMv6K attributes, object size; on
  hardware, model / memory / clock fields and frame pacing in the report.
- **What this unlocks:** CTR-012 (linked build), CTR-013 (hardware boot),
  confirmation of the framebuffer rotation and of the measured clock mode.
- **Parallel work meanwhile:** CTR-016 retarget spike (needs OA-001), CTR-025,
  PICA backend design.
