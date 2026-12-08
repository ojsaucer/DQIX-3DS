/* NSBTX metadata and texel-decoding tests (priority 8).
 *
 * The container is assembled here from GBATEK's documented BTX0/TEX0 layout and
 * the texel rules are the ones recorded in docs/re/ASSET_FORMATS.md
 * (scurest/apicula decode_texture.rs for the linear stream; GBATEK for the
 * per-format bit packing). No game file is involved: every expected byte below
 * is stated by this test.
 *
 * Layout used below (absolute offsets):
 *
 *   0x00 BTX0 header (0x10 bytes), chunk offset at 0x10 -> 0x14
 *   0x14 TEX0 chunk header (0x3C bytes)
 *   0x50 texture dictionary (1 entry, 8-byte entry, name "hero")
 *   0x7C palette dictionary (1 entry, 4-byte entry, name "hero")
 *   0xA0 palette data (up to 512 bytes)
 *   0x2A0 texel data (up to 128 bytes)
 */
#include "harness.h"

#include "dqix3ds/nsbtx.h"

#include <stdint.h>
#include <string.h>

#define FIXTURE_SIZE 0x400u
#define TEX0_AT 0x14u
#define TEXDICT_AT 0x50u
#define PALDICT_AT 0x7Cu
#define PALDATA_AT 0xA0u
#define TEXDATA_AT 0x2A0u

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)(v >> 24);
}

static void put_name(uint8_t *p, const char *name) {
    size_t i = 0;
    for (; i < DQ_NSBTX_NAME_SIZE && name[i] != '\0'; ++i) {
        p[i] = (uint8_t)name[i];
    }
    for (; i < DQ_NSBTX_NAME_SIZE; ++i) {
        p[i] = 0u;
    }
}

/* One-entry dictionary with no Patricia nodes (data section at 0x0C). */
static void put_dict(uint8_t *buf, uint32_t at, unsigned count,
                     uint16_t entry_size, const char *name) {
    uint8_t *d = buf + at;
    d[1] = (uint8_t)count;
    put16(d + 4, 8u);
    put16(d + 6, 0x0Cu);
    put16(d + 0x0C, entry_size);
    put16(d + 0x0E, (uint16_t)(4u + count * entry_size));
    put_name(buf + at + 0x0C + 4u + count * entry_size, name);
}

/* `format` is a TEXIMAGE_PARAM format code; 8x8 texels in every case. */
static void build_fixture(uint8_t *buf, unsigned format, bool color0_clear) {
    memset(buf, 0, FIXTURE_SIZE);
    memcpy(buf, "BTX0", 4u);
    put16(buf + 4, 0xFEFFu);
    put16(buf + 6, 1u);
    put32(buf + 8, FIXTURE_SIZE);
    put16(buf + 0x0C, 0x10u);
    put16(buf + 0x0E, 1u);
    put32(buf + 0x10, TEX0_AT);

    memcpy(buf + TEX0_AT, "TEX0", 4u);
    put32(buf + TEX0_AT + 4u, FIXTURE_SIZE - TEX0_AT);
    put16(buf + TEX0_AT + 0x0E, (uint16_t)(TEXDICT_AT - TEX0_AT));
    put32(buf + TEX0_AT + 0x14, TEXDATA_AT - TEX0_AT);
    put32(buf + TEX0_AT + 0x34, PALDICT_AT - TEX0_AT);
    put32(buf + TEX0_AT + 0x38, PALDATA_AT - TEX0_AT);

    put_dict(buf, TEXDICT_AT, 1u, 8u, "hero");
    const uint32_t image_param =
        (format << 26) | (color0_clear ? (1u << 29) : 0u);
    put32(buf + TEXDICT_AT + 0x0C + 4u, image_param);
    put32(buf + TEXDICT_AT + 0x0C + 8u, 8u | (8u << 11));

    put_dict(buf, PALDICT_AT, 1u, 4u, "hero");
    put16(buf + PALDICT_AT + 0x0C + 4u, 0u);
}

/* RGB555 word from 5-bit channels. */
static uint16_t rgb555(unsigned r, unsigned g, unsigned b) {
    return (uint16_t)((r & 31u) | ((g & 31u) << 5) | ((b & 31u) << 10));
}

