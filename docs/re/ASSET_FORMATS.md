# Asset formats

## Source formats (DS, owner dump)

The extractor will need to understand at least:

| Format | Contents | Port relevance |
|---|---|---|
| NitroFS (FAT + FNT) | file tree | extraction entry point |
| NSBMD | 3D models, materials, texture links | M3/M7 |
| NSBTX | textures/palettes | M3 |
| NSBTP / NSBTA / NSBMA | pattern (texture/UV), material, and material-animation tracks | M7 |
| SDAT | sequences, banks, wave archives | M8 |
| 2D screen data | tilemaps, palettes, OAM | M3/M9 |

No proprietary converter is used. Format understanding comes from public
documentation and the owner's dump; conversions happen on the host.

## Structure probe (implemented)

`tools/dqixprobe.py` reports a file set's *shape* before any parser is guessed:
count, size min/median/max, 4/16-byte alignment, leading and trailing 4-byte
magics, extension counts, and for the first four u32 fields how often each is
within / equal to / beyond the file size, 4-aligned, or count-like (1..10000).
It accepts an extracted directory or a ROM subtree (`--rom … --only …`).

Only 4-byte magics are printed; file contents are never echoed or exported.
Host tests cover aggregation, field classification, ROM prefix filtering and
empty input. Results are pasted into chat; the data stays local.

## GPC2 archives (`.gp2`, implemented)

Level-5 archive; 791 of the 983 `data/scenario` files use it. Layout (from
the public-domain `dqix-decomp` `GPC.h`, cross-checked with DQ9Recompiled's
MIT `l5_archive`):

```
0x00  "GPC2"
0x04  u16  entry count in the low 12 bits; bits 12-15 are
           binarySearchStepCount (valid, not a flag to reject)
0x06  u16 x 5  header fields (lengths/offsets in words)
0x10  u32  bit 28: entries stored raw (no per-entry block header)
0x14  block  entry table, 12 B each: crc, name-offset byte + offset/4, size
      block  NUL-separated names
      data   entries at base + 4 * offset
```

The table and name block are compressed blocks. Block header: `u32 size << 3 |
method`, methods 0 raw, 1 LZ10, 2 Huffman/nibble, 3 Huffman/byte, 4 RLE (GBA
BIOS formats, no inner headers).

`tools/l5compress.py` decodes those methods; `tools/dqixgpc.py` validates the
archive, every entry extent and name, and reports counts, sizes, methods and
raw/compressed totals without printing contents. Raw, LZ10 and RLE paths have
host tests; Huffman is implemented from the documented algorithm.

The owner run parsed all 791 archives and 43,510 entries: 34,683 LZ10, 7,044
RLE and 1,783 `huffman8`, at 0.46 stored/expanded. `--verify` then decoded every
entry with 0 failures, so all three methods hold on real data; two 0x1C-byte
archives are legitimately empty. `--extract DIR` writes decoded entries locally
with a SHA-256 manifest for the next format step.

## Script bytecode (implemented)

The other 43,395 decoded scenario entries are Script objects:

```
0x00  u32 numInstructions
0x04  u32 dataOffset (start of the data section; always 16-byte aligned)
0x08  u32 dataLength
0x0C  u32 maybeNumStrings
0x10  instructions: u16 opcode, u8 numParams, 2-bit types padded to 4 B,
      then 4 B per parameter (0 = string offset, 1 = int, 2 = float)
...   0xFF padding (0-12 bytes) up to dataOffset
```

Two details came from real data, not the public header description:

- the instruction walk ends 0-12 bytes before `dataOffset`, and that gap is
  `0xFF` padding to a 16-byte boundary (`dataOffset` is 16-byte aligned in
  43,395/43,395 files). Requiring an exact end rejected 35,036 scripts;
- a string parameter of `0xFFFFFFFF` means "no string" (9,040 uses in 75
  `Header_*` scripts), so it is a sentinel, not an offset.

`tools/dqixscript.py` walks the instructions and requires the walk to end at
or before `dataOffset`, with a gap shorter than 16 bytes that is entirely
`0xFF`, then validates every string offset and its NUL terminator inside the
data section. It reports instruction counts, an opcode histogram, parameter
types, string references and null references; it never decodes or prints a
string.

