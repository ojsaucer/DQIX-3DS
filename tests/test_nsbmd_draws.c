/* NSBMD render command list tests.
 *
 * Byte layout from nsbmd_docs ("RenderCommandList", "Bind Material", "Draw
 * Mesh", "Calculate Skinning Equation"); the fixture is built here, so every
 * opcode and parameter below is stated by the test.
 *
 *   0x00 BMD0 header, 0x10 chunk offset -> MDL0 at 0x14
 *   0x14 MDL0 + model dictionary
 *   0x60 model: render command list at 0x20 from the model (0x80), model size
 *       0x60 so the list's limit is 0xC0, shape dict at 0x100
 *   0x80 command list
 *   0x100 empty shape dictionary
 */
#include "harness.h"

#include "dqix3ds/nsbmd.h"

#include <stdint.h>
#include <string.h>

#define FIXTURE_SIZE 0x120u
#define MDL0_AT 0x14u
#define MODEL_AT 0x60u
#define CMDS_AT 0x80u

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

static void build_fixture(uint8_t *buf) {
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
    put32(m + 0x00, 0x60u);      /* model size: list limit 0xC0 */
    put32(m + 0x04, 0x20u);      /* render command list, from the model */
    put32(m + 0x0C, 0xA0u);      /* shape dictionary at 0x100 */
    m[0x17] = 1u;
    m[0x18] = 2u; /* materials 0 and 1 */
    m[0x19] = 2u; /* meshes 0 and 1, so the indices are in range */
    put32(m + 0x1C, 4096u);
    put32(m + 0x20, 4096u);

    uint8_t *c = buf + CMDS_AT;
    c[0] = 0x04u; /* Bind Material */
    c[1] = 0x01u; /*   material 1 */
    c[2] = 0x05u; /* Draw Mesh */
    c[3] = 0x00u; /*   mesh 0 */
    c[4] = 0x09u; /* Calculate Skinning Equation: 5 parameters */
    c[5] = 0x00u; /*   store index */
    c[6] = 0x01u; /*   one term */
    c[7] = 0x00u; /*   stack index */
    c[8] = 0x01u; /*   inverse bind index */
    c[9] = 0x80u; /*   weight */
    c[10] = 0x04u; /* Bind Material */
    c[11] = 0x00u; /*   material 0 */
    c[12] = 0x05u; /* Draw Mesh */
    c[13] = 0x01u; /*   mesh 1 */
    c[14] = 0x01u; /* End */

    put_dict(buf, 0x100u, 0u, 4u, "");
}

TEST_CASE(test_nsbmd_reads_draw_commands) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_INT(bmd.models[0].render_cmds_offset, 0x20u);
    CHECK_EQ_INT(bmd.models[0].material_offset, 0u);

    dq_nsbmd_draw draws[DQ_NSBMD_MAX_DRAWS];
    unsigned count = 0u;
    CHECK(dq_nsbmd_draw_commands(&bmd, &bmd.models[0], draws,
                                 DQ_NSBMD_MAX_DRAWS, &count, NULL, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "ok");
    CHECK_EQ_INT(count, 2u);
    CHECK_EQ_INT(draws[0].mesh, 0u);
    CHECK_EQ_INT(draws[0].material, 1u);
    CHECK_EQ_INT(draws[1].mesh, 1u);
    CHECK_EQ_INT(draws[1].material, 0u);
}

TEST_CASE(test_nsbmd_refuses_undocumented_render_commands) {
    uint8_t buf[FIXTURE_SIZE];
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    dq_nsbmd_draw draws[4];
    unsigned count = 0u;

    /* 0x47 is documented with an uncertain parameter count, so it is refused
     * rather than skipped with a guessed length. */
    build_fixture(buf);
    buf[CMDS_AT] = 0x47u;
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK(!dq_nsbmd_draw_commands(&bmd, &bmd.models[0], draws, 4u, &count, NULL, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "command");

    /* A list that never reaches End inside the model. */
    build_fixture(buf);
    for (unsigned i = 0; i < 0x40u; ++i) {
        buf[CMDS_AT + i] = 0x00u; /* Nop keeps running to the limit */
    }
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK(!dq_nsbmd_draw_commands(&bmd, &bmd.models[0], draws, 4u, &count, NULL, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "command");

    /* More draws than the caller's array holds. */
    build_fixture(buf);
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK(!dq_nsbmd_draw_commands(&bmd, &bmd.models[0], draws, 1u, &count, NULL, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "too-many");

    /* A list that starts outside the buffer. */
    build_fixture(buf);
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    bmd.models[0].render_cmds_offset = 0xFFFFu;
    CHECK(!dq_nsbmd_draw_commands(&bmd, &bmd.models[0], draws, 4u, &count, NULL, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "range");
}

void test_nsbmd_draws_all(void) {
    test_nsbmd_reads_draw_commands();
    test_nsbmd_refuses_undocumented_render_commands();
}
