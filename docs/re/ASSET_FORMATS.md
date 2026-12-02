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
