/* Graphics lab: a standalone PICA200 diagnostic, no guest runtime and no game
 * asset loading beyond an explicitly staged model file (CTR-351).
 *
 * Build:    make -f Makefile.gpulab
 * Output:   dist/dqix3ds-gpulab.3dsx  (copy to the card, run from the homebrew
 *           menu). Results are appended to sdmc:/3ds/dqix3ds/gpu-lab.txt, one
 *           line per stage, so a result survives a stalled screen.
 *
 * CTR-368 (Jay's corrective addendum, 2026-12-09) changes this file in six
 * places, each one visible in the log:
 *
 *   1/2. Exactly one program per draw. The stage picks its program first, binds
 *        it once, and writes only the uniforms that program has. The old code
 *        bound the single-matrix program, wrote its uniforms, then re-bound the
 *        two-matrix program before drawing, so the draw used the wrong program
 *        with the other program's uniform locations (-1 or foreign registers).
 *   6.  The pixel readback uses Morton (Z) order inside each 8x8 tile. The old
 *       row-major offset is why the centre pixel sometimes read as clear colour.
 *   7.  The textured stage uses an asymmetric checkerboard with known UVs and
 *       three expected sample points, and only a program that writes texcoord0
 *       fully may claim texture correctness.
 *   8.  No framebuffer read after an unresolved timeout: a stalled probe logs
 *       `pixel=not-read` and returns.
 *   9.  The only global framebuffer swap is the console presentation before
 *       C3D owns the top screen. Nothing swaps after that, between submitted
 *       frames or otherwise.
 *   10. The release probe is a queue-acceptance test, not a GPU-idle test; see
 *       release_probes() for the upstream citro3d behaviour it relies on.
 *   11. All stages stay selectable in this one executable (`stage=` in
 *       lab-cfg.txt), and every stage logs the bound program, its uniforms, the
 *       compiled output map, the build identity and the GPU result.
 *
 * A stage records "submitted" when the frame begin was accepted and the bounded
 * queue probe saw a free command buffer, "refused" when no frame could begin in
 * 100 ms, and "stalled" when the probe never saw a free slot. Nothing here
 * reports a frame as visually correct: it reports what the GPU accepted and, for
 * the textured stage, what the sampled pixels were against the expected pattern.
 *
 * Text goes to the bottom screen only. This program presents the console once
 * before the first frame and afterwards writes every result to the SD card.
 */
#include <3ds.h>
#include <3ds/gpu/shbin.h>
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
#include "textured_shbin.h"

#ifndef LAB_BUILD_ID
#define LAB_BUILD_ID "unknown"
#endif

#define LAB_NOTE_PATH "sdmc:/3ds/dqix3ds/gpu-lab.txt"
#define LAB_MODEL_PATH "sdmc:/3ds/dqix3ds/model.nsbmd"
#define LAB_MAX_TRIES 20u /* 20 * 5 ms = 100 ms, then "stalled" */
#define LAB_CFG_PATH "sdmc:/3ds/dqix3ds/lab-cfg.txt"

/* One configuration per run, chosen by a card file, so a stall names itself
 * instead of hiding behind the stage that follows it.
 *
 *   shader=example   use the devkitPro reference shader (position and colour)
 *   shader=model     use the project shader (default)
 *   perm=210|10|01   attribute permutation: 0x210, 0x10, or 0x0 + 0x1
 *   matrix=single    use the one-matrix project shader
 *   stage=a,b,...    run only the named stages (default: every stage)
 */
static u64 g_perm = 0x10u;
static bool g_use_example;
static bool g_perm_split; /* "01": logged; the staged buffers stay interleaved */
static bool g_matrix_single;

static void lab_note(const char *fmt, ...);

