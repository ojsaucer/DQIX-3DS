# `htana<L>` bookshelf (`hondana`) container

Status: **verified-host** (2026-12-04) for the container, its record shape,
the per-letter counts and the language parallelism. Text is not decoded here.
Depends: CTR-038 (`Script` bytecode), CTR-060 (unrelated item table).

No game data is included in this file: only names, offsets, sizes, counts
and hashes. The extracted containers stay in the ignored
`build/tmp/htana/` tree.

## Question and answer

Earlier notes bounded the shelf: there is no `htana` loader or `htana`
string in the pinned ARM9, the bookshelf's real name is `hondana`, the
`0x66`-record loader seen in `func_0208d860`/`func_020d7870` is for
`btl_qmes`/related message archives, and the queueing caller that picks the
map letter is outside the pinned image. This answers the remaining data-side
question: **a shelf file is an ordinary `Script` container**, not a third
container format. It carries two metadata instructions and one `0x66` record
per shelf entry.

## Extraction

`data/scenario/htana<L>.gp2` for C, D, H, M, R, S and X (FAT 7003–7009)
was parsed and extracted locally with `tools/dqixgpc.py` (7 archives, 35
entries, 312,656 B, every entry LZ10). The entries are
`htana<L>_<lang>.bin` for `de, en, es, fr, it`; 35 files in total.

Per-letter file sizes (`en`/`de` bounds; every language is in range):

| letter | entries | plain | recipe | size |
|---|---:|---:|---:|---|
| C | 21 | 13 | 8 | 7,344–8,608 |
| D | 16 | 11 | 5 | 5,568–6,448 |
| H | 10 | 6 | 4 | 5,600–6,576 |
| M | 51 | 23 | 28 | 26,784–31,520 |
| R | 43 | 35 | 8 | 5,968–6,880 |
| S | 4 | 1 | 3 | 2,432–2,864 |
| X | 18 | 16 | 2 | 3,216–3,664 |

USA `_en` digests (`SHA-1`): C `7e9e49db…`, D `555b105e…`, H `dd7181a8…`,
M `0d1af5bc…`, R `42a507f9…`, S `433ce006…`, X `17e68b82…`.

## Container layout

The header is the `Script::FileHeader` already documented in
`docs/re/ASSET_FORMATS.md`:

| offset | field | value in every file |
|---|---|---|
| `0x00` | `u32 numInstructions` | records + 2 |
| `0x04` | `u32 dataOffset` | 16-byte aligned, after the records |
| `0x08` | `u32 dataLength` | the three text slots of every entry |
| `0x0C` | `u32` (strings) | 0 |
| `0x10` | instructions | one `0x64`, one `0x65`, then `0x66` records |

`0x64` and `0x65` appear exactly once in each of the 35 files (the
metadata pair the message-bank tables also carry; their handlers are no-ops
and their meaning is not proven). No other tag appears.

## The `0x66` record is one shelf entry

Every record is `iiiisss` (four ints, three strings) or that signature plus
recipe ids (`ii`…). Measured across the 35 files:

| field | meaning | evidence |
|---|---|---|
| int 0 | map id | 3–26 distinct per letter; e.g. C `114…408`, D `7301…8703`, M `1110…2308`, R `0, 50101…50406` |
| int 1 | bookcase | 0-based, 0..18 per letter |
| int 2 | book type | only 0 and 1 (525 entries 0, 290 entries 1) |
| int 3 | recipe book | 0 for plain books, 1–55 otherwise |
| strings 0-2 | three text slots | 2,445 slots, 1,090 of them null |
| recipe ids | 1..470 | 345 per language (one `ii`… set per recipe book) |

Invariants hold in all 815 records of the 35 files: a book type 0 entry
has no recipe book and no recipe ids (525/525), and a book type 1 entry
has both (290/290). Every int is identical across the five languages of a
letter, so the language files differ only in their text bytes (and thus
their sizes and digests). Every `(map, bookcase)` pair is unique inside a
letter (21/21 C, 16/16 D, 10/10 H, 51/51 M, 43/43 R, 4/4 S, 18/18 X), and
the bookcase is a 0-based per-map index (C 0..7, D 0..3 and 11..18, M 0..12).

## Language parallelism

For every letter, the five files have the same instruction count, record
count, signatures, book types and every int, and the same recipe ids; the
tool checks this and reports `parallel True` for all seven letters. A
mismatch is a failure, not a translation difference.

## Open

- Text encoding and content: `Script` strings may be Shift-JIS-like (95
  of the reference strings are not UTF-8); they are deliberately not
  decoded here.
- The 1,090 null text slots: whether they mean "no text", an untranslated
  slot or a different language layout is not proven.
- `bookcase` semantics: it is a unique 0-based index per map, but what it
  indexes (a shelf slot) and why D skips 4–10 are not proven.
- The letter→map mapping (`C, D, H, M, R, S, X`): the caller that picks
  the letter is outside the pinned ARM9, so only the map ids inside each
  file are proven.
- `0x64`/`0x65` metadata: one each, no-op handlers; no role is proven.

Tool: `tools/dqixshelf.py` (reuses `tools/dqixscript.py`), tests in
`tools/tests/test_shelf.py` (9 host tests on synthetic containers); it
prints counts, offsets and digests, never text.
