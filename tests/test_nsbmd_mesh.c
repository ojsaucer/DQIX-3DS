/* Display-list decoding tests (priority 8).
 *
 * The display list is encoded here by hand from the documented packing (four
 * 8-bit opcodes per word, parameters after the word in command order, a dummy
 * parameter when the last command takes none), so the decoder is proven against
 * bytes whose meaning the test states explicitly. No game file is involved.
 */
#include "harness.h"

#include "dqix3ds/nsbmd.h"

#include <stdint.h>
#include <string.h>

#define PACK4(a, b, c, d)                                                      \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) |            \
     ((uint32_t)(d) << 24))

/* A minimal BMD0 whose single shape's display list is `list`. */
static size_t build_bmd0_with_list(uint8_t *buf, const uint32_t *list,
                                   size_t list_words) {
    memset(buf, 0, 0x200);
    memcpy(buf, "BMD0", 4u);
    buf[4] = 0xFF;
    buf[5] = 0xFE;
    buf[6] = 2u;
    const size_t list_at = 0x100u;
    const size_t size = list_at + list_words * 4u;
    uint32_t v;
    v = (uint32_t)size;
    memcpy(buf + 8, &v, 4u);
    buf[0x0C] = 0x10u;
    buf[0x0E] = 1u;
    v = 0x14u;
    memcpy(buf + 0x10, &v, 4u);

    memcpy(buf + 0x14, "MDL0", 4u);
    v = (uint32_t)(size - 0x14u);
    memcpy(buf + 0x18, &v, 4u);
    /* model dictionary at MDL0+8: one entry, 4-byte data, name "model" */
    uint8_t *d = buf + 0x1Cu;
    d[1] = 1u;
    d[4] = 8u;
    d[6] = 0x0Cu;
    d[0x0C] = 4u;
    d[0x0D] = 0u;
    d[0x0E] = 8u;
    d[0x0F] = 0u;
    v = 0x4Cu; /* model at 0x14 + 0x4C = 0x60 */
    memcpy(d + 0x10, &v, 4u);
    memcpy(d + 0x14, "model", 5u);

    uint8_t *m = buf + 0x60u;
    v = (uint32_t)(size - 0x60u);
    memcpy(m, &v, 4u);
    v = 0x40u; /* shape dictionary at model+0x40 */
    memcpy(m + 0x0C, &v, 4u);
    m[0x17] = 1u;
    m[0x18] = 1u;
    m[0x19] = 1u;
    v = 4096u;
    memcpy(m + 0x1C, &v, 4u);
    m[0x24] = 3u; /* vertices */
    m[0x26] = 1u; /* polygons */
    m[0x28] = 1u; /* triangles */

    /* The shape dictionary (model+0x40). Its data entry is relative to the
     * dictionary, as the cartridge's are (CTR-255), so the value 0x20 puts the
     * shape record at 0xA0+0x20 = 0xC0. */
    uint8_t *s = buf + 0xA0u;
    s[1] = 1u;
    s[4] = 8u;
    s[6] = 0x0Cu;
    s[0x0C] = 4u;
    s[0x0D] = 0u;
    s[0x0E] = 8u;
    s[0x0F] = 0u;
    v = 0x20u; /* shape record, from the dictionary */
    memcpy(s + 0x10, &v, 4u);
    memcpy(s + 0x14, "shape", 5u);

    /* The record: +0x08 display list offset from the record, +0x0C its size. */
    uint8_t *record = s + 0x20u;
    v = (uint32_t)(list_at - (0xA0u + 0x20u));
    memcpy(record + 8u, &v, 4u);
    v = (uint32_t)(list_words * 4u);
    memcpy(record + 12u, &v, 4u);

    memcpy(buf + list_at, list, list_words * 4u);
    return size;
}

static uint32_t f12(float value) {
    return (uint32_t)(int32_t)(value * 4096.0f) & 0xFFFFu;
}

