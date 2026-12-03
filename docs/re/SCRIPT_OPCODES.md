# Script tags observed in `data/scenario`

Updated 2026-12-03: the opcode tables and quest accessors are quoted from
the pinned matching C (`references/dqix-matching`, commit
`c60dbc1ef592`). Counts below are from the owner's USA dump
(2026-12-02), over the extracted `data/scenario` tree: 43,395 files, all
parse with 0 failures. Counts come from `tools/dqixopcodes.py`, which prints
type letters and counts only, never string contents.

## What these files are

The `.bin` files are `Script` command files: `Script::FileHeader` followed by
records of a `u16` tag, a `u8` parameter count, two type bits per parameter,
then the parameters (0 = string offset into the data section, 1 = int,
2 = float). The same container carries unrelated tables, so **a tag's meaning
is per table family** — in code, per `Script::OpcodeLookupEntry` table (see
"Opcode namespace" below). In talk files, tag `0x0002` carries one string; in the
920 `dbg_quest` tables it carries a second string holding a map id.

| family | files | how it is recognised |
|---|---:|---|
| talk | 42,305 | only tags 1/2/4/5, at most one string each |
| talk_debug_quest | 920 | same tags, but tag 2 has two strings |
| message_bank | 135 | tags `0x64`-`0x67`; `0x66` is one int and `0x67` holds entries |
| message_entries | 35 | tags `0x64`-`0x66`; `0x66` holds entry records (`htana*`) |

## Opcode namespace

The numeric tag is a `Script::OpcodeLookupEntry` opcode. `include/Resource/Script.h`
line 30 defines `{ int opcode; OpcodeProc proc; }`; `Script::SetOpcodeLookup`
(`src/Resource/Script.cpp:33`) counts entries until `opcode == 0` and
bubble-sorts the table, and `Script::LookupOpcode` (`:200`) binary-searches
it. A file is run by `Script::Load` (`:76`) + `Script::Execute` with one
bank's table, so a number has no meaning outside its table. Four independent
tables prove it, all giving the same two numbers different handlers:

- `bcfgScriptOpcodes` (`src/Resource/BCFG.cpp:97`): `0x64` ->
  `BCFGScript_Opcode_64`, `0x65` -> `BCFGScript_Opcode_65`.
- `s_lightingOpcodes` (`src/Graphics/LightingInfo.cpp:184`): `0x64` ->
  `LightingScript_DeclareAdvancedLighting`, `0x65` ->
  `LightingScript_Nop`.
- `effectScriptOpcodes` (`src/Graphics/AtmosphericEffect.cpp:272`): `0x64` ->
  `EffectScript_SetScrollSpeed`, `0x65` -> `EffectScript_SetScrollFlags`.
- Lootable container (`src/World/LootableContainer.cpp:137` and `:285`):
  `0x64`/`0x65` -> `Loot_Opcode_64`/`Loot_Opcode_65`.

The message-bank tables fit the same shape. `references/dqix-matching`
`src/Combat/Main/func_0208d860.cpp` shows the loader builds a
`Script`, calls `Initialize`, `SetOpcodeLookup(data_020f121c)`, `Load` and
`Execute`; `func_020d7870.cpp` does the same with `data_020f2308`. Relocations
confirm the entry layout and the `{0}` sentinel: `data_020f121c` procs at
`0x020f1220`/`0x020f1228`/`0x020f1230`/`0x020f1238` ->
`func_0208d540`/`func_0208d548`/`func_0208d550`/`func_0208d594`; the next
entry (`0x020f123c`/`0x020f1240`) has no function-pointer relocation, and
the counter requires an `opcode == 0` entry, so that slot is the terminator
candidate (the zero itself is image data, not read here); `data_020f2308` procs at
`0x020f230c`/`0x020f2314`/`0x020f231c`/`0x020f2324` ->
`func_020d773c`/`func_020d7744`/`func_020d774c`/`func_020d7754`. The opcodes
themselves are image data and are not re-derived from these checkouts; the
`0x64`-`0x67` numbers are the previously recorded table values.

## Tags

