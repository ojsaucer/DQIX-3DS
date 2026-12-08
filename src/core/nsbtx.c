/* NSBTX (BTX0/TEX0) metadata reader — see include/dqix3ds/nsbtx.h for what is
 * documented, what is not, and why the texel decoder refuses to guess. */
#include "dqix3ds/nsbtx.h"

#include <string.h>

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static bool in_range(uint64_t offset, uint64_t length, uint64_t size) {
    return offset <= size && length <= size - offset;
}

const char *dq_nsbtx_error_name(dq_nsbtx_error error) {
    switch (error) {
    case DQ_NSBTX_OK:
        return "ok";
    case DQ_NSBTX_ERR_SHORT:
        return "short";
    case DQ_NSBTX_ERR_STAMP:
        return "stamp";
    case DQ_NSBTX_ERR_BOM:
        return "bom";
    case DQ_NSBTX_ERR_RANGE:
        return "range";
    case DQ_NSBTX_ERR_DICT:
        return "dict";
    case DQ_NSBTX_ERR_TOO_MANY:
        return "too-many";
    }
    return "unknown";
}

const char *dq_tex_error_name(dq_tex_error error) {
    switch (error) {
    case DQ_TEX_OK:
        return "ok";
    case DQ_TEX_ERR_FORMAT:
        return "format";
    case DQ_TEX_ERR_RANGE:
        return "range";
    case DQ_TEX_ERR_STATE:
        return "state";
    case DQ_TEX_ERR_LAYOUT_UNDOCUMENTED:
        return "layout-undocumented";
    case DQ_TEX_ERR_PALETTE:
        return "palette";
    }
    return "unknown";
}

/* NNS dictionary (same header as the model dictionary in nsbmd.c). */
typedef struct dict_view {
    unsigned count;
    uint32_t entries_at; /* absolute offset of the first data entry */
    uint32_t names_at;
    uint16_t entry_size;
} dict_view;

static bool dict_read(const uint8_t *data, uint64_t size, uint64_t at,
                      dict_view *out, dq_nsbtx_error *error) {
    if (!in_range(at, 8u, size)) {
        *error = DQ_NSBTX_ERR_RANGE;
        return false;
    }
    const unsigned count = data[at + 1u];
    const uint16_t data_section = rd16(data + at + 6u);
    out->count = count;
    if (count == 0u) {
        out->entries_at = 0u;
        out->names_at = 0u;
        out->entry_size = 0u;
        return true;
    }
    if (!in_range(at + data_section, 4u, size)) {
        *error = DQ_NSBTX_ERR_DICT;
        return false;
    }
    const uint16_t entry_size = rd16(data + at + data_section);
    const uint16_t info_size = rd16(data + at + data_section + 2u);
    if (entry_size == 0u || info_size < 4u + (uint32_t)count * entry_size) {
        *error = DQ_NSBTX_ERR_DICT;
        return false;
    }
    if (!in_range(at + data_section, info_size, size)) {
        *error = DQ_NSBTX_ERR_DICT;
        return false;
    }
    if (!in_range(at + data_section + info_size,
                  (uint64_t)count * DQ_NSBTX_NAME_SIZE, size)) {
        *error = DQ_NSBTX_ERR_DICT;
        return false;
    }
    out->entries_at = (uint32_t)(at + data_section + 4u);
    out->names_at = (uint32_t)(at + data_section + info_size);
    out->entry_size = entry_size;
    return true;
}

static void dict_name(const uint8_t *data, const dict_view *dict, unsigned index,
                      char *out) {
    const uint8_t *name = data + dict->names_at + index * DQ_NSBTX_NAME_SIZE;
    unsigned i = 0;
    for (; i < DQ_NSBTX_NAME_SIZE; ++i) {
        out[i] = name[i] == 0u ? '\0' : (char)name[i];
        if (name[i] == 0u) {
            break;
        }
    }
    for (; i <= DQ_NSBTX_NAME_SIZE; ++i) {
        out[i] = '\0';
    }
}

