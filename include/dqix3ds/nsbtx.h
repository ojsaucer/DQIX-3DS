/* NSBTX (BTX0/TEX0) texture metadata: dictionaries, formats, palettes.
 *
 * WHY THIS STOPS AT METADATA
 *
 * Priority 8 needs the model's own texture rather than the stand-in `.spr` the
 * first draw used. The container, both dictionaries, the format codes and the
 * palette registers are documented (GBATEK, "DS Files - 3D Video BTX0 (.NSBTX
 * Texture Data)"), and this module reads all of them. The texel *memory
 * arrangement* is not: GBATEK's texture-format page documents the bit order
 * inside a texel ("the 1st Texel is located in LSBs of 1st byte") and the
 * per-format texel size, but no source this project holds states whether a 3D
 * texture's rows are contiguous or stored as 8x8 blocks. One GBATEK note about
 * a *different* format says "straight Width*Height bitmap (without splitting
 * into 8x8 sub-tiles)", which cannot be generalised to TEX0.
 *
 * So this reader reports what is documented and refuses to invent the rest:
 * `dq_nsbtx_decode_rgba8` fails with DQ_TEX_ERR_LAYOUT_UNDOCUMENTED until the
 * arrangement is established from a source, instead of guessing and drawing
 * scrambled texels. Every offset is bounds-checked; the caller owns the bytes.
 */
#ifndef DQIX3DS_NSBTX_H
#define DQIX3DS_NSBTX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_NSBTX_MAX_TEXTURES 64u
#define DQ_NSBTX_MAX_PALETTES 64u
#define DQ_NSBTX_NAME_SIZE 16u

/* TEXIMAGE_PARAM format field values (GBATEK, "DS 3D Texture Formats"). */
#define DQ_TEX_FORMAT_NONE 0u
#define DQ_TEX_FORMAT_A3I5 1u
#define DQ_TEX_FORMAT_PAL4 2u
#define DQ_TEX_FORMAT_PAL16 3u
#define DQ_TEX_FORMAT_PAL256 4u
#define DQ_TEX_FORMAT_COMPRESSED 5u
#define DQ_TEX_FORMAT_A5I3 6u
#define DQ_TEX_FORMAT_DIRECT 7u

typedef struct dq_nsbtx_texture {
    char name[DQ_NSBTX_NAME_SIZE + 1u];
    uint16_t width;  /* decoded from the S-Size field: 8 << W */
    uint16_t height; /* decoded from the T-Size field: 8 << H */
    uint8_t format;  /* DQ_TEX_FORMAT_* */
    bool color0_transparent;
    uint32_t data_offset; /* absolute, into the caller's buffer */
    uint32_t data_size;   /* bytes the texels need at the packed bit size; 0 for
                             format 5, whose size is block-based */
    /* Format 5 only: absolute offset of the 4x4 attribute stream (Block3).
     * nsbmd_docs: the texture's offset_shr_3 field is shifted left 2 for it. */
    uint32_t secondary_offset;
} dq_nsbtx_texture;

typedef struct dq_nsbtx_palette {
    char name[DQ_NSBTX_NAME_SIZE + 1u];
    uint32_t data_offset; /* absolute, into the caller's buffer */
} dq_nsbtx_palette;

typedef struct dq_nsbtx {
    const uint8_t *data;
    size_t size;
    unsigned texture_count;
    unsigned palette_count;
    dq_nsbtx_texture textures[DQ_NSBTX_MAX_TEXTURES];
    dq_nsbtx_palette palettes[DQ_NSBTX_MAX_PALETTES];
} dq_nsbtx;

typedef enum dq_nsbtx_error {
    DQ_NSBTX_OK = 0,
    DQ_NSBTX_ERR_SHORT,
    DQ_NSBTX_ERR_STAMP,  /* not BTX0, and no TEX0 chunk at 0x10 either */
    DQ_NSBTX_ERR_BOM,
    DQ_NSBTX_ERR_RANGE,
    DQ_NSBTX_ERR_DICT,
    DQ_NSBTX_ERR_TOO_MANY
} dq_nsbtx_error;

typedef enum dq_tex_error {
    DQ_TEX_OK = 0,
    DQ_TEX_ERR_FORMAT,   /* format this decoder does not implement */
    DQ_TEX_ERR_RANGE,    /* texels or palette outside the buffer */
    DQ_TEX_ERR_STATE,    /* NULL arguments */
    /* The documented rules this project holds fix the bits inside a texel but
     * not the texel arrangement in memory; decoding would be a guess. */
    DQ_TEX_ERR_LAYOUT_UNDOCUMENTED,
    DQ_TEX_ERR_PALETTE
} dq_tex_error;

const char *dq_nsbtx_error_name(dq_nsbtx_error error);
const char *dq_tex_error_name(dq_tex_error error);

/* Parses a whole `.nsbtx` (BTX0) file, or a buffer that starts at a TEX0 chunk
 * (which is how the chunk appears inside an NSBMD). */
bool dq_nsbtx_parse(const uint8_t *data, size_t size, dq_nsbtx *out,
                   dq_nsbtx_error *error);

/* Index of the texture with this name, or -1. */
int dq_nsbtx_find_texture(const dq_nsbtx *tx, const char *name);

/* Bytes the texture's texels occupy at its packed bit size (2, 4, 8 or 16 bits
 * per texel). Returns 0 for an unknown format. */
uint32_t dq_nsbtx_texture_bits(const dq_nsbtx_texture *texture);

/* Decodes a texture into `rgba` (width*height*4 bytes, row-major, top-left
 * origin). `palette_index` selects the palette for the palette formats (2, 3,
 * 4) and is ignored for format 7; pass -1 when the caller has no palette.
 *
 * Decoding rules, with their provenance:
 *   - texels form a flat linear stream in row-major order — scurest/apicula
 *     src/nds/decode_texture.rs takes texel n from data[n] in order for formats
 *     1-4, 6 and 7, with no 8x8 tiling;
 *   - format 2 is 2 bits per texel, first texel in the LSBs of byte 0; format 3
 *     is 4 bits; format 4 is 8 bits; format 7 is 16 bits, first texel in the
 *     first halfword (GBATEK, "DS 3D Texture Formats");
 *   - format 7 packs Bit0-4 red, Bit5-9 green, Bit10-14 blue, Bit15 alpha;
 *   - palette colours are 15-bit RGB555 (GBATEK), each 5-bit channel expanded
 *     to 8 bits by bit replication ((v << 3) | (v >> 2));
 *   - TEXIMAGE_PARAM bit 29 makes palette colour 0 transparent.
 * Formats 1, 5 and 6 are refused by name: 5 is 4x4-block compressed with a
 * separate attribute stream, and 1/6 carry per-texel alpha this decoder does
 * not implement yet. */
bool dq_nsbtx_decode_rgba8(const dq_nsbtx *tx, const dq_nsbtx_texture *texture,
                          int palette_index, uint8_t *rgba,
                          dq_tex_error *error);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_NSBTX_H */
