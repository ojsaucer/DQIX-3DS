# Script tags observed in `data/scenario`

Updated 2026-12-02 from the owner's USA dump, over the extracted
`data/scenario` tree: 43,395 files, all parse with 0 failures. Counts come
from `tools/dqixopcodes.py`, which prints type letters and counts only, never
string contents.

## What these files are

The `.bin` files are `Script` command files: `Script::FileHeader` followed by
records of a `u16` tag, a `u8` parameter count, two type bits per parameter,
then the parameters (0 = string offset into the data section, 1 = int,
2 = float). The same container carries unrelated tables, so **a tag's meaning
is per table family**. In talk files, tag `0x0002` carries one string; in the
920 `dbg_quest` tables it carries a second string holding a map id.

| family | files | how it is recognised |
|---|---:|---|
| talk | 42,305 | only tags 1/2/4/5, at most one string each |
| talk_debug_quest | 920 | same tags, but tag 2 has two strings |
| message_bank | 135 | tags `0x64`-`0x67`; `0x66` is one int and `0x67` holds entries |
| message_entries | 35 | tags `0x64`-`0x66`; `0x66` holds entry records (`htana*`) |

## Tags

| tag | uses | name | parameters | evidence |
|---:|---:|---|---|---|
| `0x0001` | 80,450 | `talk.substage_line` | `stage_lo, stage_hi [, time], label, text` | wiki: Character-Dialogue tag 1 handler (USA code) |
| `0x0002` | 99,160 | `talk.quest_line` | `quest, state_test [, time], label, text` | wiki: Character-Dialogue tag 2 handler |
| `0x0004` | 12,810 | `talk.multiplayer_line` | `stage_lo, stage_hi [, time], label, text` | wiki: tag 4, multiplayer variant |
| `0x0005` | 6,250 | `talk.hp_line` | `stage_lo, stage_hi [, time], label, text` | wiki: tag 5, HP-gated variant of tag 1 |
| `0x0064` | 170 | `metadata.version` | `version` | **inferred**: Accolades tag table says 0x64 is a version; samples are 6-digit dates |
| `0x0065` | 170 | `metadata.date` | `date` | **inferred**: Accolades tag table says 0x65 is a date; samples are timestamps |
| `0x0066` (bank) | 135 | `message.count` | `count` | **observed**: equals the number of `0x67` entries in 135/135 files |
| `0x0066` (entries) | 815 | `message.entry` | `group, id, value2, value3, text, value5, value6` | **inferred**: group/id pairs like `50101/0`, `50102/0`; the two zero words are unread |
| `0x0067` | 6,585 | `message.entry` | `group, message_id, text` (`iis`); `id, text` (`is`); `id, male_text, female_text` (`iss`); `quest, name, value2..value12` (`issssssssssss`) | **inferred** from payloads; the `questmsg` form is documented by the wiki (quest + 12 strings) |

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
| `0x0066` entries | `iiiisss` 525 · `iiiisssiiiiii` 110 · `iiiisssiiiii` 80 · seven longer forms |
| `0x0067` | `iss` 3,855 · `issssssssssss` 1,015 · `iis` 975 · `is` 740 |

The `time` slot exists only in the five-value form, where the wiki's tag 1
and 2 handlers read a third number as "0 = any time, otherwise night".

## Message tables

The 170 files are 34 directories of five language copies. They split by tag
set, and tag `0x0066` means different things in each half:

- **`message_bank`** (135 files: `btl_qmes`, `cmt*`, `questmsg`, `str_ol`) —
  `0x64` version, `0x65` date, `0x66` one integer, `0x67` entry records. In
  all 135 files that integer equals the number of `0x67` records (0
  mismatches), so it is the record count.
- **`message_entries`** (35 files: `htanaC/D/H/M/R/S/X`) — no `0x67`; the
  `0x66` records are `(group, id, 0, 0, text, NULL, NULL)`. All 525 sampled
  records have zeros in slots 2 and 3; groups repeat and ids restart
  (`50101/0`, `50101/1`, `50102/0`).

`0x67` payloads differ by table:

- `btl_qmes` — `iis`: `(group, message_id, text)`, e.g. `(152, 15200, …)` and
  `(33, 3301, …)`. The id embeds the group (15200 = 152 x 100), but ids skip
  and restart per group, so they are ids, not indices.
- `cmt*` — `iss`: `(id, male_text, female_text)`. Of 3,855 records, 3,180
  have byte-identical strings (gender-neutral lines); the 675 that differ
  mostly swap masculine for feminine forms (`un` -> `una`, `ein` -> `eine`,
  `stato` -> `stata`), with occasional localisation rewrites. The pair is read
  as male/female variants, inferred because no handler was read.
- `str_ol` — `is`: `(id, text)`.
- `questmsg` — `issssssssssss`: `(quest, name, value2..value12)`. The wiki
  documents tag `0x67` as a quest's `questmsg` number plus twelve string
  offsets; slot 0 is the name. It reads slots 1-11 as the offer, progress 0-7,
  the clear line and the pre-discovery hint, but marks those INFERRED, so the
  tool keeps them positional.

## Not established

- `questmsg` slots 1-11 beyond the name: the wiki's roles come from reading
  the texts and are marked INFERRED.
- The `cmt*` male/female order is inferred from the substitutions (masculine
  second, feminine third); no handler was read.
- `0x66` (`message_entries`) slots 2/3, zero in all 525 sampled records, and
  the longer trailing forms (arities 10-19).
- Whether the leading integer is always an id; in `btl_qmes` it acts as a
  group prefix.
- No public code reading exists for these tables: the decomp has no handler
  for them, and the wiki's Battle-Text page covers `.nat` system strings, not
  these script files. `0x64`/`0x65` remain inferred from Accolades; the count
  is the only proven fact here.
- The `dbg_quest` second string looks like a map id in the inspected samples;
  that has not been proven for all 8,730 two-string tag-2 records.
- Whether any tag outside these eight is used by files not in this slice.

## Reproduce

```
python tools/dqixopcodes.py --dir <extracted data/scenario>
python tools/dqixopcodes.py --dir <extracted data/scenario> --json
```

`tools/dqixscript.py` records each instruction's type signature and owns the
shared file/directory/ROM loader used by both CLIs; `tools/dqixopcodes.py`
aggregates per (family, tag) and falls back to `value0..` names when a
signature does not match the family's documented shape.

## References

- `DQIX/wiki` @ `35ff9d3ef01a` — Character-Dialogue, Accolades, Quests,
  Tagged-Data-Table (no licence file in the checkout; documentation only).
- `DQIX/dqix-script-disasm` @ `a3a5e9d0b813` — MIT; the container layout and
  the warning that tags are reused across script types.
- `DQIX/dqix-decomp` @ `6bc290369117` — Unlicense; `Script::FileHeader`,
  parameter types, and the handler-registration design.
