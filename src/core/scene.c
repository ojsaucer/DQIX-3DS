#include "dqix3ds/scene.h"

#include <string.h>

const char *dq_scene_error_name(dq_scene_error error) {
    switch (error) {
    case DQ_SCENE_OK:
        return "ok";
    case DQ_SCENE_ERR_ARG:
        return "arg";
    case DQ_SCENE_ERR_RANGE:
        return "range";
    case DQ_SCENE_ERR_FULL:
        return "full";
    }
    return "unknown";
}

uint32_t dq_scene_vertex_stride(void) {
    return (uint32_t)DQ_SCENE_VERTEX_FLOATS * (uint32_t)sizeof(float);
}

/* A draw must be whole triangles, inside the index array, and every index must
 * name a vertex that exists: a decoder slip becomes a named error here instead
 * of a renderer reading past the buffer. */
static bool range_is_valid(const dq_mesh *mesh, uint32_t first,
                           uint32_t count) {
    if (count == 0u || (count % 3u) != 0u) {
        return false;
    }
    if ((uint64_t)first + (uint64_t)count > (uint64_t)mesh->index_count) {
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (mesh->indices[first + i] >= mesh->vertex_count) {
            return false;
        }
    }
    return true;
}

bool dq_scene_add_draw(dq_scene *scene, uint32_t first_index,
                       uint32_t index_count, int32_t texture, int32_t palette,
                       dq_scene_error *error) {
    dq_scene_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_SCENE_OK;
    if (scene == NULL || scene->mesh == NULL || texture < -1 || palette < -1) {
        *error = DQ_SCENE_ERR_ARG;
        return false;
    }
    if (!range_is_valid(scene->mesh, first_index, index_count)) {
        *error = DQ_SCENE_ERR_RANGE;
        return false;
    }
    if (scene->draw_count >= DQ_SCENE_MAX_DRAWS) {
        *error = DQ_SCENE_ERR_FULL;
        return false;
    }
    dq_scene_draw *draw = &scene->draws[scene->draw_count];
    draw->mesh = scene->mesh;
    draw->first_index = first_index;
    draw->index_count = index_count;
    draw->texture = texture;
    draw->palette = palette;
    scene->draw_count += 1u;
    return true;
}

bool dq_scene_add_mesh_draw(dq_scene *scene, const dq_mesh *mesh,
                            int32_t texture, int32_t palette,
                            dq_scene_error *error) {
    dq_scene_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_SCENE_OK;
    if (scene == NULL || scene->mesh == NULL || mesh == NULL || texture < -1 ||
        palette < -1) {
        *error = DQ_SCENE_ERR_ARG;
        return false;
    }
    if (!range_is_valid(mesh, 0u, mesh->index_count)) {
        *error = DQ_SCENE_ERR_RANGE;
        return false;
    }
    if (scene->draw_count >= DQ_SCENE_MAX_DRAWS) {
        *error = DQ_SCENE_ERR_FULL;
        return false;
    }
    dq_scene_draw *draw = &scene->draws[scene->draw_count];
    draw->mesh = mesh;
    draw->first_index = 0u;
    draw->index_count = mesh->index_count;
    draw->texture = texture;
    draw->palette = palette;
    scene->draw_count += 1u;
    return true;
}

bool dq_scene_from_mesh(const dq_mesh *mesh, int32_t texture, int32_t palette,
                        dq_scene *out, dq_scene_error *error) {
    dq_scene_error ignored;
    if (error == NULL) {
        error = &ignored;
    }
    *error = DQ_SCENE_OK;
    if (mesh == NULL || out == NULL) {
        *error = DQ_SCENE_ERR_ARG;
        return false;
    }
    memset(out, 0, sizeof *out);
    out->mesh = mesh;
    if (mesh->index_count == 0u) {
        *error = DQ_SCENE_ERR_RANGE;
        return false;
    }
    return dq_scene_add_draw(out, 0u, mesh->index_count, texture, palette,
                             error);
}