uint32_t dq_nsbtx_texture_bits(const dq_nsbtx_texture *texture) {
    if (texture == NULL) {
        return 0u;
    }
    switch (texture->format) {
    case DQ_TEX_FORMAT_PAL4:
        return 2u;
    case DQ_TEX_FORMAT_PAL16:
        return 4u;
    case DQ_TEX_FORMAT_A3I5:
    case DQ_TEX_FORMAT_PAL256:
    case DQ_TEX_FORMAT_A5I3:
        /* GBATEK: each texel of A3I5, 256-colour and A5I3 occupies 8 bits. */
        return 8u;
    case DQ_TEX_FORMAT_COMPRESSED:
        /* 4x4 blocks live in their own data block, not this one: the packed
         * texel size alone would not describe the data. */
        return 0u;
    case DQ_TEX_FORMAT_DIRECT:
        return 16u;
    default:
        return 0u;
    }
}

bool dq_nsbtx_parse(const uint8_t *data, size_t size, dq_nsbtx *out,
                    dq_nsbtx_error *error) {
    dq_nsbtx_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_NSBTX_OK;
    if (out == NULL || data == NULL) {
        *error = DQ_NSBTX_ERR_SHORT;
        return false;
    }
    memset(out, 0, sizeof *out);
    if (size < 0x14u) {
        *error = DQ_NSBTX_ERR_SHORT;
        return false;
    }
    uint64_t tex0_at;
    if (memcmp(data, "BTX0", 4u) == 0) {
        if (rd16(data + 4u) != 0xFEFFu) {
            *error = DQ_NSBTX_ERR_BOM;
            return false;
        }
        tex0_at = rd32(data + 0x10u);
    } else if (memcmp(data, "TEX0", 4u) == 0) {
        tex0_at = 0u; /* a bare TEX0 chunk, as embedded in an NSBMD */
    } else {
        *error = DQ_NSBTX_ERR_STAMP;
        return false;
    }
    if (!in_range(tex0_at, 0x3Cu, size) ||
        memcmp(data + tex0_at, "TEX0", 4u) != 0) {
        *error = DQ_NSBTX_ERR_RANGE;
        return false;
    }
    const uint8_t *tex0 = data + tex0_at;
    const uint16_t tex_dict = rd16(tex0 + 0x0Eu);
    const uint32_t tex_data = rd32(tex0 + 0x14u);
    const uint32_t pal_dict = rd32(tex0 + 0x34u);
    const uint32_t pal_data = rd32(tex0 + 0x38u);
    if (!in_range(tex0_at + tex_data, 0u, size) ||
        !in_range(tex0_at + pal_data, 0u, size)) {
        *error = DQ_NSBTX_ERR_RANGE;
        return false;
    }

    out->data = data;
    out->size = size;

    dict_view textures;
    if (!dict_read(data, size, tex0_at + tex_dict, &textures, error)) {
        return false;
    }
    if (textures.count > DQ_NSBTX_MAX_TEXTURES) {
        *error = DQ_NSBTX_ERR_TOO_MANY;
        return false;
    }
    if (textures.count != 0u && textures.entry_size < 8u) {
        *error = DQ_NSBTX_ERR_DICT;
        return false;
    }
    for (unsigned i = 0; i < textures.count; ++i) {
        const uint32_t at = textures.entries_at + i * textures.entry_size;
        if (!in_range(at, 8u, size)) {
            *error = DQ_NSBTX_ERR_DICT;
            return false;
        }
        const uint32_t image_param = rd32(data + at);
        const uint32_t width_height = rd32(data + at + 4u);
        dq_nsbtx_texture *tex = &out->textures[i];
        dict_name(data, &textures, i, tex->name);
        tex->format = (uint8_t)((image_param >> 26) & 7u);
        tex->color0_transparent = ((image_param >> 29) & 1u) != 0u;
        tex->width = (uint16_t)(width_height & 0x7FFu);
        tex->height = (uint16_t)((width_height >> 11) & 0x7FFu);
        if (tex->format == DQ_TEX_FORMAT_COMPRESSED) {
            /* Format 5 lives in Block2 (4x4 block data) and Block3
             * (attributes): nsbmd_docs shifts the same offset field left 3 for
             * Block2 and left 2 for Block3. */
            const uint32_t comp_data = rd32(tex0 + 0x24u);
            const uint32_t comp_attr = rd32(tex0 + 0x28u);
            tex->data_offset = (uint32_t)(tex0_at + comp_data +
                                          ((image_param & 0xFFFFu) * 8u));
            tex->secondary_offset = (uint32_t)(tex0_at + comp_attr +
                                               ((image_param & 0xFFFFu) * 4u));
            tex->data_size = 0u;
        } else {
            tex->data_offset = (uint32_t)(tex0_at + tex_data +
                                          ((image_param & 0xFFFFu) * 8u));
            const uint32_t bits = dq_nsbtx_texture_bits(tex);
            tex->data_size = bits == 0u
                                 ? 0u
                                 : (uint32_t)(((uint64_t)tex->width *
                                               tex->height * bits) /
                                              8u);
        }
    }
    out->texture_count = textures.count;

    dict_view palettes;
    if (pal_dict != 0u) {
        if (!dict_read(data, size, tex0_at + pal_dict, &palettes, error)) {
            return false;
        }
        if (palettes.count > DQ_NSBTX_MAX_PALETTES) {
            *error = DQ_NSBTX_ERR_TOO_MANY;
            return false;
        }
        if (palettes.count != 0u && palettes.entry_size < 4u) {
            *error = DQ_NSBTX_ERR_DICT;
            return false;
        }
        for (unsigned i = 0; i < palettes.count; ++i) {
            const uint32_t at = palettes.entries_at + i * palettes.entry_size;
            if (!in_range(at, 4u, size)) {
                *error = DQ_NSBTX_ERR_DICT;
                return false;
            }
            dq_nsbtx_palette *pal = &out->palettes[i];
            dict_name(data, &palettes, i, pal->name);
            pal->data_offset =
                (uint32_t)(tex0_at + pal_data + (rd16(data + at) * 8u));
        }
        out->palette_count = palettes.count;
    }
    return true;
}

