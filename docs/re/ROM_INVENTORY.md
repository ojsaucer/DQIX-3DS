# ROM inventory — owner dumps (USA `YDQE`, EUR `YDQP`, JPN `YDQJ`)

Produced 2026-12-02 by the owner on their own PC with
`python tools\dqixfs.py "<dump>" --summary`. Only this text left the machine;
no file contents, and no full path listing, were shared.

- Dump SHA-1: `c7c3014c237900c8281289b8bc76a781969b6278` (pinned USA reference)
- Structural fingerprint: `670ab88c0d20ddbb83457831daab01370ae226cc323f7b315d5f2d9095b0f614`
- 7,481 named files in 23 directories; 35 overlays, all compressed
- Overlay RAM + BSS: `0x2ff260` (~3.0 MiB)
- Named bytes: `0xf233d41` (~242 MiB); header `total_used`: `0xd7e0da1`
  (~216 MiB); file size: `0x10000000` (256 MiB)

## Directories as reported

| Path | Files | Bytes |
|---|---:|---:|
| `/` (whole tree) | 7,481 | `0xf233d41` |
| `data` | 7,480 | `0xf150d05` |
| `data/ani` | 1,434 | `0x55a9bb` |
| `data/bin` | 120 | `0x18df58` |
| `data/chara` | 263 | `0x11e478` |
| `data/chara_sub` | 405 | `0x707c48` |
| `data/effect` | 1,430 | `0x15d0a57` |
| `data/enemy` | 26 | `0x745e8` |
| `data/event` | 528 | `0x2cb520` |
| `data/event_lv5` | 565 | `0x5a5d98` |
| `data/evspt_lv5` | 168 | `0x16b914` |
| `data/map` | 1,386 | `0x2fd3934` |
| `data/menu` | 80 | `0x2de450` |
| `data/movie` | 7 | `0xa741e4` |
| `data/pack` | 1 | `0x130818` |
| `data/pack_lv5` | 12 | `0x1a81cf9` |
| `data/prm` | 60 | `0x2255fb` |
| `data/scenario` | 983 | `0x24d0e30` |
| `data/skill` | 3 | `0x2e2cc` |
| `data/sound` | 7 | `0x42166f7` |
| `data/tmap` | 2 | `0xd4c0` |
| `dwc` | 1 | `0xe303c` |

One directory deeper than depth 2 was omitted by `--summary` (local `--list`
has it).

## Types by size

`gp2` 1,671 files / `0x48a5434`; `sdat` 3 / `0x41fa3c0`; `chr` 2,683 /
`0x23dfffc`; `ambl` 681 / `0x1acf05c`; `amdj` 669 / `0x14c3b80`; `mods` 6 /
`0xa74064`; `spr` 1,300 / `0x2c3b66`; `pac` 126 / `0x237134`; `bin` 162 /
`0x218cdc`; `stb` 46 / `0x154020`.

## Size anomaly resolved (2026-12-02)

Second owner run: `coverage 0xf233d41 unique, 0x0 overlapped`; `fat 7516
entries, 35 without a name` (exactly the overlays); `past hdr 62 files beyond
0xd7e0da1; max end 0xf5f7c3c`, still below the 256 MiB file size.

So the extents are disjoint and inside the image, and the header's `total_used`
field is simply not authoritative for this dump. Treat `max end` / file size as
the boundary and `total_used` as a hint only. Extraction may proceed.

## Extraction

`tools/dqixextract.py` writes files byte-exactly to a chosen local directory and
records a manifest (path, FAT id, ROM offset, size, SHA-256) bound to the dump's
SHA-1. It never uploads or prints contents. The manifest is the record that lets
a later step prove it used the same bytes without moving them.

## `data/scenario` composition (probed 2026-12-02)

| Format | Files | Notes |
|---|---:|---|
| `GPC2` (`.gp2`) | 791 | Level-5 archive; table + names are compressed blocks |
| `NARC` | 76 | standard Nitro archive; reader implemented (`dqixnarc.py`) |
| `SB2\0` (`.stb`) | 33 | no public spec; probe-only until evidence arrives |
| small `.bin` / `.npc` | 83 + 74 | first u32 is count-like (83/83 for `.bin`) |

All 983 files are 4-byte aligned; median size `0x27d0`, max `0x81044`. The
aggregate field stats are dominated by the magics, which is why format-aware
tools are needed. One `.pac` and one `.nsarc` are also present.