| tag | uses | name | parameters | evidence |
|---:|---:|---|---|---|
| `0x0001` | 80,450 | `talk.substage_line` | `stage_lo, stage_hi [, time], label, text` | wiki: Character-Dialogue tag 1 handler (USA code) |
| `0x0002` | 99,160 | `talk.quest_line` | `quest, state_test [, time], label, text` | wiki: Character-Dialogue tag 2 handler |
| `0x0004` | 12,810 | `talk.multiplayer_line` | `stage_lo, stage_hi [, time], label, text` | wiki: tag 4, multiplayer variant |
| `0x0005` | 6,250 | `talk.hp_line` | `stage_lo, stage_hi [, time], label, text` | wiki: tag 5, HP-gated variant of tag 1 |
| `0x0064` | 170 | `metadata.field_64` | `value` | **inferred shape, not code**: one of two date-like strings; the two message-bank tables map it to an 8-byte stub, but other banks give the same number real handlers, so it is not metadata |
| `0x0065` | 170 | `metadata.field_65` | `value` | **inferred shape, not code**: the other date-like string; same per-bank caveat as `0x64` |
| `0x0066` (bank) | 135 | `message.count` | `count` | **observed**: equals the number of `0x67` entries in 135/135 files |
| `0x0066` (entries) | 815 | `bookshelf.entry` | `map, bookcase, book_type, recipe_book, text0, text1, text2 [, recipe0..]` | wiki: Bookshelves loader (USA code); no USA loader found here to confirm |
| `0x0067` | 6,585 | `message.entry` | `quest, message_id, text` (`iis`); `page, text` (`is`); `id, male_text, female_text` (`iss`); `quest, name, offer, progress1..progress7, value10, clear, hint` (`issssssssssss`) | **code**: `btl_qmes` loader names `data/scenario/btl_qmes.gp2`; quest filter and message lookup; `str_ol` story page; `cmt*` text selected by sex; `questmsg` slots from the quest accessors |

**0x64/0x65 handling.** Both message-bank tables are generic Script opcode
tables whose two entries happen to be no-ops, not date handlers:

- `data_020f121c`, installed by `func_0208d860` at `0x0208d8e8`, maps
  `0x64 -> func_0208d540`, `0x65 -> func_0208d548`, `0x66 -> func_0208d550`,
  `0x67 -> func_0208d594`. The first two handlers are `mov r0,#1; bx lr`.
- `data_020f2308`, installed by the `btl_qmes` loader `func_020d7870`, maps
  `0x64 -> func_020d773c`, `0x65 -> func_020d7744`, `0x66 -> func_020d774c`,
  `0x67 -> func_020d7754`. The first three handlers are `mov r0,#1; bx lr`.

No code reads the `0x64`/`0x65` strings: the two stubs return 1 and never
`ToInt`/`ToString` their parameter, while `0x66` -> `func_0208d550` and
`0x67` -> `func_0208d594` do read their parameters (`ToInt`/`ToString`). The
numbers are per-table; a shape audit of all 170 message files
finds one 6-digit value and one 19-character value in every file:

- 165 files: `0x64` is six ASCII digits that parse as `YYMMDD`; `0x65` is
  `YYYY/MM/DD HH:MM:SS`.
- 5 `questmsg` files: the order is reversed (`0x64` timestamp, `0x65`
  six-digit date).
- All 170 six-digit values parse as `%y%m%d`; all 170 19-character values
  parse as `%Y/%m/%d %H:%M:%S`. Values differ between language copies.

That is enough to reject the old `metadata.version` / `metadata.date` labels:
the tags do not have a fixed version/date role, and the code never interprets
them. The names stay neutral until a reader is found.

Measured signatures:

| tag | signatures |
|---|---|
| `0x0001` | `iiis` 71,785 · `iiiis` 8,665 |
| `0x0002` | `iiis` 88,695 · `iiiss` 8,525 · `iiiis` 1,735 · `iiiiss` 205 |
| `0x0004` | `iiis` 10,835 · `iiiis` 1,975 |
| `0x0005` | `iiis` 5,565 · `iiiis` 685 |
| `0x0064` | `s` 170 |
| `0x0065` | `s` 170 |
| `0x0066` bank | `i` 135 |
| `0x0066` entries | `iiiisss` 525 · `iiiisssiiiiii` 110 · `iiiisssiiiii` 80 · six longer forms |
| `0x0067` | `iss` 3,855 · `issssssssssss` 1,015 · `iis` 975 · `is` 740 |

The `time` slot exists only in the five-value form, where the wiki's tag 1
and 2 handlers read a third number as "0 = any time, otherwise night".

## Message tables

The 170 files are 34 directories of five language copies. They split by tag
set, and tag `0x0066` means different things in each half:

- **`message_bank`** (135 files: `btl_qmes`, `cmt*`, `questmsg`, `str_ol`) —
  `0x64`/`0x65` header date-like strings, `0x66` one integer, `0x67` entry
  records. In all 135 files that integer equals the number of `0x67` records
  (0 mismatches), so it is the record count. The two header tags are ignored
  by the known loaders; see above.