enum {
    STAGE_CLEAR = 1u << 0,
    STAGE_REFERENCE = 1u << 1,
    STAGE_TRIANGLE = 1u << 2,
    STAGE_INDEXED = 1u << 3,
    STAGE_TEXTURE = 1u << 4,
    STAGE_TEXTURED = 1u << 5,
    STAGE_MESH = 1u << 6,
    STAGE_COVER = 1u << 7,
};

static u32 g_stage_mask; /* 0 = every stage */
static u32 g_stage_unknown; /* names in the cfg that no stage matched */

static const struct {
    const char *name;
    u32 bit;
} STAGE_NAMES[] = {
    {"clear", STAGE_CLEAR},   {"reference", STAGE_REFERENCE},
    {"triangle", STAGE_TRIANGLE}, {"indexed", STAGE_INDEXED},
    {"texture", STAGE_TEXTURE},   {"textured", STAGE_TEXTURED},
    {"mesh", STAGE_MESH},
    /* CTR-378: a full-screen triangle with identity projection, so the
     * centre pixel must be covered if the pipeline draws at all. */
    {"cover", STAGE_COVER},
    /* CTR-372: `stage=model` is the project shader on the static triangle, the
     * one stage that tests the corrected texcoord0 write. It is an alias, so
     * the log still says `stage=triangle ... program=model`. */
    {"model", STAGE_TRIANGLE},
};

static bool want_stage(u32 bit) {
    return g_stage_mask == 0u || (g_stage_mask & bit) != 0u;
}

static void want_stage_name(const char *name) {
    for (unsigned i = 0; i < sizeof STAGE_NAMES / sizeof STAGE_NAMES[0]; ++i) {
        if (strcmp(name, STAGE_NAMES[i].name) == 0) {
            g_stage_mask |= STAGE_NAMES[i].bit;
            return;
        }
    }
    ++g_stage_unknown;
    lab_note("lab: cfg stage=%s unknown, ignored", name);
}

