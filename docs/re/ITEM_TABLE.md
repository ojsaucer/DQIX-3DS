# Item names and item ids

Status: **verified-host** for the name table, the id space, the category
records' head/record shape and the save's bag ids (2026-12-04). Depends:
CTR-060, CTR-052. Only counts, offsets, sizes and hashes are here; names
are not, and the tables stay in the ignored `build/tmp/prm/` tree.

The layout was read from the local dump and cross-checked against the
reference wiki (`references/wiki/Items.md`, read-only). The name text is
game data and never enters a tracked file.

## The name table — `itemname/itemname_<lang>.nat`

Extracted from `data/prm/itemname.gp2` by
`tools/dqixgpc.py --only data/prm --extract build/tmp/prm`.

| offset | size | type | meaning |
|---|---|---|---|
| `+0x00` | 2 | `u16` | record count — 1,178 in English |
| `+0x02` | 2 | `u16` | changes by language; not established |
| `+0x04` | 16 × count | records | below |
| then | | strings | NUL-terminated, offsets count from the smallest offset |

Each record is four words: **singular-name offset, plural-name offset,
grammar word, the item's id**. The singular runs from its offset to its
plural's offset (the byte before it is the NUL); the plural is
NUL-terminated from its own offset. An offset of 0 belongs to the one
empty record, so the text starts at `+0x04 + 16 × count`.

- USA `itemname_en.nat`: 56,756 B, SHA-1
  `edf6ae4d99ca554065e704e47b435355ad486b00`; count 1,178, records at
  `+0x04`, text at `+0x49A4`; ids `0x2F8A..0x5712` (sparse), every id
  once; 1,069 singular names and 1,111 plural names decode (the rest are
  empty).
- **66 records** have their plural offset **below** their singular offset
  (the constant `801`): their plural name is **shared** with another
  record. Nothing is special about their singulars.
- Record 0 is id `0x2F8A` (the wiki's first helm record), and
  `0x55F0..0x55F4` are the tools table's first five records — the wiki's
  order matches the cartridge's, record for record.

## The category tables — `itemdt_<c>_<lang>.nat`

One table per category (`a` gloves, `b` body, `d` accessories, `h` helms,
`l` footwear, `s` shields, `t` tools, `u` legwear, `w` weapons) plus the
combined `itemdt_<lang>.nat`. A 32-byte head, then 32-byte records; in a
record word 0 holds the two action numbers, the low 16 bits of word 1 are
**the item's id**, its high 16 bits the selling price, and the low 16 bits
of word 2 the asking-price code (0xFFFF/0xFFFE/0xFFFD/0xFFFC scale the
price word — inference of the wiki, not re-checked here).

English tables from the same extraction:

| table | entries | ids | SHA-1 |
|---|---|---|---|
| `itemdt_en` (combined) | 1,423 | `0x03E2..0x5712` | `b870cab1…` |
| `itemdt_a_en` | 78 | `0x3A98..0x3BC3` | `c0c14501…` |
| `itemdt_b_en` | 183 | `0x32C8..0x35E2` | `c157af41…` |
| `itemdt_d_en` | 52 | `0x4650..0x4687` | `44c1e8f7…` |
| `itemdt_h_en` | 132 | `0x2F8A..0x3275` | `18465bd2…` |
| `itemdt_l_en` | 101 | `0x42C3..0x440D` | `9c8536b2…` |
| `itemdt_s_en` | 45 | `0x5208..0x5395` | `b31fb10c…` |
| `itemdt_t_en` | 234 | `0x55F0..0x5712` | `acb3d4a0…` |
| `itemdt_u_en` | 85 | `0x3EDD..0x4006` | `02e50a13…` |
| `itemdt_w_en` | 268 | `0x4A6A..0x51B6` | `dd6e3d8d…` |

The head's `u32` at `+0x00` carries the count in its low 16 bits
(`0x800000EA` for 234 tools); every record's id is nonzero and no table
repeats one, which is what `tools/dqixitem.py` checks.

## The bag — item ids directly

The save's slot area at data-block `+0x1D68` (slot `+0x1DF0`, 152 slots,
`docs/re/SAVE_FORMAT.md`) holds `0xFFFF` for an empty slot or **the item
id itself: there is no base**. `0x55F0` is the tools table's first record,
so a slot reads straight off the name table.

Across the 91 local saves (731 live slots) **all 731 resolve to a name**
and cover **91 distinct ids**; the two values that did not resolve before
(`0x5607`, `0x5636`) are ids with no record in the name table, not a
different base. A bag slot is therefore named as `itemname[value]`, and
`tools/dqixitem.py --save <image>` does exactly that.

## Where the evidence comes from

- Name records, ids and the shared plurals: `itemname_en.nat` itself, the
  66 records and the record 0/`0x55F0` anchors above.
- The category layout, prices and actions: the reference wiki
  (`references/wiki/Items.md`), read-only; the counts, ids and hashes were
  re-read from the local tables here.
- Bag ids: 91 local saves, 731 live slots, 731 named.

## Not established

- The name table's second `u16`, the grammar word's exact meaning, and the
  `+0x0A` run (sort position, counting numbers, icon) inside a record.
- Which record word the seller price and the asking code scale by, and
  why.
- The rarity field, the remaining stat words and the used-by bits — the
  wiki carries them, this page does not re-check them.
- The 99 categories' ids with no name record (`0x5607`, `0x5636` among
  them) and why the id space is sparse.