TEST_CASE(test_mesh_decodes_a_triangle_list) {
    /* BEGIN_VTXS(0 = triangles), three VTX_16 (2 params each), NORMAL+UV on the
     * last vertex re-used by the others only if set before them - set the
     * attributes first so every vertex carries them. */
    const uint32_t list[] = {
        PACK4(0x40, 0x21, 0x22, 0x00), /* BEGIN, NORMAL, TEXCOORD */
        0u,                            /* BEGIN param: 0 = separate triangles */
        /* normal +x: 1.9 signed in 10 bits, so the largest representable
         * positive value is 511/512, not 1.0 (the field is not wide enough). */
        (511u) | (0u << 10) | (0u << 20),
        0u | (0u << 16),               /* uv (0,0) */
        PACK4(0x23, 0x00, 0x00, 0x00), /* VTX_16 */
        (f12(1.0f) | (f12(0.0f) << 16)),
        f12(0.0f),
        PACK4(0x23, 0x00, 0x00, 0x00),
        (f12(0.0f) | (f12(1.0f) << 16)),
        f12(0.0f),
        PACK4(0x23, 0x00, 0x00, 0x00),
        (f12(0.0f) | (f12(0.0f) << 16)),
        f12(1.0f),
        PACK4(0x41, 0x00, 0x00, 0x00), /* END_VTXS: last op takes none */
        0u,                            /* the dummy parameter word */
    };
    uint8_t buf[0x200];
    const size_t size = build_bmd0_with_list(buf, list, sizeof list / 4u);

    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, size, &bmd, &err));
    CHECK_EQ_INT(bmd.model_count, 1u);
    CHECK_EQ_INT(bmd.models[0].shape_count, 1u);

    dq_mesh mesh;
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    CHECK(dq_nsbmd_decode_shape(&bmd, &bmd.models[0], &bmd.models[0].shapes[0],
                                &mesh, &merr));
    CHECK_EQ_STR(dq_mesh_error_name(merr), "ok");
    CHECK_EQ_INT(mesh.vertex_count, 3u);
    CHECK_EQ_INT(mesh.index_count, 3u);
    CHECK_EQ_INT(mesh.indices[0], 0u);
    CHECK_EQ_INT(mesh.indices[1], 1u);
    CHECK_EQ_INT(mesh.indices[2], 2u);
    CHECK(mesh.vertices[0].x > 0.999f && mesh.vertices[0].x < 1.001f);
    CHECK(mesh.vertices[1].y > 0.999f && mesh.vertices[1].y < 1.001f);
    CHECK(mesh.vertices[2].z > 0.999f && mesh.vertices[2].z < 1.001f);
    /* The normal was set before the vertices, so all three carry it. */
    CHECK(mesh.vertices[0].nx > 0.997f && mesh.vertices[0].nx < 0.999f);
    CHECK(mesh.vertices[2].ny == 0.0f);
}

TEST_CASE(test_mesh_decodes_a_triangle_strip) {
    const uint32_t list[] = {
        PACK4(0x40, 0x23, 0x00, 0x00),
        2u, /* triangle strip */
        (f12(0.0f) | (f12(0.0f) << 16)), /* VTX_16 params */
        f12(0.0f),
        PACK4(0x23, 0x00, 0x00, 0x00),
        (f12(1.0f) | (f12(0.0f) << 16)),
        f12(0.0f),
        PACK4(0x23, 0x00, 0x00, 0x00),
        (f12(0.0f) | (f12(1.0f) << 16)),
        f12(0.0f),
        PACK4(0x23, 0x00, 0x00, 0x00),
        (f12(1.0f) | (f12(1.0f) << 16)),
        f12(0.0f),
        PACK4(0x41, 0x00, 0x00, 0x00),
        0u,
    };
    uint8_t buf[0x200];
    const size_t size = build_bmd0_with_list(buf, list, sizeof list / 4u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, size, &bmd, &err));
    dq_mesh mesh;
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    CHECK(dq_nsbmd_decode_shape(&bmd, &bmd.models[0], &bmd.models[0].shapes[0],
                                &mesh, &merr));
    CHECK_EQ_INT(mesh.vertex_count, 4u);
    CHECK_EQ_INT(mesh.index_count, 6u); /* two triangles from four vertices */
    CHECK_EQ_INT(mesh.indices[0], 0u);
    CHECK_EQ_INT(mesh.indices[1], 1u);
    CHECK_EQ_INT(mesh.indices[2], 2u);
    /* Second triangle flips winding: 2,1,3 */
    CHECK_EQ_INT(mesh.indices[3], 2u);
    CHECK_EQ_INT(mesh.indices[4], 1u);
    CHECK_EQ_INT(mesh.indices[5], 3u);
}