static void read_cfg(void) {
    FILE *fp = fopen(LAB_CFG_PATH, "rb");
    if (fp == NULL) {
        return;
    }
    char line[128];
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
        } else if (strncmp(line, "stage=", 6u) == 0) {
            char *list = line + 6;
            for (char *item = strtok(list, ",\r\n"); item != NULL;
                 item = strtok(NULL, ",\r\n")) {
                if (*item != '\0') {
                    want_stage_name(item);
                }
            }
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

/* One program and the uniform registers that belong to it. -1 means the
 * program has no such uniform. CTR-368 item 1/2: the draw path takes one of
 * these and never mixes two programs. */
typedef struct {
    const char *name;
    shaderProgram_s prog;
    DVLE_s *dvle;
    int proj;
    int mv;
    int uv;
    bool ready;
} lab_program;

static lab_program g_model = {"model"};
static lab_program g_example = {"example"};
static lab_program g_textured = {"textured"};
static lab_program g_single = {"single"};

static const char *out_summary(DVLE_s *dvle) {
    static char buf[160];
    buf[0] = '\0';
    if (dvle == NULL) {
        return "unknown";
    }
    const char *names[] = {"position", "normalquat", "color",   "texcoord0",
                           "texcoord0w", "texcoord1", "texcoord2"};
    size_t used = 0;
    for (unsigned i = 0; i < dvle->outTableSize; ++i) {
        const DVLE_outEntry_s *e = &dvle->outTableData[i];
        const char *name = e->type < 7u ? names[e->type] : "other";
        const int n = snprintf(buf + used, sizeof buf - used, "%s%s=reg%u/mask0x%02X",
                               used ? "," : "", name, (unsigned)e->regID,
                               (unsigned)e->mask);
        if (n < 0 || (size_t)n >= sizeof buf - used) {
            break;
        }
        used += (size_t)n;
    }
    return used ? buf : "empty";
}

static bool load_program(lab_program *lp, const unsigned char *shbin,
                         u32 size) {
    DVLB_s *dvlb = DVLB_ParseFile((u32 *)shbin, size);
    if (dvlb == NULL) {
        lab_note("lab: program %s shader failed to parse", lp->name);
        return false;
    }
    shaderProgramInit(&lp->prog);
    shaderProgramSetVsh(&lp->prog, &dvlb->DVLE[0]);
    lp->dvle = &dvlb->DVLE[0];
    lp->proj =
        shaderInstanceGetUniformLocation(lp->prog.vertexShader, "projection");
    lp->mv = shaderInstanceGetUniformLocation(lp->prog.vertexShader, "modelView");
    lp->uv = shaderInstanceGetUniformLocation(lp->prog.vertexShader, "uvScale");
    lp->ready = lp->proj >= 0;
    lab_note("lab: program %s ready u_projection=%d u_modelView=%d u_uvScale=%d",
             lp->name, lp->proj, lp->mv, lp->uv);
    lab_note("lab: program %s output-map %s", lp->name, out_summary(lp->dvle));
    return lp->ready;
}

/* CTR-368 item 10. Upstream citro3d (c3d/renderqueue.h): C3D_FRAME_NONBLOCK
 * means "return false instead of waiting if the GPU is busy", and
 * C3D_FRAME_SYNCDRAW means "perform C3D_FrameSync before checking the GPU
 * status". So the format is: C3D_FrameBegin(0) waits without a bound (it can
 * hang on a wedged GPU), C3D_FrameBegin(C3D_FRAME_NONBLOCK) never waits, and
 * C3D_FrameEnd(0) queues the frame and does not wait. This probe therefore
 * tests "the GPU is not busy and a command buffer is free" within 100 ms; it
 * does not test that the GPU reached the end of the submitted frame, and it
 * makes no such claim. The probe's own empty frame is queued, which is why
 * every stage begins its frame through the same bounded retry instead of
 * treating one busy queue as a refusal. */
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

static bool begin_frame_bounded(unsigned *tries) {
    for (unsigned i = 0; i < LAB_MAX_TRIES; ++i) {
        if (C3D_FrameBegin(C3D_FRAME_NONBLOCK)) {
            if (tries != NULL) {
                *tries = i;
            }
            return true;
        }
        svcSleepThread(5000000LL);
    }
    if (tries != NULL) {
        *tries = LAB_MAX_TRIES;
    }
    return false;
}

typedef struct lab_vertex {
    float position[3];
    float texcoord[2];
} lab_vertex;

/* CTR-368 item 6: an 8x8 RGBA8 framebuffer tile is stored in Morton (Z) order:
 * x bit 0 -> offset bit 0, y bit 0 -> offset bit 1, and so on for 3 bits. Tiles
 * themselves are left to right, top to bottom (Lime3DS sw_framebuffer.cpp uses
 * GetMortonOffset(x,y,bpp) + coarse_y * width * bpp). The old row-major offset
 * read a neighbour texel, which is why a drawn quad could read as clear colour.
 * The self-test below pins the bit order. */
static unsigned morton8(unsigned x, unsigned y) {
    unsigned m = 0u;
    for (unsigned bit = 0; bit < 3u; ++bit) {
        m |= ((x >> bit) & 1u) << (2u * bit);
        m |= ((y >> bit) & 1u) << (2u * bit + 1u);
    }
    return m;
}

/* The tile layout is checked against a hand-written table so a wrong bit order
 * fails here instead of in a pixel claim. */
static bool morton_selftest(void) {
    static const struct {
        unsigned x, y, want;
    } cases[] = {
        {0u, 0u, 0u},  {1u, 0u, 1u},  {0u, 1u, 2u},   {1u, 1u, 3u},
        {2u, 0u, 4u},  {0u, 2u, 8u},  {4u, 0u, 16u},  {0u, 4u, 32u},
        {7u, 0u, 21u}, {0u, 7u, 42u}, {7u, 7u, 63u},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        if (morton8(cases[i].x, cases[i].y) != cases[i].want) {
            return false;
        }
    }
    return true;
}

/* Read back the colour that actually landed. The GPU stores the channels as
 * A,B,G,R, and the CPU cache must be invalidated for the range before it is
 * read. PICA framebuffers are stored bottom-up, so screen row y is framebuffer
 * row height-1-y (Lime3DS sw_framebuffer.cpp flips y before GetMortonOffset). */
static bool read_pixel_rgb(void *color_buf, unsigned width, unsigned height,
                           unsigned x, unsigned y, u32 *rgb_out) {
    if (color_buf == NULL || x >= width || y >= height) {
        return false;
    }
    const unsigned fy = height - 1u - y;
    const unsigned tiles_per_row = width / 8u;
    const unsigned tile = (fy / 8u) * tiles_per_row + (x / 8u);
    const unsigned offset = tile * 64u * 4u + morton8(x % 8u, fy % 8u) * 4u;
    uint8_t *base = (uint8_t *)color_buf + offset;
    GSPGPU_InvalidateDataCache(base, 4u);
    *rgb_out = ((u32)base[3] << 16) | ((u32)base[2] << 8) | (u32)base[1];
    return true;
}

/* Per-stage transform and UV scale. The texture stage must divide the
 * texel-space coordinates by the texture size, and the mesh stage must fit the
 * model's own coordinates into the view instead of using an identity matrix. */
static const C3D_Mtx *g_stage_model;
static float g_stage_uv_scale;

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

/* One stage: pick one program, bind it once, write only its uniforms, draw,
 * submit, bounded queue probe, record. Returns true only when the frame was
 * submitted and the queue answered, so a caller never reads pixels after a
 * stall (item 8). */
static bool run_stage(const char *name, C3D_RenderTarget *top, void *vbo,
                      const void *ibo, int count, bool indexed, C3D_Tex *tex,
                      const C3D_Mtx *projection, lab_program *lp,
                      float uv_scale) {
    if (lp == NULL || !lp->ready) {
        lab_note("stage=%s result=skipped reason=no-program", name);
        return false;
    }
    lab_note("stage=%s begin program=%s outs=%s", name, lp->name,
             out_summary(lp->dvle));
    unsigned tries = 0;
    if (!begin_frame_bounded(&tries)) {
        lab_note("stage=%s result=refused queue=full probes=%u", name, tries);
        return false;
    }
    C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x101020FFu, 0);
    C3D_FrameDrawOn(top);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    /* Exactly one program, bound once before any uniform of this draw. */
    C3D_BindProgram(&lp->prog);
    C3D_Mtx identity;
    Mtx_Identity(&identity);
    const C3D_Mtx *model = g_stage_model != NULL ? g_stage_model : &identity;
    lab_note("stage=%s bound=program:%s ptr=%p proj=%p", name, lp->name,
             (const void *)&lp->prog, (const void *)projection);
    if (projection != NULL) {
        const float *pm = (const float *)projection;
        lab_note("stage=%s matrix=%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,"
                 "%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f", name,
                 (double)pm[0], (double)pm[1], (double)pm[2],
                 (double)pm[3], (double)pm[4], (double)pm[5],
                 (double)pm[6], (double)pm[7], (double)pm[8],
                 (double)pm[9], (double)pm[10], (double)pm[11],
                 (double)pm[12], (double)pm[13], (double)pm[14],
                 (double)pm[15]);
    }
    if (lp->mv >= 0) {
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, lp->proj, projection);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, lp->mv, model);
        lab_note("stage=%s uniforms=projection,modelView", name);
    } else if (lp == &g_single) {
        /* One matrix: modelView is folded into the projection on the CPU. */
        C3D_Mtx combined;
        Mtx_Multiply(&combined, projection, model);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, lp->proj, &combined);
        lab_note("stage=%s uniforms=projection(modelView folded)", name);
    } else {
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, lp->proj, projection);
        lab_note("stage=%s uniforms=projection", name);
    }
    if (lp->uv >= 0) {
        const float scale = uv_scale != 0.0f ? uv_scale : 1.0f;
        C3D_FVUnifSet(GPU_VERTEX_SHADER, lp->uv, scale, scale, 0.0f, 0.0f);
        lab_note("stage=%s uniform uvScale=%.4f", name, (double)scale);
    }
    if (vbo != NULL && count > 0) {
        C3D_AttrInfo *attr = C3D_GetAttrInfo();
        AttrInfo_Init(attr);
        AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
        /* perm=0 means one attribute only: the second input is a fixed value, so
         * a shader that reads v1 still gets one. */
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
    /* Item 8: a stalled probe means the queue never came back. Reading the
     * framebuffer now would claim a result from an unresolved timeout. */
    if (probes >= LAB_MAX_TRIES) {
        lab_note("stage=%s result=stalled queue=full probes=%u pixel=not-read",
                 name, probes);
        return false;
    }
    u32 centre = 0u;
    const bool read = read_pixel_rgb(top->frameBuf.colorBuf, 240u, 400u, 120u,
                                     200u, &centre);
    u32 corner = 0u;
    const bool read_corner =
        read_pixel_rgb(top->frameBuf.colorBuf, 240u, 400u, 8u, 8u, &corner);
    if (read && read_corner) {
        lab_note("stage=%s result=submitted queue=accepted probes=%u "
                 "centre=#%06lX corner=#%06lX",
                 name, probes, (unsigned long)centre, (unsigned long)corner);
    } else {
        lab_note("stage=%s result=submitted queue=accepted probes=%u "
                 "pixel=unavailable",
                 name, probes);
    }
    return true;
}

