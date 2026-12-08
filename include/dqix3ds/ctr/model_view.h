/* Opt-in NSBMD model view: the first Dragon Quest IX 3D model drawn through the
 * PICA200 by this port (priority 8, console-free half).
 *
 *   sdmc:/3ds/dqix3ds/model.nsbmd          the model, from the owner's own dump
 *   sdmc:/3ds/dqix3ds/model_texture.spr    the texture, as a decoded RGBA8 source
 *
 * Nothing from either file is committed or uploaded: both are read from the SD
 * card at run time, exactly like the sprite view.
 *
 * WHAT IS REAL HERE
 *
 * The geometry is the model's own: `dq_nsbmd_parse` reads the container and
 * `dq_nsbmd_decode_shape` decodes the shape's display list into positions, UVs
 * and normals (both verified on the host against synthetic files). The vertex
 * shader (`src/ctr/shaders/model.v.pica`) is compiled by picasso into the
 * application, and the draw is citro3d: attribute loaders, a vertex shader
 * program, a GPU_RGBA8 texture uploaded through the project's own tested
 * tiling (`dq_tex_rgba8_tiled`), and a TEV stage that replaces with texture0.
 *
 * WHAT IS NOT
 *
 * The texture is NOT resolved from the model's material yet: NSBTX (TEX0) and
 * the material record's texture-name references are the next slice, so this
 * view takes a sprite file as its texture and says so on the console. Drawing
 * the model's geometry with a stand-in texture is stated as exactly that; it is
 * not reported as the model's own material.
 */
#ifndef DQIX3DS_CTR_MODEL_VIEW_H
#define DQIX3DS_CTR_MODEL_VIEW_H

#include <stdbool.h>

#define DQ_MODEL_VIEW_PATH "sdmc:/3ds/dqix3ds/model.nsbmd"
#define DQ_MODEL_VIEW_TEXTURE_PATH "sdmc:/3ds/dqix3ds/model_texture.spr"
/* Written by the view itself: this build's digests and the frames it drew. */
#define DQ_MODEL_VIEW_NOTE_PATH "sdmc:/3ds/dqix3ds/model-view.txt"

/* Returns false when there is nothing to show (either file is absent or one
 * fails to parse), so the caller keeps its ordinary boot. True means the view
 * ran and has already exited. Requires gfx to be initialised. */
bool dq_model_view_run(void);

#endif /* DQIX3DS_CTR_MODEL_VIEW_H */
