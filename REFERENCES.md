# References

Retrieved 2026-12-02 from github.com (the only reachable host). Checkouts live
in the git-ignored `references/` tree and are read-only inputs; they are not
build dependencies.

Evidence ranking used: reproducible physical test > primary headers/specs >
game observation/disassembly > working reference > community docs >
hypothesis. A README claim is not proof of target performance.

## P0 — CTR platform

| Reference | Commit | License | Findings / limitations |
|---|---|---|---|
| devkitPro/libctru | `0347d0da6891` (2026-11-14) | **no LICENSE file in this checkout**; upstream documents zlib | APIs used: `aptMainLoop`, `APT_CheckNew3DS`, `CFGU_GetSystemModel`, `osSetSpeedupEnable`, `osGetMemRegionSize/Free`, `linearAlloc/linearSpaceFree`, `gfxSetScreenFormat`, `gfxScreenSwapBuffers`, `svcGetSystemTick`, `ndspInit`, HID. `gfx.h` documents the portrait framebuffer and 90° CCW scan-out; `source/gfx.c` confirms stride 240. `sdmcInit` no longer exists (SD archive auto-mounted); `ndspWaveBuf.data_vaddr` is `const void*` and converted internally. |
| devkitPro/citro3d | `9f21cf7b380c` (2023-10-28) | zlib-style (fincs) | Command buffer, render targets, TEV, texture transfer, frame sync. Not yet used. |
| devkitPro/citro2d | `147b02aae021` (2025-01-26) | zlib-style (fincs) | Sprite/text batching. Candidate for M9 UI. |
| devkitPro/picasso | `d522455ea59c` (2023-10-11) | MIT-style (fincs) | Preassembled SHBIN; required for M3 shaders. |
| devkitPro/3ds-examples | `be2001fee08c` (2026-01-30) | no top-level license file | Makefile template pins the flags (`-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft`) and the 3dsx/SMDH flow. The RGB565 camera helper's rotation index (`240 - y`) does not match our derived mapping and may be one pixel off; it was not used as a source. Verify per-file headers before reuse. |
| 3dbrew Hardware / Memory layout / GPU | web | community docs | Initial platform facts; primary manuals still to be recorded (CTR-027). |

**Blocked:** `pkg.devkitpro.org`, `downloads.devkitpro.org`, `apt.devkitpro.org`
and `ghcr.io` return HTTP 403 from this environment; `devkitPro/buildtools`
returns 404 on GitHub. Official toolchain acquisition is OA-002.

## P0 — DQIX

| Reference | Commit | License | Findings |
|---|---|---|---|
| `sackchief/dqix-enhanced` | `990ffada9431` (2026-12-01) | GPL-3.0 | Recompiled Windows/Linux/macOS runtime; classic mode verified per frame; melonDS-derived GPU (translated, GPL); public-domain DQIX names. **Documentation only** for this project: DS hardware behavior, test ideas, known feature surface (DQVC, quests, multiplayer). No code reuse (license + desktop assumptions). |
| `birabittoh/DQ9Recompiled` | `318c1745b40a` (2026-11-28) | MIT; runner links GPL-3.0 melonDS | `game.toml` documents ROM layout (ARM9 entry `0x02000800`, load `0x02000000`, 35 overlays, EEPROM 64 KiB) and region hashes. Cross-platform runtime is SDL3 + melonDS GPU. Used as architectural evidence for the recompilation baseline, not ported. |
| `mstan/ndsrecomp` | `60f6652e815a` (2026-11-11) | MIT core; GPL-3.0 parts linking vendored melonDS | Lifts guest ARM to C ahead of time; bounded interpreter for code copied into RAM; dual-CPU event-aligned scheduler; SDL presentation. The C emission with goto dispatch is the retargetable artifact for ARM32. Pre-alpha, unstable APIs. |
| `DQIX/dqix-decomp` | `6bc290369117` (2026-11-26) | public domain (Unlicense) | Matching decompilation (USA/JPN primary, EUR via config port). 7.4 MB of USA config; real function boundaries and names. Incomplete but the best naming oracle. |
| `ZevyaDev/dqix-decomp` branch `decomp-matching` | `c60dbc1ef592` (2026-12-02) | public domain (Unlicense) | Fork with matching C for message loaders. `func_0207267c` skips a configurable number of leading strings; `func_ov008_02185dc0` passes the hero's sex, so `cmt*` string 0 is male and string 1 female. `func_0208d9e8/da00/da18/dac4/dadc` map `questmsg` slots 0/1/2-9/10/11 to name/offer/progress/clear/hint. `func_ov023_021f2e6c` and `func_020d7870/7754/794c` load and query the `iis` table that overlay 23 names directly as `data/scenario/btl_qmes.gp2` › `btl_qmes_<LG>.bin` (decompressed USA overlay strings at `0x021fe2ca`/`0x021fe2e5`). Used only to confirm these roles; not a build dependency. |
| `DQIX/dqix-script-disasm` | `a3a5e9d0b813` (2026-12-02) | MIT | Disassembler/assembler for the same command files. Confirms the tag / count / 2-bit-type layout and states that tags are reused across script types. Its contexts name `0x64`-`0x6d` for atmosphere and lighting scripts only; those names were not applied to the scenario tables. Documentation only. |
| `DQIX/wiki` | `35ff9d3ef01a` (2026-12-02) | **no licence file in this checkout** | File-format notes whose file counts are EU and whose tag handlers were read from USA code: Character-Dialogue, Accolades, Tagged-Data-Table, Bookshelves, Quests, Story-So-Far. Source for the `0x0001`/`0x0002`/`0x0004`/`0x0005` names and parameter roles, the bookshelf `0x66` fields, the `questmsg` 12-string table, and `str_ol` as resource 402. Documentation only; not a build dependency. |