/* CTR-368 item 7: an asymmetric pattern where every texel names its position:
 * R = x*32, G = y*32, B = 200 when (x^y) is odd and 40 when it is even. */
static void make_checker(uint8_t *rgba, unsigned size) {
    for (unsigned y = 0; y < size; ++y) {
        for (unsigned x = 0; x < size; ++x) {
            uint8_t *p = rgba + (y * size + x) * 4u;
            p[0] = (uint8_t)(x * 32u);
            p[1] = (uint8_t)(y * 32u);
            p[2] = (uint8_t)(((x ^ y) & 1u) ? 200u : 40u);
            p[3] = 255u;
        }
    }
}

static u32 checker_rgb(unsigned x, unsigned y) {
    return ((u32)(x * 32u) << 16) | ((u32)(y * 32u) << 8) |
           (u32)(((x ^ y) & 1u) ? 200u : 40u);
}

/* The quad spans NDC -0.8..0.8 with UV (0,1) at the bottom-left. A sample on a
 * texel centre avoids a filtering boundary, so the expected texel is exact. */
static const struct {
    unsigned px, py, tx, ty;
} SAMPLE_POINTS[] = {
    {132u, 220u, 4u, 4u},
    {60u, 300u, 1u, 6u},
    {180u, 140u, 6u, 2u},
};

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    gfxInitDefault();
    consoleInit(GFX_BOTTOM, NULL);
    gfxFlushBuffers();
    gfxSwapBuffers(); /* item 9: the only global swap, before C3D owns the top */
    printf("DQIX-3DS graphics lab\n");

    FILE *fp = fopen(LAB_NOTE_PATH, "wb");
    if (fp != NULL) {
        fclose(fp);
    }
    lab_note("lab: start build=%s", LAB_BUILD_ID);
    lab_note("lab: console presented once, no further global swaps (item 9)");
    lab_note("lab: morton8 selftest=%s", morton_selftest() ? "PASS" : "FAIL");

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

    load_program(&g_model, model_shbin, (u32)(size_t)model_shbin_size);
    load_program(&g_example, example_shbin, (u32)(size_t)example_shbin_size);
    load_program(&g_textured, textured_shbin, (u32)(size_t)textured_shbin_size);
    load_program(&g_single, single_shbin, (u32)(size_t)single_shbin_size);

    C3D_Mtx identity;
    Mtx_Identity(&identity);

    read_cfg();
    lab_note("lab: cfg shader=%s perm=0x%llX split=%d matrix=%s stages=%s",
             g_use_example ? "example" : "model",
             (unsigned long long)g_perm, g_perm_split ? 1 : 0,
             g_matrix_single ? "single" : "two",
             g_stage_mask == 0u ? "all" : "filtered");

    lab_program *stage_prog = g_model.ready ? &g_model : NULL;
    if (g_matrix_single && g_single.ready) {
        stage_prog = &g_single;
    } else if (g_use_example && g_example.ready) {
        stage_prog = &g_example;
    }

    /* Stage 1: clear only. */
    if (want_stage(STAGE_CLEAR)) {
        run_stage("clear", top, NULL, NULL, 0, false, NULL, &identity, stage_prog,
                  0.0f);
    }

    /* Stage 1b: the devkitPro reference shader on the same 20-byte buffer, with
     * one attribute. It reads position only, so it separates the pipeline from
     * the project shader. */
    if (g_use_example && g_example.ready && want_stage(STAGE_REFERENCE)) {
        static const lab_vertex ref_pos[3] = {
            {{-0.8f, -0.8f, 0.0f}, {0.0f, 0.0f}},
            {{0.8f, -0.8f, 0.0f}, {0.0f, 0.0f}},
            {{0.0f, 0.8f, 0.0f}, {0.0f, 0.0f}},
        };
        lab_vertex *rv = (lab_vertex *)linearAlloc(sizeof ref_pos);
        if (rv == NULL) {
            lab_note("lab: reference stage skipped, allocation failed");
        } else {
            memcpy(rv, ref_pos, sizeof ref_pos);
            GSPGPU_FlushDataCache(rv, sizeof ref_pos);
            lab_note("lab: reference stride=%d attrs=1",
                     (int)sizeof(lab_vertex));
            run_stage("reference", top, rv, NULL, 3, false, NULL, &identity,
                      &g_example, 0.0f);
        }
    }

    /* Stage 2: hardcoded triangle, interleaved 20-byte vertices. */
    static const lab_vertex tri[3] = {
        {{-0.8f, -0.8f, 0.0f}, {0.0f, 1.0f}},
        {{0.8f, -0.8f, 0.0f}, {1.0f, 1.0f}},
        {{0.0f, 0.8f, 0.0f}, {0.5f, 0.0f}},
    };
    lab_vertex *vbo = NULL;
    if (want_stage(STAGE_TRIANGLE) || want_stage(STAGE_INDEXED)) {
        vbo = (lab_vertex *)linearAlloc(sizeof tri);
        if (vbo == NULL) {
            lab_note("lab: no memory for the vertex buffer");
        } else {
            memcpy(vbo, tri, sizeof tri);
            GSPGPU_FlushDataCache(vbo, sizeof tri);
            lab_note("lab: vbo=%p bytes=%u stride=%u", (void *)vbo,
                     (unsigned)sizeof tri, (unsigned)sizeof(lab_vertex));
        }
    }
    if (vbo != NULL && want_stage(STAGE_TRIANGLE)) {
        run_stage("triangle", top, vbo, NULL, 3, false, NULL, &identity,
                  stage_prog, 0.0f);
    }
    /* CTR-378: the test that cannot be fooled by a small triangle. NDC
     * corners (-1,-1), (3,-1) and (-1,3) cover the whole screen with an
     * identity projection, so a centre pixel equal to the clear colour
     * means the draw did not cover it. */
    if (want_stage(STAGE_COVER)) {
        static const lab_vertex cover[3] = {
            {{-1.0f, -1.0f, 0.0f}, {0.0f, 0.0f}},
            {{3.0f, -1.0f, 0.0f}, {0.0f, 0.0f}},
            {{-1.0f, 3.0f, 0.0f}, {0.0f, 0.0f}},
        };
        lab_vertex *cv = (lab_vertex *)linearAlloc(sizeof cover);
        if (cv == NULL) {
            lab_note("lab: no memory for the cover buffer");
        } else {
            memcpy(cv, cover, sizeof cover);
            GSPGPU_FlushDataCache(cv, sizeof cover);
            run_stage("cover", top, cv, NULL, 3, false, NULL, &identity,
                      stage_prog, 0.0f);
        }
    }
    if (vbo != NULL && want_stage(STAGE_INDEXED)) {
        static const u16 tri_idx[3] = {0, 1, 2};
        u16 *ibo = (u16 *)linearAlloc(sizeof tri_idx);
        if (ibo == NULL) {
            lab_note("lab: no memory for the index buffer");
        } else {
            memcpy(ibo, tri_idx, sizeof tri_idx);
            GSPGPU_FlushDataCache(ibo, sizeof tri_idx);
            run_stage("indexed", top, vbo, ibo, 3, true, NULL, &identity,
                      stage_prog, 0.0f);
            lab_note("lab: ibo=%p bytes=%u", (void *)ibo,
                     (unsigned)sizeof tri_idx);
        }
    }

    static const lab_vertex quad[4] = {
        {{-0.8f, -0.8f, 0.0f}, {0.0f, 1.0f}},
        {{0.8f, -0.8f, 0.0f}, {1.0f, 1.0f}},
        {{0.8f, 0.8f, 0.0f}, {1.0f, 0.0f}},
        {{-0.8f, 0.8f, 0.0f}, {0.0f, 0.0f}},
    };
    static const u16 quad_idx[6] = {0, 1, 2, 0, 2, 3};

    C3D_Tex tex;
    bool tex_ready = false;
    lab_vertex *qv = NULL;
    u16 *qi = NULL;
    if (want_stage(STAGE_TEXTURE) || want_stage(STAGE_TEXTURED)) {
        uint8_t checker[8 * 8 * 4];
        make_checker(checker, 8);
        qv = (lab_vertex *)linearAlloc(sizeof quad);
        qi = (u16 *)linearAlloc(sizeof quad_idx);
        if (qv != NULL && qi != NULL && C3D_TexInit(&tex, 8, 8, GPU_RGBA8)) {
            memcpy(qv, quad, sizeof quad);
            memcpy(qi, quad_idx, sizeof quad_idx);
            GSPGPU_FlushDataCache(qv, sizeof quad);
            GSPGPU_FlushDataCache(qi, sizeof quad_idx);
            C3D_TexSetFilter(&tex, GPU_NEAREST, GPU_NEAREST);
            dq_tex_rgba8_tiled(checker, 8, 8, (uint32_t)tex.width,
                               (uint32_t)tex.height, (uint8_t *)tex.data);
            C3D_TexFlush(&tex);
            tex_ready = true;
            lab_note("lab: checker texture %ux%u bytes=%u", 8u, 8u,
                     (unsigned)tex.size);
        } else {
            lab_note("lab: texture stages skipped, allocation failed");
        }
    }

    /* Stage 4: procedural checker on the project shader. The project shader
     * writes texcoord0.xy against a compiled mask of 0x0F (see
     * tools/dump_shbin.py), so this stage makes no texture claim. */
    if (tex_ready && want_stage(STAGE_TEXTURE)) {
        lab_note("lab: stage texture claim=none, program writes texcoord0.xy "
                 "against mask 0x0F");
        g_stage_uv_scale = 1.0f / 8.0f;
        run_stage("texture", top, qv, qi, 6, true, &tex, &identity, stage_prog,
                  g_stage_uv_scale);
        g_stage_uv_scale = 0.0f;
    }

    /* Stage 4b (addendum items 4, 5 and 7): the reference shader plus exactly
     * one change: the texture-coordinate register is written in full, and the
     * vertex colour is a constant white because this buffer carries no colour.
     * Matrix count, uvScale and the uniform set are the reference's. */
    if (tex_ready && want_stage(STAGE_TEXTURED)) {
        lab_note("lab: stage textured variant=reference+full-texcoord-write, "
                 "colour=constant-white, uv=passthrough");
        const bool submitted =
            run_stage("textured", top, qv, qi, 6, true, &tex, &identity,
                      &g_textured, 0.0f);
        if (!submitted) {
            /* Item 8: no pixel read after a refused or stalled frame. */
            lab_note("tex: result=not-read reason=stage-not-submitted");
        }
        unsigned matches = 0u;
        for (unsigned i = 0; submitted &&
             i < sizeof SAMPLE_POINTS / sizeof SAMPLE_POINTS[0]; ++i) {
            u32 got = 0u;
            const u32 want = checker_rgb(SAMPLE_POINTS[i].tx,
                                         SAMPLE_POINTS[i].ty);
            if (!read_pixel_rgb(top->frameBuf.colorBuf, 240u, 400u,
                                SAMPLE_POINTS[i].px, SAMPLE_POINTS[i].py,
                                &got)) {
                lab_note("tex: sample (%u,%u) texel=(%u,%u) pixel=unavailable",
                         SAMPLE_POINTS[i].px, SAMPLE_POINTS[i].py,
                         SAMPLE_POINTS[i].tx, SAMPLE_POINTS[i].ty);
                continue;
            }
            if (got == want) {
                ++matches;
            }
            lab_note("tex: sample (%u,%u) texel=(%u,%u) got=#%06lX want=#%06lX %s",
                     SAMPLE_POINTS[i].px, SAMPLE_POINTS[i].py,
                     SAMPLE_POINTS[i].tx, SAMPLE_POINTS[i].ty,
                     (unsigned long)got, (unsigned long)want,
                     got == want ? "match" : "MISMATCH");
        }
        lab_note("tex: result=%s matches=%u/%u",
                 !submitted
                     ? "not-read"
                     : (matches == sizeof SAMPLE_POINTS / sizeof SAMPLE_POINTS[0]
                            ? "PASS"
                            : "MISMATCH"),
                 matches,
                 (unsigned)(sizeof SAMPLE_POINTS / sizeof SAMPLE_POINTS[0]));
    }

    /* Stage 5: one original mesh, untextured. */
    if (want_stage(STAGE_MESH)) {
        FILE *mfp = fopen(LAB_MODEL_PATH, "rb");
        if (mfp == NULL) {
            lab_note("lab: model stage skipped, no %s", LAB_MODEL_PATH);
        } else {
            fseek(mfp, 0, SEEK_END);
            const long size = ftell(mfp);
            fseek(mfp, 0, SEEK_SET);
            uint8_t *bytes = (uint8_t *)malloc((size_t)size);
            if (bytes == NULL ||
                fread(bytes, 1u, (size_t)size, mfp) != (size_t)size) {
                lab_note("lab: model read failed");
            } else {
                dq_nsbmd bmd;
                dq_nsbmd_error err = DQ_NSBMD_ERR_SHORT;
                if (!dq_nsbmd_parse(bytes, (size_t)size, &bmd, &err)) {
                    lab_note("lab: model parse failed: %s",
                             dq_nsbmd_error_name(err));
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
                        lab_vertex *mv = (lab_vertex *)linearAlloc(
                            mesh->vertex_count * sizeof(lab_vertex));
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
                            memcpy(mi, mesh->indices,
                                   mesh->index_count * sizeof(u16));
                            GSPGPU_FlushDataCache(
                                mv, mesh->vertex_count * sizeof(lab_vertex));
                            GSPGPU_FlushDataCache(
                                mi, mesh->index_count * sizeof(u16));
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
                                      &identity, stage_prog, 0.0f);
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
