/* `.spr` decoder tests (M3 / CTR-168 step 1).
 *
 * The fixtures are synthetic, so nothing here depends on the owner's dump:
 * the point is the layout rules SPRSprite::LoadFromSPR documents, namely two
 * 4bpp 8x8 pieces placed at different corners, the low nibble first, and the
 * BGR555 bit 15 that decides alpha.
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

/* 16x16, 4bpp, two 8x8 pieces: index 1 in the top-left, index 2 in the
 * bottom-right, top-right and bottom-left left uncovered (index 0). */
static size_t build_sprite(uint8_t *buf, size_t cap) {
    size_t p = 0;
    p += put_u16(buf + p, 1u);          /* one texture */
    p += put_u16(buf + p, 3u);          /* 4bpp */
    p += put_u16(buf + p, 16u);         /* width */
    p += put_u16(buf + p, 16u);         /* height */
    p += put_u32(buf + p, 2u);          /* pieces */
    p += put_u16(buf + p, 0u);          /* x */
    p += put_u16(buf + p, 0u);          /* y */
    p += put_u16(buf + p, 0u);          /* log2(8/8) wide */
    p += put_u16(buf + p, 0u);          /* log2(8/8) high */
    for (int i = 0; i < 32; ++i) {
        buf[p++] = 0x11u;               /* both pixels index 1 */
    }
    p += put_u16(buf + p, 8u);          /* x */
    p += put_u16(buf + p, 8u);          /* y */
    p += put_u16(buf + p, 0u);          /* log2(8/8) wide */
    p += put_u16(buf + p, 0u);          /* log2(8/8) high */
    for (int i = 0; i < 32; ++i) {
        buf[p++] = 0x22u;               /* both pixels index 2 */
    }
    p += put_u32(buf + p, 3u);          /* three palette entries */
    p += put_u16(buf + p, 0x0000u);     /* 0: transparent black */
    p += put_u16(buf + p, 0x801Fu);     /* 1: opaque red */
    p += put_u16(buf + p, 0x83E0u);     /* 2: opaque green */
    p += put_u32(buf + p, 1u);          /* one animation name */
    p += 30u;                           /* its name, unused here */
    (void)cap;
    return p;
}

TEST_CASE(decode_places_pieces_and_expands_palette) {
    uint8_t buf[256];
    const size_t length = build_sprite(buf, sizeof buf);
    dq_spr_image image;
    char why[64] = "";
    memset(&image, 0, sizeof image);
    CHECK_EQ_INT(dq_spr_decode(buf, length, 0u, &image, why, sizeof why),
                 DQ_SPR_OK);
    CHECK_EQ_INT(image.width, 16u);
    CHECK_EQ_INT(image.height, 16u);
    if (image.rgba != NULL) {
        const uint8_t *top_left = image.rgba;
        const uint8_t *bottom_right = image.rgba + (8u * 16u + 8u) * 4u;
        const uint8_t *uncovered = image.rgba + (8u * 16u) * 4u;
        CHECK_EQ_INT(top_left[0], 255u);   /* red 5-bit 31 -> 8-bit 255 */
        CHECK_EQ_INT(top_left[1], 0u);
        CHECK_EQ_INT(top_left[2], 0u);
        CHECK_EQ_INT(top_left[3], 255u);
        CHECK_EQ_INT(bottom_right[0], 0u);
        CHECK_EQ_INT(bottom_right[1], 255u);
        CHECK_EQ_INT(bottom_right[3], 255u);
        CHECK_EQ_INT(uncovered[3], 0u);    /* index 0 is the key colour */
    }
    dq_spr_image_free(&image);
    CHECK(image.rgba == NULL);
}

TEST_CASE(refuses_malformed_input) {
    uint8_t buf[256];
    const size_t length = build_sprite(buf, sizeof buf);
    dq_spr_image image;
    char why[64];
    memset(&image, 0, sizeof image);
    CHECK_EQ_INT(dq_spr_decode(buf, 2u, 0u, &image, why, sizeof why),
                 DQ_SPR_ERR_SHORT);
    CHECK_EQ_INT(dq_spr_decode(buf, length, 1u, &image, why, sizeof why),
                 DQ_SPR_ERR_FORMAT);
    CHECK_EQ_INT(dq_spr_decode(buf, length - 40u, 0u, &image, why, sizeof why),
                 DQ_SPR_ERR_SHORT);

    /* A pixel index past the palette must be refused, not clamped. */
    uint8_t bad[256];
    const size_t bad_length = build_sprite(bad, sizeof bad);
    bad[20] = 0x55u; /* first tile byte: both pixels index 5 */
    CHECK_EQ_INT(dq_spr_decode(bad, bad_length, 0u, &image, why, sizeof why),
                 DQ_SPR_ERR_PALETTE);

    /* Format 2 is neither 4bpp nor 8bpp. */
    uint8_t wrong_format[256];
    const size_t wrong_length = build_sprite(wrong_format, sizeof wrong_format);
    wrong_format[2] = 2u;
    wrong_format[3] = 0u;
    CHECK_EQ_INT(
        dq_spr_decode(wrong_format, wrong_length, 0u, &image, why, sizeof why),
        DQ_SPR_ERR_FORMAT);
}

void test_spr_all(void) {
    decode_places_pieces_and_expands_palette();
    refuses_malformed_input();
}
