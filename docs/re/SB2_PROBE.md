# SB2 (`.stb`) evidence probe

Updated: 2026-12-02. Scope: the 33 `data/scenario/*.stb` files in the owner's
USA extraction. This is structural evidence only; no payload bytes, strings or
game data are recorded here. A container/table parser is implemented; the
payload bytecode remains undecoded, so CTR-035 is not a completed reader.

## Command and aggregate shape

```bash
/c/msys64/ucrt64/bin/python.exe tools/dqixprobe.py \
  --dir C:/Users/johnn/dqix-extract --ext stb
```

Observed:

```text
files        33
bytes        1,097,248 (0x10be20)
size         min 0x138  median 0x56d8  max 0x20938
alignment    4-byte 33/33  16-byte 3/33
magic        0x53423200 'SB2.' x33
trailer      0x00000000 '....' x33
```

Every file is 4-byte sized; 30 are `8 mod 16`, three are `0 mod 16`. The final
four bytes are zero in all 33 files. `dqixprobe.py` already reports the first
four u32 fields; no probe-code change was needed. The table/correlation checks
below came from a local read-only analysis script, not a committed tool.

## Header and table shape

The first 0x40 bytes are a fixed header. Only five words are non-zero:

| Offset | Observed shape | Count |
|---|---|---|
| `0x00` | `SB2\0` little-endian magic | 33/33 |
| `0x04` | `entry_offset`: within file, 4-aligned; equals `data_offset` in 32/33; `title_gyalel.stb` is the exception (`0x10fa4`) | 33/33 |
| `0x08` | `data_offset`: always `0x40 + 8 * table_count` | 33/33 |
| `0x0c` | fixed `0x40` | 33/33 |
| `0x10` | `table_count`: 1-32 | 33/33 |
| `0x14`-`0x3f` | zero | 33/33 |

The table starts at `0x40` and is `table_count * 8` bytes. Each pair is two
little-endian u32s:

- first word: an id, observed range 0-203; unique within each file (33/33);
  29/33 files have them sorted, so sortedness is not a format rule; one entry
  has id 0;
- second word: an absolute file offset into the data region; all 140/140
  entries are 4-aligned and lie in `[data_offset, size)`.

Observed table classes:

| Classes | `data_offset` / `table_count` |
|---|---|
| 27 ordinary files, plus `title_gyalel.stb` with a distinct entry offset | `0x48` / 1 |
| `quest_btl.stb` | `0x50` / 2 |
| `quest_btl_1.stb`, `quest_btl_3.stb` | `0x128` / 29 |
| `quest_btl_2.stb` | `0x140` / 32 |
| `quest_btl_4.stb` | `0xe0` / 20 |

For all 33 files, `size - data_offset` is a multiple of 16. The table's last
entry therefore ends at the data base, and the data region has a 16-byte
length; the observed 4-byte trailer zero is consistent with terminator/padding
but is not yet proven to be either.

`title_gyalel.stb` is the one important exception: its single table entry has
offset `0x11000`, while its `entry_offset` is `0x10fa4`, 0x5c bytes earlier.
The entry offset is not any table entry's second word (0/33 files match), so it
must be kept as a separate field rather than derived from the table.

## Format hypothesis

A container/table parser is justified by the evidence and is implemented in
`tools/dqixsb2.py`; a bytecode parser is not.

```text
0x00  u32  magic 'SB2\0'
0x04  u32  entry_offset      within [data_offset, size), 4-aligned
0x08  u32  data_offset       0x40 + 8 * table_count
0x0c  u32  header_size       exactly 0x40
0x10  u32  table_count       observed 1..32
0x14  ...  reserved zeros through 0x3f
0x40  table_count * { u32 id; u32 absolute_offset }
...   data region; length multiple of 16
```

Do not assume `entry_offset == data_offset`; 32 files do, `title_gyalel.stb`
does not. Do not assume table ids are sorted. Do not decode or print the data
region yet.

## Container parser (2026-12-02)

`tools/dqixsb2.py` validates the header, table bounds/alignment, duplicate ids
and the separate `entry_offset` without reading or exposing the data region.
The API returns `Sb2Archive`/`Sb2Entry` structural metadata only. The CLI
accepts one file or `--dir`, and its summary prints counts, table-count range,
data bytes and the number of files where `entry_offset != data_offset`; it never
prints payload bytes or strings.

