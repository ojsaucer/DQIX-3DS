/* `.spr` 2D sprite sheets under data/ani, decoded to RGBA8.
 *
 * The format is the one SPRSprite::LoadFromSPR parses on the DS side
 * (references/dqix-decomp, read-only): a u16 texture count and a u16 format,
 * then per texture a 4-byte header and per piece an 8x8-tile-aligned bitmap
 * placed at (x, y) from the top, then the palette. Nothing here is specific to
 * the 3DS: the decoder is a plain C module so the host test can prove it, and
 * the CTR view only uploads the result.
 *
 * Layout, all little-endian:
 *   0x00 u16 texture count
 *   0x02 u16 format: 3 = 4bpp (16 colours), 4 = 8bpp (256 colours)
 *   repeated per texture:
 *     u8 width, u8 height, u8 piece count, u8 pad
 *     repeated per piece:
 *       u8 log_width, u8 log_height, u8 x, u8 y
 *       raw pixels: (8 << log_width) x (8 << log_height), rows contiguous
 *   4 bytes: palette entry count, then count * u16 BGR555 entries
 *
 * Pixel order inside a piece is row-major with a stride of width/2 bytes at
 * 4bpp (width at 8bpp): the piece's rows are contiguous, not 8x8 tiles. That
 * is measured — a 16x16 piece only renders correctly this way (CTR-170). 4bpp
 * packs two pixels per byte, low nibble first.
 */
#ifndef DQIX3DS_SPR_H
#define DQIX3DS_SPR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct dq_spr_image {
    uint32_t width;
    uint32_t height;
    /* RGBA8, row-major, top-left origin. Alpha is 0 for palette index 0 and
     * 255 otherwise: these palettes spend all 15 bits on colour, so the DS
     * opaque bit is not available and the engine keys transparency on index 0. */
    uint8_t *rgba;
} dq_spr_image;

typedef enum dq_spr_result {
    DQ_SPR_OK = 0,
    DQ_SPR_ERR_SHORT,      /* the file ends before a declared field */
    DQ_SPR_ERR_FORMAT,     /* not 4bpp or 8bpp, or a zero/oversized extent */
    DQ_SPR_ERR_PALETTE,    /* an index has no palette entry */
    DQ_SPR_ERR_OVERFLOW    /* a piece does not fit its texture */
} dq_spr_result;

/* Decodes texture `index` of `data` into `out` (allocated with malloc; free
 * with dq_spr_image_free). Returns DQ_SPR_OK or the first error, and writes a
 * one-line reason into `why` when it is not null and not zero-length. */
dq_spr_result dq_spr_decode(const uint8_t *data, size_t length, uint32_t index,
                            dq_spr_image *out, char *why, size_t why_size);

void dq_spr_image_free(dq_spr_image *image);

const char *dq_spr_result_name(dq_spr_result result);

#endif /* DQIX3DS_SPR_H */
