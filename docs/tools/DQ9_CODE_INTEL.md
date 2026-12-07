# DQ9 code intelligence (`dq9-code` v4)

Status: **local development tool**, adopted for semantic source questions.
It is not a shipping dependency and nothing in `src/` or the build links it.

The tool is a Python CLI over **clangd 23.1.0** and **ripgrep**. It indexes the
`dqix-decomp` `decomp-matching` tree (commit
`c60dbc1ef5921297f7f7cc1dbfbff7872d668245`) and answers symbol, reference, call
and type questions against that source. It is not an LSP or MCP server: each
query is one process that prints one JSON document.

## Installation on this host

Everything lives under `.tools/dq9/` (git-ignored, never committed):

| Path | What |
|---|---|
| `.tools/dq9/dq9-code/` | tool, clangd 23.1.0, per-region index caches |
| `.tools/dq9/dqix-decomp-decomp-matching/` | indexed source tree (decompiled code) |
| `.tools/bin/rg/…/rg.exe` | ripgrep 16.0.0 |

Artifacts and provenance:

| Artifact | Size | SHA-256 (matches GitHub's published asset digest) |
|---|---:|---|
| `dq9-code-v4-sandbox.zip` | 42,313 B | `bf345593c618de9439bc75f4bc1515912f5d29e570fa2d390f3f7ec588253802` |
| `dq9-code-prebuilt_v4-sandbox.tar.gz` | 50,628,288 B | `ca22c66d5140710691a62e9e1a3cd300f877da1bf991d13f82eac4935d05d54d` |
| `clangd-windows-23.1.0.zip` (fetched by `clangd23.py`) | 51,872,768 B (exe) | `23412a240756a162e7b98a282f36aa2a23a88db5ce16a0cbc4fef7253768c810` |
| `ripgrep-16.0.0-x86_64-pc-windows-msvc.zip` | — | `f418ae83e63046a94a7b5f3a44bf3a169f66e689164856ecee02547131c73931` |

The prebuilt package is used because it bundles the source tree and the
`CMakeLists.txt` + `tools/ide/mwcc_compat.h` that `configure.py` requires; the
repository's own `references/dqix-decomp` checkout has neither. Both packages
were downloaded once, hash-checked, inspected, and only then used.

Extra host dependencies: Python 3.11 (`py -3`), CMake 4.5.1 and Ninja from
`pip install --user`, GCC/G++ from `C:\msys64\ucrt64\bin`.

**Windows caveat (measured).** The bundled caches were generated on Linux with
zlib-compressed clangd shards; the Windows clangd 23.1.0 cannot read them
(`Compressed string table, but zlib is unavailable`). The USA index was
regenerated locally (`index --version usa`, ~5 min, 13,517 shards); JPN and EUR
still hold the unreadable Linux caches and must be re-indexed the same way if
they are needed.

## How to run

Use the wrapper; it sets the host-specific tool locations:

```sh
tools/dq9-code.sh --version usa functions SetGameSpeed
```

Equivalent direct form (from `.tools/dq9/dq9-code`):

```sh
DQ9_GCC=… DQ9_GXX=… DQ9_CMAKE=… DQ9_NINJA=… DQ9_RG=… \
  py -3 dq9-code.py --version usa functions SetGameSpeed
```

`--version` is one of `jpn`, `eur`, `usa` and defaults to `jpn`; always pass
`usa` for this project's USA research. Positions in the JSON are 1-based
`file`/`line`/`column` (columns are UTF-16 code units). `--limit`/`--offset`
page long results; `nextOffset: null` means the end.

## Capability matrix

| Question | Command | Verified |
|---|---|---|
| Symbol of any kind by name | `symbols <query> [--exact]` | yes |
| Function or method by name | `functions <query> [--exact]` | yes |
| Definition at a position | `definition <file> <line> <col>` | yes |
| All references at a position | `references <file> <line> <col> [--exclude-declaration]` | yes |
| Callers and callees | `calls <file> <line> <col> [--direction incoming\|outgoing\|both]` | yes |
| Call graph (one hop at a time) | `calls` per node | yes, not transitive |
| Base/derived types | `types <file> <line> <col> [--direction bases\|derived\|both]` | yes |
| Local variables and parameters | `locals <file> <line> <col>`, `local <file> <line> <col>` | yes |
| Return type and its fields | `returns '<pattern>' [--members N]` | yes (declarations, not binary layout) |
| Integer literal by value | `constants 0x4000` | yes (needs `rg`) |
| File paths | `files <query>` | yes (needs `rg`) |
| Raw UTF-8 text / regex | `text '<s>' [--regex] [--glob G]` | yes (needs `rg`) |
| Overlay identity | path `src/Combat/Overlay_NN/`, symbol `func_ov0NN_…` | indirect only |
| Index readiness / build | `status --all-versions`, `index --version usa` | yes |
| **Function address** | **not supported** | join with `config/<region>/arm9/symbols.txt` |
| **Function boundaries / sizes** | **not supported** | `symbols.txt` `size=` or the ROM |
| **Field/struct offsets** | **not supported** (README: binary size/offset out of scope) | image + disassembly |
| **Decompiled body from the ROM** | **not supported** | source tree only |
| **Semantic search over the binary** | **not supported** | clangd over source only |

Addresses are recovered by joining the source location with the region's
symbol map, for example `_ZN9GameState12SetGameSpeedEi … addr:0x02010228`
in `config/usa/arm9/symbols.txt`. Do not assume the same address in JPN or EUR.
Overlay code is identified by the source path and the `func_ov0NN_<addr>`
naming convention; a function-pointer table slot is **not** a function address
(e.g. `0x021EF548` is overlay 25's handler-table entry 4, whose handler is
`func_ov025_021e2c34` at `0x021E2C34`).

## Phase 4 validation against this project's research

USA index, 2026-12-07.

| # | Research item | Server answer | Cross-check |
|---|---|---|---|
| 1 | `GameState::SetGameSpeed` | `src/GameState/GameTime.cpp:25` | `symbols.txt`: `0x02010228`, size `0xC` |
| 2 | `Object3D::SetAnimationPlaybackSpeed` | `src/World/Object3D.cpp:1749` | matches the animation note's getter/setter group |
| 3 | `GetEffectiveDeltaTime` | `src/GameState/GameTime.cpp:21`; a second C-linkage copy at `src/Combat/Overlay_2/func_ov002_0216acf0.cpp:22` | matches `GameTime.cpp` field order in §11 |
| 4 | `GetAnimationDeltaTime` | `src/GameState/GameTime.cpp:23` | matches §11 |
| 5 | Overlay 025 battle pacing | 275 `func_ov025_*` symbols under `src/Combat/Overlay_25/`, incl. `func_ov025_021e2c34` | confirms §11's handler attribution |
| 6 | ARM9/ARM7 IPC init | `src/NitroSDK/IPC.cpp:55` `InitializeInterProcessorCommunication`, `:127` `IsIPCCommandHandlerRegistered`; 9 IPC-named functions | matches M2-211/M2-212 |
| 7 | VRAM configuration | `include/Graphics/itcm/VRAMStaging.h`, `include/NitroSDK/LoadToVRAM.h`, `src/NitroSDK/TextureVRAMAllocation.cpp:59`; 218 VRAM-named symbols | reference only, unverified against the image |
| 8 | Graphics init / render entry | `src/NitroSDK/Graphics3D/*`, `src/NitroSDK/TextureVRAMAllocation.cpp` | reference only |
| 9 | BIOS services | `include/NitroSDK/BiosData.h` (`CartridgeHeader::…`); 13 `OS_`-prefixed hits | no BIOS SWI table in the tree |
| 10 | NitroSDK filesystem | `src/NitroSDK/Filesystem/CardReadManager.cpp` (`IPCCommand11Proc`); **no `FS_*` API names** in this decomp | limitation, not a failure |

An independent check that the data is real: `references` on `SetGameSpeed`
returns 6 sites (the header declaration plus two overlay-0 functions), and
`calls` reports 3 incoming callers — the same overlay-0 functions the §11
analysis reached by hand.

## Efficiency measurement

Measured on this host, one query per process, ready USA index:

| Query class | Wall time | Tool calls |
|---|---:|---|
| `functions` / `symbols` / `definition` / `references` / `calls` / `returns` | 24.5–29.0 s (12 samples) | 1 |
| `files` | 0.6 s | 1 |
| `text` | 3.0 s | 1 |
| `constants` | 3.5 s | 1 |

The ~27 s is clangd loading 13,517 shards at startup; the CLI has no warm
daemon and this project does not modify it.

### With/without on three representative tasks

Each task was solved both ways against the same USA tree on 2026-12-07, counting
assistant tool calls to reach the answer (a search counts once, each file read
counts once) and bytes of output consumed.

| Task | Without the server | With `dq9-code` |
|---|---|---|
| **T1.** Which functions call `GameState::SetGameSpeed`, and in which module? | `rg -n SetGameSpeed`: **1 call, 1.3 s, 758 B**, 6 lines — 4 call sites in 3 functions plus the definition and declaration | `calls GameTime.cpp 25 17`: **1 call, 27.6 s**, 3 caller functions with 4 sites, no declaration noise |
| **T2.** Which code reads `Object3D::animationTime_`? | `rg -n animationTime_`: **1 call, 1.2 s, 2,913 B**, 24 lines — 23 uses plus the declaration | `symbols` + `references --exclude-declaration`: **2 calls, 44.2 s, 3,405 B**, 22 uses |
| **T3.** What fields does the object returned by `GameState::GetInstance` have? | `rg` the class, then read the header: **2 calls, ~3 s, ~2 KB**, 30 fields across two reads (the class spans more than one screen) | `returns 'GameState::GetInstance*'`: **1 call, 24.2 s, 3,050 B**, 30 fields with file/line/column |

Accuracy check, T2: the server returned 22 of the 23 real uses. The missing one
is `src/Combat/Overlay_9/ov009_021853a0.cpp:2687`
(`var3->SetCurrentAnimationTime(var2->animationTime_)`), a translation unit
clangd did not resolve for that access. T1 matched `rg` exactly (3 functions,
4 sites); T3 matched the header exactly.

Result: **one of the three tasks improved** (T3: one call instead of two, with
exact field locations, at 8x the latency). T1 tied on calls and was 21x slower;
T2 was both slower and one reference short. So the server does not deliver a
general efficiency win on this workload, and it must not be presented as one.

Adoption verdict: **installed and kept as a conditional aid**, used when the
question is about types/return records or declaration-versus-use resolution and
the answer needs locations rather than text. For name, field and constant scans
`rg` stays the primary tool, and every server result that feeds a code change is
checked against `rg` or `symbols.txt`.

First application (same day): the reset gate's stop at `unmapped io:
addr=0x0801FFFE` was named by one query (`symbols func_020d135c`) plus reading
one file. `src/NitroSDK/Main/func_020d135c.cpp:47` is the card-header validity
check: it compares the mirrored header at `0x027FFC30` with `0x08000000`, and
for a non-DSi header byte (`0xB2 != 0x96`) compares the mirrored halfword with
`*(u16*)0x0801FFFE`, setting a failure flag on mismatch. That is a genuine
128 KiB-window read, so M2-220's fix is to size the window to the ROM, not to
special-case the address. That fix was then implemented and verified in the
same batch: the window is now the whole ROM, the gate passes at 600,262
instructions on both sides, and the stop moved on to `0xFFFF0020` (M2-221).

## Security and licensing notes

- Inspected before execution: 13 files in the minimal zip, plain Python
  (`dq9-code.py`, `configure.py`, `clangd23.py`, `portable_cache.py`,
  `sandbox_mode.py`, install scripts, docs). No obfuscation, no network access
  at query time, no writes outside its own directory. `clangd23.py` downloads
  only the official clangd archive and verifies its SHA-256 before extraction.
- `install.sh` / `install.cmd` install packages with `apt`/`sudo` or WinGet;
  they were **not** used. Dependencies were installed per-user instead
  (`pip install --user`, official ripgrep ZIP with a verified digest).
- The source tree is decompiled game code and lives only under `.tools/`
  (git-ignored). Nothing from it is committed, uploaded or shipped; the
  shipping application does not link or read it.
- The tool is a research accelerator, not a correctness oracle: decompiled
  bodies can be inaccurate, symbol names may be inferred, boundaries may be
  incomplete, and indirect calls can be missing. Consequential findings are
  verified against the owner's image before code changes, as usual.
