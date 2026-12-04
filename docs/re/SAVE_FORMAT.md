# Save image (`DRAGON QUEST IX`) — structure and checksums

Status: **verified-host** (2026-12-03) for the container and the checksum
geometry, against the owner's corpus of 85 legitimate saves (USA dump). The
data block has a structural field map and, since 2026-12-03, named fields
from a controlled save pair (the character records, level, experience and
gold). Three header fields remain unknown, and what is still undecoded is
marked below.

The corpus stays local in the git-ignored `testdata/` tree — 85 files, every
one 65,536 B. No save bytes, slot tag or file name are copied here: this page
records counts, offsets, sizes and hashes only.

The 2 × 32,768-byte split and the first two CRC windows are documented by
`birabittoh/DQ9Recompiled` (MIT; `references/DQ9Recompiled/scripts/
convert_save.py`). This page confirms them on all 85 files and adds the third
window and the header record. No code was copied: `tools/dqixsave.py` was
written for this repository.

## Image

| Offset | Length | Role | Status |
|---|---|---|---|
| `0x00000` | 32,768 B | slot 0 | observed |
| `0x08000` | 32,768 B | slot 1 | observed |

## Slot

| Offset | Length | Role | Status |
|---|---|---|---|
| `0x0000` | 16 B | marker `DRAGON QUEST IX` + NUL; `0xFF` × 16 while the slot is not current | proven |
| `0x0010` | 4 B | CRC-32 of `0x0014..0x0024` | proven |
| `0x0014` | 16 B | header record (below) | fields unknown |
| `0x0024` | 4 B | CRC-32 of `0x0028..0x0084` | inferred |
| `0x0028` | 92 B | reserved block, zero in every corpus file | observed |
| `0x0084` | 4 B | CRC-32 of `0x0088..0x6FE4` | proven |
| `0x0088` | 28,508 B | save data (field map below) | structure observed |
| `0x6FE4` | 16 B | reserved block, zero in every corpus file | observed |
| `0x6FF4` | 4,108 B | `0xFF` padding to the slot end | observed |

Checksum: the standard CRC-32 (reflected polynomial `0xEDB88320`, initial and
final XOR `0xFFFFFFFF`), stored little-endian — zlib's `crc32`, the same
algorithm as the reference's routine.

## Header record (`0x0014..0x0024`)

| Offset | Length | Role | Status |
|---|---|---|---|
| `0x0014` | 2 B | `0x0100` in all 85 files | observed |
| `0x0016` | 2 B | 5 distinct values across the corpus | unknown |
| `0x0018` | 8 B | one constant ASCII tag + NUL in all 85 files (value not recorded here) | observed |
| `0x0020` | 4 B | 26 distinct values; reads as floats `0.0`–`390.4` | unknown |

## Data block (`0x0088..0x6FE4`, 28,508 B)

Status: **observed** structure (2026-12-03) over all 85 images, and named
fields from a controlled save pair (below); values are counts for this
corpus, not guarantees for the format.

| Property | Count |
|---|---|
| varying bytes | 9,833 of 28,508 (34.5%) |
| constant bytes | 18,675 |
| varying runs | 1,560 |
| never-varying runs | 1,938 (204 of them 8 B or more) |
| single-value runs of 8 B or more | 204 (every listed constant run is one value across the corpus) |
| distinct data blocks | 53 of 85 (largest group 12 images, then 6, then 4; 40 occur once) |
| bytes with exactly two values | 9,014, in 932 different two-value patterns (no single split explains them) |
| text-style runs | 68 distinct (start, length) pairs |
| bit changes | 37,920 of 228,064 bits vary |

The longest single-value runs (one repeated byte in every save), relative to
the data block:

| Offset | Length | Value |
|---|---|---|
| `+0x11E0` | 2,860 B | `0x00` |
| `+0x5B0F` | 757 B | `0x00` |
| `+0x69FA` | 578 B | `0x00` |
| `+0x1FB8` | 408 B | `0xFF` |
| `+0x3CB2` | 290 B | `0x00` |
| `+0x224A` | 230 B | `0xFF` |
| `+0x2440` | 208 B | `0xFF` |
| `+0x2754` | 204 B | `0x00` |
| `+0x017C`, `+0x03B8`, `+0x05F4`, `+0x0830` | 192 B each | `0xFF` |
| `+0x0291` | 191 B | `0x00` |
| `+0x04CD` | 188 B | `0x00` |

Runs split at a byte-value change, so every reported constant run is one
byte value across the corpus. The 192-byte `0xFF` fills at `+0x017C`,
`+0x03B8` and `+0x05F4` are each preceded by a one-byte constant below the
8-byte threshold (`0x10` at `+0x017B`, `0x0F` at `+0x03B7` and `+0x05F3`,
one value in all 85 images), which is why those fills start one byte later.

Text-style runs are NUL-terminated runs of bytes in `0x20..0x3F` at least 2
long. Their alphabet uses 31 of those 32 values, i.e. one 32-symbol alphabet's
worth rather than the spread of letter codes over `0x20..0x7E`, so they do not
read as ASCII. UTF-16 is ruled out too: exactly one 4-character ASCII + NUL
run occurs in the 85 images (`+0x3B3A`, one image), which is indistinguishable
from byte coincidence. Four runs sit at fixed offsets in 84 of the 85 images
and take 2 distinct values in the corpus:

| Offset | Length | Images | Distinct |
|---|---|---|---|
| `+0x013F` | 6 | 84/85 | 2 |
| `+0x037B` | 9 | 84/85 | 2 |
| `+0x05B9` | 7 | 84/85 | 2 |
| `+0x07F7` | 2 | 84/85 | 2 |

One more text-style run, `+0x354C` (2 B), appears in 55 of 85 images with 32
distinct values; it is not named.

### Inferred, not established

- The four fixed runs are the character records' names: `inferred` from the
  corpus alone, and confirmed by the named records below, where the name sits
  at record `+0x140` as glyph codes, NUL-terminated. The map cut each name at
  its first code outside `0x20..0x3F`, so the runs are shorter than the names.
- 26,286 bits are clear in the first image and set in the last in file-name
  order; 24,969 of those never clear again (5,442 bits go the other way).
  Those are `inferred` progressive unlock/seen bits, not any specific flag.
  This rests on the file names being play order: the 84 numbered images are
  named for successive main-story points, and the 85th records a long final
  session. No file name is copied into this repository.
- The long `0x00` and `0xFF` fills are reserved or unwritten space; their
  contents are not interpreted, and the uniform stretches are not proven to
  be separate fields rather than one field with a repeated value.

### Named from a controlled pair (2026-12-03)

Three saves were taken from one baseline (`016 - Arrival in Coffinwell`),
each changing exactly one thing: one shop purchase, one item moved into the
bag, and one level-up battle. All six images pass `--verify`; they stay
local in the ignored `testdata/save-pairs/` tree and are never committed.
Only offsets, widths and deltas are recorded here.

The layout is not guessed: it is the persistent character record documented
by the reference wiki (`references/wiki/Party.md`), and every offset below
lands where that page puts it. Offsets here are **relative to the data
block** (the block begins at slot `+0x0088`).

| Offset | Size | Field | Pair | Delta |
|---|---|---|---|---|
| `+k·0x23C + 0x02 + v` | 1 | level, record k, vocation v | level | +1 |
| `+k·0x23C + 0x1C + 4·v` | 4 | experience, record k, vocation v | level | +1,050 |
| `+0x2C30` | 3 | gold | gold | −40 |
| `+0x1D12` | 8 × 2 | list A, `0xFFFF` empty | item | one entry emptied |
| `+0x1D68` | 152 × 2 | the bag, `0xFFFF` empty, first free `+0x1D70` | gold/item | item written |

