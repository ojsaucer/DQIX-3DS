/* NSBTX metadata tests (priority 8).
 *
 * The fixture is assembled here from GBATEK's documented BTX0/TEX0 layout; no
 * game file is involved. Layout used below (absolute offsets):
 *
 *   0x00 BTX0 header (0x10 bytes), chunk offset at 0x10 -> 0x14
 *   0x14 TEX0 chunk header (0x3C bytes)
 *   0x50 texture dictionary (1 entry, 8-byte entry, name "hero")
 *   0x7C palette dictionary (1 entry, 4-byte entry, name "hero")
 *   0xA0 palette data
 *   0xB0 texture data
 */
#include "harness.h"

#include "dqix3ds/nsbtx.h"

#include <stdint.h>
#include <string.h>

#define FIXTURE_SIZE 0x200u
#define TEX0_AT 0x14u
#define TEXDICT_AT 0x50u
#define PALDICT_AT 0x7Cu
#define PALDATA_AT 0xA0u
#define TEXDATA_AT 0xB0u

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

static void build_fixture(uint8_t *buf) {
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
    /* TEXIMAGE_PARAM: data offset/8 = 0, S-Size 0 (=8), T-Size 0 (=8),
     * format 3 (16-colour palette). WidthHeight: 8 x 8. */
    put32(buf + TEXDICT_AT + 0x0C + 4u, (3u << 26));
    put32(buf + TEXDICT_AT + 0x0C + 8u, 8u | (8u << 11));

    put_dict(buf, PALDICT_AT, 1u, 4u, "hero");
    put16(buf + PALDICT_AT + 0x0C + 4u, 0u); /* PLTT_BASE: offset/8 = 0 */

    /* Palette and texel bytes are irrelevant to the metadata test. */
    put16(buf + PALDATA_AT, 0x7FFFu);
    buf[TEXDATA_AT] = 0x10u;
}

TEST_CASE(test_nsbtx_reads_textures_and_palettes) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf);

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
    /* 8x8 texels at 4 bits each. */
    CHECK_EQ_INT(tx.textures[0].data_size, 32u);
    CHECK_EQ_STR(tx.palettes[0].name, "hero");
    CHECK_EQ_INT(tx.palettes[0].data_offset, PALDATA_AT);
    CHECK_EQ_INT(dq_nsbtx_find_texture(&tx, "hero"), 0);
    CHECK_EQ_INT(dq_nsbtx_find_texture(&tx, "nobody"), -1);
}

TEST_CASE(test_nsbtx_refuses_to_guess_the_texel_layout) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf);
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(buf, sizeof buf, &tx, &err));

    uint8_t rgba[8u * 8u * 4u];
    memset(rgba, 0xAA, sizeof rgba);
    dq_tex_error terr = DQ_TEX_OK;
    CHECK(!dq_nsbtx_decode_rgba8(&tx, &tx.textures[0], rgba, &terr));
    CHECK_EQ_STR(dq_tex_error_name(terr), "layout-undocumented");
    /* The refusal leaves the caller's buffer untouched. */
    CHECK_EQ_INT(rgba[0], 0xAAu);
}

TEST_CASE(test_nsbtx_rejects_malformed_files) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf);
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_OK;

    CHECK(!dq_nsbtx_parse(buf, 0x10u, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "short");

    memcpy(buf, "BTX1", 4u);
    CHECK(!dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "stamp");
    build_fixture(buf);

    put16(buf + 4, 0x1234u);
    CHECK(!dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "bom");
    build_fixture(buf);

    put32(buf + 0x10, 0xFF00u);
    CHECK(!dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "range");
    build_fixture(buf);

    /* A dictionary whose data section lies outside the buffer. */
    put16(buf + TEX0_AT + 0x0E, 0x7FF0u);
    CHECK(!dq_nsbtx_parse(buf, sizeof buf, &tx, &err));
    CHECK_EQ_STR(dq_nsbtx_error_name(err), "range");
}

TEST_CASE(test_nsbtx_accepts_a_bare_tex0_chunk) {
    /* Inside an NSBMD the TEX0 chunk is not wrapped in a BTX0 container. */
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf);
    const size_t chunk_size = FIXTURE_SIZE - TEX0_AT;
    uint8_t chunk[FIXTURE_SIZE];
    memcpy(chunk, buf + TEX0_AT, chunk_size);
    /* The chunk's own offsets are already relative to TEX0, so parsing it from
     * its start yields the same texture. */
    dq_nsbtx tx;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    CHECK(dq_nsbtx_parse(chunk, chunk_size, &tx, &err));
    CHECK_EQ_INT(tx.texture_count, 1u);
    CHECK_EQ_STR(tx.textures[0].name, "hero");
}

void test_nsbtx_all(void) {
    test_nsbtx_reads_textures_and_palettes();
    test_nsbtx_refuses_to_guess_the_texel_layout();
    test_nsbtx_rejects_malformed_files();
    test_nsbtx_accepts_a_bare_tex0_chunk();
}