int dq_nsbtx_find_texture(const dq_nsbtx *tx, const char *name) {
    if (tx == NULL || name == NULL) {
        return -1;
    }
    for (unsigned i = 0; i < tx->texture_count; ++i) {
        if (strncmp(tx->textures[i].name, name, DQ_NSBTX_NAME_SIZE) == 0) {
            return (int)i;
        }
    }
    return -1;
}

/* 5-bit channel to 8 bits by bit replication: exactly 0 -> 0 and 31 -> 255. */
static uint8_t expand5(uint32_t value) {
    return (uint8_t)((value << 3) | (value >> 2));
}

/* 3-bit alpha to 8 bits by bit replication: 7 -> 255, 0 -> 0. */
static uint8_t expand3(uint32_t value) {
    return (uint8_t)((value << 5) | (value << 2) | (value >> 1));
}

static void decode_rgb555(uint16_t colour, uint8_t *out) {
    out[0] = expand5((colour >> 0) & 0x1Fu);
    out[1] = expand5((colour >> 5) & 0x1Fu);
    out[2] = expand5((colour >> 10) & 0x1Fu);
    out[3] = 255u; /* RGB555 has no alpha; bit 15 is unused */
}

static uint32_t texel_bits_for(uint8_t format) {
    switch (format) {
    case DQ_TEX_FORMAT_PAL4:
        return 2u;
    case DQ_TEX_FORMAT_A3I5:
    case DQ_TEX_FORMAT_A5I3:
        /* GBATEK: A3I5 and A5I3 texels each occupy 8 bits. */
        return 8u;
    case DQ_TEX_FORMAT_PAL16:
        return 4u;
    case DQ_TEX_FORMAT_PAL256:
        return 8u;
    case DQ_TEX_FORMAT_DIRECT:
        return 16u;
    default:
        return 0u; /* format 5 lives in 4x4 blocks, not a packed texel stream */
    }
}