## P1 — native CTR precedent

| Reference | Commit | License | Findings |
|---|---|---|---|
| `SebastienBreton/sm64ds-3ds` | `88725627c529` (2026-10-12) | MIT | DS→CTR with citro3d. CIA RSF documents memory modes (Old 96 MiB / New 124 MiB), `osSetSpeedupEnable` at launch, `APT_SetAppCpuTimeLimit(80)` for one extra core, `sdmc:/3ds/dspfirm.cdc` requirement, title-ID collision care. Reports ~30 FPS on New 3DS under load; useful as a warning, not a benchmark. |

## P0 — differential oracle (owner decision, ADR-013)

| Reference | Version | License | Findings / limitations |
|---|---|---|---|
| `RetroPortingToolKit/ndsrecomp` `oracle/` | `main` (2026-12-05) | **NOASSERTION** | Documentation for the oracle design only (no code copied): melonDS as a SEPARATE `nds_oracle` binary serving a JSON command set (`regs`, `read_mem`, `framebuffer`, `touch`, `keys`, `run_to_event`, `event_counts`) on `127.0.0.1:19843`, with `diff_mem`/`diff_frame`/`find_first_diverge` and event-based (not frame-based) sync. This is the same lineage as our baseline and the strongest precedent for CTR-020. |
| `it-was-katsumata/BizHawk-nds-mcp` | `main` (2026-06-01) | **MIT** (bridge); BizHawk itself is GPL | Lua bridge for the BizHawk NDS core (melonDS): batched input sequences, touchscreen, screenshots, ARM9/ARM7 memory domains, .bk2 movies. Candidate for the scripted-input half if we do not patch melonDS. Never linked. |
| `pakoito/agent-desmume` | `main` (2026-05-16) | **GPL-3.0** | Headless DeSmuME daemon/CLI over a Unix socket: boot, step frames, buttons, touch, save/load state, RAM read/poke. A DeSmuME oracle, not melonDS; useful as a second behavioural cross-check. Never linked. |
| `py-desmume` / `py_melonds` Python bindings | — | GPL/varies | The blogged `py_melonds` (headless melonDS with `button()`, `tick()`, savestates, screenshots) builds on macOS/Linux; Windows untested. Reference only. |
| melonDS (oracle only) | **1.1**, release 2025-11-18, Windows x86_64 asset `melonDS-1.1-windows-x86_64.zip` 19,484,283 B sha256 `9f3f8a24…53d4f8c8`, in ignored `build/tmp/melonds/` | **GPL-3.0** | Reference behaviour for the differential only: never linked, never a build dependency, results labelled emulator-oracle, never hardware performance. Binary inspected (not run): savestates are `*.mln`, a GDB stub exists, and there is **no movie/scripted-input support** (no `.dsm`, no Lua). So state capture is ready; scripted input needs an input-injection path or a different oracle (CTR-020). Needs the owner's lawful ROM only. |

## Not yet acquired

- Primary Arm architecture manuals for ARM11 MPCore / ARMv6K / VFPv2 (needed
  for CTR-027; do not cite Cortex-A57 docs).
- NDSP/SDAT format references for M8.

## Tools installed (not reference checkouts)

| Tool | Version / path | Use |
|---|---|---|
| Azahar | 2127.1 (2026-11-29), portable at `%LOCALAPPDATA%\Programs\Azahar\azahar-windows-msvc-2127.1`, RPC server enabled in its own `user/` profile | Tier-3 emulator smoke (`scripts/check_azahar_smoke.sh`). GPLv2+ desktop tool: drives a `.3dsx`, never linked into the build. What it cannot establish is listed under TEST_MATRIX tier 3. |

## P2 / unverified

- `hypnotize.works` Old 3DS draw/queue postmortem — investigate only against
  our own measurements.
- `blocksds` DS hardware test programs — candidate synthetic fixtures.
- `ndspy` / `apicula` — DS asset format documentation for the extractor.

Every future subsystem task records its own reference row before implementation.
