# ARM9 overlay table — USA dump

Status: **verified-host** by `tools/dqixoverlay.py` against the owner's USA
dump (`YDQE`, SHA-1 `c7c3014c237900c8281289b8bc76a781969b6278`). Only counts,
hashes, ids and size classes are recorded here; no overlay contents are
included.

## Header and table

| Item | Value |
|---|---|
| Header overlay-table offset (`0x50`) | `0x0009fe00` |
| Header overlay-table size (`0x54`) | `0x460` (1120 B) |
| Entry count (`size / 32`) | **35** |
| Raw table SHA-256 | `01cfc6e095b2e471c9e4e28f1edc73f3679e8df87b5f3cc2155a5c17eb8d8007` |
| Structural fingerprint | `d440ec01982d1e664f2c849dc8f2c2969322378f2d5e2191f23c9ec841b91309` |
| FAT entries | 7516 |
| Overlay file bytes (sum of extents) | `0x13fba8` B |
| RAM bytes (sum of `ram_size`) | `0x20dcc0` B |
| BSS bytes (sum of `bss_size`) | `0xf15a0` B |

The structural fingerprint is SHA-256 over the sorted
`id, ram, ram_size, bss_size, sinit_start, sinit_end, file_id, flags,
fat_start, fat_size` fields. The raw table hash covers the 1120 table bytes
only; neither hash includes an overlay file.

## Inventory

- Overlay ids are exactly **0–34**, each once.
- All **35/35** entries have the compressed flag (`bit 24`) and a stored-size
  field matching the resolved FAT extent.
- All **35** have a non-empty, word-aligned SInit range; the 35 ranges are
  pairwise disjoint. Zero/zero would be accepted as "no SInit".
- Six distinct load addresses are used: `0x021536e0`, `0x021842a0`,
  `0x0218b5a0`, `0x021d8a40`, `0x02200160`, `0x022a2180`.
- RAM sizes range from `0x20` to `0x4cd40` bytes.

| RAM-size class | Entries |
|---|---:|
| `<= 0x20` | 4 |
| `0x21..0x100` | 0 |
| `0x101..0x1000` | 5 |
| `0x1001..0x10000` | 15 |
| `> 0x10000` | 11 |

## The 35-vs-31 discrepancy

The table has **35 entries**, not 31. This is directly supported by the header
size (`0x460 / 32 = 35`), the unique ids `0..34`, and DQ9Recompiled's own
`game.toml`, which declares `overlay_count = 35` (line 127).

DQ9Recompiled's `game.toml` status string says `31 overlays` (line 9). No
pinned tooling filters the table to 31:

- `tools/prepare_dq9.py` iterates every entry from
  `rom.loadArm9Overlays()` and writes one bank input for each entry below
  `DS_MAIN_RAM_LIMIT = 0x02400000`; all 35 are below that limit.
- `tools/static_scan_dq9.py` reads every record in `overlays.json`; it has no
  count threshold.

The only grouping in this dump that produces 31 is excluding the four
`0x20`-byte entries: ids **7, 18, 22, 32**. That is `35 - 4 = 31` and is
consistent with a "large overlays only" bank label, but the status string does
not state that filter. Treat **31 as a stale/ambiguous bank-status label**, not
as the overlay-table count. The parser and this record use 35.

`tools/dqixfs.py` remains the general NitroFS/overlay reader. This validator
independently re-reads the 32-byte table and FAT extents so a bug in the
inventory path cannot silently validate itself; neither tool reads overlay
contents.

## Reproduce

```sh
python tools/dqixoverlay.py <dump.nds>
python tools/dqixoverlay.py <dump.nds> --json > <local-temp>/overlays.json
python tools/tests/test_overlay.py -v
```

The JSON output contains structural fields only; overlay contents are never
read or printed.
