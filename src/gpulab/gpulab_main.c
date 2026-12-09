/* Graphics lab: a standalone PICA200 diagnostic, no guest runtime and no game
 * asset loading beyond an explicitly staged model file (CTR-351).
 *
 * Build:    make -f Makefile.gpulab
 * Output:   dist/dqix3ds-gpulab.3dsx  (copy to the card, run from the homebrew
 *           menu). Results are appended to sdmc:/3ds/dqix3ds/gpu-lab.txt, one
 *           line per stage, so a result survives a stalled screen.
 *
 * Each stage is one submitted frame with its own clear colour. A stage records
 * "submitted" when the frame begin was accepted and the bounded release probe
 * saw the GPU hand the frame back, "refused" when begin said no, and "stalled"
 * when the probe never saw a release. Nothing here reports a frame as visually
 * correct: it reports what the GPU accepted.
 *
 * Text goes to the bottom screen only. This program never swaps the top screen
 * while citro3d owns it: it presents the console once before the first frame and
 * afterwards writes every result to the SD card instead.
 */
#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dqix3ds/nsbmd.h"
#include "dqix3ds/tex_upload.h"

#include "model_shbin.h"
#include "example_shbin.h"
#include "single_shbin.h"

#define LAB_NOTE_PATH "sdmc:/3ds/dqix3ds/gpu-lab.txt"
#define LAB_MODEL_PATH "sdmc:/3ds/dqix3ds/model.nsbmd"
#define LAB_MAX_TRIES 20u /* 20 * 5 ms = 100 ms, then "stalled" */
#define LAB_CFG_PATH "sdmc:/3ds/dqix3ds/lab-cfg.txt"

/* CTR-353: one configuration per run, chosen by a card file, so a stall names
 * itself instead of hiding behind the stage that follows it.
 *
 *   shader=example   use the devkitPro reference shader (position only)
 *   shader=model     use the project shader (default)
 *   perm=210|10|01   attribute permutation: 0x210, 0x10, or 0x0 + 0x1
 */
static u64 g_perm = 0x10u;
static bool g_use_example;
static bool g_perm_split; /* "01": position buffer 0, uv buffer 1 */
static bool g_matrix_single; /* "matrix=single": one matrix, folded on the CPU */
static shaderProgram_s g_sprog;
static int g_sproj = -1;
static int g_suv = -1;
static bool g_single_ready;

static void read_cfg(void) {
    FILE *fp = fopen(LAB_CFG_PATH, "rb");
    if (fp == NULL) {
        return;
    }
    char line[64];
    while (fgets(line, (int)sizeof line, fp) != NULL) {
        if (strncmp(line, "shader=example", 14u) == 0) {
            g_use_example = true;
        } else if (strncmp(line, "perm=210", 8u) == 0) {
            g_perm = 0x210u;
        } else if (strncmp(line, "perm=01", 7u) == 0) {
            g_perm_split = true;
        } else if (strncmp(line, "perm=10", 7u) == 0) {
            g_perm = 0x10u;
            g_perm_split = false;
        } else if (strncmp(line, "perm=0", 6u) == 0) {
            g_perm = 0u;
            g_perm_split = false;
        } else if (strncmp(line, "matrix=single", 13u) == 0) {
            g_matrix_single = true;
        }
    }
    fclose(fp);
}

static void lab_note(const char *fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    printf("%s\n", line);
    fflush(stdout);
    FILE *fp = fopen(LAB_NOTE_PATH, "ab");
    if (fp != NULL) {
        fputs(line, fp);
        fputc('\n', fp);
        fclose(fp);
    }
}

/* Bounded queue-completion check: never waits without a limit. */
static unsigned release_probes(void) {
    for (unsigned tries = 0; tries < LAB_MAX_TRIES; ++tries) {
        if (C3D_FrameBegin(C3D_FRAME_NONBLOCK)) {
            C3D_FrameEnd(0);
            return tries;
        }
        svcSleepThread(5000000LL);
    }
    return LAB_MAX_TRIES;
}

typedef struct lab_vertex {
    float position[3];
    float texcoord[2];
} lab_vertex;

/* CTR-355: read back the colour that actually landed. The target's colour
 * buffer is tiled 8x8 RGBA8, so a pixel is addressed through its tile. The GPU
 * stores the channels as A,B,G,R and the CPU cache must be invalidated for the
 * range before it is read. */
