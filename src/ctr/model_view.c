/* The first Dragon Quest IX model on the PICA200 (priority 8).
 *
 * The model file is read from the SD card, parsed by the host-verified NSBMD
 * reader and decoded into positions/UVs by the host-verified display-list
 * decoder, then drawn with citro3d: an interleaved vertex buffer, the picasso
 * vertex shader compiled into the build, and a GPU_RGBA8 texture uploaded
 * through `dq_tex_rgba8_tiled`. The texture comes from the model's own NSBTX
 * set when one is staged at `model.nsbtx`; a supplied `.spr` is the fallback,
 * and the console prints which of the two it used.
 */
#include "dqix3ds/ctr/model_view.h"

#include "dqix3ds/nsbmd.h"
#include "dqix3ds/nsbtx.h"
#include "dqix3ds/scene.h"
#include "dqix3ds/spr.h"
#include "dqix3ds/tex_upload.h"

#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model_shbin.h" /* picasso output: model_shbin[], model_shbin_size */

#define DQ_MODEL_MAX_BYTES (8u * 1024u * 1024u)

/* The model's own texture set, when the owner has staged one. */
#define DQ_MODEL_VIEW_TEXTURE_SET_PATH "sdmc:/3ds/dqix3ds/model.nsbtx"

typedef struct model_vertex {
    float position[3];
    float texcoord[2];
} model_vertex;

/* The run's numbers go to the card as well as the console: a 3DS console's
 * stdout is not readable from a PC, and a captured frame alone cannot say what
 * was uploaded. This file is written next to the staged model and holds only
 * this build's own figures, never game bytes. */
static void write_note(const char *text) {
    FILE *fp = fopen(DQ_MODEL_VIEW_NOTE_PATH, "wb");
    if (fp == NULL) {
        return;
    }
    fputs(text, fp);
    fclose(fp);
}

/* FNV-1a 64, the same function `tools/measure/nsbmd_textured.c` prints, so a
 * run's vertex and texel digests can be compared with the host decode. */