/* One palette entry at an absolute byte offset, as opaque RGBA. */
static bool fetch_palette(const dq_nsbtx *tx, uint32_t at, uint8_t *out) {
    if ((uint64_t)at + 2u > (uint64_t)tx->size) {
        return false;
    }
    uint16_t colour;
    memcpy(&colour, tx->data + at, sizeof colour);
    decode_rgb555(colour, out);
    return true;
}

static void average(const uint8_t *a, const uint8_t *b, uint8_t *out) {
    for (unsigned i = 0; i < 4u; ++i) {
        out[i] = (uint8_t)(((uint32_t)a[i] + (uint32_t)b[i]) / 2u);
    }
}

/* (3*a + 5*b) / 8, the two interpolated colours of mode 3. */
static void mix358(const uint8_t *a, const uint8_t *b, uint8_t *out) {
    for (unsigned i = 0; i < 4u; ++i) {
        out[i] = (uint8_t)((3u * (uint32_t)a[i] + 5u * (uint32_t)b[i]) / 8u);
    }
}

/* Format 5 block-compressed textures.
 *
 * Rules (scurest/nsbmd_docs, "Textures & Palettes", plus apicula
 * decode_texture.rs):
 *   - the texture's offset_shr_3 field is shifted left 3 for the 4x4 block data
 *     (Block2, u32 per block) and left 2 for the attribute stream (Block3, u16
 *     per block): "texture data at offset X into Block2 is at offset X/2 into
 *     Block3";
 *   - block index = (width/4) * (y/4) + (x/4); texel offset within the block is
 *     2 * (4*(y%4) + (x%4)) bits;
 *   - attribute bits 14-16 are the two-bit block mode, bits 0-14 the palette
 *     address, shifted left 1 (apicula: `pal_addr = extra.bits(0,14) << 1`);
 *   - mode 0: texels 0-2 are colours 0-2, texel 3 is transparent;
 *     mode 1: 0/1 are colours 0/1, 2 is their average, 3 transparent;
 *     mode 2: texels 0-3 are colours 0-3;
 *     mode 3: 2 is (3*c1 + 5*c0)/8 and 3 is (3*c0 + 5*c1)/8.
 * A dimension that is not a multiple of 4, a block or attribute range past the
 * buffer, and a palette lookup outside the buffer all fail by name. */