TEST_CASE(test_mesh_refuses_undocumented_commands) {
    /* 0x1A is a matrix opcode whose parameter count this decoder does not
     * document: it must be refused, not skipped. */
    const uint32_t list[] = {
        PACK4(0x1A, 0x00, 0x00, 0x00),
        0u,
    };
    uint8_t buf[0x200];
    const size_t size = build_bmd0_with_list(buf, list, sizeof list / 4u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, size, &bmd, &err));
    dq_mesh mesh;
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    CHECK(!dq_nsbmd_decode_shape(&bmd, &bmd.models[0], &bmd.models[0].shapes[0],
                                 &mesh, &merr));
    CHECK_EQ_STR(dq_mesh_error_name(merr), "command");
    CHECK_EQ_INT(mesh.vertex_count, 0u);
}

TEST_CASE(test_mesh_refuses_a_list_that_ends_mid_primitive) {
    /* BEGIN triangles with only two vertices: no complete triangle exists, so
     * the decode reports truncated rather than returning a short mesh. */
    const uint32_t list[] = {
        PACK4(0x40, 0x23, 0x00, 0x00),
        0u,
        (f12(0.0f) | (f12(0.0f) << 16)),
        f12(0.0f),
        PACK4(0x23, 0x00, 0x00, 0x00),
        (f12(1.0f) | (f12(0.0f) << 16)),
        f12(0.0f),
    };
    uint8_t buf[0x200];
    const size_t size = build_bmd0_with_list(buf, list, sizeof list / 4u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, size, &bmd, &err));
    dq_mesh mesh;
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    CHECK(!dq_nsbmd_decode_shape(&bmd, &bmd.models[0], &bmd.models[0].shapes[0],
                                 &mesh, &merr));
    CHECK_EQ_STR(dq_mesh_error_name(merr), "truncated");
}

/* MTX_SCALE takes three 1.19.12 axis scales and folds them into the positions
 * after it; MTX_RESTORE drops them; VTX_DIFF adds its deltas to the current
 * position. The parameter count is the measured one: three parameters walk all
 * 51 shapes of the six `data/enemy/z077a_*` models to exactly their declared
 * size (one or two leave 10 of them short). */
TEST_CASE(test_mesh_applies_mtx_scale_then_restores) {
    const uint32_t list[] = {
        PACK4(0x1B, 0x40, 0x23, 0x00), /* MTX_SCALE, BEGIN, VTX_16 */
        f12(2.0f), f12(2.0f), f12(2.0f), /* the three axis scales */
        0u,                              /* BEGIN: separate triangles */
        (f12(1.0f) | (f12(2.0f) << 16)), /* x, y */
        f12(3.0f),                       /* z */
        PACK4(0x23, 0x23, 0x14, 0x23), /* two more scaled, then MTX_RESTORE */
        (f12(1.0f) | (f12(2.0f) << 16)), f12(3.0f),
        (f12(1.0f) | (f12(2.0f) << 16)), f12(3.0f),
        0u, /* MTX_RESTORE's stored matrix index */
        (f12(1.0f) | (f12(2.0f) << 16)), /* after the restore: unstored size */
        f12(3.0f),
        PACK4(0x41, 0x00, 0x00, 0x00),
        0u,
    };
    uint8_t buf[0x200];
    const size_t size = build_bmd0_with_list(buf, list, sizeof list / 4u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, size, &bmd, &err));
    dq_mesh mesh;
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    CHECK(dq_nsbmd_decode_shape(&bmd, &bmd.models[0], &bmd.models[0].shapes[0],
                                &mesh, &merr));
    CHECK_EQ_INT(mesh.vertex_count, 4u);
    CHECK(mesh.vertices[0].x > 1.999f && mesh.vertices[0].x < 2.001f);
    CHECK(mesh.vertices[0].z > 5.999f && mesh.vertices[0].z < 6.001f);
    /* After MTX_RESTORE the next vertex is back at its stored size. */
    CHECK(mesh.vertices[3].x > 0.999f && mesh.vertices[3].x < 1.001f);
    CHECK(mesh.vertices[3].z > 2.999f && mesh.vertices[3].z < 3.001f);
}

