/* What to draw, independent of the renderer (priority 9).
 *
 * A decoded mesh knows its vertices and indices; a renderer needs to know which
 * index ranges to submit with which material. `dq_scene` carries exactly that,
 * so the citro3d model view and any other backend submit the same list from the
 * same validated data. It borrows the mesh and never owns vertices or indices.
 *
 * The vertex layout both renderers agree on is `DQ_SCENE_VERTEX_FLOATS` 32-bit
 * floats per vertex: position xyz then texcoord uv (the interleaved buffer the
 * PICA200 view already builds). Version: 1.
 */
#ifndef DQIX3DS_SCENE_H
#define DQIX3DS_SCENE_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/nsbmd.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_SCENE_MAX_DRAWS 32
#define DQ_SCENE_VERTEX_FLOATS 5 /* x, y, z, u, v */

typedef struct dq_scene_draw {
    const dq_mesh *mesh;  /* the mesh this draw indexes */
    uint32_t first_index; /* into that mesh's index array */
    uint32_t index_count; /* multiple of 3; triangles */
    int32_t texture;      /* renderer texture slot, -1 = none */
    int32_t palette;      /* palette slot within that texture, -1 = none */
} dq_scene_draw;

typedef struct dq_scene {
    const dq_mesh *mesh; /* borrowed: must outlive the scene */
    uint32_t draw_count;
    dq_scene_draw draws[DQ_SCENE_MAX_DRAWS];
} dq_scene;

typedef enum dq_scene_error {
    DQ_SCENE_OK = 0,
    DQ_SCENE_ERR_ARG,   /* NULL scene, mesh or draw destination */
    DQ_SCENE_ERR_RANGE, /* index range invalid: empty, not triangles, past the
                           mesh, or referencing a vertex that does not exist */
    DQ_SCENE_ERR_FULL   /* more than DQ_SCENE_MAX_DRAWS draws */
} dq_scene_error;

const char *dq_scene_error_name(dq_scene_error error);

/* Clears `out` and appends one draw covering the whole mesh. */
bool dq_scene_from_mesh(const dq_mesh *mesh, int32_t texture, int32_t palette,
                        dq_scene *out, dq_scene_error *error);

/* Appends one draw for `mesh` (its whole index array) with its own material
 * slots. A model whose render commands bind several materials produces one draw
 * per command, each with its own texture/palette slot. */
bool dq_scene_add_mesh_draw(dq_scene *scene, const dq_mesh *mesh,
                            int32_t texture, int32_t palette,
                            dq_scene_error *error);

/* Validates the range against the scene's mesh before appending it. */
bool dq_scene_add_draw(dq_scene *scene, uint32_t first_index,
                       uint32_t index_count, int32_t texture, int32_t palette,
                       dq_scene_error *error);

/* Bytes per vertex for the shared interleaved layout. */
uint32_t dq_scene_vertex_stride(void);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_SCENE_H */