static void put_palette(uint8_t *buf, unsigned colours, unsigned pattern) {
    for (unsigned i = 0; i < colours; ++i) {
        /* A recognisable ramp so a wrong index is visible in the assertion. */
        const uint16_t colour = pattern == 0u
                                    ? rgb555(i, 0u, 0u)
                                    : rgb555(0u, i, 0u);
        put16(buf + PALDATA_AT + i * 2u, colour);
    }
}

TEST_CASE(test_nsbtx_reads_textures_and_palettes) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, false);
    put_palette(buf, 16u, 0u);

    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "ok");
    CHECK_EQ_INT(tx.texture_count, 1u);
    CHECK_EQ_INT(tx.palette_count, 1u);
    CHECK_EQ_STR(tx.textures[0].name, "hero");
    CHECK_EQ_INT(tx.textures[0].width, 8u);
    CHECK_EQ_INT(tx.textures[0].height, 8u);
    CHECK_EQ_INT(tx.textures[0].format, DQ_TEX_FORMAT_PAL16);
    CHECK(!tx.textures[0].color0_transparent);
    CHECK_EQ_INT(tx.textures[0].data_offset, TEXDATA_AT);
    CHECK_EQ_INT(tx.textures[0].data_size, 32u); /* 8x8 at 4 bits */
    CHECK_EQ_STR(tx.palettes[0].name, "hero");
    CHECK_EQ_INT(tx.palettes[0].data_offset, PALDATA_AT);
    CHECK_EQ_INT(dq_nsbtx_find_texture(&tx, "hero"), 0);
    CHECK_EQ_INT(dq_nsbtx_find_texture(&tx, "nobody"), -1);
}

TEST_CASE(test_nsbtx_decodes_16_colour_texels) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, false);
    put_palette(buf, 16u, 0u);
    /* 4 bits per texel, first texel in the LSBs of byte 0: byte i holds texels
     * (2i % 16) and (2i+1 % 16), low nibble first. */
    for (unsigned i = 0; i < 32u; ++i) {
        const unsigned low = (2u * i) % 16u;
        const unsigned high = (2u * i + 1u) % 16u;
        buf[TEXDATA_AT + i] = (uint8_t)(low | (high << 4));
    }
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));

    uint8_t rgba[8u * 8u * 4u];
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 0, rgba, &terr));
    CHECK_EQ_STR(dq_tex_error_name(terr), "ok");

    /* Pixel 0 uses palette entry 0 = rgb555(0,0,0): black, fully opaque. */
    CHECK_EQ_INT(rgba[0], 0);
    CHECK_EQ_INT(rgba[1], 0);
    CHECK_EQ_INT(rgba[2], 0);
    CHECK_EQ_INT(rgba[3], 255);
    /* Pixel 1 uses entry 1 = rgb555(1,0,0): red channel 1 -> 1*8+0 = 8. */
    CHECK_EQ_INT(rgba[4], (1u << 3) | (1u >> 2));
    CHECK_EQ_INT(rgba[5], 0);
    CHECK_EQ_INT(rgba[7], 255);
    /* Pixel 15 uses entry 15 = rgb555(15,0,0) -> 15*8+3 = 123. */
    const unsigned last = 15u * 4u;
    CHECK_EQ_INT(rgba[last], (15u << 3) | (15u >> 2));
    /* Pixel 16 wraps to entry 0: the stream is linear, so row 2 starts with the
     * same colour as row 1's first texel. */
    CHECK_EQ_INT(rgba[16u * 4u], 0);
}

TEST_CASE(test_nsbtx_color0_can_be_made_transparent) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, true); /* TEXIMAGE_PARAM bit 29 */
    put_palette(buf, 16u, 0u);
    memset(buf + TEXDATA_AT, 0, 32u); /* every texel indexes colour 0 */
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK(tx.textures[0].color0_transparent);

    uint8_t rgba[8u * 8u * 4u];
    memset(rgba, 0x11, sizeof rgba);
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 0, rgba, &terr));
    CHECK_EQ_INT(rgba[0], 0);
    CHECK_EQ_INT(rgba[3], 0); /* alpha 0: colour 0 is see-through */
}

