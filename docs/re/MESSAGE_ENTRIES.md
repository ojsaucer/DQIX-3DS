# `message_entries` (bookshelf, `hondana`) container

Status: **verified-host, static image evidence only** (2026-12-03). Depends:
CTR-038. No game data is included here; only names, addresses and sizes.

## Question and answer

The open CTR-038 question was: which loader opens the 35 `message_entries`
files, and what is the `htana` container? Answer, with the earlier "no name"
bounded result now resolved:

**There is no dedicated `htana` loader in the ARM9, and no `htana` string in
the ARM9 image at all.** A scan of every printable run in the pinned
decompressed USA image (`0x02000000`, 1,000,984 bytes) for `htana` and
`hatena` finds **0 matches**. The bookshelf's real name is **`hondana`**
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

## What this proves and what is still open

Proven: no `htana` literal exists in ARM9; the shelf's name is `hondana` and
it appears as a directory-category entry; shelf files are the
`data/scenario/htana<L>.gp2` archives holding five per-language `.bin` files;
the `0x44` record is a `BackgroundLoader::Task`, and the shelf archive is
selected by a task whose `outerFilename_` is `htana<L>.gp2` with
`containerDirectoryIndex_ = 21` (`scenario/`) and an inner
`htana<L>_<LG>.bin`.
Open: the queueing call site that supplies the letter (outside the pinned
ARM9 and sources), and the same per-bank `0x66` record shape noted in
`SCRIPT_OPCODES.md`.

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
```
