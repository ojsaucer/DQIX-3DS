/* Shared draw-list tests (priority 9). */
#include "harness.h"

#include "dqix3ds/scene.h"

#include <string.h>

static dq_mesh make_quad(void) {
    dq_mesh mesh;
    memset(&mesh, 0, sizeof mesh);
    mesh.vertex_count = 4u;
    mesh.index_count = 6u;
    for (unsigned i = 0; i < mesh.vertex_count; ++i) {
        mesh.vertices[i].x = (float)i;
        mesh.vertices[i].u = 0.25f * (float)i;
    }
    static const uint16_t quad[6] = {0u, 1u, 2u, 0u, 2u, 3u};
    memcpy(mesh.indices, quad, sizeof quad);
    return mesh;
}

TEST_CASE(test_scene_covers_the_mesh) {
    dq_mesh mesh = make_quad();
    dq_scene scene;
    dq_scene_error err = DQ_SCENE_ERR_ARG;
    CHECK(dq_scene_from_mesh(&mesh, 3, -1, &scene, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "ok");
    CHECK(scene.mesh == &mesh);
    CHECK_EQ_INT(scene.draw_count, 1u);
    CHECK_EQ_INT(scene.draws[0].first_index, 0u);
    CHECK_EQ_INT(scene.draws[0].index_count, 6u);
    CHECK_EQ_INT(scene.draws[0].texture, 3);
    CHECK_EQ_INT(scene.draws[0].palette, -1);
    /* The shared vertex layout is position xyz + texcoord uv. */
    CHECK_EQ_INT(DQ_SCENE_VERTEX_FLOATS, 5u);
    CHECK_EQ_INT(dq_scene_vertex_stride(), 5u * sizeof(float));
}

TEST_CASE(test_scene_rejects_bad_ranges) {
    dq_mesh mesh = make_quad();
    dq_scene scene;
    dq_scene_error err = DQ_SCENE_ERR_ARG;
    CHECK(dq_scene_from_mesh(&mesh, 0, 0, &scene, &err));

    /* Not a whole triangle. */
    CHECK(!dq_scene_add_draw(&scene, 0u, 4u, 0, 0, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "range");
    /* Past the index array. */
    CHECK(!dq_scene_add_draw(&scene, 3u, 6u, 0, 0, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "range");
    /* Empty. */
    CHECK(!dq_scene_add_draw(&scene, 0u, 0u, 0, 0, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "range");
    /* An index naming a vertex that does not exist. */
    mesh.indices[4] = 9u;
    CHECK(!dq_scene_add_draw(&scene, 0u, 6u, 0, 0, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "range");
    /* The failed appends left the list untouched. */
    CHECK_EQ_INT(scene.draw_count, 1u);

    /* A valid second range is accepted and appended. */
    mesh.indices[4] = 2u;
    CHECK(dq_scene_add_draw(&scene, 3u, 3u, 1, 2, &err));
    CHECK_EQ_INT(scene.draw_count, 2u);
    CHECK_EQ_INT(scene.draws[1].first_index, 3u);
    CHECK_EQ_INT(scene.draws[1].texture, 1);
    CHECK_EQ_INT(scene.draws[1].palette, 2);
}

TEST_CASE(test_scene_argument_and_capacity_errors) {
    dq_scene scene;
    dq_scene_error err = DQ_SCENE_OK;
    CHECK(!dq_scene_from_mesh(NULL, 0, 0, &scene, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "arg");
    dq_mesh mesh = make_quad();
    CHECK(!dq_scene_from_mesh(&mesh, 0, 0, NULL, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "arg");
    /* A negative slot other than -1 is a caller mistake, not a texture. */
    CHECK(!dq_scene_from_mesh(&mesh, -2, 0, &scene, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "arg");

    /* An empty mesh is a range error, not an empty scene. */
    dq_mesh empty;
    memset(&empty, 0, sizeof empty);
    CHECK(!dq_scene_from_mesh(&empty, 0, 0, &scene, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "range");

    /* The list is bounded. */
    CHECK(dq_scene_from_mesh(&mesh, 0, 0, &scene, &err));
    for (unsigned i = 1; i < DQ_SCENE_MAX_DRAWS; ++i) {
        CHECK(dq_scene_add_draw(&scene, 0u, 3u, 0, 0, &err));
    }
    CHECK_EQ_INT(scene.draw_count, (unsigned)DQ_SCENE_MAX_DRAWS);
    CHECK(!dq_scene_add_draw(&scene, 0u, 3u, 0, 0, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "full");
}

TEST_CASE(test_scene_draws_can_name_their_own_mesh) {
    /* A model whose render commands bind two materials produces one draw per
     * command, each with its own slots over its own mesh. */
    dq_mesh first = make_quad();
    dq_mesh second = make_quad();
    second.vertex_count = 3u;
    second.index_count = 3u;
    dq_scene scene;
    dq_scene_error err = DQ_SCENE_ERR_ARG;
    CHECK(dq_scene_from_mesh(&first, 0, -1, &scene, &err));
    CHECK(dq_scene_add_mesh_draw(&scene, &second, 1, 2, &err));
    CHECK_EQ_INT(scene.draw_count, 2u);
    CHECK(scene.draws[0].mesh == &first);
    CHECK(scene.draws[1].mesh == &second);
    CHECK_EQ_INT(scene.draws[1].first_index, 0u);
    CHECK_EQ_INT(scene.draws[1].index_count, 3u);
    CHECK_EQ_INT(scene.draws[1].texture, 1);
    CHECK_EQ_INT(scene.draws[1].palette, 2);

    /* An invalid second mesh is refused and changes nothing. */
    dq_mesh broken = make_quad();
    broken.index_count = 4u;
    CHECK(!dq_scene_add_mesh_draw(&scene, &broken, 0, 0, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "range");
    CHECK_EQ_INT(scene.draw_count, 2u);
    CHECK(!dq_scene_add_mesh_draw(&scene, NULL, 0, 0, &err));
    CHECK_EQ_STR(dq_scene_error_name(err), "arg");
}

void test_scene_all(void) {
    test_scene_covers_the_mesh();
    test_scene_rejects_bad_ranges();
    test_scene_argument_and_capacity_errors();
    test_scene_draws_can_name_their_own_mesh();
}