static bool decode_compressed(const dq_nsbtx *tx, const dq_nsbtx_texture *t,
                              int palette_index, uint8_t *rgba,
                              dq_tex_error *error) {
    if (t->width == 0u || t->height == 0u || (t->width % 4u) != 0u ||
        (t->height % 4u) != 0u) {
        *error = DQ_TEX_ERR_FORMAT;
        return false;
    }
    const uint32_t blocks_x = t->width / 4u;
    const uint32_t blocks_y = t->height / 4u;
    const uint64_t blocks = (uint64_t)blocks_x * (uint64_t)blocks_y;
    if (!in_range(t->data_offset, blocks * 4u, tx->size) ||
        !in_range(t->secondary_offset, blocks * 2u, tx->size)) {
        *error = DQ_TEX_ERR_RANGE;
        return false;
    }
    if (palette_index < 0 || (unsigned)palette_index >= tx->palette_count) {
        *error = DQ_TEX_ERR_PALETTE;
        return false;
    }
    const uint32_t pal_at = tx->palettes[palette_index].data_offset;
    const uint8_t *block_ptr = tx->data + t->data_offset;
    const uint8_t *attr_ptr = tx->data + t->secondary_offset;
    for (uint32_t y = 0; y < t->height; ++y) {
        for (uint32_t x = 0; x < t->width; ++x) {
            const uint32_t b = blocks_x * (y / 4u) + (x / 4u);
            const uint32_t attr = rd16(attr_ptr + b * 2u);
            /* apicula: `mode = extra.bits(14,16)`, i.e. two bits, so 0-3 are
             * the only modes the sources describe. */
            const uint32_t mode = (attr >> 14) & 3u;
            const uint32_t texel_off = 2u * (4u * (y % 4u) + (x % 4u));
            const uint32_t texel = (rd32(block_ptr + b * 4u) >> texel_off) & 3u;
            const uint32_t base = pal_at + ((attr & 0x3FFFu) << 1);
            uint8_t *out = rgba + ((size_t)y * t->width + x) * 4u;
            uint8_t c0[4];
            uint8_t c1[4];
            uint8_t mixed[4];
            uint8_t c2[4];
            bool transparent = false;
            switch (mode) {
            case 0:
                if (texel == 3u) {
                    transparent = true;
                } else if (!fetch_palette(tx, base + texel * 2u, c0)) {
                    *error = DQ_TEX_ERR_RANGE;
                    return false;
                }
                break;
            case 1:
                if (texel == 3u) {
                    transparent = true;
                } else {
                    if (!fetch_palette(tx, base, c0) ||
                        !fetch_palette(tx, base + 2u, c1)) {
                        *error = DQ_TEX_ERR_RANGE;
                        return false;
                    }
                    if (texel == 2u) {
                        average(c0, c1, mixed);
                        memcpy(c0, mixed, sizeof c0);
                    } else if (texel == 1u) {
                        memcpy(c0, c1, sizeof c0);
                    }
                }
                break;
            case 2:
                if (!fetch_palette(tx, base + texel * 2u, c0)) {
                    *error = DQ_TEX_ERR_RANGE;
                    return false;
                }
                break;
            default: /* mode 3 */
                if (!fetch_palette(tx, base, c0) ||
                    !fetch_palette(tx, base + 2u, c1)) {
                    *error = DQ_TEX_ERR_RANGE;
                    return false;
                }
                if (texel == 2u) {
                    mix358(c1, c0, mixed); /* (3*c1 + 5*c0) / 8 */
                    memcpy(c0, mixed, sizeof c0);
                } else if (texel == 3u) {
                    mix358(c0, c1, mixed); /* (3*c0 + 5*c1) / 8 */
                    memcpy(c0, mixed, sizeof c0);
                } else if (texel == 1u) {
                    memcpy(c0, c1, sizeof c0);
                }
                break;
            }
            (void)c2;
            if (transparent) {
                out[0] = out[1] = out[2] = out[3] = 0u;
            } else {
                memcpy(out, c0, 4u);
            }
        }
    }
    return true;
}