The 22 synthetic tests in `tools/tests/test_sb2.py` cover minimal, 32-entry,
unsorted/id-zero, distinct entry-offset, `title_gyalel`-shaped, and all listed
rejection paths. A structural run over the local extraction reports:

```text
files        33 (0 failed)
entries      140
table_count  min 1  median 1  max 32
data bytes   1094016
entry offset differs 1/33
```

The separate `title_gyalel.stb` exception is accepted rather than normalized.
No entry id, offset table or data byte is written to a tracked file.

## Parser acceptance tests (implemented)

Use synthetic fixtures only; do not commit extracted files.

1. Minimal valid file: `SB2\0`, `header_size=0x40`, `table_count=1`,
   `data_offset=0x48`, one `(id, 0x48)` entry, data region 16 bytes; accept and
   report one entry.
2. `title_gyalel` shape: `entry_offset=0x10fa4`, `data_offset=0x48`,
   `table_count=1`; accept the distinct entry offset without rewriting it.
3. Multi-entry table: 29 or 32 entries; accept, verify every absolute offset is
   in the data region and 4-aligned.
4. Reject wrong magic, `header_size != 0x40`, `table_count == 0`,
   `data_offset != 0x40 + 8 * table_count`, table extending past EOF,
   any table offset below `data_offset` or at/above `size`, unaligned table
   offsets, `entry_offset` outside the file, a non-multiple-of-4 file size, or
   a data-region length that is not a multiple of 16.
5. Reject duplicate ids within a file; do not require ids to be sorted or to
   exclude the observed id 0.
6. Run the parser structurally over all 33 local files and require 0 failures;
   report only counts and offsets. Do not emit strings or payloads.

## Data-region shape probe (2026-12-02)

A read-only local analysis, using aggregate counts only, found a repeatable
container-level record shape but no bytecode format. Every one of the 140
table targets and all 33 entry points begins a fixed 56-byte record prefix.
In every case the first word is a data-relative pointer to the same
record-relative displacement, and the second and fourth words are zero. The
third word is zero in 28/33 entry points and a small bounded value in the
remaining five entry points and all 140 table records. For table records the
pointer target lies inside the same target span, and its first word is a small
value, never another pointer. This is a record/header structure only; it does
not establish what the remaining fields mean.

The table targets are sparse. Target-to-next-target intervals cover 300,864 of
the 1,094,016 data bytes; 793,152 bytes precede the first target. A
next-target gap therefore cannot be treated as a record length. Repeated
16-byte blocks are common (18,754 blocks, 5,692 distinct), but 16-, 24- and
32-byte alignments do not yield a stable record size; only 44 of 140 spans are
16-byte aligned. The repeats are not sufficient to identify records or code.

The known `.bin` `Script` shape does not match. All 83 directly extracted
`.bin` files parse with the established reader, but 0/140 table-target spans
and 0/33 entry-to-end regions parse as `Script`; no table-target span satisfies
the `Script` header invariants either. The data-region encoding is still
unknown; the 56-byte prefix and its pointer are the only confirmed
payload-level structure.

Falsifiable next test: treat each 56-byte prefix as a record header whose
first-word target begins a bounded payload, and require a synthetic parser to
consume exactly to the next table target (or EOF) for all 140 records without
leftover bytes or overlap. If that fails on any record, reject the
header-as-payload-boundary model and keep CTR-035 at container-only. Do not
promote this to a bytecode reader without that test and a synthetic fixture.

## Record-prefix follow-up (2026-12-02)

A second read-only aggregate pass checked the 140 table targets plus the 33
entry points (173 records). The fixed prefix is exactly fourteen u32 words:
word 0 and word 2 are the only words that are ever non-zero; words 1 and 3-13
are zero in all 173 records. Word 0 is the data-relative pointer: its target is
the first byte after the prefix in 173/173 records (a single record-relative
displacement), not a variable table or stream pointer. Word 2 has a small
bounded value and splits the records into 145 with a non-zero value (including
all 140 table targets and 5 of 33 entry points) and 28 entry-point records with
zero.