TEST_CASE(test_nsbtx_decodes_4_colour_texels_low_bits_first) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_PAL4, false);
    put_palette(buf, 4u, 1u); /* green ramp */
    /* 2 bits per texel: byte 0 = texels 0..3 in bits 0-1, 2-3, 4-5, 6-7. */
    buf[TEXDATA_AT] = (uint8_t)(0u | (1u << 2) | (2u << 4) | (3u << 6));
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_INT(tx.textures[0].data_size, 16u); /* 8x8 at 2 bits */

    uint8_t rgba[8u * 8u * 4u];
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 0, rgba, &terr));
    CHECK_EQ_INT(rgba[0], 0);              /* texel 0 = index 0 = rgb555(0,0,0) */
    CHECK_EQ_INT(rgba[4 + 1], (1u << 3));  /* texel 1 = index 1 = green 1 */
    CHECK_EQ_INT(rgba[8 + 1], (2u << 3));  /* texel 2 = index 2 */
    CHECK_EQ_INT(rgba[12 + 1], (3u << 3)); /* texel 3 = index 3 */
}

TEST_CASE(test_nsbtx_decodes_256_colour_texels) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_PAL256, false);
    put_palette(buf, 256u, 0u);
    for (unsigned i = 0; i < 64u; ++i) {
        buf[TEXDATA_AT + i] = (uint8_t)i; /* texel n = index n */
    }
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_INT(tx.textures[0].data_size, 64u); /* 8x8 at 8 bits */

    uint8_t rgba[8u * 8u * 4u];
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 0, rgba, &terr));
    /* Palette entry 63 holds a 5-bit red of 63 & 31 = 31, so the channel
     * expands to 255: a palette word cannot carry more than 5 bits per
     * channel, which the expected byte states rather than the index. */
    CHECK_EQ_INT(rgba[63u * 4u], 255);
}

TEST_CASE(test_nsbtx_decodes_direct_colour_texels) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_DIRECT, false);
    /* 16 bits per texel, first texel in halfword 0: bit0-4 R, 5-9 G, 10-14 B,
     * bit15 alpha (0 = transparent). */
    put16(buf + TEXDATA_AT, (uint16_t)(rgb555(31u, 0u, 0u) | 0x8000u));
    put16(buf + TEXDATA_AT + 2u, (uint16_t)rgb555(0u, 0u, 31u)); /* alpha 0 */
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_INT(tx.textures[0].data_size, 128u); /* 8x8 at 16 bits */

    uint8_t rgba[8u * 8u * 4u];
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], -1, rgba, &terr));
    CHECK_EQ_INT(rgba[0], 255); /* red */
    CHECK_EQ_INT(rgba[1], 0);
    CHECK_EQ_INT(rgba[2], 0);
    CHECK_EQ_INT(rgba[3], 255); /* bit 15 set */
    CHECK_EQ_INT(rgba[6], 255); /* blue on texel 1 */
    CHECK_EQ_INT(rgba[7], 0);   /* bit 15 clear: transparent */
}

TEST_CASE(test_nsbtx_decodes_a3i5_texels) {
    /* GBATEK format 1: 8-bit texels, colour index in bits 0-4, 3-bit alpha in
     * bits 5-7, 32-colour palette. */
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_A3I5, false);
    put_palette(buf, 32u, 0u); /* red ramp: entry i has red = i & 31 */
    buf[TEXDATA_AT] = (uint8_t)(1u | (7u << 5));  /* index 1, alpha 7 */
    buf[TEXDATA_AT + 1u] = (uint8_t)(2u | (0u << 5)); /* index 2, alpha 0 */
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_INT(tx.textures[0].data_size, 64u); /* 8x8 at 8 bits */

    uint8_t rgba[8u * 8u * 4u];
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 0, rgba, &terr));
    CHECK_EQ_INT(rgba[0], 8);   /* palette entry 1 -> red 1*8+0 */
    CHECK_EQ_INT(rgba[3], 255); /* alpha 7 expands to 255 */
    CHECK_EQ_INT(rgba[4], 16);  /* palette entry 2 -> red 16 */
    CHECK_EQ_INT(rgba[7], 0);   /* alpha 0 is transparent */
}