TEST_CASE(test_mesh_adds_vtx_diff_deltas) {
    const uint32_t list[] = {
        PACK4(0x40, 0x23, 0x28, 0x23), /* BEGIN, VTX_16, VTX_DIFF, VTX_16 */
        0u,                            /* separate triangles */
        (f12(1.0f) | (f12(1.0f) << 16)),
        f12(1.0f),
        /* three signed 10-bit deltas, 4.6: +1.0, -1.0, +0.5 */
        (64u) | (0x3C0u << 10) | (32u << 20),
        (f12(5.0f) | (f12(5.0f) << 16)), /* third vertex, one triangle */
        f12(5.0f),
        PACK4(0x41, 0x00, 0x00, 0x00),
        0u, /* END_VTXS takes none: the closing dummy word */
    };
    uint8_t buf[0x200];
    const size_t size = build_bmd0_with_list(buf, list, sizeof list / 4u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, size, &bmd, &err));
    dq_mesh mesh;
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    CHECK(dq_nsbmd_decode_shape(&bmd, &bmd.models[0], &bmd.models[0].shapes[0],
                                &mesh, &merr));
    CHECK_EQ_INT(mesh.vertex_count, 3u);
    CHECK(mesh.vertices[1].x > 1.999f && mesh.vertices[1].x < 2.001f);
    CHECK(mesh.vertices[1].y > -0.001f && mesh.vertices[1].y < 0.001f);
    CHECK(mesh.vertices[1].z > 1.499f && mesh.vertices[1].z < 1.501f);
}

TEST_CASE(test_mesh_reports_the_refused_command) {
    const uint32_t list[] = {
        PACK4(0x21, 0x99, 0x00, 0x00), /* NORMAL then an undocumented opcode */
        0u,
    };
    uint8_t buf[0x200];
    const size_t size = build_bmd0_with_list(buf, list, sizeof list / 4u);
    dq_nsbmd bmd;
    dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
    CHECK(dq_nsbmd_parse(buf, size, &bmd, &err));
    dq_mesh mesh;
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    dq_mesh_cmd_diagnostic diag;
    memset(&diag, 0, sizeof diag);
    CHECK(!dq_nsbmd_decode_shape_ex(&bmd, &bmd.models[0],
                                    &bmd.models[0].shapes[0], &mesh, &merr,
                                    &diag));
    CHECK_EQ_STR(dq_mesh_error_name(merr), "command");
    CHECK_EQ_INT(diag.opcode, 0x99u);
    /* The opcode byte sits in the second byte of the list's first word. */
    CHECK_EQ_INT(diag.offset, 1u);
}

void test_nsbmd_mesh_all(void) {
    test_mesh_decodes_a_triangle_list();
    test_mesh_decodes_a_triangle_strip();
    test_mesh_refuses_undocumented_commands();
    test_mesh_refuses_a_list_that_ends_mid_primitive();
    test_mesh_applies_mtx_scale_then_restores();
    test_mesh_adds_vtx_diff_deltas();
    test_mesh_reports_the_refused_command();
}