static bool read_pixel_rgb(void *color_buf, unsigned width, unsigned height,
                           unsigned x, unsigned y, u32 *rgb_out) {
    if (color_buf == NULL || x >= width || y >= height) {
        return false;
    }
    const unsigned tiles_per_row = width / 8u;
    const unsigned tile = (y / 8u) * tiles_per_row + (x / 8u);
    const unsigned offset = tile * 64u * 4u + ((y % 8u) * 8u + (x % 8u)) * 4u;
    uint8_t *base = (uint8_t *)color_buf + offset;
    GSPGPU_InvalidateDataCache(base, 4u);
    *rgb_out = ((u32)base[3] << 16) | ((u32)base[2] << 8) | (u32)base[1];
    return true;
}

/* CTR-352: per-stage transform and UV scale. The texture stage must divide the
 * texel-space coordinates by the texture size, and the mesh stage must fit the
 * model's own coordinates into the view instead of using an identity matrix. */
static const C3D_Mtx *g_stage_model;
static float g_stage_uv_scale;
static int g_u_uv = -1;
/* CTR-354: the stage's program and its projection location, so the reference
 * shader and the project shader take the same draw path. */
static shaderProgram_s *g_bind_prog;
static int g_proj_loc = -1;

static void flat_texenv(u32 colour) {
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    C3D_TexEnvColor(env, colour);
}

static void texture_texenv(void) {
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
}

/* One stage: clear, optional draw, submit, bounded probe, record. */
static void run_stage(const char *name, C3D_RenderTarget *top, void *vbo,
                      const void *ibo, int count, bool indexed, C3D_Tex *tex,
                      const C3D_Mtx *projection, int u_proj, int u_mv) {
    printf("stage %s: begin\n", name);
    fflush(stdout);
    lab_note("stage=%s begin", name);
    if (!C3D_FrameBegin(C3D_FRAME_NONBLOCK)) {
        lab_note("stage=%s result=refused", name);
        return;
    }
    C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x101020FFu, 0);
    C3D_FrameDrawOn(top);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_Mtx identity;
    Mtx_Identity(&identity);
    if (g_matrix_single && g_single_ready) {
        /* CTR-359: one matrix only. modelView is folded into the projection on
         * the CPU, so the program reads a single sampler-free matrix. */
        C3D_BindProgram(&g_sprog);
        C3D_Mtx combined;
        Mtx_Multiply(&combined, projection,
                     g_stage_model != NULL ? g_stage_model : &identity);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_sproj, &combined);
        if (g_suv >= 0) {
            const float scale =
                g_stage_uv_scale != 0.0f ? g_stage_uv_scale : 1.0f;
            C3D_FVUnifSet(GPU_VERTEX_SHADER, g_suv, scale, scale, 0.0f, 0.0f);
        }
        lab_note("stage=%s matrix=single uv=%s", name,
                 g_stage_uv_scale != 0.0f ? "texel" : "normalised");
    } else {
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_proj, projection);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_mv,
                         g_stage_model != NULL ? g_stage_model : &identity);
    }
    if (g_bind_prog != NULL) {
        C3D_BindProgram(g_bind_prog);
    }
    /* CTR-358: EVERY uniform the program reads is written on every draw.
     * The stages that drew with the example shader set all of its uniforms; the
     * stages that stalled with the project shader left `uvScale` unset. A vertex
     * uniform the shader reads but nothing writes is the last difference left. */
    if (g_u_uv >= 0) {
        const float scale = g_stage_uv_scale != 0.0f ? g_stage_uv_scale : 1.0f;
        C3D_FVUnifSet(GPU_VERTEX_SHADER, g_u_uv, scale, scale, 0.0f, 0.0f);
        lab_note("stage=%s uvScale=%.4f", name, (double)scale);
    }
    if (vbo != NULL && count > 0) {
        C3D_AttrInfo *attr = C3D_GetAttrInfo();
        AttrInfo_Init(attr);
        AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
        /* CTR-354: perm=0 means one attribute only. The second input is a fixed
         * value, so a shader that reads v1 still gets one. That separates a
         * second-attribute fetch failure from a shader failure. */
        const int attrs = g_perm == 0u ? 1 : 2;
        if (attrs == 2) {
            AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2);
        } else {
            AttrInfo_AddFixed(attr, 1);
        }
        C3D_BufInfo *buf = C3D_GetBufInfo();
        BufInfo_Init(buf);
        BufInfo_Add(buf, vbo, (int)sizeof(lab_vertex), attrs, g_perm);
        lab_note("stage=%s attrs=%d stride=%d permutation=0x%llX", name, attrs,
                 (int)sizeof(lab_vertex), (unsigned long long)g_perm);
        if (tex != NULL) {
            texture_texenv();
            C3D_TexBind(0, tex);
        } else {
            flat_texenv(0xFF8000FFu);
        }
        if (indexed) {
            C3D_DrawElements(GPU_TRIANGLES, count, C3D_UNSIGNED_SHORT, ibo);
        } else {
            C3D_DrawArrays(GPU_TRIANGLES, 0, count);
        }
    }
    C3D_FrameEnd(0);
    const unsigned probes = release_probes();
    /* CTR-355: the centre of the screen says what colour landed, so "accepted"
     * and "drew the expected colour" are no longer the same claim. */
    u32 centre = 0u;
    const bool read = read_pixel_rgb(top->frameBuf.colorBuf, 240u, 400u, 120u,
                                     200u, &centre);
    u32 corner = 0u;
    const bool read_corner =
        read_pixel_rgb(top->frameBuf.colorBuf, 240u, 400u, 8u, 8u, &corner);
    if (read && read_corner) {
        lab_note("stage=%s result=%s probes=%u centre=#%06lX corner=#%06lX", name,
                 probes >= LAB_MAX_TRIES ? "stalled" : "submitted", probes,
                 (unsigned long)centre, (unsigned long)corner);
    } else {
        lab_note("stage=%s result=%s probes=%u pixel=unavailable", name,
                 probes >= LAB_MAX_TRIES ? "stalled" : "submitted", probes);
    }
}