TEST_CASE(test_nsbtx_decodes_a5i3_texels) {
    /* GBATEK format 6: 8-bit texels, colour index in bits 0-2, 5-bit alpha in
     * bits 3-7, 8-colour palette. */
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_A5I3, false);
    put_palette(buf, 8u, 1u); /* green ramp */
    buf[TEXDATA_AT] = (uint8_t)(3u | (31u << 3)); /* index 3, alpha 31 */
    buf[TEXDATA_AT + 1u] = (uint8_t)(1u | (16u << 3)); /* index 1, alpha 16 */
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));

    uint8_t rgba[8u * 8u * 4u];
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 0, rgba, &terr));
    CHECK_EQ_INT(rgba[1], 24);  /* palette entry 3 -> green 3*8 */
    CHECK_EQ_INT(rgba[3], 255); /* alpha 31 expands to 255 */
    CHECK_EQ_INT(rgba[4 + 1], 8); /* palette entry 1 -> green 8 */
    CHECK_EQ_INT(rgba[4 + 3], (16u << 3) | (16u >> 2)); /* alpha 16 -> 132 */
}

TEST_CASE(test_nsbtx_refuses_formats_it_does_not_decode) {
    uint8_t buf[FIXTURE_SIZE];
    uint8_t rgba[8u * 8u * 4u];
    memset(rgba, 0xAA, sizeof rgba);
    dq_tex_error terr = DQ_TEX_OK;
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;

    /* A palette format without a usable palette is refused, not defaulted. */
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, false);
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK(!dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], -1, rgba, &terr));
    CHECK_EQ_STR(dq_tex_error_name(terr), "palette");
    CHECK(!dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 7, rgba, &terr));
    CHECK_EQ_STR(dq_tex_error_name(terr), "palette");
}

/* 4x4 block data at 0x2A0, attributes at 0x2B0: the compressed fields in the
 * TEX0 header point at them, relative to TEX0. */
#define ATTR_AT 0x2B0u

static void set_compressed_offsets(uint8_t *buf) {
    put32(buf + TEX0_AT + 0x24u, TEXDATA_AT - TEX0_AT);
    put32(buf + TEX0_AT + 0x28u, ATTR_AT - TEX0_AT);
}

static void set_attr(uint8_t *buf, unsigned block, unsigned mode,
                     unsigned pal_addr_words) {
    put16(buf + ATTR_AT + block * 2u,
          (uint16_t)((mode << 14) | (pal_addr_words & 0x3FFFu)));
}

TEST_CASE(test_nsbtx_decodes_compressed_blocks) {
    /* Rules: scurest/nsbmd_docs (Block2 u32 per block, Block3 u16 attributes,
     * offset shifted 3 for Block2 and 2 for Block3) and apicula
     * decode_texture.rs (block index, texel offset, mode in bits 14-16, palette
     * address bits 0-14 shifted left 1, the four modes' colour rules). */
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_COMPRESSED, false);
    set_compressed_offsets(buf);
    put_palette(buf, 4u, 0u); /* entry i has red = i */
    for (unsigned b = 0; b < 4u; ++b) {
        put32(buf + TEXDATA_AT + b * 4u, 0x55555555u); /* every texel = 1 */
    }
    /* block0: mode 2, every texel 0, palette address 1 -> the base is entry 1,
     * so colour 0 is entry 1 (red 8): the address really shifts left by one. */
    put32(buf + TEXDATA_AT, 0u);
    set_attr(buf, 0u, 2u, 1u);
    /* block1: mode 0 with every texel 3, which is transparent. */
    set_attr(buf, 1u, 0u, 0u);
    put32(buf + TEXDATA_AT + 4u, 0xFFFFFFFFu);
    /* block2: mode 1, every texel 2 -> average of colours 0 and 1. */
    set_attr(buf, 2u, 1u, 0u);
    put32(buf + TEXDATA_AT + 8u, 0xAAAAAAAAu); /* every texel = 2 */
    /* block3: mode 3, every texel 2 -> (3*c1 + 5*c0)/8. */
    set_attr(buf, 3u, 3u, 0u);
    put32(buf + TEXDATA_AT + 12u, 0xAAAAAAAAu);

    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_INT(tx.textures[0].format, DQ_TEX_FORMAT_COMPRESSED);
    CHECK_EQ_INT(tx.textures[0].data_size, 0u); /* block-based, not packed */
    CHECK_EQ_INT(tx.textures[0].data_offset, TEXDATA_AT);
    CHECK_EQ_INT(tx.textures[0].secondary_offset, ATTR_AT);

    uint8_t rgba[8u * 8u * 4u];
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 0, rgba, &terr));
    CHECK_EQ_STR(dq_tex_error_name(terr), "ok");
    /* Block 0, texel (0,0): mode 2 colour 0 from palette entry 1, red 8. */
    CHECK_EQ_INT(rgba[0], 8);
    CHECK_EQ_INT(rgba[3], 255);
    /* Block 1, texel (4,0) = (0,0) of the block: mode 0 texel 3 is clear. */
    CHECK_EQ_INT(rgba[4u * 4u + 3u], 0);
    /* Block 2, texel (0,4): mode 1 texel 2 = average(0, 8) = 4. */
    CHECK_EQ_INT(rgba[((size_t)4u * 8u) * 4u], 4);
    /* Block 3, texel (4,4): mode 3 texel 2 = (3*8 + 5*0)/8 = 3. */
    CHECK_EQ_INT(rgba[((size_t)4u * 8u + 4u) * 4u], 3);
}

