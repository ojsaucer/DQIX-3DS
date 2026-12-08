/* NSBMD material -> texture/palette pairing tests.
 *
 * Layout from nsbmd_docs ("MaterialList", "TexturePairingList",
 * "PalettePairingList", "MaterialIdxList"); the fixture is built here byte by
 * byte, so every offset the reader uses is stated by the test.
 *
 *   0x00 BMD0 header, 0x10 chunk offset -> MDL0 at 0x14
 *   0x14 MDL0 + model dictionary (1 entry, name "model")
 *   0x60 model: material list at 0x20 from the model, shape dict at 0xC0
 *   0x80 MaterialList: u16 texture pairings 0x30, u16 palette pairings 0x60
 *   0x84 materials NameList (1 material, "mat0")
 *   0xB0 texture pairings NameList (1 pairing "hero_tex" -> material 0)
 *   0xE0 palette pairings NameList (1 pairing "hero_pal" -> material 0)
 *   0x120 empty shape dictionary
 */
#include "harness.h"

#include "dqix3ds/nsbmd.h"

#include <stdint.h>
#include <string.h>

#define FIXTURE_SIZE 0x200u
#define MDL0_AT 0x14u
#define MODEL_AT 0x60u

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
    for (; i < DQ_NSBMD_NAME_SIZE && name[i] != '\0'; ++i) {
        p[i] = (uint8_t)name[i];
    }
    for (; i < DQ_NSBMD_NAME_SIZE; ++i) {
        p[i] = 0u;
    }
}

/* One-entry dictionary, data section at 0x0C, entry_size bytes per entry. */
static void put_dict(uint8_t *buf, uint32_t at, unsigned count,
                     uint16_t entry_size, const char *name) {
    uint8_t *d = buf + at;
    d[1] = (uint8_t)count;
    put16(d + 4, 8u);
    put16(d + 6, 0x0Cu);
    put16(buf + at + 0x0Cu, entry_size);
    put16(buf + at + 0x0Eu, (uint16_t)(4u + count * entry_size));
    if (count != 0u) {
        put_name(buf + at + 0x0Cu + 4u + count * entry_size, name);
    }
}

/* A pairing NameList at `at` whose single entry names material 0, with the
 * MaterialIdxList indices placed at `indices_at`. */
static void put_pairing(uint8_t *buf, uint32_t at, const char *name,
                        uint32_t indices_at) {
    put_dict(buf, at, 1u, 4u, name);
    const uint32_t entry = at + 0x0Cu + 4u;
    put16(buf + entry, (uint16_t)(indices_at - entry));
    buf[entry + 2u] = 1u; /* count */
    buf[entry + 3u] = 0u; /* dummy */
    buf[indices_at] = 0u; /* material index 0 */
}

static void build_fixture(uint8_t *buf, uint32_t material_offset) {
    memset(buf, 0, FIXTURE_SIZE);
    memcpy(buf, "BMD0", 4u);
    put16(buf + 4, 0xFEFFu);
    put16(buf + 6, 2u);
    put32(buf + 8, FIXTURE_SIZE);
    put16(buf + 0x0C, 0x10u);
    put16(buf + 0x0E, 1u);
    put32(buf + 0x10, MDL0_AT);

    memcpy(buf + MDL0_AT, "MDL0", 4u);
    put32(buf + MDL0_AT + 4u, FIXTURE_SIZE - MDL0_AT);
    put_dict(buf, MDL0_AT + 8u, 1u, 4u, "model");
    put32(buf + MDL0_AT + 8u + 0x0C + 4u, MODEL_AT - MDL0_AT);

    uint8_t *m = buf + MODEL_AT;
    put32(m + 0x00, FIXTURE_SIZE - MODEL_AT);
    put32(m + 0x08, material_offset);
    put32(m + 0x0C, 0xC0u); /* shape dictionary, from the model */
    m[0x17] = 1u;
    m[0x18] = 1u; /* one material */
    m[0x19] = 0u; /* no shapes */
    put32(m + 0x1C, 4096u);

    put16(buf + 0x80, 0x30u); /* texture pairings, from 0x80 */
    put16(buf + 0x82, 0x60u); /* palette pairings, from 0x80 */
    put_dict(buf, 0x84u, 1u, 4u, "mat0");
    put_pairing(buf, 0xB0u, "hero_tex", 0xD8u);
    put_pairing(buf, 0xE0u, "hero_pal", 0x108u);
    put_dict(buf, 0x120u, 0u, 4u, ""); /* empty shape dictionary */
}

TEST_CASE(test_nsbmd_reads_material_pairings) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, 0x20u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_INT(bmd.model_count, 1u);
    CHECK_EQ_INT(bmd.models[0].num_materials, 1u);

    dq_nsbmd_pairing textures[DQ_NSBMD_MAX_PAIRINGS];
    unsigned count = 0u;
    CHECK(dq_nsbmd_material_pairings(&bmd, &bmd.models[0], false, textures,
                                     DQ_NSBMD_MAX_PAIRINGS, &count, &err));
    CHECK_EQ_INT(count, 1u);
    CHECK_EQ_STR(textures[0].name, "hero_tex");
    CHECK_EQ_INT(textures[0].materials, 1u); /* bit 0 */
    CHECK_EQ_INT(textures[0].over_32, 0u);
    CHECK_EQ_INT(dq_nsbmd_pairing_for_material(textures, count, 0u), 0);
    CHECK_EQ_INT(dq_nsbmd_pairing_for_material(textures, count, 1u), -1);

    dq_nsbmd_pairing palettes[DQ_NSBMD_MAX_PAIRINGS];
    CHECK(dq_nsbmd_material_pairings(&bmd, &bmd.models[0], true, palettes,
                                     DQ_NSBMD_MAX_PAIRINGS, &count, &err));
    CHECK_EQ_INT(count, 1u);
    CHECK_EQ_STR(palettes[0].name, "hero_pal");
    CHECK_EQ_INT(dq_nsbmd_pairing_for_material(palettes, count, 0u), 0);
}

TEST_CASE(test_nsbmd_pairings_absent_is_not_an_error) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, 0u); /* no material list at all */
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    dq_nsbmd_pairing pairings[DQ_NSBMD_MAX_PAIRINGS];
    unsigned count = 99u;
    CHECK(dq_nsbmd_material_pairings(&bmd, &bmd.models[0], false, pairings,
                                     DQ_NSBMD_MAX_PAIRINGS, &count, &err));
    CHECK_EQ_INT(count, 0u);
    CHECK_EQ_INT(dq_nsbmd_pairing_for_material(pairings, count, 0u), -1);
}

TEST_CASE(test_nsbmd_pairings_refuse_a_broken_list) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf, 0x20u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    dq_nsbmd_pairing pairings[1];
    unsigned count = 0u;

    /* The pairing list starts past the buffer. */
    put16(buf + 0x80, 0xFFF0u);
    CHECK(!dq_nsbmd_material_pairings(&bmd, &bmd.models[0], false, pairings, 1u,
                                      &count, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "materials");
    build_fixture(buf, 0x20u);
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));

    /* More pairings than the caller's array holds. */
    CHECK(!dq_nsbmd_material_pairings(&bmd, &bmd.models[0], false, pairings, 0u,
                                      &count, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "too-many");
}

void test_nsbmd_pairings_all(void) {
    test_nsbmd_reads_material_pairings();
    test_nsbmd_pairings_absent_is_not_an_error();
    test_nsbmd_pairings_refuse_a_broken_list();
}