The full local aggregate over the extracted `data/scenario` tree parses
**43,395/43,395 scripts with 0 failures**: 206,545 instructions (1-206 per
script, median 2), 8 distinct opcodes (0x0002 99,160; 0x0001 80,450;
0x0004 12,810; 0x0067 6,585; 0x0005 6,250; 0x0066 950; 0x0065 170; 0x0064
170), 621,955 int / 231,790 string / 0 float parameters, 231,790 string
references plus 9,040 null references, and 72,593,796 data bytes. The eight
opcodes describe this scenario slice only.

`--strings DIR` extracts the referenced strings locally (CTR-039): one JSON
per script with lowercase hex bytes, a SHA-256 manifest, and a summary of
counts and lengths only. It refuses an output directory inside the project
tree. The full run wrote 43,395 files (247 MB) covering 190,422 strings unique
per script (40,054 distinct) from 222,750 non-null references plus 9,040
nulls, 72,403,374 string bytes at lengths 4-2,375 (median 244), and every
manifest hash re-verified with 0 mismatches. No encoding is assumed: 95
strings are not valid UTF-8 and look like Shift-JIS, so text decoding remains
a separate step.

Tag names and parameter roles are recorded in
[SCRIPT_OPCODES.md](SCRIPT_OPCODES.md); they are family-scoped because the same
container carries unrelated tables.

## NAT measurement

The 115 `.nat` files hold 3,495 entries and 352,310 string bytes (`~344 KiB`),
lengths 0–808, 150 empty strings, indices 0–10000. That is supplementary
text, so the scenario dialogue must be reached through the scripts' data
sections.

## NARC archives (implemented)

Standard DS container: `NARC` header (`0xFFFE` BOM, declared size, chunk count),
then `BTAF` (file count + start/end pairs relative to the `GMIF` data start),
`BTNF` (Nitro FNT tree with directory ids as indices), `GMIF` (file data).

`tools/dqixnarc.py` validates the header, chunk sizes, FAT extents, directory
ids, cycles and names, falls back to numeric names when the tree is empty, and
reports counts/sizes/named coverage. `--rom … --only …` aggregates a subtree.
Host tests use a synthetic archive with a sub-directory.

## NAT string lists (`.nat`, implemented)

The 43,510 files decoded from `data/scenario`'s GPC2 archives are two formats.
115 are `.nat`, matching the decompilation's `StringList::NATData`:

```
0x00  u32 control: entry count (bits 0-11), string-section size
      (bits 12-30), initialized (bit 31)
0x04  n * 8 B: int16 index, 2 B padding, u32 offset into strings
...   string section: NUL-terminated strings
file  length == 4 + n*8 + string_section_size
```

`tools/dqixnat.py` validates the declared size, every offset and every
terminator, then reports counts, length statistics, empty strings, index range
and trailing bytes. String contents are never printed or written. Host tests cover
parsing, an offset outside the section, and the CLI summary.

The other 43,395 `.bin` files match `Script::FileHeader` exactly (four u32:
instruction count, data offset, data length, string count; `dataOffset`
16-byte aligned with `0xFF` padding), and `tools/dqixscript.py` parses all of
them (see the script section above).

## SB2 scripts (`.stb`, container only)

33 `data/scenario` files start with `SB2\0`. There is **no public bytecode
specification** for this DQIX container: the only documented Level-5 `.stb`
belongs to a different engine, and the decompilation's `Script::FileHeader`
does not carry this magic. The structural container is parsed by
`tools/dqixsb2.py` (fixed 0x40 header, table bounds/alignment, duplicate ids,
separate entry offset), with synthetic tests and a 33-file structural scan;
payload/bytecode decoding is not claimed.

Evidence step: `tools/dqixprobe.py --rom … --only data/scenario --ext stb`
reports those files' sizes, alignment, magic and u32 field classes.

## `.dqx3` container (implemented)

`tools/dqx3.py` writes, `src/core/assetpack.c` reads, tests cross-check them.

