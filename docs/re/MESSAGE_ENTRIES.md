# `message_entries` (bookshelf, `hondana`) container

Status: **verified-host, static image evidence plus the record shapes read
from the local dump** (2026-12-03). Depends: CTR-038. No game data is
included here; only names, addresses, sizes, counts and field ranges.

## Question and answer

The open CTR-038 question was: which loader opens the 35 `message_entries`
files, and what is the `htana` container? Answer, with the earlier "no name"
bounded result now resolved:

**There is no dedicated `htana` loader in the ARM9, and no `htana` string in
the ARM9 image at all.** A scan of every printable run in the extracted
USA image (`build/tmp/extract-usa/arm9/arm9.bin`, 994,912 bytes, SHA-1
`c7bd3a50…`) for `htana` and `hatena` finds **0 matches**. The bookshelf's real name is **`hondana`**
(本棚, "bookshelf"): the ARM9 holds the directory name `bin/hondana/` at
`0x020EF896`, and the shelf files live in `data/scenario/htana<L>.gp2` (the
wiki's `htana` is an abbreviation of *hondana*).

## The directory table and the generic path builder

`0x020EF8A4` is a table of `data/` directory names, indexed by a byte at
offset `+51` of a 0x44-byte (68-byte) descriptor record:

| index | name | address |
|---|---|---|
| 0 | `ani/` | `0x020EF7DE` |
| 1 | `bin/` | `0x020EF7D4` |
| 2 | `bin/encount/` | `0x020EF87C` |
| 3 | `bin/flditem/` | `0x020EF889` |
| 4 | **`bin/hondana/`** | `0x020EF896` |
| 5 | `bin/menu/` | `0x020EF830` |
| 6 | `bin/tbox/` | `0x020EF83A` |
| 7 | `chara/` | `0x020EF802` |
| 8 | `chara_sub/` | `0x020EF864` |
| 9 | `effect/` | `0x020EF81E` |
| 10 | `enemy/` | `0x020EF810` |

`func_0202F760` (ARM9) is the generic builder:

```
200f760: push {r3, lr}
200f764: str  r0, [sp]
200f768: ldrb r3, [r0, #51]        @ the category byte
200f76c: ldr  r2, [pc, #24]        @ 0x202f78c -> 0x020EF8A4
200f770: mov  r0, r1                @ destination buffer
200f774: ldr  r3, [r2, r3, lsl #2]  @ table[category]
200f778: ldr  r1, [pc, #16]         @ 0x202f790 -> 0x020EF908 "%s%s%s"
200f77c: ldr  r2, [pc, #16]         @ 0x202f794 -> 0x020EF90F "data/"
200f780: bl   0x2003ce8             @ sprintf(dst, "%s%s%s", "data/", dir, name)
200f784: mov  r0, #1
200f788: pop  {r3, pc}
```

Strings: `"%s%s%s"` at `0x020EF908`, `"data/"` at `0x020EF90F`. Callers of
`0x0202F760` are `0x0202FF74`, `0x02030018` and `0x020303D4`; each walks
`BackgroundLoader::Task` entries (stride 0x44) and builds one path per task.
This is a **generic category path builder** (`Task::GetFullFilename`), not a
bookshelf-specific one; the record layout is below.

## The container and its files

The FNT has only `data/scenario/htana<L>.gp2`, seven archives (FAT 7003–7009)
for `C, D, H, M, R, S, X`; the owner's extraction of `htanaC.gp2` holds five
language files, `htanaC_{de,en,es,fr,it}.bin`. There is **no `data/bin/hondana/`
file or directory entry in the USA FNT** even though the name is in the table,
so that entry is a category mapping rather than a present USA directory. The
`0x66`-record loader seen in `func_0208d860`/`func_020d7870` is for
`btl_qmes`/related message archives, not the shelf.

## The `0x44` record is a load task, not a map descriptor

The earlier note called the `0x44` records "descriptor records". They are
`BackgroundLoader::Task` entries — queued file-load tasks. The matched
header `include/Filesystem/BackgroundLoader.h` and the disassembly agree:

| offset | field | evidence |
|---|---|---|
| `+0x00` | `char outerFilename_[0x18]` | the builder's third `%s` — `str r0,[sp]` at `0x0202F764` saves the record pointer as the stack argument |
| `+0x18` | `char innerFilename_[0x18]` | `0x02030034` passes `r5+0x18` to the inner-name compare |
| `+0x30` | `short taskID_` | `ldrsh r4,[r5,#0x30]` is the value `GetLoadedFileByName` returns |
| `+0x32` | `status_:4` / `type_:4` | `ldrsb r0,[r5,#0x32]` shifted `lsl #28` / `asr #28` |
| `+0x33` | `containerDirectoryIndex_` | the builder's `ldrb r3,[r0,#51]` |
| `+0x34` | `SafeAllocator* externalAllocator_` | source only |
| `+0x38` | `void* pFileData` | `ldreq r0,[r5,#0x38]` (complete-task out pointer) |
| `+0x3c` | `unsigned fileLengthOrOverlayID_` | `ldreq r0,[r5,#0x3c]` (out length) |
| `+0x40` | `scratchAlloc_ { firstWord_, numWords_ }` | source only |

The in-image symbols name the caller: `_ZN16BackgroundLoader19GetLoadedFile\
ByNameEPKcPPvPj` at `0x0202FF34`, size `0xA4` (symbols line 1041). It loops
`queuedTasks_` (manager `+0x128`, count `+0x124`), calls `func_0202F760` on
each task to build its full path, `strcmp`s that with the requested name
(`bl 0x02004070`) and returns the task's `taskID_`. The neighbouring
function at `0x0202FFD8` is the archive form (`GetLoadedFileInArchive`): it
builds the outer path and also compares `innerFilename_`. A third caller at
`0x020303D4` is the by-ID form, comparing `ldrsh r1,[r0,#0x30]` with a task
ID.

## How a task becomes `data/scenario/htana<L>.gp2`

`Task::GetFullFilename` is exactly the builder, from the matched source
(`src/Filesystem/BackgroundLoader.cpp:63`):

```
sprintf(out, "%s%s%s", "data/", data_020ef8a4[containerDirectoryIndex_],
        outerFilename_);
```

`QueueFileTask` (`:185`) does the inverse: it normalises `\` to `/`, finds
`"data/"`, walks the category table until one entry is a prefix of the rest,
then stores `containerDirectoryIndex_ = index` and copies the remainder into
`outerFilename_`. So the record is produced from a caller-supplied full path.

Category indices (table at `0x020EF8A4`): **21 = `scenario/`**
(`0x020EF826`), 4 = `bin/hondana/` (`0x020EF896`), 15 = `map/`, 19 =
`pack_lv5/`. A task queued with `filename = "data/scenario/htana<L>.gp2"`
therefore has `containerDirectoryIndex_ = 21` and
`outerFilename_ = "htana<L>.gp2"`, and its inner file is
`"htana<L>_<LG>.bin"` (`StringReplaceLanguageTag` substitutes the five
global languages at queue time). That is the whole selection rule.

**Bounded, not guessed:** no `htan`, `hona`, `tana`, `%c.gp2`, `%s.gp2` or
`scenario/%s` literal exists in the pinned ARM9 (0 hits each), and neither
pinned source checkout references the shelf archive. So the caller that
queues that exact name is outside the pinned image (an overlay or runtime
data), and because the record has **no map/plane field** (`+0x30` is only a
task ID), the per-map letter is chosen by that caller and cannot be
resolved statically here. The wiki's letter→map mapping is therefore still
unmatched to a code path; what is proven is the exact record, field, load
site and path rule a caller must use.

## The `0x66` record is a count in every message bank

The local dump (135 message-bank files under `dqix-gp2`) answers the shape
question for all four families: every message-bank file holds **exactly one
`0x66` instruction**, its parameter is a single integer, and that integer
equals the number of `0x67` records in the same file. No second `0x66`, no
string parameter, no exception:

| family | files | `0x66` | value | equals the `0x67` count |
|---|---|---|---|---|
| `btl_qmes` | 5 | 1 × `i` | 195 | 5/5 |
| `cmt*` | 120 | 1 × `i` | 8..181 | 120/120 |
| `str_ol` | 5 | 1 × `i` | 148 | 5/5 |
| `questmsg` | 5 | 1 × `i` | 203 | 5/5 |
| **total** | **135** | 135 × `i` | 8..203 (19 distinct) | **135/135** |

The `0x67` shape has no variance inside a family either (6,585 records):

| family | records | signature | roles | measured |
|---|---|---|---|---|
| `btl_qmes` | 975 | `iis` | quest, message id, text | quest 0..198 (110 distinct); id 0..19,800 (195 distinct); text always set |
| `cmt*` | 3,855 | `iss` | id, male text, female text | id 11..12,510 (771 distinct); male null in 10; female always set |
| `str_ol` | 740 | `is` | story page, text | page 1..1,000 (148 distinct); text always set |
| `questmsg` | 1,015 | `issssssssssss` | 1 int + 12 strings | int 0..255 (186 distinct); nulls below |

So `0x66` is the bank's entry count in every message table; the `0x64`/`0x65`
date fields of the earlier audit are separate records in these files, not
`0x66` parameters. That closes the per-bank `0x66` shape which
`SCRIPT_OPCODES.md` still listed as open. `--shapes` over the 170 message
files reports 950 `0x66` records: the 135 bank counts above plus the 815
shelf records below.

## The `questmsg` record shape

All 1,015 records (203 per language file, five languages) are **one integer
and twelve strings** (`issssssssssss`, 13 parameters). The integer spans
0..255 with 186 distinct values. The twelve strings' null counts, combined
over the five files, are 35, 95, 95, 755, 890, 970, 995, 1,015, 1,010, 915,
95 and 615 for indices 1..12 (1,497 per file, 7,485 in total). Index 8 is
null in every record; index 9 is set in only 5. No record has 14 parameters,
so the extra slot the earlier note asked about does not exist in the data.
The shape is closed; which string is which is not proven here, so the
parameter names stay as recorded.

## The shelf's `0x66` records (field ranges)

815 records in the 35 `htana<L>_<LG>.bin` files (7 archives × 5 languages,
4..51 records per file) all start with **four integers and three strings**
(`iiiisss`), and the 290 that teach recipes add 3..12 more integers. The
roles follow the Bookshelves page; the numbers are measured by `--shapes`,
which groups them by signature so two families never mix:

| signature | records | map | bookcase | book type | recipe book |
|---|---|---|---|---|---|
| `iiiisss` | 525 | 0..50,406 (42 distinct) | 0..18 (19 distinct) | 0 | 0 |
| `iiiisssiii` | 15 | 408..50,406 | 0..2 | 1 | 2..43 |
| `iiiisssiiii` | 25 | 1,312..50,406 | 0..3 | 1 | 13..48 |
| `iiiisssiiiii` | 80 | 203..50,406 | 0..12 | 1 | 1..53 |
| `iiiisssiiiiii` | 110 | 203..50,406 | 0..9 | 1 | 4..54 |
| `iiiisssiiiiiii` | 10 | 4,202..7,804 | 0..1 | 1 | 7..38 |
| `iiiisssiiiiiiii` | 15 | 8,302..16,000 | 0..2 | 1 | 40..55 |
| `iiiisssiiiiiiiii` | 30 | 408..5,704 | 0..10 | 1 | 5..35 |
| `iiiisssiiiiiiiiiiii` | 5 | 1,302 | 0 | 1 | 3 |

So the 525 seven-word records are exactly the plain books (book type 0, no
recipes) and the 290 longer records are the recipe books (book type 1, 3..12
recipe ids). Every recipe id stays inside `Alchemy`'s 1..470 table (the
highest reported is 470), and the three texts split the same way: `text 1`
and `text 2` are null in exactly the 525 plain books, while `text 0` is null
in 40 of them (485 set).

## The queueing call site: bounded negative

The caller that queues the shelf task is **in no pinned source and in no
scanned code image as a literal**. What was searched, and where:

- the extracted USA ARM9 image (`build/tmp/extract-usa/arm9/arm9.bin`,
  994,912 B):
  `htana` 0, `hondana` 1 (the `bin/hondana/` category string at file offset
  `0xEF896`), `scenario/` 11 (the directory names of the category table),
  `%c.gp2` 0, `%s.gp2` 0, `scenario/%s` 0, `htan`/`hona`/`tana` 0;
- every pinned source checkout (matching and decomp, ARM9 and the matched
  overlay sources): `htana`/`hondana` appear only in `wiki/Bookshelves.md`,
  and the matching tree's `src` holds **0** `scenario/` literals, so the
  overlay sources that build these names are not part of it.

`BackgroundLoader::QueueFileTask` (`src/Filesystem/BackgroundLoader.cpp:185`)
requires the caller's full path to start with `data/` and to match one of the
category prefixes (`bin/hondana/` is index 4, `scenario/` is 21). Since no
code image or matched source contains the shelf word, the caller composes the
name from a runtime value (a letter index into a table or a script string),
which no literal search can reach.

**Bound:** the scan covers the decompressed ARM9 image and every pinned
source, including the matched overlay sources. It does **not** cover the 35
overlay *binaries* at runtime: the ROM is not in this workspace, so overlay
data strings were searched through their matched sources only. That makes the
negative bounded rather than closed.

## What this proves and what is still open

Proven: no `htana` literal exists in ARM9, in any pinned source or in the
matched overlay sources; the shelf's name is `hondana` and it appears as a
directory-category entry; shelf files are the
`data/scenario/htana<L>.gp2` archives holding five per-language `.bin` files;
the `0x44` record is a `BackgroundLoader::Task`, and the shelf archive is
selected by a task whose `outerFilename_` is `htana<L>.gp2` with
`containerDirectoryIndex_ = 21` (`scenario/`) and an inner
`htana<L>_<LG>.bin`; every message bank's `0x66` is its entry count with no
exception, and its `0x67` shape has no variance; the shelf's `0x66` records
have the field ranges above and their recipe ids stay inside 1..470.
Open: the queueing call site that supplies the letter (bounded: outside the
pinned sources and the ARM9 image, and the overlay binaries are not in this
workspace), and which of the `questmsg` strings is which.

## Reproduce

```
# scan the pinned image for a name (prints offsets, not contents)
python3 - <<'PY'
import re
data = open('/tmp/ctr016/arm9.bin', 'rb').read()
for m in re.finditer(rb'[\x20-\x7e]{4,}', data):
    s = m.group(0)
    if re.search(rb'htana|hatena', s, re.I):
        print(hex(m.start()), s[:80])
PY

# the FNT side (owner dump, local only)
python3 tools/dqixfs.py --list <dump.nds> | grep -E 'hondana|scenario/htana'

# record shapes over the extracted tree (numbers only, never text)
python3 tools/dqixscript.py --dir <extracted>/data/scenario --shapes
```
