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

The owner's USA copy is identified (`YDQE`). The overlay table is parsed by
`tools/dqixoverlay.py`; see `docs/re/OVERLAY_TABLE.md` for the hashes and
counts. `tools/dqixrom.py` prints the header facts; it does not extract.

## Layout (from DQ9Recompiled `game.toml`, Europe)

| Item | Value |
|---|---|
| ARM9 ROM offset / entry / load | `0x00004000` / `0x02000800` / `0x02000000` |
| ARM9 compressed / decompressed | `0x0009BD08` / `0x000F2E60` |
| ARM7 ROM offset / entry / size | `0x001E2400` / `0x02380000` / `0x00028FC4` |
| ARM7 image | shared SDK image, byte-identical in USA/EUR/JPN (`a662d5c6…`, 167,876 B); JPN offset `0x001D9E00` — see ARM7_IMAGE.md |
| ARM9 overlays | 35 table entries (ids 0-34); the “31 banks” label is the large-overlay subset |
| Save | 64 KiB EEPROM, raw image |

Treat as leads: the owner's revision may differ. CTR-015 verifies them.

**Resolved count:** the owner's table at header `0x50` has 35 entries (1120
bytes / 32), ids 0-34. Four entries (7, 18, 22, 32) are only 0x20 bytes, so
the “31 overlays” status string is a large-overlay subset label, not a second
table count. DQ9Recompiled's `overlay_count = 35` agrees with the dump. See
`docs/re/OVERLAY_TABLE.md`.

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
3. produce an overlay/FAT inventory (CTR-015/CTR-028);
4. record counts and hashes here, link the local artifact paths, and keep the
   content out of git.
