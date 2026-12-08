/* NSBMD container tests (priority 8).
 *
 * The fixture is built here byte by byte from GBATEK's documented layout, not
 * taken from any game file: the parser has to be proven before it is pointed at
 * the owner's data, and a synthetic container makes every offset in the test
 * explicit. Layout used below (all offsets absolute):
 *
 *   0x00 BMD0 header, 0x10 MDL0, 0x18 model dictionary (1 entry, data 4 bytes,
 *   name "model"), 0x50 model header (1 node, 1 material, 1 shape, 4 vertices,
 *   2 triangles), 0x90 shape dictionary (1 entry, name "shape"), display list
 *   offset 0x60 from the model.
 */
#include "harness.h"

#include "dqix3ds/nsbmd.h"

#include <stdint.h>
#include <string.h>

#define FIXTURE_SIZE 0x100u
/* The BMD0 header is 0x10 bytes and the chunk offsets follow it, so the first
 * chunk starts at 0x10 + 4 * chunks: 0x14 for one chunk (GBATEK). */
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

/* A one-entry dictionary at `at`: revision 0, `count` entries, no Patricia
 * nodes (data section at 0x0C), `entry_size` bytes per data entry, and the
 * names after the data section. */
static void put_dict(uint8_t *buf, uint32_t at, unsigned count,
                     uint16_t entry_size, const char *name) {
    uint8_t *d = buf + at;
    d[0] = 0u;
    d[1] = (uint8_t)count;
    put16(d + 2, 0u);  /* whole-dict size: unused by the reader */
    put16(d + 4, 8u);  /* tree section */
    put16(d + 6, 0x0Cu);
    put16(buf + at + 0x0Cu, entry_size);
    put16(buf + at + 0x0Eu, (uint16_t)(4u + count * entry_size));
    put_name(buf + at + 0x0Cu + 4u + count * entry_size, name);
}

static void build_fixture(uint8_t *buf) {
    memset(buf, 0, FIXTURE_SIZE);
    memcpy(buf, "BMD0", 4u);
    put16(buf + 4, 0xFEFFu);
    put16(buf + 6, 2u);
    put32(buf + 8, FIXTURE_SIZE);
    put16(buf + 0x0C, 0x10u);
    put16(buf + 0x0E, 1u); /* MDL0 only: no TEX0 chunk in this container */
    put32(buf + 0x10, MDL0_AT); /* chunk offset, after the 0x10-byte header */

    memcpy(buf + MDL0_AT, "MDL0", 4u);
    put32(buf + MDL0_AT + 4u, FIXTURE_SIZE - MDL0_AT);
    put_dict(buf, MDL0_AT + 8u, 1u, 4u, "model");
    /* The dictionary's single data entry is the model's offset from MDL0. */
    put32(buf + MDL0_AT + 8u + 0x0C + 4u, MODEL_AT - MDL0_AT);

    uint8_t *m = buf + MODEL_AT;
    put32(m + 0x00, FIXTURE_SIZE - MODEL_AT); /* model size */
    put32(m + 0x04, 0u);                      /* SBC dict */
    put32(m + 0x08, 0u);                      /* material data */
    put32(m + 0x0C, 0x40u);                   /* shape dict, from the model */
    put32(m + 0x10, 0u);                      /* inverse bind */
    m[0x17] = 1u;                             /* nodes */
    m[0x18] = 1u;                             /* materials */
    m[0x19] = 1u;                             /* shapes */
    m[0x1A] = 1u;                             /* first unused matrix */
    put32(m + 0x1C, 4096u);                   /* model scale, fx32 1.0 */
    put16(m + 0x24, 4u);                      /* vertices */
    put16(m + 0x26, 2u);                      /* polygons */
    put16(m + 0x28, 2u);                      /* triangles */
    put16(m + 0x2A, 0u);                      /* quads */

    put_dict(buf, MODEL_AT + 0x40u, 1u, 4u, "shape");
    put32(buf + MODEL_AT + 0x40u + 0x0C + 4u, 0x60u); /* display list */
}