- **Character records** fill `+0x0000..+0x1D0C` as thirteen records of
  `0x23C` bytes. Each holds thirteen level bytes at `+0x02`, thirteen
  experience words at `+0x1C`, the current vocation at `+0x50` and its held
  bit at `+0x54`, the skill-point pool at `+0xF4` and the tree points at
  `+0xF6..+0x110`, and the name at `+0x140`. In the baseline the first four
  records carry exactly one bit in `+0x54`, and it is the bit of their
  `+0x50` vocation; the last nine are empty (level bytes 0, no name).
- **The level pair**: the current vocation's level byte gains 1 and its
  experience word gains 1,050; the same record's pool at `+0xF4` drops to 0
  while two tree bytes rise by the same total (inferred: the points were
  spent after the level-up). The stats at `+0x14C..+0x15F` (fourteen 10-bit
  fields) move by 1 or 2, consistent with the level-up's gains (inferred).
- **The four fixed text runs are these names.** A name is one glyph code per
  byte, NUL-terminated, `0xFF` a space, at record `+0x140` (so `+0x0140`,
  `+0x037C`, `+0x05B8` and `+0x07F4`). The map's window `0x20..0x3F` cut each
  name at its first code outside it, which is why the runs are shorter and
  shifted by a byte or two (`+0x013F` 6 B, `+0x037B` 9 B, `+0x05B9` 7 B,
  `+0x07F7` 2 B).
- **Gold** is a 3-byte little-endian value at `+0x2C30` (a 32-bit word whose
  top byte is zero in every image): the shop pair lowers it by 40, and the
  item and level pairs leave it byte-identical. Every corpus image holds the
  same value there — the corpus looks save-edited, at the game's cap with
  whole level thresholds (inferred) — so the pair, not the corpus, is the
  evidence.
- **Item entries** are 2 bytes, `0xFFFF` empty, in fixed-size tables: a
  three-`u16` header at `+0x1D0C`, list A of 8 entries at `+0x1D12..+0x1D21`
  (live entries then a `0xFFFF` tail that always fills the eight), zeros to
  `+0x1D66`, and the bag: 152 entries from `+0x1D68..+0x1E96` (live then a
  `0xFFFF` tail = 152 in every image, 0-12 live; every bag value has high
  byte `0x56`). The 90 images (84 corpus + the six pair files) hold one
  list A each, so which character owns it is not determined, and
  `woodus_393hrs.sav` uses another layout (item area `+0x1C84`), so it is
  excluded from these counts. Moving one item clears its list A slot to
  `0xFFFF` and writes the same value into the bag's first free slot; buying
  one writes it into that slot. The two entries differ by 14.
- **The numbering is not decoded.** An additive base is plausible from the
  values alone, but no single offset lands a documented item number on an
  observed entry — each candidate fits one and misses another — and the
  documented numbers are the items' actions, not their ids. The entry carries
  the item identity; neither its base nor its id space is recorded (OA-015).
- **Header:** `+0x16` differs between the three pairs and `+0x20` only in the
  level pair, so both are session state; neither is decoded. The container
  and both CRC windows are untouched in all three pairs.

### Not decoded

The item numbering behind an entry and list A's owner, the three-`u16` header
at `+0x1D0C`, the records' per-vocation sub-record (`+0x58..+0xF3`) and its
stats and equipment blocks, and the quest-flag and story-progress layouts.
Play time, money and progress are not in the corpus as separable fields:
every corpus save differs in many things at once.

## Checks

| Check | Result |
|---|---|
| marker in slot 0 | 85/85 |
| marker in slot 1 | 0/85 (`0xFF` × 16) |
| header CRC `0x10` | 85/85 slot 0, 85/85 slot 1 |
| data CRC `0x84` | 85/85 slot 0, 85/85 slot 1 |
| reserved CRC `0x24` | 85/85 both slots (inferred; the covered block is zero) |
| `0x6FE4..0x6FF4` zero | 85/85 both slots |
| `0x6FF4..0x8000` `0xFF` | 85/85 both slots |
| data last byte `0x6FE3` non-zero | 85/85 slot 0 |

## Slot 1