TEST_CASE(test_nsbtx_refuses_compressed_ranges_past_the_buffer) {
    /* The mode field is two bits (apicula: `bits(14,16)`), so there is no mode
     * above 3 to refuse; what can be wrong is the stream itself. */
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_COMPRESSED, false);
    set_compressed_offsets(buf);
    put_palette(buf, 4u, 0u);
    for (unsigned b = 0; b < 4u; ++b) {
        set_attr(buf, b, 2u, 0u);
        put32(buf + TEXDATA_AT + b * 4u, 0u);
    }
    /* Move Block3 to 4 bytes before the end: its 8 attribute bytes do not fit. */
    put32(buf + TEX0_AT + 0x28u, FIXTURE_SIZE - 4u - TEX0_AT);
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    uint8_t rgba[8u * 8u * 4u];
    memset(rgba, 0xAA, sizeof rgba);
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(!dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], 0, rgba, &terr));
    CHECK_EQ_STR(dq_tex_error_name(terr), "range");
    CHECK_EQ_INT(rgba[0], 0xAAu); /* nothing was written */
}

TEST_CASE(test_nsbtx_rejects_malformed_files) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, false);
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_OK;

    CHECK(!dq_nsbtx_parse(buf, 0x10u, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "short");

    memcpy(buf, "BTX1", 4u);
    CHECK(!dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "stamp");
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, false);

    put16(buf + 4, 0x1234u);
    CHECK(!dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "bom");
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, false);

    put32(buf + 0x10, 0xFF00u);
    CHECK(!dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "range");
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, false);

    put16(buf + TEX0_AT + 0x0E, 0x7FF0u);
    CHECK(!dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "range");
}

TEST_CASE(test_nsbtx_accepts_a_bare_tex0_chunk) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, DQ_TEX_FORMAT_PAL16, false);
    const size_t chunk_size = FIXTURE_SIZE - TEX0_AT;
    uint8_t *chunk = buf + TEX0_AT;
    /* The chunk's offsets are already relative to TEX0, so parsing it from its
     * own start yields the same texture. */
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(chunk, chunk_size, &tx, &err));
    CHECK_EQ_INT(tx.texture_count, 1u);
    CHECK_EQ_STR(tx.textures[0].name, "hero");
}

void test_nsbtx_all(void) {
    test_nsbtx_reads_textures_and_palettes();
    test_nsbtx_decodes_16_colour_texels();
    test_nsbtx_color0_can_be_made_transparent();
    test_nsbtx_decodes_4_colour_texels_low_bits_first();
    test_nsbtx_decodes_256_colour_texels();
    test_nsbtx_decodes_direct_colour_texels();
    test_nsbtx_decodes_a3i5_texels();
    test_nsbtx_decodes_a5i3_texels();
    test_nsbtx_decodes_compressed_blocks();
    test_nsbtx_refuses_compressed_ranges_past_the_buffer();
    test_nsbtx_refuses_formats_it_does_not_decode();
    test_nsbtx_rejects_malformed_files();
    test_nsbtx_accepts_a_bare_tex0_chunk();
}
