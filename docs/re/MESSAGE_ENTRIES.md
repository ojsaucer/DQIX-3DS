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
0x44-byte descriptor records (stride 0x44) and builds one path per record.
This is a **generic category loader**, not a bookshelf-specific one.

## The container and its files

The FNT has only `data/scenario/htana<L>.gp2`, seven archives (FAT 7003–7009)
for `C, D, H, M, R, S, X`; the owner's extraction of `htanaC.gp2` holds five
language files, `htanaC_{de,en,es,fr,it}.bin`. There is **no `data/bin/hondana/`
file or directory entry in the USA FNT** even though the name is in the table,
so that entry is a category mapping rather than a present USA directory. The
`0x66`-record loader seen in `func_0208d860`/`func_020d7870` is for
`btl_qmes`/related message archives, not the shelf.

## What this proves and what is still open

Proven: no `htana` literal exists in ARM9; the shelf's name is `hondana` and
it appears as a directory-category entry; shelf files are the
`data/scenario/htana<L>.gp2` archives holding five per-language `.bin` files.
Open: which descriptor record selects `htana<L>.gp2` (the per-map first-letter
mapping in the wiki is not matched to a code path yet), and the same per-bank
`0x66` record shape noted in `SCRIPT_OPCODES.md`. A code-side resolution
needs the shelf archive loader's name string, which is built, not literal.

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