Slot 1 verifies by all three CRCs in all 85 files, but its marker bytes are
blank (`0xFF` × 16). Compared from `0x0010` on, 53/85 slot 1 copies equal
their slot 0 exactly and 32/85 differ. The closest corpus match for one
differing slot 1 was another save's slot 0, and it was not exact (148 bytes
differed), so whether the game keeps its previous or next save there is
**not proven**. What is proven: the marker decides which slot is current,
since the CRCs alone accept both.

## Proven vs unknown

- Proven: image size, slot size, marker, the two CRC windows, the algorithm.
- Inferred: the `0x24` field is the CRC-32 of the 92-byte zero block (every
  corpus file has that block zero, so a constant would look the same).
- Observed constants without a role: `0x0014` = `0x0100`, one tag value, two
  zero blocks, the `0xFF` padding.
- Unknown: the item numbering behind an item entry, the records'
  per-vocation sub-record, the `0x0016` and `0x0020` fields, why a valid
  slot 1 exists with a blank marker, and whether the tag names a save file or
  a slot.

## Reader

`tools/dqixsave.py` prints the structure only (tags as hex, never save data),
`--verify` checks the two proven windows of every slot with a marker,
`--copy OUT` writes a byte-identical image and refuses a destination inside
the repository, and `--copy OUT --reseal` rewrites the two proven CRC fields
only. Its test corrupts a stored CRC, reseals, and gets the original bytes
back; another test corrupts a data byte to show a reseal covers the new data.

`--map DIR` builds the field map above across every `*.sav` in a directory
(at least two images): the varying runs, the constant fills of 8 B or more,
the text-style runs seen in half the images or more, and the one-way bit
count. It writes nothing, previews at most 4 bytes of a non-text run, and
refuses to scan the repository or one of its parents. `--json` prints the map
as JSON; `--verify`, `--copy` and `--reseal` apply to one image and are
refused with `--map`. `--pair BASE CHANGE` diffs the current slot's data
block of two images and prints only the runs that differ, as offsets
relative to the data block, with each run's length and, for 8 B or fewer,
the value and its signed delta; a text-style run prints no value, and both
images must parse, carry the marker and pass the two proven CRC windows. Its
tests cover run detection and boundaries, the 8 B constant cut-off, fill
values, text runs, preview suppression, the one-way bit count, the
two-image and directory errors, the flag refusals, that the map writes
nothing, and the pair diff, its text-run suppression and its refusals.

```sh
python tools/dqixsave.py "<save>.sav"
python tools/dqixsave.py "<save>.sav" --verify
python tools/dqixsave.py "<save>.sav" --copy /tmp/save-copy.sav
python tools/dqixsave.py "<save>.sav" --copy /tmp/save-resealed.sav --reseal
python tools/dqixsave.py --map /tmp/saves
python tools/dqixsave.py --map /tmp/saves --json
python tools/dqixsave.py --pair "<before>.sav" "<after>.sav"
python -m unittest discover -s tools/tests -p 'test_dqixsave.py' -v
```

Corpus sweep — every file must print `verify        PASS`:

```sh
for f in testdata/dq9-tools/saves/*.sav; do
    python tools/dqixsave.py "$f" --verify || exit 1
done
```

Field map over the local corpus:

```sh
python tools/dqixsave.py --map testdata/dq9-tools/saves | head -7
```

A wrapper (`.duc`, `.dsv`, padded `.sav`) has to be reduced to the 65,536
bytes after the marker before this reader, exactly as the reference converter
does; the reader itself takes the raw image.

## Next

Byte-identical read/write is proven, the data block has a structural field
map, and the character records, level, experience, gold and an item entry are
named from a controlled pair; `--pair BASE CHANGE` repeats that single-datum
analysis on any two images, and `tools/tests/test_save_pairs.py` locks the
decoded offsets (skipping when the local pairs are absent). What remains for
CTR-052 is the item numbering behind an entry — the values sit in a 0x78-wide
window but no additive offset fits the documented numbers, so it needs the
item table locally (OA-015) — then the records' per-vocation sub-record and
per-stat fields, and the quest-flag and story-progress layouts; the region
overlay-table diff follows. All of it is host-side only; nothing here is
`verified-hardware`.
