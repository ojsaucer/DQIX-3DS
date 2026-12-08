#include "dqix3ds/spr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct spr_reader {
    const uint8_t *data;
    size_t length;
    size_t pos;
    bool short_file;
} spr_reader;

static uint16_t read_u16(spr_reader *r) {
    if (r->pos + 2u > r->length) {
        r->short_file = true;
        r->pos = r->length;
        return 0;
    }
    const uint16_t v =
        (uint16_t)(r->data[r->pos] | (uint16_t)(r->data[r->pos + 1] << 8));
    r->pos += 2u;
    return v;
}

static uint32_t read_u32(spr_reader *r) {
    if (r->pos + 4u > r->length) {
        r->short_file = true;
        r->pos = r->length;
        return 0;
    }
    const uint32_t v = (uint32_t)r->data[r->pos] |
                       ((uint32_t)r->data[r->pos + 1] << 8) |
                       ((uint32_t)r->data[r->pos + 2] << 16) |
                       ((uint32_t)r->data[r->pos + 3] << 24);
    r->pos += 4u;
    return v;
}

static void explain(char *why, size_t why_size, const char *text) {
    if (why != NULL && why_size > 0u) {
        snprintf(why, why_size, "%s", text);
    }
}

const char *dq_spr_result_name(dq_spr_result result) {
    switch (result) {
    case DQ_SPR_OK:
        return "ok";
    case DQ_SPR_ERR_SHORT:
        return "short";
    case DQ_SPR_ERR_FORMAT:
        return "format";
    case DQ_SPR_ERR_PALETTE:
        return "palette";
    case DQ_SPR_ERR_OVERFLOW:
        return "overflow";
    }
    return "unknown";
}

void dq_spr_image_free(dq_spr_image *image) {
    if (image == NULL) {
        return;
    }
    free(image->rgba);
    image->rgba = NULL;
    image->width = 0;
    image->height = 0;
}

/* Copies one piece's tiles into the indexed bitmap. Tiles are 8x8, laid out
 * row-major inside the piece, and the piece itself sits at (x, y) from the
 * texture's top edge (the file stores y from the top even though the DS side
 * keeps it from the bottom). */
static bool place_piece(uint8_t *indexed, uint32_t tex_w, uint32_t tex_h,
                        uint32_t x, uint32_t y, uint32_t piece_w,
                        uint32_t piece_h, const uint8_t *src, bool four_bpp) {
    if (x > tex_w || y > tex_h || piece_w > tex_w - x ||
        piece_h > tex_h - y) {
        return false;
    }
    for (uint32_t py = 0; py < piece_h; ++py) {
        for (uint32_t px = 0; px < piece_w; ++px) {
            const uint32_t tile_x = px / 8u;
            const uint32_t tile_y = py / 8u;
            const uint32_t tiles_per_row = (piece_w + 7u) / 8u;
            const uint32_t tile_index = tile_y * tiles_per_row + tile_x;
            const uint32_t within_x = px % 8u;
            const uint32_t within_y = py % 8u;
            uint8_t value;
            if (four_bpp) {
                const size_t off = (size_t)tile_index * 32u + within_y * 4u +
                                   within_x / 2u;
                const uint8_t packed = src[off];
                value = (uint8_t)((within_x & 1u) ? (packed >> 4) : (packed & 0x0Fu));
            } else {
                const size_t off =
                    (size_t)tile_index * 64u + within_y * 8u + within_x;
                value = src[off];
            }
            indexed[(y + py) * tex_w + (x + px)] = value;
        }
    }
    return true;
}