bool dq_nsbtx_decode_rgba8(const dq_nsbtx *tx, const dq_nsbtx_texture *texture,
                           int palette_index, uint8_t *rgba,
                           dq_tex_error *error) {
    dq_tex_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_TEX_OK;
    if (tx == NULL || texture == NULL || rgba == NULL) {
        *error = DQ_TEX_ERR_STATE;
        return false;
    }
    if (texture->width == 0u || texture->height == 0u) {
        *error = DQ_TEX_ERR_FORMAT;
        return false;
    }
    if (texture->format == DQ_TEX_FORMAT_COMPRESSED) {
        return decode_compressed(tx, texture, palette_index, rgba, error);
    }
    const uint32_t bits = texel_bits_for(texture->format);
    if (bits == 0u) {
        *error = DQ_TEX_ERR_FORMAT;
        return false;
    }
    uint64_t palette_colours = 0;
    if (texture->format == DQ_TEX_FORMAT_PAL4) {
        palette_colours = 4u;
    } else if (texture->format == DQ_TEX_FORMAT_PAL16) {
        palette_colours = 16u;
    } else if (texture->format == DQ_TEX_FORMAT_PAL256) {
        palette_colours = 256u;
    } else if (texture->format == DQ_TEX_FORMAT_A3I5) {
        palette_colours = 32u; /* 5-bit index: GBATEK */
    } else if (texture->format == DQ_TEX_FORMAT_A5I3) {
        palette_colours = 8u; /* 3-bit index: GBATEK */
    }

    const uint64_t texels = (uint64_t)texture->width * texture->height;
    const uint64_t need = (texels * bits) / 8u;
    if (!in_range(texture->data_offset, need, tx->size)) {
        *error = DQ_TEX_ERR_RANGE;
        return false;
    }

    const uint8_t *palette = NULL;
    if (palette_colours != 0u) {
        if (palette_index < 0 ||
            (unsigned)palette_index >= tx->palette_count) {
            *error = DQ_TEX_ERR_PALETTE;
            return false;
        }
        const uint64_t pal_bytes = palette_colours * 2u;
        if (!in_range(tx->palettes[palette_index].data_offset, pal_bytes,
                      tx->size)) {
            *error = DQ_TEX_ERR_PALETTE;
            return false;
        }
        palette = tx->data + tx->palettes[palette_index].data_offset;
    }

    /* Texels are a flat linear stream in row-major order (apicula's
     * decode_texture.rs takes texel n from data[n] in order, no 8x8 tiling). */
    const uint8_t *src = tx->data + texture->data_offset;
    for (uint64_t n = 0; n < texels; ++n) {
        uint8_t *out = rgba + n * 4u;
        if (texture->format == DQ_TEX_FORMAT_DIRECT) {
            uint16_t colour;
            memcpy(&colour, src + n * 2u, sizeof colour);
            out[0] = expand5((colour >> 0) & 0x1Fu);
            out[1] = expand5((colour >> 5) & 0x1Fu);
            out[2] = expand5((colour >> 10) & 0x1Fu);
            /* Bit 15 is the DS's 1-bit alpha: 0 is transparent. */
            out[3] = (colour & 0x8000u) != 0u ? 255u : 0u;
            continue;
        }
        uint32_t index;
        uint32_t alpha = 255u;
        if (texture->format == DQ_TEX_FORMAT_PAL4) {
            index = (src[n / 4u] >> ((n % 4u) * 2u)) & 0x3u;
        } else if (texture->format == DQ_TEX_FORMAT_PAL16) {
            index = (src[n / 2u] >> ((n % 2u) * 4u)) & 0xFu;
        } else if (texture->format == DQ_TEX_FORMAT_PAL256) {
            index = src[n];
        } else if (texture->format == DQ_TEX_FORMAT_A3I5) {
            /* GBATEK format 1: 5-bit colour index in bits 0-4, 3-bit alpha in
             * bits 5-7. */
            const uint32_t texel = src[n];
            index = texel & 0x1Fu;
            alpha = expand3((texel >> 5) & 0x7u);
        } else { /* DQ_TEX_FORMAT_A5I3 */
            /* GBATEK format 6: 3-bit colour index in bits 0-2, 5-bit alpha in
             * bits 3-7. */
            const uint32_t texel = src[n];
            index = texel & 0x7u;
            alpha = expand5((texel >> 3) & 0x1Fu);
        }
        if (index == 0u && texture->color0_transparent) {
            out[0] = out[1] = out[2] = out[3] = 0u;
            continue;
        }
        uint16_t colour;
        memcpy(&colour, palette + index * 2u, sizeof colour);
        decode_rgb555(colour, out);
        out[3] = (uint8_t)alpha;
    }
    return true;
}