static uint64_t model_digest(const void *bytes, size_t size) {
    const uint8_t *p = (const uint8_t *)bytes;
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < size; ++i) {
        hash ^= p[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

static uint8_t *read_whole_file(const char *path, size_t *size_out) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    const long size = ftell(file);
    rewind(file);
    if (size <= 0 || (unsigned long)size > DQ_MODEL_MAX_BYTES) {
        fclose(file);
        return NULL;
    }
    uint8_t *bytes = (uint8_t *)malloc((size_t)size);
    if (bytes == NULL) {
        fclose(file);
        return NULL;
    }
    if (fread(bytes, 1, (size_t)size, file) != (size_t)size) {
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *size_out = (size_t)size;
    return bytes;
}

/* Fits the mesh into the view: the model is centred on its bounding box and
 * scaled so its largest extent spans one unit before the camera translate. */
static void fit_mesh(const dq_mesh *mesh, float *out_scale, float *out_cx,
                     float *out_cy, float *out_cz) {
    float min[3] = {1e30f, 1e30f, 1e30f};
    float max[3] = {-1e30f, -1e30f, -1e30f};
    for (unsigned i = 0; i < mesh->vertex_count; ++i) {
        const float p[3] = {mesh->vertices[i].x, mesh->vertices[i].y,
                            mesh->vertices[i].z};
        for (unsigned a = 0; a < 3u; ++a) {
            if (p[a] < min[a]) min[a] = p[a];
            if (p[a] > max[a]) max[a] = p[a];
        }
    }
    if (mesh->vertex_count == 0u) {
        *out_scale = 1.0f;
        *out_cx = *out_cy = *out_cz = 0.0f;
        return;
    }
    float extent = 0.0f;
    for (unsigned a = 0; a < 3u; ++a) {
        const float span = max[a] - min[a];
        if (span > extent) extent = span;
    }
    *out_scale = extent > 1e-6f ? 1.0f / extent : 1.0f;
    *out_cx = (min[0] + max[0]) * 0.5f;
    *out_cy = (min[1] + max[1]) * 0.5f;
    *out_cz = (min[2] + max[2]) * 0.5f;
}

static bool upload_rgba(const uint8_t *rgba, uint32_t width_in,
                        uint32_t height_in, C3D_Tex *tex) {
    uint32_t width = 8;
    uint32_t height = 8;
    while (width < width_in) {
        width <<= 1;
    }
    while (height < height_in) {
        height <<= 1;
    }
    if (!C3D_TexInit(tex, (u16)width, (u16)height, GPU_RGBA8)) {
        return false;
    }
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    dq_tex_rgba8_tiled(rgba, width_in, height_in, (uint32_t)tex->width,
                       (uint32_t)tex->height, (uint8_t *)tex->data);
    C3D_TexFlush(tex);
    return true;
}

bool dq_model_view_run(void) {
    size_t size = 0;
    uint8_t *bytes = read_whole_file(DQ_MODEL_VIEW_PATH, &size);
    if (bytes == NULL) {
        return false; /* nothing was staged: keep the ordinary boot */
    }
    printf("model   %s %u bytes\n", DQ_MODEL_VIEW_PATH, (unsigned)size);

    dq_nsbmd bmd;
    dq_nsbmd_error nerr = DQ_NSBMD_ERR_SHORT;
    if (!dq_nsbmd_parse(bytes, size, &bmd, &nerr)) {
        printf("model   parse failed: %s\n", dq_nsbmd_error_name(nerr));
        free(bytes);
        return true;
    }
    printf("model   bmd0 v%u, %u model(s), mdl0 at 0x%06X\n", (unsigned)bmd.version,
           bmd.model_count, (unsigned)bmd.mdl0_offset);
    if (bmd.model_count == 0u || bmd.models[0].shape_count == 0u) {
        printf("model   no model or no shape to draw\n");
        free(bytes);
        return true;
    }
    const dq_nsbmd_model *model = &bmd.models[0];
    printf("model   model0: %u shape(s), %u vertices, %u triangles, scale %u\n",
           (unsigned)model->num_shapes, (unsigned)model->num_vertices,
           (unsigned)model->num_triangles, (unsigned)model->model_scale);

    dq_mesh *mesh = (dq_mesh *)calloc(1u, sizeof *mesh);
    if (mesh == NULL) {
        free(bytes);
        return true;
    }
    dq_mesh_error merr = DQ_MESH_ERR_STATE;
    if (!dq_nsbmd_decode_shape(&bmd, model, &model->shapes[0], mesh, &merr)) {
        printf("model   shape '%s' decode failed: %s\n", model->shapes[0].name,
               dq_mesh_error_name(merr));
        free(mesh);
        free(bytes);
        return true;
    }
    printf("model   shape '%s': %u vertices, %u indices (%u triangles), "
           "vertex digest 0x%016llX\n",
           model->shapes[0].name, mesh->vertex_count, mesh->index_count,
           mesh->index_count / 3u,
           (unsigned long long)model_digest(mesh->vertices,
                                            mesh->vertex_count *
                                                sizeof *mesh->vertices));

    /* The model's own texture first, when one is staged; the supplied sprite is
     * the fallback, not the only route. */
    const uint8_t *rgba = NULL;
    uint32_t tex_w = 0;
    uint32_t tex_h = 0;
    uint8_t *decoded = NULL;
    dq_spr_image image;
    memset(&image, 0, sizeof image);

    size_t set_size = 0;
    uint8_t *set_bytes = read_whole_file(DQ_MODEL_VIEW_TEXTURE_SET_PATH, &set_size);
    /* DQ9 keeps a model's texture set inside the model file: the BMD0's own
     * second chunk is TEX0, not a separate BTX0 (measured on the cartridge,
     * CTR-257). When nothing is staged at `model.nsbtx`, that chunk is used in
     * place, which is the same bytes the host tool decodes. */
    const uint8_t *set_source = set_bytes;
    if (set_source == NULL && bmd.has_tex0) {
        set_source = bmd.data + bmd.tex0_offset;
        set_size = bmd.size - bmd.tex0_offset;
        printf("model   texture set: the BMD0's own TEX0 chunk at +0x%X\n",
               (unsigned)bmd.tex0_offset);
    }
    if (set_source != NULL) {
        dq_nsbtx set;
        dq_nsbtx_error seterr = DQ_NSBTX_ERR_SHORT;
        if (!dq_nsbtx_parse(set_source, set_size, &set, &seterr)) {
            printf("model   texture set: %s\n", dq_nsbtx_error_name(seterr));
        } else if (set.texture_count == 0u) {
            printf("model   nsbtx has no textures\n");
        } else {
            /* Material 0's own texture and palette names, from the NSBMD's
             * documented pairings. The survey measured that name equality fails
             * for 47% of the set's textures, so the pairing is consulted first
             * and the fallbacks say what they did. */
            dq_nsbmd_pairing tex_pairings[DQ_NSBMD_MAX_PAIRINGS];
            dq_nsbmd_pairing pal_pairings[DQ_NSBMD_MAX_PAIRINGS];
            unsigned tex_pairing_count = 0u;
            unsigned pal_pairing_count = 0u;
            dq_nsbmd_error perr = DQ_NSBMD_ERR_SHORT;
            if (!dq_nsbmd_material_pairings(&bmd, model, false, tex_pairings,
                                            DQ_NSBMD_MAX_PAIRINGS,
                                            &tex_pairing_count, &perr)) {
                printf("model   texture pairings unreadable: %s\n",
                       dq_nsbmd_error_name(perr));
                tex_pairing_count = 0u;
            }
            if (!dq_nsbmd_material_pairings(&bmd, model, true, pal_pairings,
                                            DQ_NSBMD_MAX_PAIRINGS,
                                            &pal_pairing_count, &perr)) {
                printf("model   palette pairings unreadable: %s\n",
                       dq_nsbmd_error_name(perr));
                pal_pairing_count = 0u;
            }
            const int tex_pair =
                dq_nsbmd_pairing_for_material(tex_pairings, tex_pairing_count, 0u);
            const int pal_pair =
                dq_nsbmd_pairing_for_material(pal_pairings, pal_pairing_count, 0u);

            int texture = 0;
            if (tex_pair >= 0) {
                const int found =
                    dq_nsbtx_find_texture(&set, tex_pairings[tex_pair].name);
                if (found >= 0) {
                    texture = found;
                    printf("model   material 0 pairs with texture '%s'\n",
                           tex_pairings[tex_pair].name);
                } else {
                    printf("model   material 0 pairs with texture '%s', which "
                           "this set does not hold; using '%s'\n",
                           tex_pairings[tex_pair].name, set.textures[0].name);
                }
            }
            const dq_nsbtx_texture *t = &set.textures[texture];

            int palette = -1;
            if (pal_pair >= 0) {
                for (unsigned i = 0; i < set.palette_count; ++i) {
                    if (strncmp(set.palettes[i].name, pal_pairings[pal_pair].name,
                                DQ_NSBTX_NAME_SIZE) == 0) {
                        palette = (int)i;
                        printf("model   material 0 pairs with palette '%s'\n",
                               pal_pairings[pal_pair].name);
                        break;
                    }
                }
                if (palette < 0) {
                    printf("model   material 0 pairs with palette '%s', which "
                           "this set does not hold\n",
                           pal_pairings[pal_pair].name);
                }
            }
            if (palette < 0) {
                for (unsigned i = 0; i < set.palette_count; ++i) {
                    if (strncmp(set.palettes[i].name, t->name,
                                DQ_NSBTX_NAME_SIZE) == 0) {
                        palette = (int)i;
                        break;
                    }
                }
            }
            if (palette < 0 && set.palette_count == 1u) {
                /* One palette in the set: the only choice, not a guess. */
                printf("model   no pairing for '%s'; the set has one palette "
                       "('%s'), using it\n",
                       t->name, set.palettes[0].name);
                palette = 0;
            } else if (palette < 0 && set.palette_count > 1u) {
                /* Several palettes and none named or paired: a real ambiguity.
                 * GBATEK documents no naming scheme, so the console says which
                 * one was used instead of implying a match. */
                printf("model   no pairings for '%s' among %u palettes; using "
                       "palette 0 ('%s')\n",
                       t->name, set.palette_count, set.palettes[0].name);
                palette = 0;
            }

            const size_t need = (size_t)t->width * t->height * 4u;
            decoded = (uint8_t *)malloc(need);
            dq_tex_error terr = DQ_TEX_OK;
            if (decoded == NULL) {
                printf("model   out of memory for a %ux%u texture\n",
                       (unsigned)t->width, (unsigned)t->height);
            } else if (!dq_nsbtx_decode_rgba8(&set, t, palette, decoded, &terr)) {
                printf("model   texture '%s' (%ux%u, format %u) not decoded: %s\n",
                       t->name, (unsigned)t->width, (unsigned)t->height,
                       (unsigned)t->format, dq_tex_error_name(terr));
                free(decoded);
                decoded = NULL;
            } else {
                rgba = decoded;
                tex_w = t->width;
                tex_h = t->height;
                printf("model   texture '%s' %ux%u format %u palette %d "
                       "decoded, digest 0x%016llX\n",
                       t->name, (unsigned)tex_w, (unsigned)tex_h,
                       (unsigned)t->format, palette,
                       (unsigned long long)model_digest(decoded, need));
                char note[320];
                snprintf(note, sizeof note,
                         "build=%s shape=%s verts=%u indices=%u "
                         "vertex_digest=0x%016llX texture=%s %ux%u format=%u "
                         "palette=%d texel_digest=0x%016llX\n",
                         DQIX3DS_BUILD_ID, model->shapes[0].name,
                         (unsigned)mesh->vertex_count,
                         (unsigned)mesh->index_count,
                         (unsigned long long)model_digest(
                             mesh->vertices,
                             mesh->vertex_count * sizeof *mesh->vertices),
                         t->name, (unsigned)tex_w, (unsigned)tex_h,
                         (unsigned)t->format, palette,
                         (unsigned long long)model_digest(decoded, need));
                write_note(note);
            }
        }
        free(set_bytes);
    }

    if (rgba == NULL) {
        size_t tex_size = 0;
        uint8_t *tex_bytes =
            read_whole_file(DQ_MODEL_VIEW_TEXTURE_PATH, &tex_size);
        if (tex_bytes == NULL) {
            printf("model   no texture: %s absent and %s gave nothing\n",
                   DQ_MODEL_VIEW_TEXTURE_SET_PATH, DQ_MODEL_VIEW_TEXTURE_PATH);
            free(mesh);
            free(bytes);
            return true;
        }
        char why[96] = "";
        const dq_spr_result sres =
            dq_spr_decode(tex_bytes, tex_size, 0u, &image, why, sizeof why);
        free(tex_bytes);
        if (sres != DQ_SPR_OK) {
            printf("model   texture decode failed: %s (%s)\n",
                   dq_spr_result_name(sres), why);
            free(mesh);
            free(bytes);
            return true;
        }
        rgba = image.rgba;
        tex_w = image.width;
        tex_h = image.height;
        printf("model   texture %ux%u from a supplied sprite (fallback)\n",
               (unsigned)tex_w, (unsigned)tex_h);
    }

    /* Interleaved position + texcoord, and a 16-bit index buffer. */
    model_vertex *vbo = (model_vertex *)linearAlloc(mesh->vertex_count *
                                                    sizeof(model_vertex));
    u16 *ibo = (u16 *)linearAlloc(mesh->index_count * sizeof(uint16_t));
    if (vbo == NULL || ibo == NULL) {
        printf("model   out of linear memory for %u vertices\n",
               mesh->vertex_count);
        if (vbo) linearFree(vbo);
        if (ibo) linearFree(ibo);
        dq_spr_image_free(&image);
        free(mesh);
        free(bytes);
        return true;
    }
    for (unsigned i = 0; i < mesh->vertex_count; ++i) {
        vbo[i].position[0] = mesh->vertices[i].x;
        vbo[i].position[1] = mesh->vertices[i].y;
        vbo[i].position[2] = mesh->vertices[i].z;
        vbo[i].texcoord[0] = mesh->vertices[i].u;
        vbo[i].texcoord[1] = mesh->vertices[i].v;
    }
    memcpy(ibo, mesh->indices, mesh->index_count * sizeof(uint16_t));

    float scale = 1.0f;
    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    fit_mesh(mesh, &scale, &cx, &cy, &cz);

    const bool bottom_was_bgr8 =
        gfxGetScreenFormat(GFX_TOP) == GSP_BGR8_OES;
    if (!bottom_was_bgr8) {
        gfxSetScreenFormat(GFX_TOP, GSP_BGR8_OES);
    }
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C3D_RenderTarget *top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8,
                                                   GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT,
                              GX_TRANSFER_FLIP_VERT(0) |
                                  GX_TRANSFER_OUT_TILED(0) |
                                  GX_TRANSFER_RAW_COPY(0) |
                                  GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                  GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
                                  GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));

    DVLB_s *dvlb = DVLB_ParseFile((u32 *)model_shbin,
                                  (u32)(size_t)model_shbin_size);
    shaderProgram_s program;
    shaderProgramInit(&program);
    shaderProgramSetVsh(&program, &dvlb->DVLE[0]);
    C3D_BindProgram(&program);

    const int u_projection =
        shaderInstanceGetUniformLocation(program.vertexShader, "projection");
    const int u_modelview =
        shaderInstanceGetUniformLocation(program.vertexShader, "modelView");

    C3D_AttrInfo *attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3); /* position */
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2); /* texcoord */

    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    /* Permutation nibbles name the buffer each attribute reads, counted from
     * zero: attribute 0 from buffer 0, attribute 1 from buffer 1. `0x21` named
     * buffers 1 and 2 of a single registration, so both loaders read an
     * unset descriptor and the draw produced no pixels under Azahar. */
    BufInfo_Add(buf, vbo, sizeof(model_vertex), 2, 0x10);

    C3D_Tex tex;
    const bool textured = upload_rgba(rgba, tex_w, tex_h, &tex);

    /* The model's own draw list: which mesh each command draws and which
     * material is bound when it does. */
    dq_nsbmd_draw cmds[DQ_NSBMD_MAX_DRAWS];
    unsigned cmd_count = 0u;
    dq_nsbmd_cmd_diagnostic cmd_diag;
    memset(&cmd_diag, 0, sizeof cmd_diag);
    if (!dq_nsbmd_draw_commands(&bmd, model, cmds, DQ_NSBMD_MAX_DRAWS,
                                &cmd_count, &cmd_diag, &nerr)) {
        printf("model   render commands unreadable: %s\n",
               dq_nsbmd_error_name(nerr));
        cmd_count = 0u;
    }
    printf("model   %u draw command(s)\n", cmd_count);

    /* The draw list is renderer-independent: this backend submits it, and
     * nothing about the range validation lives here. Only the mesh decoded
     * above has a vertex buffer, so commands for other meshes are counted and
     * reported instead of being drawn with the wrong geometry. */
    dq_scene scene;
    memset(&scene, 0, sizeof scene);
    scene.mesh = mesh;
    dq_scene_error scene_err = DQ_SCENE_ERR_ARG;
    unsigned drawn = 0u;
    unsigned skipped = 0u;
    for (unsigned d = 0; d < cmd_count; ++d) {
        if (cmds[d].mesh != 0u) {
            skipped += 1u;
            continue;
        }
        /* Texture slot 0 is the single uploaded texture, and only material 0's
         * was uploaded; any other material is reported as untextured rather
         * than given the wrong image. */
        const int32_t slot = (textured && cmds[d].material == 0u) ? 0 : -1;
        if (dq_scene_add_mesh_draw(&scene, mesh, slot, -1, &scene_err)) {
            drawn += 1u;
        }
    }
    if (drawn == 0u) {
        /* No command names mesh 0: draw it once, and say that is what happened. */
        printf("model   no draw command uses mesh 0; drawing it once anyway\n");
        if (!dq_scene_from_mesh(mesh, textured ? 0 : -1, -1, &scene,
                                &scene_err)) {
            printf("model   scene build failed: %s\n",
                   dq_scene_error_name(scene_err));
        }
    } else {
        printf("model   drawing %u command(s) for mesh 0, %u for other meshes "
               "not staged\n",
               drawn, skipped);
    }
    if (textured) {
        C3D_TexBind(0, &tex);
        C3D_TexEnv *env = C3D_GetTexEnv(0);
        C3D_TexEnvInit(env);
        C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, 0, 0);
        C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    }

    C3D_Mtx projection;
    Mtx_PerspTilt(&projection, C3D_AngleFromDegrees(60.0f),
                  C3D_AspectRatioTop, 0.01f, 100.0f, false);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_projection, &projection);

    {
        char note[160];
        snprintf(note, sizeof note,
                 "draws=%u skipped=%u indices=%u textured=%d scale=%.6f "
                 "centre=(%.3f,%.3f,%.3f)\n",
                 (unsigned)scene.draw_count, skipped,
                 (unsigned)mesh->index_count, textured ? 1 : 0,
                 (double)scale, (double)cx, (double)cy, (double)cz);
        FILE *fp = fopen(DQ_MODEL_VIEW_NOTE_PATH, "ab");
        if (fp != NULL) {
            fputs(note, fp);
            fclose(fp);
        }
    }
    printf("model   drawing on the top screen through PICA200 (START to exit)\n");
    unsigned frames = 0u;
    while (aptMainLoop()) {
        frames += 1u;
        hidScanInput();
        if ((hidKeysDown() & KEY_START) != 0u) {
            break;
        }
        C3D_Mtx model_view;
        Mtx_Identity(&model_view);
        Mtx_Translate(&model_view, 0.0f, 0.0f, -2.2f, true);
        Mtx_Scale(&model_view, scale, scale, scale);
        Mtx_Translate(&model_view, -cx, -cy, -cz, true);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_modelview, &model_view);

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x202030FF, 0);
        C3D_FrameDrawOn(top);
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
        for (unsigned d = 0; d < scene.draw_count; ++d) {
            const dq_scene_draw *draw = &scene.draws[d];
            C3D_DrawElements(GPU_TRIANGLES, (int)draw->index_count,
                             C3D_UNSIGNED_SHORT, ibo + draw->first_index);
        }
        C3D_FrameEnd(0);
    }

    if (textured) {
        C3D_TexDelete(&tex);
    }
    shaderProgramFree(&program);
    DVLB_Free(dvlb);
    C3D_Fini();
    linearFree(vbo);
    linearFree(ibo);
    dq_spr_image_free(&image);
    free(decoded);
    free(mesh);
    free(bytes);
    printf("model   view exited after %u frame(s)\n", frames);
    {
        char note[96];
        snprintf(note, sizeof note, "frames=%u\n", frames);
        FILE *fp = fopen(DQ_MODEL_VIEW_NOTE_PATH, "ab");
        if (fp != NULL) {
            fputs(note, fp);
            fclose(fp);
        }
    }
    return true;
}