All 173 record spans are at least 92 bytes; none is shorter than 64, the median
is 1,136 bytes and the maximum observed is 108,692. The prefix target is
followed by at least 36 bytes in every record, so a minimum inline subheader is
real, but there is no observed upper bound on the payload and only two records
end exactly 36 bytes after the target. The next-target gap is therefore still
not a record length.

The target's first eight words are small bounded enumerations, not a pointer:
word 0 takes only two small values, words 1, 2 and 4 are 0/1, words 3 and 6 are
small ranges, and words 5 and 7 are always zero. The same 145/28 split appears
in those target words (the 28 zero-word-2 records have the alternate target-word
pattern). This is an inline record/subheader shape, not evidence of a nested
table: a simple count-plus-fixed-entries check fits no candidate entry size for
more than 2 of 173 records. It is
also not a `Script` stream: the prefix's second word is zero in every record,
0/173 prefix spans satisfy the `Script` header invariants or parse with
`dqixscript.py`, while all 83 directly extracted `.bin` files parse and all
have a non-zero 16-byte-aligned data offset.

The record-prefix model is therefore supported at the container/header level
but still not a payload decoder. Rejected hypotheses: a variable nested-table
pointer (the target is fixed at the prefix boundary), a uniform record layout
(the 28/145 split is real), a next-target span length (spans are sparse and
highly variable), and a `Script` header (0/173 parse). Confirmed facts are the
fourteen-word prefix, the pointer-to-prefix-end rule, the minimum 92-byte span,
and the two-class tiny-word subheader.

Falsifiable next test: require one uniform interpretation of the inline
subheader to consume exactly to each record's next target (or EOF) for all 173
records; if no interpretation covers all records, reject the record-boundary
model and keep CTR-035 container-only. A synthetic parser test must be added
before any payload/bytecode claim.

## Record-boundary hypothesis test (2026-12-02)

The falsifiable test above was implemented as `tools/dqixsb2_records.py`. It
enumerates all 173 records (140 table targets + 33 entry points; 145 distinct
starts), computes each span to the next distinct start or EOF, and searches the
inline window (a 56-byte prefix plus up to 8 words, i.e. headers 56-88 bytes)
for one model that predicts every span. Models cover a fixed size, a length
field, or a count times a fixed entry size, with the field read as a full word,
a low halfword or a high halfword, and entry sizes 1/2/4/8/12/16.

Observed over the 33 local files:

```text
files        33 (0 failed)
records      173 (140 table, 33 entry; 145 distinct starts)
span         min 92  max 108692 bytes
prefix       173/173 satisfy 14-word invariants
subheader    173/173 have all 8 words inline
sub zeros    [0, 145, 28, 0, 28, 173, 28, 173]
sub distinct [2, 2, 2, 2, 2, 1, 2, 1]
best model   H=68 word[0].word x 8 covers 2/173
verdict      REJECTED - no uniform inline-subheader model covers every record
```

The hypothesis is **rejected**: the best candidate consumes only 2 of 173
spans, so a single uniform inline-subheader-plus-length model does not describe
the record layout. CTR-035 stays a container parser. This is the rejection path
the earlier note specified, not a new open question.

The run also pinned the prefix pointer rule mechanically. Word 0 is a
data-region-relative pointer whose value is `(record_start - data_offset) + 56`.
It equals 56 only for the 32 records sitting at the data base; the first
implementation of the tool assumed a constant and consequently matched 32/173.
With the relative rule all 173 records satisfy word 0 == data_rel + 56, word 1
== 0 and words 3-13 == 0.

The eight subheader words are extremely low-entropy (at most two distinct
values each; words 5 and 7 are always zero, word 0 never is), which is why a
size/length reading looked plausible and why testing it was worthwhile. Low
entropy does not make it a length field.

8 synthetic tests in `tools/tests/test_sb2_records.py` cover a uniform fixture
that must be accepted, a single-span mismatch and a prefix violation that must
be rejected, the data-relative pointer rule, a full-word count model, a low16
count model with high bits set, and the guarantee that the report contains no
payload bytes.

## Remaining uncertainty

The data-region encoding is still unknown. The next step is to inspect the
entry at `entry_offset` and the table offsets for repeated command/record
shape, then compare that shape with the parsed `.bin` `Script` stream. Until
that has an independently checked hypothesis and a synthetic regression test,
CTR-035 stays a **container parser only**, not a bytecode reader.
