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
| message_table | 170 | tags `0x64`-`0x67` |

## Tags

| tag | uses | name | parameters | evidence |
|---:|---:|---|---|---|
| `0x0001` | 80,450 | `talk.substage_line` | `stage_lo, stage_hi [, time], label, text` | wiki: Character-Dialogue tag 1 handler (USA code) |
| `0x0002` | 99,160 | `talk.quest_line` | `quest, state_test [, time], label, text` | wiki: Character-Dialogue tag 2 handler |
| `0x0004` | 12,810 | `talk.multiplayer_line` | `stage_lo, stage_hi [, time], label, text` | wiki: tag 4, multiplayer variant |
| `0x0005` | 6,250 | `talk.hp_line` | `stage_lo, stage_hi [, time], label, text` | wiki: tag 5, HP-gated variant of tag 1 |
| `0x0064` | 170 | `metadata.version` | `version` | **inferred**: Accolades tag table says 0x64 is a version; samples are 6-digit dates |
| `0x0065` | 170 | `metadata.date` | `date` | **inferred**: Accolades tag table says 0x65 is a date; samples are timestamps |
| `0x0066` | 950 | `message.record` | `value0..` (arities 1, 7, 10-16, 19) | **inferred**: four integers then text; not read from code |
| `0x0067` | 6,585 | **unknown** | `value0..` (arities 2, 3, 13) | no reading |

Measured signatures:

| tag | signatures |
|---|---|
| `0x0001` | `iiis` 71,785 · `iiiis` 8,665 |
| `0x0002` | `iiis` 88,695 · `iiiss` 8,525 · `iiiis` 1,735 · `iiiiss` 205 |
| `0x0004` | `iiis` 10,835 · `iiiis` 1,975 |
| `0x0005` | `iiis` 5,565 · `iiiis` 685 |
| `0x0064` | `s` 170 |
| `0x0065` | `s` 170 |
| `0x0066` | `iiiisss` 525 · `i` 135 · `iiiisssiiiiii` 110 · `iiiisssiiiii` 80 · seven longer forms |
| `0x0067` | `iss` 3,855 · `issssssssssss` 1,015 · `iis` 975 · `is` 740 |

The `time` slot exists only in the five-value form, where the wiki's tag 1
and 2 handlers read a third number as "0 = any time, otherwise night".

## Not established

- `0x0067`: 6,585 uses in several shapes, with no reading. Left `unknown`.
- `0x0066`: the text payload is observed, but the meaning of the four leading
  integers is not read.
- The 170 message-table files (`btl_qmes_*`, `htanaC_*`) have no public
  writing. The `0x64`/`0x65` names are inferred from another table that uses
  the same tags, not from these files.
- The `dbg_quest` second string looks like a map id in the inspected samples;
  that has not been proven for all 8,730 two-string tag-2 records.
- Whether any tag outside these eight is used by files not in this slice.

## Reproduce

```
python tools/dqixopcodes.py --dir <extracted data/scenario>
python tools/dqixopcodes.py --dir <extracted data/scenario> --json
```

The tool records each instruction's type signature in
`tools/dqixscript.py`, aggregates per tag, and falls back to `value0..` names
when a signature does not match the family's documented shape.

## References

- `DQIX/wiki` @ `35ff9d3ef01a` — Character-Dialogue, Accolades,
  Tagged-Data-Table (no licence file in the checkout; documentation only).
- `DQIX/dqix-script-disasm` @ `a3a5e9d0b813` — MIT; the container layout and
  the warning that tags are reused across script types.
- `DQIX/dqix-decomp` @ `6bc290369117` — Unlicense; `Script::FileHeader`,
  parameter types, and the handler-registration design.