TEST_CASE(test_nsbmd_parses_the_container_and_shape_dictionary) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf);

    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "ok");
    CHECK_EQ_INT(bmd.version, 2u);
    CHECK_EQ_INT(bmd.file_size, FIXTURE_SIZE);
    CHECK_EQ_INT(bmd.mdl0_offset, MDL0_AT);
    CHECK_EQ_INT(bmd.mdl0_size, FIXTURE_SIZE - MDL0_AT);
    CHECK(!bmd.has_tex0);

    CHECK_EQ_INT(bmd.model_count, 1u);
    const dq_nsbmd_model *m = &bmd.models[0];
    CHECK_EQ_INT(m->offset, MODEL_AT);
    CHECK_EQ_INT(m->num_nodes, 1u);
    CHECK_EQ_INT(m->num_materials, 1u);
    CHECK_EQ_INT(m->num_shapes, 1u);
    CHECK_EQ_INT(m->num_vertices, 4u);
    CHECK_EQ_INT(m->num_polygons, 2u);
    CHECK_EQ_INT(m->num_triangles, 2u);
    CHECK_EQ_INT(m->num_quads, 0u);
    CHECK_EQ_INT(m->model_scale, 4096u);
    CHECK_EQ_INT(m->shape_dict_offset, 0x40u);
    CHECK_EQ_INT(m->shape_count, 1u);
    CHECK_EQ_STR(m->shapes[0].name, "shape");
    /* The dictionary's entry is 0x60 and is relative to the dictionary, which
     * sits at model+0x40, so the shape record is at model+0xA0 (CTR-255). */
    CHECK_EQ_INT(m->shapes[0].offset, 0xA0u);
    CHECK(m->bounds[0] == 0);
}

TEST_CASE(test_nsbmd_rejects_malformed_containers) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_OK;

    CHECK(!dq_nsbmd_parse(buf, 0x10u, &bmd, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "short");

    memcpy(buf, "BMD1", 4u);
    CHECK(!dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "stamp");
    build_fixture(buf);

    put16(buf + 4, 0x1234u);
    CHECK(!dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "bom");
    build_fixture(buf);

    /* MDL0 offset pointing past the buffer is a range error, not a stamp one. */
    put32(buf + 0x10, FIXTURE_SIZE);
    CHECK(!dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "range");
    build_fixture(buf);

    /* A model size that runs past the buffer. */
    put32(buf + MODEL_AT + 0x00, FIXTURE_SIZE);
    CHECK(!dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "range");
    build_fixture(buf);

    /* Shape dictionary pointing outside the buffer. */
    put32(buf + MODEL_AT + 0x0C, 0xF000u);
    CHECK(!dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "range");
    build_fixture(buf);

    /* A four-byte display-list entry is required; two is not a shape offset. */
    put16(buf + MODEL_AT + 0x40u + 0x0Cu, 2u);
    put16(buf + MODEL_AT + 0x40u + 0x0Eu, 4u + 1u * 2u);
    CHECK(!dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_STR(dq_nsbmd_error_name(err), "shape-dict");
}

void test_nsbmd_all(void);

TEST_CASE(test_nsbmd_model_without_shapes_is_valid) {
    uint8_t buf[FIXTURE_SIZE];
    build_fixture(buf);
    /* material data and a shape dictionary can be absent in a container. */
    put32(buf + MODEL_AT + 0x0C, 0u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, sizeof buf, &bmd, &err));
    CHECK_EQ_INT(bmd.model_count, 1u);
    CHECK_EQ_INT(bmd.models[0].shape_count, 0u);
    CHECK_EQ_INT(bmd.models[0].num_vertices, 4u);
}

void test_nsbmd_all(void) {
    test_nsbmd_parses_the_container_and_shape_dictionary();
    test_nsbmd_rejects_malformed_containers();
    test_nsbmd_model_without_shapes_is_valid();
}
