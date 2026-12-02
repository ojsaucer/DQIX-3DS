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

### CTR-006 — libctru header compatibility
- Status: **implemented-unverified**. All five `src/ctr/*.c` compile against
  pinned libctru headers with `-D__3DS__`; they are not linked.
- Limitation: xpack newlib is not devkitARM newlib; linking/gating on devkitARM.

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
- Status: **verified-host** against synthetic fixture; needs owner dump.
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

## Next (unblocked)

### CTR-014 — Measure original simulation cadence
- Owner: QA/RE. Status: queued. Depends: CTR-020 (emulator oracle), owner ROM.
- Goal: determine whether DQIX simulates at ~59.83 Hz or a divided rate, from
  observed state boundaries rather than presentation FPS.
- Acceptance: recorded method, frames, tick counts and uncertainty; no
  hard-coded cadence before this exists.

### CTR-015 — Overlay and NitroFS inventory
- Owner: RE. Status: queued. Depends: OA-001.
- Goal: enumerate FAT/FNT and 35 overlays from the owner dump; validate overlay
  identity and invalidation rules.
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
- Status: queued. Depends: OA-001. Currently only header identity is parsed;
  no guessed directory-table parsing is shipped.

### CTR-025 — Pin CI inputs
- Status: **accepted** for actions; devkitARM image digest still open.
- Done: checkout/devkitpro actions pinned by commit
  (`11d5960a…`, `a26af69b…`, `ea165f8d…`); token permissions `contents: read`;
  xpack archive verified by sha256 in the workflow.
- Remaining: pin `devkitpro/devkitarm` by digest when the registry is reachable.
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
- Owner: RE/recompiler. Status: queued, blocked on OA-001.
- Goal: parse the 32-byte overlay entries referenced by header offset `0x50`,
  validate bounds/`sinit` ranges, and reconcile the 35-vs-31 count discrepancy
  in docs/re/FUNCTION_MAP.md.
- Why not written yet: the format is public, but the port would be acting on
  unvalidated assumptions about this specific release. It must be checked
  against the owner's dump rather than guessed.
- Acceptance: synthetic parser tests plus a verified inventory (counts and
  hashes only) from the owner's dump; no game data committed.

## Blocked

### CTR-012 — Linked target build
- Status: **blocked** on devkitARM availability (OWNER_ACTIONS OA-002).
- Acceptance: `scripts/build_target.sh` produces `.3dsx` and `.elf`; ELF has
  ARMv6K attributes; size and static memory recorded.

### CTR-013 — Hardware boot verification
- Status: **blocked** on a console (OA-002). Acceptance: boot log + report
  retrieved from both a New and an Old model; report matches the on-screen
  summary; no crash on exit.

### CTR-020 — Emulator oracle harness
- Status: queued/blocked on a lawful ROM and a pinned emulator build.
- Acceptance: scripted input + deterministic state hash extraction documented;
  emulator results labelled as such, never as hardware performance.
