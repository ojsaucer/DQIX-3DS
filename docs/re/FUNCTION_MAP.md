# DQIX function map

Status: **skeleton**. No ROM-derived symbols are stored in this repository.
This file records what can be known without the dump and what must be
generated locally.

## Identity

| Region | Game code | SHA-1 |
|---|---|---|
| Europe | `YDQP` | `ff761d349709f329c8ac4bd0023fdce21861e8a1` |
| USA | `YDQE` | `c7c3014c237900c8281289b8bc76a781969b6278` |
| Japan | `YDQJ` | `4b219246c06343ad56cedfb183ea3bd737776eda` |

Unknown until OA-001: revision, cartridge size, exact overlay count for the
owner's copy. `tools/dqixrom.py` prints the header facts; it does not extract.

## Layout (from DQ9Recompiled `game.toml`, Europe)

| Item | Value |
|---|---|
| ARM9 ROM offset / entry / load | `0x00004000` / `0x02000800` / `0x02000000` |
| ARM9 compressed / decompressed | `0x0009BD08` / `0x000F4618` |
| ARM7 ROM offset / entry / size | `0x001E2400` / `0x02380000` / `0x00028FC4` |
| ARM9 overlays | 35 in `game.toml`; the same project's README says 31 banks — see note below |
| Save | 64 KiB EEPROM, raw image |

Treat as leads: the owner's revision may differ. CTR-015 verifies them.

**Known source disagreement:** DQ9Recompiled's `game.toml` declares
`overlay_count = 35`, while its README describes "31 overlays" in the
static-scan bank status. The difference is likely bank grouping versus overlay
entries. Do not pick a number before reading the owner's overlay table.

## Known subsystems (from the decompilation tree)

Names only, for planning; implementations are not copied:

- `Resource/Script` — the game's scripting system (used by world objects and
  atmospheric effects), with a separate disassembler project.
- `NitroSDK/Filesystem` — card reads, overlay filesystem management, file
  accessors.
- `NitroSDK/TouchScreen`, `NitroSDK/VRAM`, `Input/Input`.
- `Combat`, `World`, `Graphics`, `Grotto`, `GameState`, `Memory`.
- Overlays named by the decompilation: 6 (alchemy pot), 8 (battle records),
  14 (bestiary).

## What the port needs from this map

| Need | Source | Status |
|---|---|---|
| Stable function boundaries for hooks | dqix-decomp config (local) | not generated |
| Overlay load/unload entry points | decomp + dump analysis | unknown |
| Frame boundary / VBlank wait sites | decomp + trace | unknown |
| Input poll site | decomp + trace | unknown |
| Save routine and checksum | decomp + save diff | unknown |
| Model/animation draw entry | Graphics subsystem | unknown |

## Local artifact policy

Generated maps, symbol dumps and disassembly belong in the git-ignored
`generated/` tree. Only counts, hashes and non-reconstructive notes may be
committed. Do not paste game code into public services (decomp.me, godbolt) —
these are copyrighted fragments.

## Update procedure

When the owner supplies the dump:
1. `python3 tools/dqixrom.py <rom> --json > generated/rominfo.json`
2. build the decompilation config locally with its tooling;
3. produce an overlay/FAT inventory (CTR-015);
4. record counts and hashes here, link the local artifact paths, and keep the
   content out of git.
