/* `.spr` decoder tests.
 *
 * The fixtures are synthetic, so nothing here depends on the owner's dump.
 * What they pin down is the layout that took a measurement to get right: a
 * piece's rows are contiguous (stride = width / 2 at 4bpp), not 8x8 tiles.
 * The 16-wide piece below fails under the tile reading, which is exactly the
 * bug CTR-169 shipped and CTR-170 fixed.
 */
#include "harness.h"

#include "dqix3ds/spr.h"

#include <stdint.h>
#include <string.h>

static size_t put_u16(uint8_t *at, uint16_t v) {
    at[0] = (uint8_t)(v & 0xFFu);
    at[1] = (uint8_t)(v >> 8);
    return 2u;
}

static size_t put_u32(uint8_t *at, uint32_t v) {
    at[0] = (uint8_t)(v & 0xFFu);
    at[1] = (uint8_t)((v >> 8) & 0xFFu);
    at[2] = (uint8_t)((v >> 16) & 0xFFu);
    at[3] = (uint8_t)((v >> 24) & 0xFFu);
    return 4u;
}

/* 16x16, 4bpp, two pieces. Piece A is 16x8 at (0,0) with pixel (x,y) set to
 * index (x + y) & 15; piece B is 8x8 at (8,8) with every pixel index 6. */
static size_t build_sprite(uint8_t *buf) {
    size_t p = 0;
    p += put_u16(buf + p, 1u);      /* one texture */
    p += put_u16(buf + p, 3u);      /* 4bpp */
    p += put_u16(buf + p, 16u);     /* width */
    p += put_u16(buf + p, 16u);     /* height */
    p += put_u32(buf + p, 2u);      /* two pieces */
    p += put_u16(buf + p, 0u);      /* piece A x */
    p += put_u16(buf + p, 0u);      /* piece A y */
    p += put_u16(buf + p, 1u);      /* 16 wide */
    p += put_u16(buf + p, 0u);      /* 8 high */
    for (unsigned y = 0; y < 8u; ++y) {
        for (unsigned x = 0; x < 16u; x += 2u) {
            buf[p++] = (uint8_t)(((x + y) & 0x0Fu) |
                                 (((x + 1u + y) & 0x0Fu) << 4));
        }
    }
    p += put_u16(buf + p, 8u);      /* piece B x */
    p += put_u16(buf + p, 8u);      /* piece B y */
    p += put_u16(buf + p, 0u);      /* 8 wide */
    p += put_u16(buf + p, 0u);      /* 8 high */
    for (unsigned i = 0; i < 32u; ++i) {
        buf[p++] = 0x66u;           /* every pixel index 6 */
    }
    p += put_u32(buf + p, 16u);     /* sixteen palette entries */
    p += put_u16(buf + p, 0x0000u); /* 0: the key colour */
    for (unsigned i = 1; i < 16u; ++i) {
        p += put_u16(buf + p, (uint16_t)(0x8000u | i));
    }
    p += put_u32(buf + p, 0u);      /* no animations */
    return p;
}

/* 8bpp variant whose only pixel index has no palette entry. */
static size_t build_eight_bpp(uint8_t *buf) {
    size_t p = 0;
    p += put_u16(buf + p, 1u);
    p += put_u16(buf + p, 4u);      /* 8bpp */
    p += put_u16(buf + p, 8u);
    p += put_u16(buf + p, 8u);
    p += put_u32(buf + p, 1u);
    p += put_u16(buf + p, 0u);
    p += put_u16(buf + p, 0u);
    p += put_u16(buf + p, 0u);
    p += put_u16(buf + p, 0u);
    for (unsigned i = 0; i < 64u; ++i) {
        buf[p++] = 5u;              /* index 5 */
    }
    p += put_u32(buf + p, 4u);      /* only four entries */
    for (unsigned i = 0; i < 4u; ++i) {
        p += put_u16(buf + p, 0x8000u);
    }
    p += put_u32(buf + p, 0u);
    return p;
}

TEST_CASE(rows_are_contiguous_within_a_piece) {
    uint8_t buf[512];
    const size_t length = build_sprite(buf);
    dq_spr_image image;
    char why[64] = "";
    memset(&image, 0, sizeof image);
    CHECK_EQ_INT(dq_spr_decode(buf, length, 0u, &image, why, sizeof why),
                 DQ_SPR_OK);
    CHECK_EQ_INT(image.width, 16u);
    CHECK_EQ_INT(image.height, 16u);
    if (image.rgba != NULL) {
        const uint8_t *row0_8 = image.rgba + 8u * 4u;          /* (8,0) */
        const uint8_t *row5_3 = image.rgba + (5u * 16u + 3u) * 4u;
        const uint8_t *piece_b = image.rgba + (8u * 16u + 8u) * 4u;
        const uint8_t *key = image.rgba;                        /* (0,0) */
        /* (8,0) is index 8: a tiled reading would have produced index 0. */
        CHECK_EQ_INT(row0_8[0], 66u);   /* (8 << 3) | (8 >> 2) */
        CHECK_EQ_INT(row0_8[3], 255u);
        CHECK_EQ_INT(row5_3[0], 66u);   /* (3 + 5) & 15 == 8 */
        CHECK_EQ_INT(piece_b[0], 49u);  /* index 6 -> (6 << 3) | 1 */
        CHECK_EQ_INT(piece_b[3], 255u);
        CHECK_EQ_INT(key[3], 0u);
    }
    dq_spr_image_free(&image);
    CHECK(image.rgba == NULL);
}

TEST_CASE(refuses_malformed_input) {
    uint8_t buf[512];
    const size_t length = build_sprite(buf);
    dq_spr_image image;
    char why[64];
    memset(&image, 0, sizeof image);
    CHECK_EQ_INT(dq_spr_decode(buf, 2u, 0u, &image, why, sizeof why),
                 DQ_SPR_ERR_SHORT);
    CHECK_EQ_INT(dq_spr_decode(buf, length, 1u, &image, why, sizeof why),
                 DQ_SPR_ERR_FORMAT);
    CHECK_EQ_INT(dq_spr_decode(buf, length - 8u, 0u, &image, why, sizeof why),
                 DQ_SPR_ERR_SHORT);

    uint8_t wrong_format[512];
    const size_t wrong_length = build_sprite(wrong_format);
    wrong_format[2] = 2u;
    wrong_format[3] = 0u;
    CHECK_EQ_INT(
        dq_spr_decode(wrong_format, wrong_length, 0u, &image, why, sizeof why),
        DQ_SPR_ERR_FORMAT);

    uint8_t eight_bpp[256];
    const size_t eight_length = build_eight_bpp(eight_bpp);
    CHECK_EQ_INT(dq_spr_decode(eight_bpp, eight_length, 0u, &image, why,
                               sizeof why),
                 DQ_SPR_ERR_PALETTE);
}

void test_spr_all(void) {
    rows_are_contiguous_within_a_piece();
    refuses_malformed_input();
}
