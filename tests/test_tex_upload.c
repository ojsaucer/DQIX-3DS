/* GPU_RGBA8 texture layout tests (CTR-173).
 *
 * These pin down the layout that devkitPro's `tex3ds` produces, measured by
 * converting a 32x32 image in which every pixel was distinct and reading back
 * where each one landed. The view shipped without it and drew noise at 8x, so
 * the two facts are asserted separately here: the A,B,G,R byte order, and the
 * 8x8 Morton block order with x in the even bits and y in the odd bits.
 */
#include "harness.h"

#include "dqix3ds/tex_upload.h"

#include <stdint.h>
#include <string.h>

/* Unique RGBA per (x, y) so a misplaced pixel cannot be mistaken for a
 * correctly placed one that happens to share its colour. */
static void fill_distinct(uint8_t *rgba, uint32_t width, uint32_t height) {
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            uint8_t *p = rgba + ((size_t)y * width + x) * 4u;
            p[0] = (uint8_t)(x * 8u + 1u);
            p[1] = (uint8_t)(y * 8u + 1u);
            p[2] = (uint8_t)((x * 33u + y * 7u) & 0xFFu);
            p[3] = 0xFFu;
        }
    }
}

/* Word index a pixel must occupy: 64 per block, blocks row-major. */
static size_t word_of(uint32_t x, uint32_t y, uint32_t tex_width) {
    uint32_t inside = 0;
    for (uint32_t bit = 0; bit < 3u; ++bit) {
        inside |= ((x >> bit) & 1u) << (2u * bit);
        inside |= ((y >> bit) & 1u) << (2u * bit + 1u);
    }
    return (size_t)((y >> 3u) * (tex_width >> 3u) + (x >> 3u)) * 64u + inside;
}

static void test_byte_count(void) {
    CHECK_EQ_INT(dq_tex_rgba8_bytes(8u, 8u), 256);
    CHECK_EQ_INT(dq_tex_rgba8_bytes(32u, 32u), 4096);
}

/* PICA200 RGBA8 keeps each pixel as A, B, G, R — the opposite of the memory
 * order a row copy produces. */
static void test_channel_order(void) {
    uint8_t rgba[8u * 8u * 4u];
    memset(rgba, 0, sizeof rgba);
    rgba[0] = 0x11u; /* R */
    rgba[1] = 0x22u; /* G */
    rgba[2] = 0x33u; /* B */
    rgba[3] = 0x44u; /* A */
    uint8_t out[8u * 8u * 4u];
    dq_tex_rgba8_tiled(rgba, 8u, 8u, 8u, 8u, out);
    CHECK_EQ_INT(out[0], 0x44u);
    CHECK_EQ_INT(out[1], 0x33u);
    CHECK_EQ_INT(out[2], 0x22u);
    CHECK_EQ_INT(out[3], 0x11u);
}

/* Positions inside the first block, from the measured converter output:
 * (1,0) -> 1, (0,1) -> 2, (1,1) -> 3, (2,0) -> 4, (3,0) -> 5, (4,0) -> 16,
 * (7,7) -> 63. A linear copy would give (1,0) -> 1 and (0,1) -> 8. */
static void test_morton_inside_block(void) {
    const uint32_t tex = 8u;
    uint8_t rgba[8u * 8u * 4u];
    fill_distinct(rgba, tex, tex);
    uint8_t out[8u * 8u * 4u];
    dq_tex_rgba8_tiled(rgba, tex, tex, tex, tex, out);
    for (uint32_t y = 0; y < tex; ++y) {
        for (uint32_t x = 0; x < tex; ++x) {
            const uint8_t *p = rgba + ((size_t)y * tex + x) * 4u;
            const uint8_t *got = out + word_of(x, y, tex) * 4u;
            CHECK_EQ_INT(got[0], p[3]);
            CHECK_EQ_INT(got[1], p[2]);
            CHECK_EQ_INT(got[2], p[1]);
            CHECK_EQ_INT(got[3], p[0]);
        }
    }
    /* The three positions that separate Morton from a row copy. */
    CHECK_EQ_INT(word_of(1u, 0u, tex), 1);
    CHECK_EQ_INT(word_of(0u, 1u, tex), 2);
    CHECK_EQ_INT(word_of(2u, 0u, tex), 4);
    CHECK_EQ_INT(word_of(0u, 2u, tex), 8);
    CHECK_EQ_INT(word_of(4u, 0u, tex), 16);
    CHECK_EQ_INT(word_of(7u, 7u, tex), 63);
}

/* Blocks themselves are row-major: in a 16x16 texture (8,0) is block 1 and
 * (0,8) is block 2, so a pixel at y=8 is not 8 rows down a linear buffer. */