```
0x00  u32 magic 'DQX3'        0x14  u8 rom_sha1[20]
0x04  u16 version (1)         0x28  u8 build_id[8]
0x06  u16 flags               0x30  u8 reserved[16]
0x08  u32 entry_count         0x40  entries: 24 B each
0x0C  u32 header_size             u32 name_hash (FNV-1a)
0x10  u32 data_offset             u32 offset, u32 size, u32 crc32
                                  u16 type, u16 align_log2, u32 reserved
```

Properties:

- little-endian, byte-wise reads (no unaligned accesses, no struct padding);
- ROM SHA-1 binds a package to a dump revision;
- every entry bounds- and alignment-checked on load, CRC-verified on demand;
- 32-bit offsets: packages are bounded and cheaper on ARM11 than 64-bit;
- data aligned to 16 bytes, entries aligned per `align_log2` (textures may
  require 64 or 128).

Types: `blob`, `mesh`, `texture`, `audio`, `ui`, `table`, `code`.

Current limitation: the type tag describes the payload but no per-type schema
is defined yet; converters arrive with M3/M6.

## Extraction pipeline (M6, planned)

1. Identify the dump (`tools/dqixrom.py`), refuse unknown revisions.
2. Parse NitroFS/FAT/FNT — **implemented** (`tools/dqixfs.py`, CTR-021) and
   verified on the owner's dump: disjoint extents, 35 unnamed overlay entries,
   real boundary taken from the file rather than the stale `total_used` field.
3. Extract files byte-exactly — **implemented** (`tools/dqixextract.py`): writes
   to a local directory plus a manifest of path/offset/size/SHA-256 bound to the
   dump SHA-1. Contents never leave the owner's machine.
4. Convert only what has a verified consumer:
   - static meshes → packed vertex/index buffers for PICA;
   - textures → tiled formats chosen by measured fidelity/size (RGBA8, RGB565,
     RGBA4, ETC1/ETC1A4 for large images; small pixel art stays uncompressed);
   - animation and material tracks → compact runtime tracks;
   - SDAT → native sequence/sample banks.
5. Write the package through `tools/dqx3.py`; verify with `dqixpack.py verify`.
6. Load on device with CRC checks; log rejected packages as diagnostics.

## Fidelity rules

- Preserve wrap modes, alpha, filtering, palette animation and quantisation.
- Dynamic textures/palettes stay dynamic; only static data may be prebaked.
- No lossy round-trip without an A/B image comparison and a recorded decision.
- Decoded data is not duplicated in RAM and VRAM; measure the tradeoff.

## Tests

- Host: container structure, corruption, wrong ROM hash, alignment, lookup,
  Python↔C agreement.
- Format tests (M6): golden byte fixtures generated synthetically where
  possible; real-asset comparisons stay local and are described, not attached.

## NSBMD container, model header and shape dictionary (implemented)

Grounded in GBATEK, "DS Files - 3D Video BMD0 (.NSBMD Model Data)", cross-checked
against the offsets `src/core/nsbmd.c` reads and the game's own runtime mirror in
`references/dqix-decomp/include/NitroSDK/Graphics3D/Model.h` (its field order
matches the on-disk model header: size, then the four offsets, node/material/
shape counts at 0x17-0x19, scale at 0x1C, vertex/polygon/triangle/quad counts at
0x24-0x2A, bounding box at 0x2C).

```
BMD0    0x00 "BMD0"; 0x04 u16 bom=0xFEFF; 0x06 u16 version; 0x08 u32 file size;
        0x0C u16 header size (0x10, EXCLUDING the chunk offsets);
        0x0E u16 chunk count; 0x10 u32 MDL0 offset; 0x14 u32 TEX0 offset if count=2
MDL0    0x00 "MDL0"; 0x04 u32 size; 0x08 dictionary of models (u32 offsets from MDL0)
Dict    0x00 u8 revision; 0x01 u8 N; 0x02 u16 size; 0x04 u16 tree offset (0x08);
        0x06 u16 data-section offset; data section = u16 entry size,
        u16 info size (4 + N*entry), N entries, then N names of 16 bytes, NUL padded
Model   0x00 u32 size; 0x04 SBC dict; 0x08 material data; 0x0C shape dict;
        0x10 inverse bind; 0x17 u8 nodes; 0x18 u8 materials; 0x19 u8 shapes;
        0x1C fx32 model scale; 0x24 u16 vertices; 0x26 u16 polygons;
        0x28 u16 triangles; 0x2A u16 quads; 0x2C fx16 bbox x,y,z,xSize,ySize,zSize
```