/* A checkerboard in the layout the GPU wants, through the project uploader. */
static void make_checker(uint8_t *rgba, unsigned size) {
    for (unsigned y = 0; y < size; ++y) {
        for (unsigned x = 0; x < size; ++x) {
            const bool on = ((x / 2u) + (y / 2u)) & 1u;
            uint8_t *p = rgba + (y * size + x) * 4u;
            p[0] = on ? 255u : 32u;
            p[1] = on ? 128u : 200u;
            p[2] = on ? 32u : 255u;
            p[3] = 255u;
        }
    }
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    gfxInitDefault();
    consoleInit(GFX_BOTTOM, NULL);
    /* The one and only console presentation: before citro3d owns the top
     * screen. Nothing swaps afterwards. */
    gfxFlushBuffers();
    gfxSwapBuffers();
    printf("DQIX-3DS graphics lab\n");

    FILE *fp = fopen(LAB_NOTE_PATH, "wb");
    if (fp != NULL) {
        fclose(fp);
    }
    lab_note("lab: start");

    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) {
        lab_note("lab: C3D_Init failed");
        printf("lab: C3D_Init failed\n");
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_START) {
                break;
            }
            svcSleepThread(50000000LL);
        }
        gfxExit();
        return 0;
    }
    C3D_RenderTarget *top =
        C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (top == NULL) {
        lab_note("lab: render target creation failed");
        C3D_Fini();
        gfxExit();
        return 0;
    }
    C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT,
                              GX_TRANSFER_FLIP_VERT(0) |
                                  GX_TRANSFER_OUT_TILED(0) |
                                  GX_TRANSFER_RAW_COPY(0) |
                                  GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) |
                                  GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |
                                  GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    lab_note("lab: target created colour=%p depth=%p",
             (void *)top->frameBuf.colorBuf, (void *)top->frameBuf.depthBuf);

    DVLB_s *dvlb = DVLB_ParseFile((u32 *)model_shbin,
                                  (u32)(size_t)model_shbin_size);
    if (dvlb == NULL) {
        lab_note("lab: DVLB_ParseFile failed");
        C3D_Fini();
        gfxExit();
        return 0;
    }
    shaderProgram_s program;
    shaderProgramInit(&program);
    shaderProgramSetVsh(&program, &dvlb->DVLE[0]);
    C3D_BindProgram(&program);
    const int u_proj =
        shaderInstanceGetUniformLocation(program.vertexShader, "projection");
    const int u_mv =
        shaderInstanceGetUniformLocation(program.vertexShader, "modelView");
    const int u_uv =
        shaderInstanceGetUniformLocation(program.vertexShader, "uvScale");
    g_u_uv = u_uv;
    lab_note("lab: program bound u_projection=%d u_modelView=%d uvScale=%d",
             u_proj, u_mv, u_uv);

    /* CTR-359: build the single-matrix program too, so one launch can select it
     * with `matrix=single` in lab-cfg.txt. Both programs stay loaded. */
    DVLB_s *sdvlb = DVLB_ParseFile((u32 *)single_shbin,
                                   (u32)(size_t)single_shbin_size);
    if (sdvlb != NULL) {
        shaderProgramInit(&g_sprog);
        shaderProgramSetVsh(&g_sprog, &sdvlb->DVLE[0]);
        g_sproj =
            shaderInstanceGetUniformLocation(g_sprog.vertexShader, "projection");
        g_suv = shaderInstanceGetUniformLocation(g_sprog.vertexShader, "uvScale");
        g_single_ready = true;
        lab_note("lab: single-matrix program ready u_projection=%d uvScale=%d",
                 g_sproj, g_suv);
    } else {
        lab_note("lab: single-matrix shader failed to parse");
    }

    C3D_Mtx identity;
    Mtx_Identity(&identity);

    read_cfg();
    lab_note("lab: cfg shader=%s perm=0x%llX split=%d",
             g_use_example ? "example" : "model",
             (unsigned long long)g_perm, g_perm_split ? 1 : 0);

    /* Stage 1: clear only. */
    run_stage("clear", top, NULL, NULL, 0, false, NULL, &identity, u_proj, u_mv);

    /* CTR-353 stage 1b: the devkitPro reference shader on the same three
     * positions. It reads position only, so it separates the pipeline from the
     * project shader. Positions are 12 bytes, one attribute, permutation 0. */
    if (g_use_example) {
        /* CTR-357: the reference now uses the SAME 20-byte interleaved buffer
         * as the project stage, with one attribute. The only thing left between
         * the two stages is then the shader program itself. */
        static const lab_vertex ref_pos[3] = {
            {{-0.8f, -0.8f, 0.0f}, {0.0f, 0.0f}},
            {{0.8f, -0.8f, 0.0f}, {0.0f, 0.0f}},
            {{0.0f, 0.8f, 0.0f}, {0.0f, 0.0f}},
        };
        lab_vertex *rv = (lab_vertex *)linearAlloc(sizeof ref_pos);
        static DVLB_s *edvlb;
        static shaderProgram_s eprog;
        static int e_proj = -1;
        edvlb = DVLB_ParseFile((u32 *)example_shbin,
                               (u32)(size_t)example_shbin_size);
        bool ok = rv != NULL && edvlb != NULL;
        if (ok) {
            memcpy(rv, ref_pos, sizeof ref_pos);
            GSPGPU_FlushDataCache(rv, sizeof ref_pos);
            shaderProgramInit(&eprog);
            shaderProgramSetVsh(&eprog, &edvlb->DVLE[0]);
            e_proj =
                shaderInstanceGetUniformLocation(eprog.vertexShader, "projection");
            lab_note("lab: reference program bound u_projection=%d", e_proj);
            lab_note("stage reference: begin");
            if (!C3D_FrameBegin((C3D_FRAME_NONBLOCK))) {
                lab_note("stage=reference result=refused");
            } else {
                C3D_BindProgram(&eprog);
                C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x404040FFu, 0);
                C3D_FrameDrawOn(top);
                C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
                C3D_AttrInfo *ea = C3D_GetAttrInfo();
                AttrInfo_Init(ea);
                AttrInfo_AddLoader(ea, 0, GPU_FLOAT, 3);
                AttrInfo_AddFixed(ea, 1);
                C3D_BufInfo *eb = C3D_GetBufInfo();
                BufInfo_Init(eb);
                BufInfo_Add(eb, rv, (int)sizeof(lab_vertex), 1, 0x0);
                lab_note("lab: reference stride=%d attrs=1",
                         (int)sizeof(lab_vertex));
                C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, e_proj, &identity);
                C3D_DrawArrays(GPU_TRIANGLES, 0, 3);
                C3D_FrameEnd(0);
                const unsigned probes = release_probes();
                u32 centre = 0u;
                const bool read = read_pixel_rgb(top->frameBuf.colorBuf, 240u,
                                                 400u, 120u, 200u, &centre);
                lab_note("stage=reference result=%s probes=%u centre=%s%06lX",
                         probes >= LAB_MAX_TRIES ? "stalled" : "submitted",
                         probes, read ? "#" : "n/a",
                         (unsigned long)centre);
            }
            C3D_BindProgram(&program);
            /* The reference program stays available for the attribute-count
             * test: shader=example + perm=210 draws with two attributes through
             * a shader that reads only position. */
            g_bind_prog = &eprog;
            g_proj_loc = e_proj;
        } else {
            lab_note("lab: reference stage skipped, allocation failed");
        }
    }
    if (!g_use_example) {
        g_bind_prog = &program;
        g_proj_loc = u_proj;
    }

    /* Stage 2: hardcoded triangle, interleaved 20-byte vertices. */
    static const lab_vertex tri[3] = {
        {{-0.8f, -0.8f, 0.0f}, {0.0f, 1.0f}},
        {{0.8f, -0.8f, 0.0f}, {1.0f, 1.0f}},
        {{0.0f, 0.8f, 0.0f}, {0.5f, 0.0f}},
    };
    lab_vertex *vbo = (lab_vertex *)linearAlloc(sizeof tri);
    if (vbo == NULL) {
        lab_note("lab: no memory for the vertex buffer");
    } else {
        memcpy(vbo, tri, sizeof tri);
        GSPGPU_FlushDataCache(vbo, sizeof tri);
        lab_note("lab: vbo=%p bytes=%u stride=%u", (void *)vbo, (unsigned)sizeof tri,
                 (unsigned)sizeof(lab_vertex));
        run_stage("triangle", top, vbo, NULL, 3, false, NULL, &identity, u_proj,
                  u_mv);

        /* Stage 3: the same triangle through an index buffer. */
        static const u16 tri_idx[3] = {0, 1, 2};
        u16 *ibo = (u16 *)linearAlloc(sizeof tri_idx);
        if (ibo == NULL) {
            lab_note("lab: no memory for the index buffer");
        } else {
            memcpy(ibo, tri_idx, sizeof tri_idx);
            GSPGPU_FlushDataCache(ibo, sizeof tri_idx);
            run_stage("indexed", top, vbo, ibo, 3, true, NULL, &identity, u_proj,
                      u_mv);
            lab_note("lab: ibo=%p bytes=%u", (void *)ibo, (unsigned)sizeof tri_idx);
        }
    }

    /* Stage 4: procedural checker texture on a quad. */
    {
        static const lab_vertex quad[4] = {
            {{-0.8f, -0.8f, 0.0f}, {0.0f, 1.0f}},
            {{0.8f, -0.8f, 0.0f}, {1.0f, 1.0f}},
            {{0.8f, 0.8f, 0.0f}, {1.0f, 0.0f}},
            {{-0.8f, 0.8f, 0.0f}, {0.0f, 0.0f}},
        };
        static const u16 quad_idx[6] = {0, 1, 2, 0, 2, 3};
        lab_vertex *qv = (lab_vertex *)linearAlloc(sizeof quad);
        u16 *qi = (u16 *)linearAlloc(sizeof quad_idx);
        uint8_t checker[8 * 8 * 4];
        make_checker(checker, 8);
        C3D_Tex tex;
        if (qv != NULL && qi != NULL && C3D_TexInit(&tex, 8, 8, GPU_RGBA8)) {
            memcpy(qv, quad, sizeof quad);
            memcpy(qi, quad_idx, sizeof quad_idx);
            GSPGPU_FlushDataCache(qv, sizeof quad);
            GSPGPU_FlushDataCache(qi, sizeof quad_idx);
            C3D_TexSetFilter(&tex, GPU_NEAREST, GPU_NEAREST);
            dq_tex_rgba8_tiled(checker, 8, 8, (uint32_t)tex.width,
                               (uint32_t)tex.height, (uint8_t *)tex.data);
            C3D_TexFlush(&tex);
            lab_note("lab: checker texture %ux%u bytes=%u", 8u, 8u,
                     (unsigned)tex.size);
            lab_note("lab: stage texture bound (no uvScale: uv is already 0..1)");
            /* CTR-352: the shader divides texel coordinates by the texture
             * size, so an 8x8 texture needs uvScale 1/8 on both axes. */
            g_stage_uv_scale = 1.0f / 8.0f;
            lab_note("lab: texture stage uvScale=%.4f", (double)g_stage_uv_scale);
            run_stage("texture", top, qv, qi, 6, true, &tex, &identity, u_proj,
                      u_mv);
            g_stage_uv_scale = 0.0f;
        } else {
            lab_note("lab: texture stage skipped, allocation failed");
        }
    }

    /* Stage 5: one original mesh, untextured. */
    {
        FILE *mfp = fopen(LAB_MODEL_PATH, "rb");
        if (mfp == NULL) {
            lab_note("lab: model stage skipped, no %s", LAB_MODEL_PATH);
        } else {
            fseek(mfp, 0, SEEK_END);
            const long size = ftell(mfp);
            fseek(mfp, 0, SEEK_SET);
            uint8_t *bytes = (uint8_t *)malloc((size_t)size);
            if (bytes == NULL || fread(bytes, 1u, (size_t)size, mfp) != (size_t)size) {
                lab_note("lab: model read failed");
            } else {
                dq_nsbmd bmd;
                dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
                if (!dq_nsbmd_parse(bytes, (size_t)size, &bmd, &err)) {
                    lab_note("lab: model parse failed: %s", dq_nsbmd_error_name(err));
                } else if (bmd.model_count == 0u) {
                    lab_note("lab: model has no model record");
                } else {
                    const dq_nsbmd_model *model = &bmd.models[0];
                    dq_mesh *mesh = (dq_mesh *)calloc(1u, sizeof *mesh);
                    dq_mesh_error merr = DQ_MESH_ERR_STATE;
                    dq_mesh_cmd_diagnostic diag;
                    memset(&diag, 0, sizeof diag);
                    if (mesh == NULL || model->shape_count == 0u ||
                        !dq_nsbmd_decode_shape_ex(&bmd, model, &model->shapes[0],
                                                  mesh, &merr, &diag)) {
                        lab_note("lab: model mesh decode failed");
                    } else {
                        lab_vertex *mv =
                            (lab_vertex *)linearAlloc(mesh->vertex_count *
                                                      sizeof(lab_vertex));
                        u16 *mi = (u16 *)linearAlloc(mesh->index_count *
                                                     sizeof(u16));
                        if (mv == NULL || mi == NULL) {
                            lab_note("lab: model buffers failed");
                        } else {
                            for (unsigned i = 0; i < mesh->vertex_count; ++i) {
                                mv[i].position[0] = mesh->vertices[i].x;
                                mv[i].position[1] = mesh->vertices[i].y;
                                mv[i].position[2] = mesh->vertices[i].z;
                                mv[i].texcoord[0] = mesh->vertices[i].u;
                                mv[i].texcoord[1] = mesh->vertices[i].v;
                            }
                            memcpy(mi, mesh->indices, mesh->index_count * sizeof(u16));
                            GSPGPU_FlushDataCache(mv, mesh->vertex_count *
                                                          sizeof(lab_vertex));
                            GSPGPU_FlushDataCache(mi, mesh->index_count * sizeof(u16));
                            /* CTR-352: fit the model's own coordinates into
                             * the view, so stage 5 shows a mesh and not a
                             * speck or an off-screen blob. */
                            float mn[3] = {1e9f, 1e9f, 1e9f};
                            float mx[3] = {-1e9f, -1e9f, -1e9f};
                            for (unsigned i = 0; i < mesh->vertex_count; ++i) {
                                const float p[3] = {mesh->vertices[i].x,
                                                    mesh->vertices[i].y,
                                                    mesh->vertices[i].z};
                                for (unsigned k = 0; k < 3u; ++k) {
                                    if (p[k] < mn[k]) mn[k] = p[k];
                                    if (p[k] > mx[k]) mx[k] = p[k];
                                }
                            }
                            const float cx = (mn[0] + mx[0]) * 0.5f;
                            const float cy = (mn[1] + mx[1]) * 0.5f;
                            const float cz = (mn[2] + mx[2]) * 0.5f;
                            float extent = 0.001f;
                            for (unsigned k = 0; k < 3u; ++k) {
                                const float e = mx[k] - mn[k];
                                if (e > extent) extent = e;
                            }
                            const float scale = 1.6f / extent;
                            C3D_Mtx fit;
                            Mtx_Identity(&fit);
                            Mtx_Translate(&fit, 0.0f, 0.0f, -2.2f, true);
                            Mtx_Scale(&fit, scale, scale, scale);
                            Mtx_Translate(&fit, -cx, -cy, -cz, true);
                            lab_note("lab: model shape 0 verts=%u indices=%u "
                                     "extent=%.3f scale=%.3f",
                                     mesh->vertex_count, mesh->index_count,
                                     (double)extent, (double)scale);
                            g_stage_model = &fit;
                            run_stage("mesh", top, mv, mi,
                                      (int)mesh->index_count, true, NULL,
                                      &identity, u_proj, u_mv);
                            g_stage_model = NULL;
                        }
                    }
                    free(mesh);
                }
            }
            free(bytes);
            fclose(mfp);
        }
    }

    lab_note("lab: done, START to exit");
    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) {
            break;
        }
        svcSleepThread(50000000LL);
    }
    lab_note("lab: exit by START");
    C3D_Fini();
    aptExit();
    gfxExit();
    return 0;
}