- **`message_entries`** (35 files: `htanaC/D/H/M/R/S/X`) — no `0x67`; the
  `0x66` records are bookshelves: `map, bookcase, book_type, recipe_book,
  text0, text1, text2` and then the recipes taught. All 525 seven-word
  records are plain books (`book_type` 0, `recipe_book` 0, `text1`/`text2`
  NULL); the 290 longer records are recipe books (`book_type` 1, book number
  4-55, both texts non-NULL) whose trailing values are recipe ids 1-470.
  Map ids repeat and bookcase numbers restart (`50101/0`, `50101/1`,
  `50102/0`). The same six-digit/date and timestamp-shaped headers are present,
  but no `htana` loader was identified.

`0x67` payloads differ by table:

- `btl_qmes` — `iis`: `(quest, message_id, text)`, e.g. `(152, 15200, …)`
  and `(33, 3301, …)`. The file is identified directly: overlay 23's loader
  (`func_ov023_021f2e6c`) passes the decompressed USA overlay's strings at
  `0x021fe2ca` and `0x021fe2e5` to `QueueLoadFileInGP2`, and they read
  `data/scenario/btl_qmes.gp2` and `btl_qmes_<LG>.bin`; `<LG>` is replaced by
  the language tag. Its quest-battle end path fills a filter with the accepted
  quests, then loads that table through `func_020d7870`. Its `0x67` handler
  `func_020d7754` keeps only records whose first integer is in that filter and
  stores the first integer beside the second and the text. `func_020d794c`
  then looks a message up by the second integer alone, which the quest-battle
  script supplies. The five extracted copies each have 195 records, with
  quest numbers 0-198 and a unique `message_id`.
- `cmt*` — `iss`: `(id, male_text, female_text)`. `func_ov008_02185dc0`
  loads the comment file, then calls `LoadStringById_02072928(..., sex)`,
  where the handler skips `sex` strings before taking one. Sex 0 therefore
  reads the first string (male) and sex 1 the second (female), confirming the
  order. Of 3,855 records, 3,180 have byte-identical strings (gender-neutral
  lines); the 675 that differ mostly swap masculine for feminine forms
  (`un` -> `una`, `ein` -> `eine`, `stato` -> `stata`), with occasional
  localisation rewrites.
- `str_ol` — `is`: `(page, text)`. `func_ov004_0216aaec` reads
  `GetStoryProgress_0201081c` and passes it to `FindStringInList_02072a68`
  on menu object `0x192`'s string list; the wiki identifies that resource as
  `str_ol`. The 148 pages are 1-148 (no 137) plus 1000, the multiplayer
  variant.
- `questmsg` — `issssssssssss`: `(quest, name, offer, progress1..progress7,
  value10, clear, hint)`. `func_0208d9e8` returns slot 0,   `func_0208da00` slot 1, `func_0208da18` cases 1-8 return slots 2-9, `func_0208dac4` slot 10
  and `func_0208dadc` slot 11. `func_0208bf78` uses them as name, offer,
  progress, clear and hint in that order. The matching source
  (`src/Combat/Main/func_0208da18.cpp`) shows the selector directly:
  `switch (arg2)` has only cases 1-8, each returning
  `((int*)var1->unknown_c_)[arg2-1]`, and every other value (0 and 9+)
  hits `default` and returns 0. Its only producer
  (`func_0209618c.cpp`) returns `unknown_1_3_`, bits 11-13 of the accepted
  quest record (0-7), on the one call at `0x0208c3c4`. **Slot 9 is therefore
  unreachable twice over:** the producer cannot produce case 8, and the
  accessor has no case above 8 at all (`unknown_c_[8]` is never read). Case 0
  is unreachable too. This is proven from the accessor source, not only from
  the call-site mapping.

## Not established

- `0x64`/`0x65`: the two message-bank handlers ignore both, and the values
  are two date-like shapes whose order is reversed in `questmsg`. Their exact
  meaning remains unknown. The data disproves a fixed version/date pairing; no
  code reader was found. The matching C makes the structural half explicit:
  the numbers are per-table opcodes (`0x64`/`0x65` are real commands in BCFG,
  lighting, effects and loot), so they cannot be a global metadata role.