static void test_block_order(void) {
    const uint32_t tex = 16u;
    uint8_t rgba[16u * 16u * 4u];
    fill_distinct(rgba, tex, tex);
    uint8_t out[16u * 16u * 4u];
    dq_tex_rgba8_tiled(rgba, tex, tex, tex, tex, out);
    CHECK_EQ_INT(word_of(8u, 0u, tex), 64);
    CHECK_EQ_INT(word_of(0u, 8u, tex), 128);
    CHECK_EQ_INT(word_of(8u, 8u, tex), 192);
    CHECK_EQ_INT(word_of(15u, 15u, tex), 255);
    for (uint32_t y = 0; y < tex; ++y) {
        for (uint32_t x = 0; x < tex; ++x) {
            const uint8_t *p = rgba + ((size_t)y * tex + x) * 4u;
            const uint8_t *got = out + word_of(x, y, tex) * 4u;
            CHECK(got[0] == p[3] && got[1] == p[2] && got[2] == p[1] &&
                  got[3] == p[0]);
        }
    }
}

/* A sprite is rarely a power of two: 24x24 goes into a 32x32 texture and the
 * margin must be transparent black, not stale bytes. */
static void test_padding_is_transparent(void) {
    const uint32_t width = 24u, height = 24u, tex = 32u;
    uint8_t rgba[24u * 24u * 4u];
    fill_distinct(rgba, width, height);
    uint8_t out[32u * 32u * 4u];
    memset(out, 0xAA, sizeof out);
    dq_tex_rgba8_tiled(rgba, width, height, tex, tex, out);
    size_t nonzero_outside = 0;
    for (uint32_t y = 0; y < tex; ++y) {
        for (uint32_t x = 0; x < tex; ++x) {
            const uint8_t *word = out + word_of(x, y, tex) * 4u;
            if (x < width && y < height) {
                const uint8_t *p = rgba + ((size_t)y * width + x) * 4u;
                CHECK(word[0] == p[3] && word[1] == p[2] && word[2] == p[1] &&
                      word[3] == p[0]);
            } else if (word[0] != 0u || word[1] != 0u || word[2] != 0u ||
                       word[3] != 0u) {
                ++nonzero_outside;
            }
        }
    }
    CHECK_EQ_INT(nonzero_outside, 0);
}

/* Every pixel lands in its own word and no word is left unclaimed: a mapping
 * that dropped or overwrote pixels would still pass a "some pixels match"
 * check, so the bijection is asserted over the whole texture. */
static void test_bijection(void) {
    const uint32_t tex = 32u;
    uint8_t rgba[32u * 32u * 4u];
    fill_distinct(rgba, tex, tex);
    uint8_t out[32u * 32u * 4u];
    dq_tex_rgba8_tiled(rgba, tex, tex, tex, tex, out);
    size_t seen[32u * 32u];
    memset(seen, 0, sizeof seen);
    size_t duplicates = 0;
    for (uint32_t y = 0; y < tex; ++y) {
        for (uint32_t x = 0; x < tex; ++x) {
            const size_t word = word_of(x, y, tex);
            duplicates += seen[word] != 0u;
            seen[word] += 1u;
        }
    }
    CHECK_EQ_INT(duplicates, 0);
    size_t unclaimed = 0;
    for (size_t i = 0; i < tex * tex; ++i) {
        unclaimed += seen[i] == 0u;
    }
    CHECK_EQ_INT(unclaimed, 0);
}

/* Pixels beyond the padded texture extent are skipped, not written past it. */
static void test_oversized_image_is_clipped(void) {
    const uint32_t width = 24u, height = 24u, tex = 8u;
    uint8_t rgba[24u * 24u * 4u];
    fill_distinct(rgba, width, height);
    uint8_t out[8u * 8u * 4u];
    memset(out, 0x5A, sizeof out);
    dq_tex_rgba8_tiled(rgba, width, height, tex, tex, out);
    for (uint32_t y = 0; y < tex; ++y) {
        for (uint32_t x = 0; x < tex; ++x) {
            const uint8_t *p = rgba + ((size_t)y * width + x) * 4u;
            const uint8_t *got = out + word_of(x, y, tex) * 4u;
            CHECK(got[0] == p[3] && got[1] == p[2] && got[2] == p[1] &&
                  got[3] == p[0]);
        }
    }
}

void test_tex_upload_all(void) {
    test_byte_count();
    test_channel_order();
    test_morton_inside_block();
    test_block_order();
    test_padding_is_transparent();
    test_bijection();
    test_oversized_image_is_clipped();
}