`src/core/nsbmd.c` stops at that level: container, model header, shape names and
each shape's display-list offset. Geometry is not decoded there, and it returns
no mesh it cannot fill. Verified by `tests/test_nsbmd.c` against a container the
test builds itself (no game data), including truncated, wrong-stamp, wrong-bom,
out-of-range and bad-dictionary cases.

### Display-list packing (documented, not yet decoded)

The next slice decodes a shape's display list. Two documented rules decide it,
recorded here so the decoder is written from them rather than from memory:

- Commands are packed **four 8-bit opcodes per 32-bit word**, followed by the
  32-bit parameters of those commands in order. Opcode `0x00` is a no-op and
  consumes nothing. If the last command in a word has no parameter, one dummy
  parameter word must still follow (ndsdoc, "3D Geometry Engine", FIFO section;
  pret/pokediamond `arm9/lib/NitroSDK/src/GX_g3b.c` writes display lists this
  way: `*(u32 *)curr_cmd = 0x23;` then the parameters).
- Command parameters (GBATEK, "DS 3D Geometry Engine"):
  `0x40 BEGIN_VTXS` 1 param (bits 0-1 primitive: 0 tri list, 1 quad list,
  2 tri strip, 3 quad strip); `0x41 END_VTXS` none; `0x20 COLOR` 1;
  `0x21 NORMAL` 1 (10-bit x/y/z); `0x22 TEXCOORD` 1 (two s16, 12 fractional
  bits); `0x23 VTX_16` 2 (x | y<<16, then z, each s16 with 12 fractional bits);
  `0x24 VTX_10` 1 (three 10-bit signed, 6 fractional bits); `0x25 VTX_XY`,
  `0x26 VTX_XZ`, `0x27 VTX_YZ`, `0x28 VTX_DIFF` 1 each.

### TEX0 / NSBTX (implemented metadata, decode blocked)

GBATEK, "DS Files - 3D Video BTX0 (.NSBTX Texture Data)":

```
BTX0   0x00 "BTX0"; 0x04 u16 bom 0xFEFF; 0x06 u16 version; 0x08 u32 size;
       0x0C u16 header size (0x10, excluding chunk offsets); 0x0E u16 chunks;
       0x10 u32 TEX0 offset
TEX0   0x00 "TEX0"; 0x04 u32 size; 0x0C u16 texture data size/8;
       0x0E u16 texture dict offset; 0x14 u32 texture data offset;
       0x1C u16 compressed size/12; 0x1E u16 compressed dict offset;
       0x24/0x28 compressed 4x4 data/attr offsets; 0x30 u32 palette data size/8;
       0x34 u32 palette dict offset; 0x38 u32 palette data offset
tex entry (8 bytes)  u32 TEXIMAGE_PARAM: 0-15 data offset/8, 20-22 S-Size,
                     23-25 T-Size, 26-28 format, 29 color0 transparent
                     u32 width (bits 0-10), height (bits 11-21)
pal entry (4 bytes)  u16 PLTT_BASE (offset/8), u16 unknown
```

Format numbers (GBATEK, "DS 3D Texture Formats"): 1 A3I5 (8bpp), 2 4-colour
(2bpp), 3 16-colour (4bpp), 4 256-colour (8bpp), 5 4x4 compressed, 6 A5I3
(8bpp), 7 direct 16bpp (bit0-4 R, 5-9 G, 10-14 B, 15 alpha).

#### Texel arrangement (settled, two independent sources)

1. **scurest/apicula `src/nds/decode_texture.rs`** decodes formats 1, 2, 3, 4, 6
   and 7 as a flat linear stream in row-major order: `for n in 0..num_texels`,
   texel n is taken from `data[n]` in order, with no 8x8 tiling. Format 5 is the
   only block-based one (`block_idx = num_blocks_x*(y/4) + (x/4)`,
   `texel_off = 2*(4*(y%4) + (x%4))`, per-block mode/offset from the separate
   16-bit attribute stream: `mode = bits(14,16)`, `pal_addr = bits(0,14) << 1`).