- `htana`/bookshelf loader: **resolved as far as the image proves it — no
  dedicated ARM9 loader literal.** A full printable-run scan of the pinned
  decompressed USA image finds **no `htana` or `hatena` string at all**. The
  real name is `hondana`: `bin/hondana/` sits at `0x020EF896` in the
  directory table at `0x020EF8A4` (index 4 of `+51` of a 0x44-byte record),
  and the generic builder `func_0202F760` formats
  `sprintf(dst, "%s%s%s", "data/", table[byte+51], name)` (`"%s%s%s"` at
  `0x020EF908`, `"data/"` at `0x020EF90F`; callers `0x0202FF74`,
  `0x02030018`, `0x020303D4`). The shelf archives themselves are
  `data/scenario/htana<L>.gp2` (FAT 7003-7009, seven letters) with five
  language files each; the USA FNT has no `data/bin/hondana/` entry. See
  `docs/re/MESSAGE_ENTRIES.md`. What remains open is which descriptor
  record selects the archive (the per-map first-letter mapping). The only
  `htana` matches in `references/` are `wiki/Bookshelves.md` and binary recipe data,
  not a loader name. The wiki fixes the container
  (`data/scenario/htana<L>.gp2` > `htana<L>_<lang>.bin`) and says it is "run
  as a script", so the loader must be a `Script::Load`/`Execute` caller with
  a bank-specific table, but which function builds that name cannot be read
  from source names or relocations. The candidate table `0x020f1258`
  (`func_0208df20` -> `func_0208dc84`) is not it: its handler reads six
  fields and filters by a party-skill list; overlay 13 calls it at
  `0x0218748c`. The seven-field `0x66` bookshelf record still has no
  identified loader. Resolving it needs the data-section string label (the
  ROM's `htana` format) matched to a PC-relative load, which these
  checkouts do not carry.
- `questmsg` slot 9 (`value10`): the USA relocation tables contain only one
  `func_0208da18` call, from `func_0208bf78` at `0x0208c3d4`. Its index comes
  from `func_0209618c`, called at `0x0208c3c4`, which returns a 3-bit field
  (0-7). `func_0208da18` maps argument 1-8 to slots 2-9, so case 8 (slot 9)
  is unreachable on this path. A raw ARM9 scan found no literal pointer to
  `0x0208da18`; no other caller is proven. No overlay relocation references
  it either.
- The `dbg_quest` second string looks like a map id in the inspected samples;
  that has not been proven for all 8,730 two-string tag-2 records.
- Whether any tag outside these eight is used by files not in this slice.

## Reproduce

```
python tools/dqixopcodes.py --dir <extracted data/scenario>
python tools/dqixopcodes.py --dir <extracted data/scenario> --json
```

The `0x64`/`0x65` and `questmsg` findings above were checked with:

```
grep -R 'data_020f121c\|data_020f2308\|func_020d7870' references/dqix-matching
grep -R 'to:0x0208da18\|to:0x0209618c' references/dqix-matching/config/usa references/dqix-decomp/config/usa
grep -R 'func_0208da18\|func_0209618c\|func_0208bf78' references/dqix-matching/src
# 2026-12-03: accessor switch and opcode tables from the matching C
grep -R 'func_0208da18\|func_0209618c\|data_020f121c\|data_020f2308' references/dqix-matching/src
grep -n 'to:0x0208da18\|to:0x0209618c\|to:0x0208d860' references/dqix-matching/config/usa/arm9/relocs.txt
grep -n 'to:0x0208d540\|to:0x0208d548\|to:0x020d773c\|to:0x020f1248' references/dqix-matching/config/usa/arm9/relocs.txt
grep -R 'OpcodeLookupEntry\|SetOpcodeLookup' references/dqix-matching/include/Resource/Script.h references/dqix-matching/src/Resource/Script.cpp
```

The shape audit used the local `dqix-gp2` tree only; it printed lengths and
format classes, never string contents. `tools/dqixscript.py` records each
instruction's type signature and owns the shared file/directory/ROM loader
used by both CLIs; `tools/dqixopcodes.py` aggregates per (family, tag) and
falls back to `value0..` names when a signature does not match the family's
documented shape.

## References

- `DQIX/wiki` @ `35ff9d3ef01a` — Character-Dialogue, Accolades, Quests,
  Tagged-Data-Table, Bookshelves (no licence file in the checkout;
  documentation only).
- `DQIX/dqix-script-disasm` @ `a3a5e9d0b813` — MIT; the container layout and
  the warning that tags are reused across script types.
- `DQIX/dqix-decomp` @ `6bc290369117` — Unlicense; `Script::FileHeader`,
  parameter types, and the handler-registration design.
- `ZevyaDev/dqix-decomp` branch `decomp-matching` @ `c60dbc1ef592` —
  matching C used for the loader/accessor evidence above; research only.