GPC2 aggregate: **791 archives**, **43,510 entries**, 5 to 430 per archive
(median 20), entry sizes `0x40`–`0x277a0`, **35,940,660 stored → 78,664,522
expanded (0.46)**, methods 34,683 LZ10 / 7,044 RLE / 1,783 `huffman8`, no
raw-entry archives.

`--verify` decoded **all 43,510 entries with 0 failures**, which validates LZ10,
RLE and Huffman8 against real data. `D06G0.gp2` and `X04P0.gp2` are `0x1C`-byte
archives with a zero count and empty table/name blocks: valid empty archives,
not parse errors.

## Decoded `data/scenario` entries

| Format | Entries | Matches |
|---|---:|---|
| `Script` (`.bin`) | 43,395 | `Script::FileHeader` (4 u32; data offset 16-byte aligned, 0xFF padding) |
| `StringList` NAT (`.nat`) | 115 | `StringList::NATData` (control bitfield + 8-byte table) |

This is the dialogue/script surface. NAT is parsed by `tools/dqixnat.py` and
Script by `tools/dqixscript.py`, which now parses all 43,395 scripts with 0
failures on the extracted tree; string contents are referenced, not decoded.

## NARC and SB2 status

`tools/dqixnarc.py` reads the 76 NARCs (BTAF/BTNF/GMIF, FNT tree with numeric
fallback) and reports entries, sizes and named coverage; the owner's aggregate
run is pending. The 33 `SB2\0` files now have a **container/table** parser in
`tools/dqixsb2.py` (header, bounds, alignment, duplicate ids, distinct entry
offset); no bytecode reader is claimed. The data-region encoding still has no
public specification, so `dqixprobe.py --ext stb` gathers only structural
fields. Guessing payload semantics is explicitly out of scope.

## Planning notes

- `data/sound` (one 66 MiB `sdat` family) and `data/map` (`gp2`, 76 MiB) are the
  two largest consumers; neither is needed for the first playable slice.
- `data/scenario` + `data/event*` (~55 MiB) is the text/quest surface and the
  first candidate for M2 work, because it is data-driven and testable.
- 35 overlays all compressed: decompression (BLZ) is a prerequisite for any
  overlay code path.
- Nominal card size is 256 MiB; ~30 MiB is unused/padding once the anomaly is
  resolved.

## Three-region identity (2026-12-03, local `roms/`)

All three dumps were identified here with `tools/dqixrom.py`; only metadata
is recorded.

| Region | Code | SHA-1 | ARM9 size | ARM7 offset |
|---|---|---|---|---|
| USA | `YDQE` | `c7c3014c…` (pinned) | `0x9BCF4` | `0x001E2400` |
| Europe | `YDQP` | `ff761d34…` | `0x9BD08` | `0x001E2400` |
| Japan | `YDQJ` | `4b219246…` | `0x9BCF8` | `0x001D9E00` |

Each dump is 268,435,456 B (256 MiB). The ARM7 image is byte-identical in
all three (`a662d5c6…`, 167,876 B, `0x28FC4`), so ARM7 is the shared SDK
runtime; the ARM9 sizes differ.

## Overlay table across regions (2026-12-03)

`tools/dqixoverlay.py` on all three local dumps: 35 entries each, same order
and file ids; each table is 1,120 B at `0x09FE00` with a distinct SHA-256.

- USA↔EUR: 28 stored sizes differ by 20 B (compression padding); RAM
  addresses, RAM sizes, BSS and file ids match.
- USA↔JPN: all 35 RAM addresses shift by `+0x1780` (e.g. `+0x02153600`
  → `+0x02154D80`), 26 RAM sizes and 4 BSS sizes differ, and 29 stored
  sizes shrink (e.g. `123832 → 122476`).

So the table is region-stable in structure and identity, not byte-identical;
per-region addresses stay data, never constants.

## Item table is on the cartridge (2026-12-03)

`data/prm/` holds 60 files, including the item data itself: `itemdt.gp2`
and ten lettered variants, `itemname.gp2`, `iteminfo_<de|en|es|fr|it>.gp2`,
`item_tmn.gp2`, `itembtlprm.nat`, `item_fn_div.nat`, `itemsort.gp2` and
`itemexpl.gp2`. Sizes only (e.g. `itemdt.gp2` `0x39678`, `itemname.gp2`
`0x1FB54`). Item ids still need the record decode and save matching
(CTR-060); no owner-supplied table is needed.