dq_spr_result dq_spr_decode(const uint8_t *data, size_t length, uint32_t index,
                            dq_spr_image *out, char *why, size_t why_size) {
    if (out == NULL) {
        return DQ_SPR_ERR_FORMAT;
    }
    out->rgba = NULL;
    out->width = 0;
    out->height = 0;
    if (data == NULL || length < 4u) {
        explain(why, why_size, "shorter than the 4-byte header");
        return DQ_SPR_ERR_SHORT;
    }

    spr_reader r = {data, length, 0u, false};
    const uint16_t textures = read_u16(&r);
    const uint16_t format = read_u16(&r);
    if (format != 3u && format != 4u) {
        explain(why, why_size, "texture format is neither 3 (4bpp) nor 4 (8bpp)");
        return DQ_SPR_ERR_FORMAT;
    }
    if (index >= textures) {
        explain(why, why_size, "texture index past the declared count");
        return DQ_SPR_ERR_FORMAT;
    }
    const bool four_bpp = format == 3u;

    uint32_t want_w = 0;
    uint32_t want_h = 0;
    uint8_t *indexed = NULL;
    dq_spr_result status = DQ_SPR_OK;
    const char *reason = NULL;

    for (uint32_t t = 0; t < textures && status == DQ_SPR_OK; ++t) {
        /* TextureFileData: u16 width, u16 height, u32 piece count. */
        const uint32_t width = read_u16(&r);
        const uint32_t height = read_u16(&r);
        const uint32_t pieces = read_u32(&r);
        if (r.short_file) {
            status = DQ_SPR_ERR_SHORT;
            reason = "texture header ends early";
            break;
        }
        if (width == 0u || height == 0u || pieces == 0u) {
            status = DQ_SPR_ERR_FORMAT;
            reason = "texture declares a zero extent or no pieces";
            break;
        }
        const bool wanted = t == index;
        if (wanted) {
            want_w = width;
            want_h = height;
            indexed = (uint8_t *)calloc((size_t)width * height, 1u);
            if (indexed == NULL) {
                status = DQ_SPR_ERR_FORMAT;
                reason = "out of memory";
                break;
            }
        }
        for (uint32_t p = 0; p < pieces && status == DQ_SPR_OK; ++p) {
            /* TexturePieceFileData: u16 x, u16 y, u16 log2 width, u16 log2 height. */
            const uint32_t x = read_u16(&r);
            const uint32_t y = read_u16(&r);
            const uint32_t log_w = read_u16(&r);
            const uint32_t log_h = read_u16(&r);
            const uint32_t piece_w = 8u << log_w;
            const uint32_t piece_h = 8u << log_h;
            const size_t bytes =
                (size_t)piece_w * piece_h / (four_bpp ? 2u : 1u);
            if (r.short_file || bytes > r.length - r.pos) {
                status = DQ_SPR_ERR_SHORT;
                reason = "piece data ends early";
                break;
            }
            if (wanted &&
                !place_piece(indexed, width, height, x, y, piece_w, piece_h,
                             r.data + r.pos, four_bpp)) {
                status = DQ_SPR_ERR_OVERFLOW;
                reason = "a piece does not fit its texture";
                break;
            }
            r.pos += bytes;
        }
    }
    if (status != DQ_SPR_OK) {
        free(indexed);
        explain(why, why_size, reason != NULL ? reason : "malformed sprite");
        return status;
    }

    const uint32_t palette_count = read_u32(&r);
    if (r.short_file) {
        free(indexed);
        explain(why, why_size, "palette size ends early");
        return DQ_SPR_ERR_SHORT;
    }
    if (palette_count == 0u || palette_count > 256u) {
        free(indexed);
        explain(why, why_size, "palette size is zero or above 256");
        return DQ_SPR_ERR_PALETTE;
    }
    if ((size_t)palette_count * 2u > r.length - r.pos) {
        free(indexed);
        explain(why, why_size, "palette ends early");
        return DQ_SPR_ERR_SHORT;
    }
    const uint8_t *palette = r.data + r.pos;

    uint8_t *rgba = (uint8_t *)calloc((size_t)want_w * want_h * 4u, 1u);
    if (rgba == NULL) {
        free(indexed);
        explain(why, why_size, "out of memory");
        return DQ_SPR_ERR_FORMAT;
    }
    for (uint32_t i = 0; i < want_w * want_h; ++i) {
        const uint32_t entry = indexed[i];
        if (entry >= palette_count) {
            free(rgba);
            free(indexed);
            explain(why, why_size, "pixel index has no palette entry");
            return DQ_SPR_ERR_PALETTE;
        }
        const uint16_t bgr555 =
            (uint16_t)(palette[entry * 2u] | (palette[entry * 2u + 1u] << 8));
        const uint8_t r5 = (uint8_t)(bgr555 & 0x1Fu);
        const uint8_t g5 = (uint8_t)((bgr555 >> 5) & 0x1Fu);
        const uint8_t b5 = (uint8_t)((bgr555 >> 10) & 0x1Fu);
        rgba[i * 4u + 0u] = (uint8_t)((r5 << 3) | (r5 >> 2));
        rgba[i * 4u + 1u] = (uint8_t)((g5 << 3) | (g5 >> 2));
        rgba[i * 4u + 2u] = (uint8_t)((b5 << 3) | (b5 >> 2));
        /* DQIX's sprite palettes use the whole 15 bits for colour (0x7C1F is a
         * real entry), so bit 15 is not an opacity flag here: index 0 is the
         * key colour and everything else is drawn. */
        rgba[i * 4u + 3u] = (uint8_t)(entry == 0u ? 0u : 255u);
    }
    free(indexed);
    out->rgba = rgba;
    out->width = want_w;
    out->height = want_h;
    if (why != NULL && why_size > 0u) {
        why[0] = '\0';
    }
    return DQ_SPR_OK;
}