2. **GBATEK, "DS 3D Texture Formats"** fixes the packing inside that linear
   stream: format 2 is 2 bits per texel with "the first Texel located in LSBs of
   1st byte"; format 3 is 4 bits, first texel in the LSBs; format 4 is 8 bits,
   first texel in the 1st byte; format 7 is 16 bits, first texel in the 1st
   halfword, `Bit0-4 Red, Bit5-9 Green, Bit10-14 Blue, Bit15 Alpha`. "The
   S-Direction equals to the horizontal direction of the source bitmap."

Colour rules (GBATEK + apicula): palette entries are 15-bit RGB555 with bit 15
unused; each 5-bit channel expands to 8 bits; format 7 takes alpha from bit 15
(0 = transparent); TEXIMAGE_PARAM bit 29 makes palette colour 0 transparent.

`dq_nsbtx_decode_rgba8` implements formats 1 (A3I5), 2 (4-colour), 3
(16-colour), 4 (256-colour), 6 (A5I3) and 7 (direct 16 bpp) under exactly those
rules, and each is proven by a fixture in `tests/test_nsbtx.c` whose expected
bytes the test states. Channel expansion here is bit replication:
`(v << 3) | (v >> 2)` for 5-bit channels (0 -> 0, 31 -> 255) and
`(v << 5) | (v << 2) | (v >> 1)` for the 3-bit alpha (0 -> 0, 7 -> 255);
apicula derives alpha from the format rather than the palette word, which this
decoder matches.

The translucent formats take their alpha from the texel and their colour index
from the same byte (GBATEK, "DS 3D Texture Formats"): format 1 is "A3I5
Translucent Texture (3bit Alpha, 5bit Color Index)" — index in bits 0-4, alpha
in bits 5-7, 32-colour palette — and format 6 is "A5I3 Translucent Texture (5bit
Alpha, 3bit Color Index)" — index in bits 0-2, alpha in bits 3-7, 8-colour
palette. Alpha 0 is fully transparent. TEXIMAGE_PARAM bit 29 still clears
palette colour 0 in both.

#### NSBMD model header and render command list (corrected against nsbmd_docs)

nsbmd_docs' `Model` puts the offsets in this order: `0x00` filesize, **`0x04`
render command list**, `0x08` material list, `0x0C` mesh list, `0x10` inverse
bind matrices, `0x14` unknown[3], `0x17` bone-matrix count, `0x18` material
count, `0x19` mesh count, `0x1A` unknown[2], `0x1C` up scale, `0x20` down scale,
`0x24` vertices/polygons/triangles/quads, `0x2C` bounding box.

*Correction:* this file and `include/dqix3ds/nsbmd.h` previously called `0x04`
the "SBC dict" and did not model it. The reader now names it
`render_cmds_offset`; `0x08` (material list) and `0x0C` (mesh list) keep the
roles the pairing work already relied on, so no parsed value changed — only the
record was wrong and is now right.

`RenderCommandList` (same document): u8 opcode + u8 parameters, ended by opcode
`0x01`. `Bind Material` is `0x04`/`0x24`/`0x44` with the material index and
`Draw Mesh` is `0x05` with the mesh index; a draw uses the material bound before
it. Parameter counts implemented: `0x00`/`0x40`/`0x80` 0, `0x01` 0, `0x02` 2,
`0x03` 1, `0x04`/`0x24`/`0x44` 1, `0x05` 1, `0x06` 3, `0x26`/`0x46` 4, `0x66` 5,
`0x07` 1, `0x08` 1, `0x0B`/`0x2B` 0, `0x0C`/`0x0D` 2, and `0x09` variable
(`2 + 3*count`). `0x47` is **refused by name**: the document writes its count as
"1 parameter (2 for 0x47?)".

Measured on the extracted USA set (`make -f Makefile.host nsbmd-survey`): 1952
BMD0 containers parsed (6334 stamp matches refused, 5629 of them `range`), 1952
models — all with a material list, 1798 with draw commands — **17,870 draw
commands** total (max 32 per model), largest model **32 meshes / 32 materials**.
Exactly **three** models hit the undocumented `0x47`, at model offsets
**+0x668, +0x8D0, +0x529**. The survey harness (never the decoder) walked those
three with the two candidate counts: **1 parameter does not reach `End`; 2
parameters reaches `End` in all three.** That agrees with the document's
parenthetical, but the document is still marked uncertain, so the decoder keeps
refusing `0x47` and the diagnostic reports the opcode and offset instead.

#### What the USA asset set actually uses (measured, 2026-12-08)

`tools/measure/nsbtx_survey.c` (`make -f Makefile.host nsbtx-survey`) scans every
extracted file for `BTX0`/`TEX0` stamps and parses each candidate. Read-only, on
the owner's extracted set; no asset bytes leave `build/tmp`.

* 2452 files hold a stamp; **1817 sets parsed**; 4375 stamp matches were refused,
  all `range` (a four-byte match inside unrelated data, or a chunk whose offsets
  run past its file). Only 4 files yielded more than one parsed set (max 24), so
  the counts are per-set with negligible duplication.
* 5632 textures, 5628 palettes.
* Format histogram: **A5I3 (6) 3609, PAL16 (3) 1079, A3I5 (1) 852, PAL256 (4) 82,
  PAL4 (2) 7, DIRECT (7) 3, 4x4 compressed (5) 0**.
* 5533 of 5632 decode; the 99 failures are all `palette`, i.e. a palette format
  whose set carries no palette at all (the palette lives in another file) — a
  missing input, not a decoder gap. Decoded per format: 6 → 3609, 3 → 1073,
  1 → 781, 4 → 60, 2 → 7, 7 → 3.
* Palette pairing by identical name succeeds for **2998** textures and fails for
  **2634** (47%), which is the measured reason the material path must use the
  NSBMD's `TexturePairings`/`PalettePairings` rather than name equality alone.
  `model_view.c` now uses the set's only palette when the set has exactly one
  (not a guess) and prints the ambiguity when a set has several and none matches.

#### Format 5 (4x4 block-compressed), implemented

scurest/nsbmd_docs, "Textures & Palettes": the texture's `offset_shr_3` field
(`TEXIMAGE_PARAM` bits 0-15) is shifted left 3 for the 4x4 block data in Block2
(TEX0+0x24, one u32 per block) and left 2 for the attribute stream in Block3
(TEX0+0x28, one u16 per block) — "texture data at offset X into Block2 is at
offset X/2 into Block3". apicula `decode_texture.rs`:
`block_idx = (width/4)*(y/4) + (x/4)`, `texel_off = 2*(4*(y%4) + (x%4))`,
`mode = bits(14,16)` (two bits), `pal_addr = bits(0,14) << 1` bytes into the
palette block, and the four modes:

| mode | texel 0 | texel 1 | texel 2 | texel 3 |
|---|---|---|---|---|
| 0 | colour 0 | colour 1 | colour 2 | transparent |
| 1 | colour 0 | colour 1 | avg(c0,c1) | transparent |
| 2 | colour 0 | colour 1 | colour 2 | colour 3 |
| 3 | colour 0 | colour 1 | (3*c1+5*c0)/8 | (3*c0+5*c1)/8 |

Colours are opaque (alpha 255) and the averages are per 8-bit channel.
`dq_nsbtx_decode_rgba8` implements this; a dimension that is not a multiple of
4, a block or attribute range past the buffer, and a palette lookup outside the
the buffer each fail by name before or while writing.

**Recorded disagreement (alpha expansion).** apicula maps the 3-bit A3I5 alpha
through `a3_to_a5(x) = (x << 2) | (x >> 1)` and then expands 5 to 8 bits, so
a3=1 becomes 33. This decoder expands 3 bits straight to 8 by bit replication
(`(v << 5) | (v << 2) | (v >> 1)`), so a3=1 becomes 36, which is the exact
`round(v*255/7)` value. Both agree at 0 (0) and 7 (255); the difference at
intermediate values is recorded here rather than hidden, and the fixtures assert
the endpoints plus the 5-bit alpha case.
