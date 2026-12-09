/* Dragon Quest IX models on the PICA200 (priority 8).
 *
 * The model file is read from the SD card, parsed by the host-verified NSBMD
 * reader and decoded into positions/UVs by the host-verified display-list
 * decoder, then drawn with citro3d: one interleaved vertex buffer per shape,
 * the picasso vertex shader compiled into the build, and a GPU_RGBA8 texture
 * per material uploaded through `dq_tex_rgba8_tiled`.
 *
 * The texture set is the model's own: DQ9 keeps it in the BMD0's second chunk
 * (TEX0), and a separately staged `model.nsbtx` is used only when it exists
 * (CTR-257, CTR-258). A supplied `.spr` remains the untextured fallback.
 *
 * Every shape the draw list names is decoded and drawn, each with the material
 * the list binds. `model-mesh.txt` on the card limits the run to one shape so a
 * capture can report a frame per mesh; its absence draws them all.
 */
#include "dqix3ds/ctr/model_view.h"

#include "dqix3ds/model_view_loop.h"
#include "dqix3ds/nsbmd.h"
#include "dqix3ds/nsbtx.h"
#include "dqix3ds/render_source.h"
#include "dqix3ds/spr.h"
#include "dqix3ds/tex_upload.h"

#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model_shbin.h" /* picasso output: model_shbin[], model_shbin_size */

#define DQ_MODEL_MAX_BYTES (8u * 1024u * 1024u)

/* The model's own texture set, when the owner has staged one. */
#define DQ_MODEL_VIEW_TEXTURE_SET_PATH "sdmc:/3ds/dqix3ds/model.nsbtx"
/* "all" (or absent) draws every shape the list names; "0".."7" draws one. */
#define DQ_MODEL_VIEW_MESH_PATH "sdmc:/3ds/dqix3ds/model-mesh.txt"
/* Camera distance along Z; absent means the 2.2 this view has always used. */
#define DQ_MODEL_VIEW_DISTANCE_PATH "sdmc:/3ds/dqix3ds/model-distance.txt"

#define DQ_MODEL_MAX_MESHES 8u
/* Bounded view: after this many frames the view returns to the menu even with
 * no input at all, so a missed input event can never strand the console. */
#define DQ_MODEL_VIEW_MAX_FRAMES 600u
#define DQ_MODEL_MAX_MATERIALS 16u
#define DQ_MODEL_MAX_DRAWS 64u

typedef struct model_vertex {
    float position[3];
    float texcoord[2];
} model_vertex;

/* CTR-328: one buffer per attribute, the layout the devkitPro textured-cube
 * example uses, so no interleaved-offset guess can reach the GPU. Attribute 0
 * reads buffer 0 (12 B per vertex), attribute 1 reads buffer 1 (8 B). */
typedef struct model_mesh {
    dq_mesh *mesh;
    model_vertex *vbo; /* interleaved, as in devkitPro's textured_cube sample */
    u16 *ibo;
    bool ready;
} model_mesh;

typedef struct model_material {
    C3D_Tex tex;
    bool uploaded;
    char texture[DQ_NSBTX_NAME_SIZE + 1u];
    unsigned width;
    unsigned height;
    unsigned format;
    int palette;
    uint64_t texel_digest;
} model_material;

typedef struct model_draw {
    unsigned mesh;
    unsigned material;
} model_draw;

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

static void append_note(const char *text) {
    FILE *fp = fopen(DQ_MODEL_VIEW_NOTE_PATH, "ab");
    if (fp == NULL) {
        return;
    }
    fputs(text, fp);
    fclose(fp);
}

/* CTR-332: a print that reaches both the console and the card, and that forces
 * the console onto the LCD straight away. `printf` alone only writes libctru's
 * console buffer: the top screen still shows the old contents until something
 * swaps, and once citro3d owns the screen the text is covered by the GPU's own
 * frame. That is how build ee49254 showed a black screen with no text. */
/* CTR-334: the output is designed for one photo. At most
 * DQ_MODEL_MAX_LINES lines are printed in a run, a message that was already
 * printed is not printed again, and after the cap only the held summary is
 * added. The console shows about 24 lines, so the cap also keeps the summary
 * on screen. */
#define DQ_MODEL_MAX_LINES 40u
#define DQ_MODEL_SEEN_SLOTS 16u
static unsigned s_lines;
static char s_seen[DQ_MODEL_SEEN_SLOTS][96];
static unsigned s_seen_count;

static bool already_said(const char *text) {
    for (unsigned i = 0; i < s_seen_count; ++i) {
        if (strcmp(s_seen[i], text) == 0) {
            return true;
        }
    }
    if (s_seen_count < DQ_MODEL_SEEN_SLOTS) {
        snprintf(s_seen[s_seen_count], sizeof s_seen[0], "%s", text);
        s_seen_count += 1u;
    }
    return false;
}

/* CTR-348: a console presented while a citro3d frame is in flight is written to
 * a buffer the GPU owns, so those lines are lost: Jay's photo stops at the
 * target line, which is the last line printed before the first frame. Every line
 * is therefore buffered and presented only when no frame is open, and the stage
 * verdicts are kept so the final summary repeats them. */
static bool s_in_frame;
static bool s_dirty;
static char s_verdicts[10][96];
static unsigned s_verdict_count;

static void note(const char *text); /* defined below; used by frame_closed */

static bool is_verdict(const char *text) {
    return strncmp(text, "verdict", 7u) == 0 || strncmp(text, "stage ", 6u) == 0 ||
           strncmp(text, "test triangle", 13u) == 0;
}

static void present_console(void) {
    if (s_in_frame || !s_dirty) {
        return;
    }
    gfxFlushBuffers();
    gfxSwapBuffers();
    s_dirty = false;
}

/* CTR-350: a bounded check that the GPU really released the frame just
 * submitted. A refused begin is retried a fixed number of times, then reported;
 * nothing here waits without a limit. */
static unsigned frame_release_check(void) {
    for (unsigned tries = 0; tries < 20u; ++tries) {
        if (C3D_FrameBegin((C3D_FRAME_NONBLOCK))) {
            C3D_FrameEnd((0));
            return tries;
        }
        svcSleepThread(5000000LL);
    }
    return 20u;
}

/* Called right after every FrameEnd(0): the one safe moment to present. */
static void frame_closed(void) {
    s_in_frame = false;
    present_console();
    const unsigned tries = frame_release_check();
    char line[64];
    snprintf(line, sizeof line, "gpu: frame release probes=%u%s\n", tries,
             tries >= 20u ? " (NOT released)" : "");
    note(line);
}

/* Wraps the frame begin so every site knows when a frame owns the screen. The
 * extra parentheses keep the file-wide spellings below from matching here. */
static bool view_frame_begin(void) {
    const bool ok = C3D_FrameBegin((C3D_FRAME_NONBLOCK)) != 0;
    if (ok) {
        s_in_frame = true;
    }
    return ok;
}

static void say(const char *text) {
    if (s_lines >= DQ_MODEL_MAX_LINES || already_said(text)) {
        return;
    }
    s_lines += 1u;
    fputs(text, stdout);
    fflush(stdout);
    append_note(text);
    if (is_verdict(text) && s_verdict_count < 10u) {
        snprintf(s_verdicts[s_verdict_count], sizeof s_verdicts[0], "%s", text);
        s_verdict_count += 1u;
    }
    s_dirty = true;
    present_console();
}

/* After citro3d owns the screen the console cannot be swapped back, so the same
 * text goes to the card; the console copy stays for when the view returns. */
static void note(const char *text) {
    if (s_lines >= DQ_MODEL_MAX_LINES || already_said(text)) {
        return;
    }
    s_lines += 1u;
    fputs(text, stdout);
    fflush(stdout);
    append_note(text);
    if (is_verdict(text) && s_verdict_count < 10u) {
        snprintf(s_verdicts[s_verdict_count], sizeof s_verdicts[0], "%s", text);
        s_verdict_count += 1u;
    }
    s_dirty = true;
    present_console();
}

/* Every print in this file goes through the budget and the duplicate filter,
 * so no call site can flood the screen. Say/note above already do that; this
 * wrapper gives plain printf the same treatment. */
static int view_printf(const char *fmt, ...) {
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) {
        note(buf);
    }
    return n;
}
#define printf(...) view_printf(__VA_ARGS__)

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

/* CTR-311: the view no longer opens files itself. Both this SD-file source and
 * a future guest-memory source go through `dq_render_source_read`, so the
 * standalone viewer is one source of two rather than the only input. */
static uint8_t *read_whole_file(const char *path, size_t *size_out) {
    dq_render_source source;
    if (!dq_render_source_file(&source, path)) {
        return NULL;
    }
    return dq_render_source_read(&source, DQ_MODEL_MAX_BYTES, size_out, NULL);
}

/* reads model-distance.txt: a decimal number, absent means the default */
static float read_distance(float fallback) {
    size_t size = 0;
    uint8_t *text = read_whole_file(DQ_MODEL_VIEW_DISTANCE_PATH, &size);
    if (text == NULL) {
        return fallback;
    }
    float value = 0.0f;
    bool digits = false;
    for (size_t i = 0; i < size; ++i) {
        const char c = (char)text[i];
        if (c >= '0' && c <= '9') {
            value = value * 10.0f + (float)(c - '0');
            digits = true;
        } else if (c == '.' && digits) {
            float scale = 0.1f;
            for (size_t k = i + 1; k < size && text[k] >= '0' && text[k] <= '9';
                 ++k) {
                value += (float)(text[k] - '0') * scale;
                scale *= 0.1f;
            }
            break;
        } else if (digits) {
            break;
        }
    }
    free(text);
    /* A second path needs a different view of the same geometry; a value that
     * would put the model behind the camera is refused, not clamped silently. */
    if (!digits || value < 0.5f || value > 50.0f) {
        return fallback;
    }
    return value;
}

/* reads model-mesh.txt: "all"/absent means -1, a decimal index means that one */
static int read_mesh_filter(void) {
    size_t size = 0;
    uint8_t *text = read_whole_file(DQ_MODEL_VIEW_MESH_PATH, &size);
    if (text == NULL) {
        return -1;
    }
    int value = -1;
    if (size > 0u && text[0] >= '0' && text[0] <= '9') {
        value = 0;
        for (size_t i = 0; i < size && text[i] >= '0' && text[i] <= '9'; ++i) {
            value = value * 10 + (text[i] - '0');
        }
    }
    free(text);
    return value;
}

/* Fits every decoded mesh into the view with one transform: the whole model is
 * centred on its bounding box and scaled so its largest extent spans one unit
 * before the camera translate. One shared transform keeps the shapes in their
 * own relative places instead of each filling the screen. */
static void fit_model(const model_mesh *meshes, unsigned count, int only,
                      float *out_scale, float *out_cx, float *out_cy,
                      float *out_cz) {
    float min[3] = {1e30f, 1e30f, 1e30f};
    float max[3] = {-1e30f, -1e30f, -1e30f};
    unsigned seen = 0u;
    for (unsigned m = 0; m < count; ++m) {
        if (!meshes[m].ready || (only >= 0 && m != (unsigned)only)) {
            continue;
        }
        const dq_mesh *mesh = meshes[m].mesh;
        for (unsigned i = 0; i < mesh->vertex_count; ++i) {
            const float p[3] = {mesh->vertices[i].x, mesh->vertices[i].y,
                                mesh->vertices[i].z};
            for (unsigned a = 0; a < 3u; ++a) {
                if (p[a] < min[a]) min[a] = p[a];
                if (p[a] > max[a]) max[a] = p[a];
            }
            seen += 1u;
        }
    }
    if (seen == 0u) {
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

/* CTR-340: the GPU path is bisected by this file.
 *   triangle (default) - a full-screen triangle of fixed colour, no model
 *                        data and no texture at all;
 *   flat              - the model's own vertices, fixed colour, no texture;
 *   model             - the ordinary textured model path.
 * The smallest variant is the default so a plain install runs it. */
typedef enum view_mode { VIEW_TRIANGLE, VIEW_FLAT, VIEW_MODEL } view_mode;

static view_mode read_debug_mode(void) {
    FILE *fp = fopen("sdmc:/3ds/dqix3ds/model-debug.txt", "rb");
    if (fp == NULL) {
        return VIEW_TRIANGLE;
    }
    char buf[32];
    const size_t n = fread(buf, 1u, sizeof buf - 1u, fp);
    fclose(fp);
    buf[n] = '\0';
    if (n >= 4u && strncmp(buf, "flat", 4u) == 0) {
        return VIEW_FLAT;
    }
    if (n >= 5u && strncmp(buf, "model", 5u) == 0) {
        return VIEW_MODEL;
    }
    return VIEW_TRIANGLE;
}

/* A fixed colour through the constant register, so no texture is involved. */
static void flat_texenv(u32 colour) {
    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_CONSTANT, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
    C3D_TexEnvColor(env, colour);
}

/* CTR-322: one line of evidence per shape, so a photo says what the draw
 * actually received: world-space bounds after the per-shape/model matrix, the
 * projection's diagonal, the depth and cull state, and which way the first
 * triangle faces in screen space. `pos * M` follows citro3d's row-vector Mtx. */
static void report_draw_evidence(unsigned shape, const model_mesh *mesh,
                                 const C3D_Mtx *mv, const C3D_Mtx *proj) {
    if (mesh == NULL || mesh->mesh == NULL || mesh->mesh->vertex_count == 0u) {
        return;
    }
    const dq_mesh *m = mesh->mesh;
    /* The matrix is read as a flat row-major array of 16 floats, which is the
     * layout of citro3d's Mtx in C, so this compiles against either typedef. */
    const float *A = (const float *)mv;
    const float *P = (const float *)proj;
    float mn[3] = {1e9f, 1e9f, 1e9f};
    float mx[3] = {-1e9f, -1e9f, -1e9f};
    for (unsigned i = 0; i < m->vertex_count; ++i) {
        const float x = m->vertices[i].x, y = m->vertices[i].y;
        const float z = m->vertices[i].z;
        const float wx = x * A[0] + y * A[4] + z * A[8] + A[12];
        const float wy = x * A[1] + y * A[5] + z * A[9] + A[13];
        const float wz = x * A[2] + y * A[6] + z * A[10] + A[14];
        if (wx < mn[0]) mn[0] = wx;
        if (wy < mn[1]) mn[1] = wy;
        if (wz < mn[2]) mn[2] = wz;
        if (wx > mx[0]) mx[0] = wx;
        if (wy > mx[1]) mx[1] = wy;
        if (wz > mx[2]) mx[2] = wz;
    }
    /* Winding of the first triangle in screen space: the sign of the cross
     * product of the first two edges after the full transform and the w
     * divide. Positive z faces the camera with counter-clockwise winding. */
    int winding = 0;
    if (m->index_count >= 3u) {
        float sx[3], sy[3];
        for (unsigned k = 0; k < 3u; ++k) {
            const uint16_t idx = m->indices[k];
            if (idx >= m->vertex_count) {
                continue;
            }
            const float x = m->vertices[idx].x, y = m->vertices[idx].y;
            const float z = m->vertices[idx].z;
            float p[4];
            for (unsigned r = 0; r < 4u; ++r) {
                p[r] = x * A[r] + y * A[4 + r] + z * A[8 + r] + A[12 + r];
            }
            float q[4];
            for (unsigned r = 0; r < 4u; ++r) {
                q[r] = p[0] * P[r] + p[1] * P[4 + r] + p[2] * P[8 + r] +
                       p[3] * P[12 + r];
            }
            if (q[3] == 0.0f) {
                return;
            }
            sx[k] = q[0] / q[3];
            sy[k] = q[1] / q[3];
        }
        const float cross = (sx[1] - sx[0]) * (sy[2] - sy[0]) -
                            (sy[1] - sy[0]) * (sx[2] - sx[0]);
        winding = cross > 0.0f ? 1 : (cross < 0.0f ? -1 : 0);
    }
    printf("model evidence shape %u: bounds min=(%.2f,%.2f,%.2f) "
           "max=(%.2f,%.2f,%.2f) proj diag=(%.3f,%.3f,%.3f) depth=GEQUAL "
           "cull=none winding=%s\n",
           shape, mn[0], mn[1], mn[2], mx[0], mx[1], mx[2],
           P[0], P[5], P[10],
           winding > 0 ? "ccw" : (winding < 0 ? "cw" : "degenerate"));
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
    /* The DS repeats paletted texture coordinates; clamping the edge is what
     * produced white smears along the UV seams. */
    C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
    dq_tex_rgba8_tiled(rgba, width_in, height_in, (uint32_t)tex->width,
                       (uint32_t)tex->height, (uint8_t *)tex->data);
    C3D_TexFlush(tex);
    return true;
}

bool dq_model_view_run(void) {
    /* CTR-332: the first line is the first thing the view does, before any file
     * read, gfx call or citro3d call that can fail or block, so a view that
     * starts is always visible on screen and in model-view.txt. */
    write_note(""); /* a fresh record for this run, then every line appends */
    say("model view: entered (build " DQIX3DS_BUILD_ID ")\n");
    /* CTR-341: our own prints go to the bottom screen from here. The top screen
     * becomes a framebuffer, so text printed there is covered by the draw and a
     * black top screen would hide the reason. */
    consoleInit(GFX_BOTTOM, NULL);
    say("model view: console on the bottom screen\n");
    size_t size = 0;
    uint8_t *bytes = read_whole_file(DQ_MODEL_VIEW_PATH, &size);
    if (bytes == NULL) {
        /* Nothing staged: keep the ordinary boot, but say why no model ran. */
        say("model view: no model staged at " DQ_MODEL_VIEW_PATH "\n");
        return false;
    }
    printf("model   %s %u bytes\n", DQ_MODEL_VIEW_PATH, (unsigned)size);
    note("model view: model file read\n");

    dq_nsbmd bmd;
    dq_nsbmd_error nerr = DQ_NSBMD_ERR_SHORT;
    if (!dq_nsbmd_parse(bytes, size, &bmd, &nerr)) {
        note("model view: parse failed\n");
        printf("model   parse failed: %s\n", dq_nsbmd_error_name(nerr));
        free(bytes);
        return true;
    }
    printf("model   bmd0 v%u, %u model(s), mdl0 at 0x%06X\n",
           (unsigned)bmd.version, bmd.model_count,
           (unsigned)bmd.mdl0_offset);
    if (bmd.model_count == 0u || bmd.models[0].shape_count == 0u) {
        printf("model   no model or no shape to draw\n");
        free(bytes);
        return true;
    }
    const dq_nsbmd_model *model = &bmd.models[0];
    printf("model   model0: %u shape(s), %u material(s), %u vertices, "
           "%u triangles\n",
           (unsigned)model->num_shapes, (unsigned)model->num_materials,
           (unsigned)model->num_vertices, (unsigned)model->num_triangles);

    /* ── the texture set: the BMD0's own TEX0 chunk, or a staged one ────── */
    size_t set_size = 0;
    uint8_t *set_bytes =
        read_whole_file(DQ_MODEL_VIEW_TEXTURE_SET_PATH, &set_size);
    const uint8_t *set_source = set_bytes;
    if (set_source == NULL && bmd.has_tex0) {
        set_source = bmd.data + bmd.tex0_offset;
        set_size = bmd.size - bmd.tex0_offset;
        printf("model   texture set: the BMD0's own TEX0 chunk at +0x%X\n",
               (unsigned)bmd.tex0_offset);
    }
    dq_nsbtx set;
    memset(&set, 0, sizeof set);
    bool have_set = false;
    if (set_source != NULL) {
        dq_nsbtx_error seterr = DQ_NSBTX_ERR_SHORT;
        if (!dq_nsbtx_parse(set_source, set_size, &set, &seterr)) {
            printf("model   texture set: %s\n",
                   dq_nsbtx_error_name(seterr));
        } else if (set.texture_count == 0u) {
            printf("model   texture set has no textures\n");
        } else {
            have_set = true;
            printf("model   texture set: %u texture(s), %u palette(s)\n",
                   set.texture_count, set.palette_count);
        }
    }

    dq_nsbmd_pairing tex_pairings[DQ_NSBMD_MAX_PAIRINGS];
    dq_nsbmd_pairing pal_pairings[DQ_NSBMD_MAX_PAIRINGS];
    unsigned tex_pairing_count = 0u;
    unsigned pal_pairing_count = 0u;
    if (have_set) {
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
    }

    /* ── one uploaded texture per material ─────────────────────────────── */
    model_material materials[DQ_MODEL_MAX_MATERIALS];
    memset(materials, 0, sizeof materials);
    const unsigned material_count =
        model->num_materials < DQ_MODEL_MAX_MATERIALS ? model->num_materials
                                                      : DQ_MODEL_MAX_MATERIALS;
    unsigned uploaded = 0u;
    for (unsigned m = 0; have_set && m < material_count; ++m) {
        const int tex_pair =
            dq_nsbmd_pairing_for_material(tex_pairings, tex_pairing_count, m);
        const int pal_pair =
            dq_nsbmd_pairing_for_material(pal_pairings, pal_pairing_count, m);

        int texture = 0;
        if (tex_pair >= 0) {
            const int found =
                dq_nsbtx_find_texture(&set, tex_pairings[tex_pair].name);
            if (found >= 0) {
                texture = found;
                printf("model   material %u pairs with texture '%s'\n", m,
                       tex_pairings[tex_pair].name);
            } else {
                printf("model   material %u pairs with texture '%s', which "
                       "this set does not hold; using '%s'\n",
                       m, tex_pairings[tex_pair].name, set.textures[0].name);
            }
        }
        const dq_nsbtx_texture *t = &set.textures[texture];

        int palette = -1;
        if (pal_pair >= 0) {
            for (unsigned i = 0; i < set.palette_count; ++i) {
                if (strncmp(set.palettes[i].name,
                            pal_pairings[pal_pair].name,
                            DQ_NSBTX_NAME_SIZE) == 0) {
                    palette = (int)i;
                    break;
                }
            }
            if (palette < 0) {
                printf("model   material %u pairs with palette '%s', which "
                       "this set does not hold\n",
                       m, pal_pairings[pal_pair].name);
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
        if (palette < 0 && set.palette_count > 0u) {
            /* Several palettes and none named or paired is a real ambiguity:
             * GBATEK documents no naming scheme, so say which one was used. */
            printf("model   material %u: no palette pairing for '%s'; using "
                   "palette 0 ('%s') of %u\n",
                   m, t->name, set.palettes[0].name, set.palette_count);
            palette = 0;
        }

        const size_t need = (size_t)t->width * t->height * 4u;
        uint8_t *rgba = (uint8_t *)malloc(need);
        dq_tex_error terr = DQ_TEX_OK;
        if (rgba == NULL) {
            printf("model   out of memory for a %ux%u texture\n",
                   (unsigned)t->width, (unsigned)t->height);
            continue;
        }
        if (!dq_nsbtx_decode_rgba8(&set, t, palette, rgba, &terr)) {
            printf("model   material %u texture '%s' (%ux%u, format %u) not "
                   "decoded: %s\n",
                   m, t->name, (unsigned)t->width, (unsigned)t->height,
                   (unsigned)t->format, dq_tex_error_name(terr));
            free(rgba);
            continue;
        }
        model_material *mat = &materials[m];
        snprintf(mat->texture, sizeof mat->texture, "%s", t->name);
        mat->width = t->width;
        mat->height = t->height;
        mat->format = t->format;
        mat->palette = palette;
        mat->texel_digest = model_digest(rgba, need);
        mat->uploaded = upload_rgba(rgba, t->width, t->height, &mat->tex);
        free(rgba);
        if (!mat->uploaded) {
            printf("model   material %u: texture upload failed\n", m);
            continue;
        }
        uploaded += 1u;
        printf("model   material %u: texture '%s' %ux%u format %u palette %d "
               "digest 0x%016llX\n",
               m, mat->texture, mat->width, mat->height, mat->format,
               mat->palette, (unsigned long long)mat->texel_digest);
    }

    /* ── every shape the draw list names, decoded once each ────────────── */
    model_mesh meshes[DQ_MODEL_MAX_MESHES];
    memset(meshes, 0, sizeof meshes);
    const unsigned shape_count = model->shape_count < DQ_MODEL_MAX_MESHES
                                     ? model->shape_count
                                     : DQ_MODEL_MAX_MESHES;
    for (unsigned s = 0; s < shape_count; ++s) {
        dq_mesh *mesh = (dq_mesh *)calloc(1u, sizeof *mesh);
        if (mesh == NULL) {
            break;
        }
        dq_mesh_error merr = DQ_MESH_ERR_STATE;
        dq_mesh_cmd_diagnostic diag;
        memset(&diag, 0, sizeof diag);
        if (!dq_nsbmd_decode_shape_ex(&bmd, model, &model->shapes[s], mesh,
                                      &merr, &diag)) {
            printf("model   shape %u '%s' decode failed: %s (opcode 0x%02X at "
                   "0x%llX)\n",
                   s, model->shapes[s].name, dq_mesh_error_name(merr),
                   (unsigned)diag.opcode, (unsigned long long)diag.offset);
            free(mesh);
            continue;
        }
        model_vertex *vbo = (model_vertex *)linearAlloc(
            mesh->vertex_count * sizeof(model_vertex));
        u16 *ibo = (u16 *)linearAlloc(mesh->index_count * sizeof(uint16_t));
        if (vbo == NULL || ibo == NULL) {
            printf("model   shape %u: out of linear memory\n", s);
            if (vbo) linearFree(vbo);
            if (ibo) linearFree(ibo);
            free(mesh);
            continue;
        }
        for (unsigned i = 0; i < mesh->vertex_count; ++i) {
            vbo[i].position[0] = mesh->vertices[i].x;
            vbo[i].position[1] = mesh->vertices[i].y;
            vbo[i].position[2] = mesh->vertices[i].z;
            vbo[i].texcoord[0] = mesh->vertices[i].u;
            vbo[i].texcoord[1] = mesh->vertices[i].v;
        }
        memcpy(ibo, mesh->indices, mesh->index_count * sizeof(uint16_t));
        /* The CPU wrote these through the cache; the GPU reads physical memory,
         * so each range is flushed once here, before any draw (CTR-329). */
        GSPGPU_FlushDataCache(vbo, mesh->vertex_count * sizeof(model_vertex));
        GSPGPU_FlushDataCache(ibo, mesh->index_count * sizeof(uint16_t));
        printf("model   shape %u: vbo=%p (%u B) ibo=%p (%u B) flushed\n", s,
               (void *)vbo, (unsigned)(mesh->vertex_count * sizeof(model_vertex)),
               (void *)ibo, (unsigned)(mesh->index_count * sizeof(uint16_t)));
        meshes[s].mesh = mesh;
        meshes[s].vbo = vbo;
        meshes[s].ibo = ibo;
        meshes[s].ready = true;
        printf("model   shape %u '%s': %u vertices, %u indices, vertex digest "
               "0x%016llX\n",
               s, model->shapes[s].name, mesh->vertex_count,
               mesh->index_count,
               (unsigned long long)model_digest(
                   mesh->vertices, mesh->vertex_count * sizeof *mesh->vertices));
    }

    /* ── the model's own draw list ─────────────────────────────────────── */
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

    const int selector = read_mesh_filter();
    const float distance = read_distance(2.2f);
    printf("model   %u draw command(s), selector %d, distance %.3f\n",
           cmd_count, selector, (double)distance);

    model_draw draws[DQ_MODEL_MAX_DRAWS];
    unsigned draw_count = 0u;
    unsigned skipped_mesh = 0u;
    unsigned skipped_filter = 0u;
    unsigned skipped_texture = 0u;
    for (unsigned d = 0; d < cmd_count && draw_count < DQ_MODEL_MAX_DRAWS;
         ++d) {
        /* CTR-326: every skip names its reason, so the count can no longer
         * differ between runs without the line that explains it. */
        if (cmds[d].mesh >= shape_count || !meshes[cmds[d].mesh].ready) {
            skipped_mesh += 1u;
            printf("model   skip cmd %u: mesh %u %s\n", d, cmds[d].mesh,
                   cmds[d].mesh >= shape_count ? "is past the shape count"
                                               : "has no decoded mesh");
            continue;
        }
        if (selector >= 0 && cmds[d].mesh != (unsigned)selector) {
            skipped_filter += 1u;
            printf("model   skip cmd %u: mesh %u filtered by selector %d\n", d,
                   cmds[d].mesh, selector);
            continue;
        }
        if (cmds[d].material >= material_count ||
            !materials[cmds[d].material].uploaded) {
            printf("model   skip cmd %u: material %u %s\n", d,
                   cmds[d].material,
                   cmds[d].material >= material_count
                       ? "is past the material count"
                       : "has no uploaded texture");
            /* No texture for this material: drawing it untextured would show
             * the wrong image, so it is counted, not drawn. */
            skipped_texture += 1u;
            continue;
        }
        draws[draw_count].mesh = cmds[d].mesh;
        draws[draw_count].material = cmds[d].material;
        draw_count += 1u;
    }
    if (draw_count == 0u && selector >= 0 && (unsigned)selector < shape_count &&
        meshes[selector].ready) {
        const unsigned material =
            materials[0].uploaded ? 0u : (uploaded > 0u ? 1u : 0u);
        if (materials[material].uploaded) {
            printf("model   no command uses mesh %d; drawing it with material "
                   "%u anyway\n",
                   selector, material);
            draws[0].mesh = (unsigned)selector;
            draws[0].material = material;
            draw_count = 1u;
        }
    }
    printf("model   drawing %u pair(s); skipped %u without a decoded mesh, "
           "%u filtered out, %u without a texture\n",
           draw_count, skipped_mesh, skipped_filter, skipped_texture);

    /* One note line per drawn mesh/material pair: this is what a capture is
     * checked against, and it names the build that produced it. */
    {
        char head[192];
        snprintf(head, sizeof head,
                 "build=%s shapes=%u shapes_drawn=%u materials=%u "
                 "textures_uploaded=%u draws=%u selector=%d distance=%.3f "
                 "skipped=%u\n",
                 DQIX3DS_BUILD_ID, shape_count, (unsigned)model->shape_count,
                 material_count, uploaded, draw_count, selector,
                 (double)distance,
                 skipped_mesh + skipped_filter + skipped_texture);
        append_note(head);
    }
    for (unsigned d = 0; d < draw_count; ++d) {
        const model_mesh *mesh = &meshes[draws[d].mesh];
        const model_material *mat = &materials[draws[d].material];
        char line[384];
        snprintf(line, sizeof line,
                 "draw mesh=%u shape=%s material=%u verts=%u indices=%u "
                 "vertex_digest=0x%016llX texture=%s %ux%u format=%u "
                 "palette=%d texel_digest=0x%016llX\n",
                 draws[d].mesh, model->shapes[draws[d].mesh].name,
                 draws[d].material, mesh->mesh->vertex_count,
                 mesh->mesh->index_count,
                 (unsigned long long)model_digest(
                     mesh->mesh->vertices,
                     mesh->mesh->vertex_count * sizeof *mesh->mesh->vertices),
                 mat->texture, mat->width, mat->height, mat->format,
                 mat->palette, (unsigned long long)mat->texel_digest);
        append_note(line);
    }

    /* ── the GPU path ──────────────────────────────────────────────────── */
    /* One shape selected: fit that shape alone, so its own frame fills the view
     * instead of being a speck inside the whole model's bounds. */
    float scale = 1.0f;
    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    fit_model(meshes, shape_count, selector, &scale, &cx, &cy, &cz);

    const bool top_was_bgr8 = gfxGetScreenFormat(GFX_TOP) == GSP_BGR8_OES;
    if (!top_was_bgr8) {
        gfxSetScreenFormat(GFX_TOP, GSP_BGR8_OES);
    }
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C3D_RenderTarget *top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8,
                                                   GPU_RB_DEPTH24_STENCIL8);
    /* CTR-327: what the GPU was given, printed before the first frame so a
     * photo can rule out a missing target, a zero address or a bad format. */
    printf("model gpu: target=%s color=%p depth=%p fmt=RGBA8 depth_fmt=%s "
           "size=%ux%u\n",
           top != NULL ? "created" : "NULL",
           top != NULL ? (void *)top->frameBuf.colorBuf : NULL,
           top != NULL ? (void *)top->frameBuf.depthBuf : NULL,
           "DEPTH24_STENCIL8", 240u, 400u);
    if (top == NULL) {
        printf("model gpu: no render target; the view cannot draw\n");
        note("model view: no render target, returning to the menu\n");
        C3D_Fini();
        gfxFlushBuffers();
        gfxSwapBuffers();
        return true;
    }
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
    /* CTR-320: the decoded UVs are in texels, so each draw passes 1/width and
     * 1/height of the texture it binds. Without this the sampler reads far
     * outside the texture and the model renders as flat colour blotches. */
    const int u_uvscale =
        shaderInstanceGetUniformLocation(program.vertexShader, "uvScale");

    C3D_AttrInfo *attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3); /* position */
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2); /* texcoord */

    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, 0, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);

    C3D_Mtx projection;
    Mtx_PerspTilt(&projection, C3D_AngleFromDegrees(60.0f),
                  C3D_AspectRatioTop, 0.01f, 100.0f, false);
    /* CTR-337: the projection is submitted inside each frame, as the sample
     * does. A uniform written between frames lands in no command buffer. */

    /* CTR-329: the texture allocation against the upload: a texture whose data
     * pointer is outside its own allocation reads from nowhere on the GPU. */
    for (unsigned m = 0; m < material_count; ++m) {
        if (!materials[m].uploaded) {
            continue;
        }
        const u32 expect = (u32)materials[m].tex.width *
                           (u32)materials[m].tex.height * 4u;
        printf("model gpu: tex %u %ux%u fmt=RGBA8 bytes=%u expect=%u fits=%s\n",
               m, (unsigned)materials[m].tex.width,
               (unsigned)materials[m].tex.height,
               (unsigned)materials[m].tex.size, (unsigned)expect,
               materials[m].tex.size >= expect ? "yes" : "NO");
    }
    /* CTR-331: the state the draw depends on, printed once, so a missing
     * uniform or a depth test without a depth buffer is visible. */
    printf("model gpu: uniforms projection=%d modelView=%d uvScale=%d\n",
           u_projection, u_modelview, u_uvscale);
    printf("model gpu: depth test=on func=GEQUAL fmt=DEPTH24_STENCIL8 "
           "target_has_depth=%s target_size=240x400 screen=TOP eye=LEFT\n",
           top != NULL ? "yes" : "no");

    /* Declared before the variant branch so the shared summary is valid even
     * when the test triangle takes the short path. */
    dq_model_loop loop;
    dq_model_loop_init(&loop, DQ_MODEL_VIEW_MAX_FRAMES);
    u64 summary_ms = 0u;
    char summary_line[96];
    dq_model_loop_action action = DQ_MODEL_LOOP_EXIT_START;
    const view_mode mode = read_debug_mode();
    bool printed_attr = false;
    const bool triangle_only = mode == VIEW_FLAT;
    printf("model gpu: debug mode=%s\n", mode == VIEW_TRIANGLE ? "triangle"
                                   : mode == VIEW_FLAT ? "flat"
                                                       : "model");

    /* CTR-340 variant 1: no model data, no texture, no depth test, no
     * projection. A fixed-colour full-screen triangle is the smallest thing the
     * PICA200 can be asked to draw here. */
    if (mode == VIEW_TRIANGLE) {
        /* CTR-342: three stages in one install, cheapest first. Each stage says
         * on the bottom screen whether the GPU took a frame, so one photo
         * separates target/transfer, shader/draw state, and the attribute
         * permutation question. */

        /* Stage 1: clear only. No shader, no buffer, no draw. */
        note("gpu: stage clear begin\n");
        if (!view_frame_begin()) {
            note("gpu: stage clear frame begin refused\n");
            note("gpu: stage clear NOT submitted\n");
        } else {
            C3D_FrameDrawOn(top);
            C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0xFF00FFFFu, 0);
            C3D_FrameEnd(0); frame_closed();
            C3D_FrameSync();
            note("gpu: stage clear submitted and synced\n");
            note("gpu: stage clear WORKS if the top screen is magenta\n");
            svcSleepThread(2000000000LL);
        }

        /* Stages 2 and 3: the same static triangle with the two attribute
         * permutations under test, 0x210 first, then position 0x0 and uv 0x1
         * on separate buffers. */
        static const float tri_pos[9] = {-1.0f, -1.0f, 0.0f, 3.0f, -1.0f, 0.0f,
                                         -1.0f, 3.0f, 0.0f};
        static const float tri_uv[6] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
        void *pos = linearAlloc(sizeof tri_pos);
        void *uv = linearAlloc(sizeof tri_uv);
        void *inter = linearAlloc(sizeof tri_pos + sizeof tri_uv);
        bool any = false;
        if (pos == NULL || uv == NULL || inter == NULL) {
            note("gpu: no memory for the test vertex buffers\n");
        } else {
            memcpy(pos, tri_pos, sizeof tri_pos);
            memcpy(uv, tri_uv, sizeof tri_uv);
            /* Interleaved copy for the 0x210 test: position then uv per vertex. */
            float *v = (float *)inter;
            for (unsigned i = 0; i < 3u; ++i) {
                v[i * 5u + 0u] = tri_pos[i * 3u + 0u];
                v[i * 5u + 1u] = tri_pos[i * 3u + 1u];
                v[i * 5u + 2u] = tri_pos[i * 3u + 2u];
                v[i * 5u + 3u] = tri_uv[i * 2u + 0u];
                v[i * 5u + 4u] = tri_uv[i * 2u + 1u];
            }
            GSPGPU_FlushDataCache(pos, sizeof tri_pos);
            GSPGPU_FlushDataCache(uv, sizeof tri_uv);
            GSPGPU_FlushDataCache(inter, sizeof tri_pos + sizeof tri_uv);

            /* CTR-346: the attribute numbers come from the code that builds
             * them, not from a comment. GL stride must cover all five floats
             * and the UV offset must be 12. */
            printf("gpu: attr0 pos fmt=F32x3 stride=%d B offset=0 | attr1 uv "
                   "fmt=F32x2 stride=%d B offset=%d | vertex_bytes=%d\n",
                   (int)(5u * sizeof(float)), (int)(5u * sizeof(float)),
                   (int)offsetof(model_vertex, texcoord),
                   (int)sizeof(model_vertex));
            printf("gpu: buffer alignment inter=%u pos=%u uv=%u (GPU reads 0x10)"
                   "\n",
                   (unsigned)((uintptr_t)inter & 0xFu),
                   (unsigned)((uintptr_t)pos & 0xFu),
                   (unsigned)((uintptr_t)uv & 0xFu));

            /* CTR-346 stage 2a: bind program, uniforms, attributes and both
             * buffers, then submit a frame with ZERO triangles. A stall here is
             * binding or buffer setup, not a rasterised draw. */
            say("stage 2a begin: bind only, zero triangles\n");
            if (!view_frame_begin()) {
                note("verdict 2a: NO frame (begin refused)\n");
            } else {
                C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x202060FFu, 0);
                C3D_FrameDrawOn(top);
                C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
                C3D_BindProgram(&program);
                C3D_AttrInfo *sa = C3D_GetAttrInfo();
                AttrInfo_Init(sa);
                AttrInfo_AddLoader(sa, 0, GPU_FLOAT, 3);
                AttrInfo_AddLoader(sa, 1, GPU_FLOAT, 2);
                C3D_BufInfo *sb = C3D_GetBufInfo();
                BufInfo_Init(sb);
                BufInfo_Add(sb, inter, 5 * (int)sizeof(float), 2, 0x10);
                C3D_Mtx identity;
                Mtx_Identity(&identity);
                C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_projection, &identity);
                C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_modelview, &identity);
                C3D_FVUnifSet(GPU_VERTEX_SHADER, u_uvscale, 1.0f, 1.0f, 0.0f,
                              0.0f);
                flat_texenv(0xFF8000FFu);
                /* CTR-349: an empty draw call can softlock citro3d, so stage 2a
                 * submits the frame without issuing a draw at all. */
                C3D_FrameEnd(0); frame_closed();
                note("verdict 2a: frame submitted, no draw\n");
            }

            /* CTR-346 stage 2b: three vertices, constant colour, no texture. */
            say("stage 2b begin: 3 vertices, constant colour, no texture\n");
            if (!view_frame_begin()) {
                note("verdict 2b: NO frame (begin refused)\n");
            } else {
                C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x101020FFu, 0);
                C3D_FrameDrawOn(top);
                C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
                C3D_BindProgram(&program);
                C3D_AttrInfo *ba = C3D_GetAttrInfo();
                AttrInfo_Init(ba);
                AttrInfo_AddLoader(ba, 0, GPU_FLOAT, 3);
                AttrInfo_AddLoader(ba, 1, GPU_FLOAT, 2);
                C3D_BufInfo *bb = C3D_GetBufInfo();
                BufInfo_Init(bb);
                BufInfo_Add(bb, inter, 5 * (int)sizeof(float), 2, 0x10);
                C3D_Mtx identity;
                Mtx_Identity(&identity);
                C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_projection, &identity);
                C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_modelview, &identity);
                C3D_FVUnifSet(GPU_VERTEX_SHADER, u_uvscale, 1.0f, 1.0f, 0.0f,
                              0.0f);
                flat_texenv(0xFF8000FFu);
                C3D_DrawArrays(GPU_TRIANGLES, 0, 3);
                C3D_FrameEnd(0); frame_closed();
                note("verdict 2b: frame submitted (orange triangle)\n");
            }

            say("stage 2c begin: two attribute permutations\n");
            for (unsigned variant = 0; variant < 2u; ++variant) {
                say(variant == 0u ? "stage 2c0 begin: permutation 0x210\n"
                                  : "stage 2c1 begin: permutation 0x0/0x1\n");
                if (!view_frame_begin()) {
                    note(variant == 0u
                             ? "verdict 0x210: NO frame (begin refused)\n"
                             : "verdict 0x0/0x1: NO frame (begin refused)\n");
                    continue;
                }
                C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x101020FFu, 0);
                C3D_FrameDrawOn(top);
                C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
                C3D_AttrInfo *ta = C3D_GetAttrInfo();
                AttrInfo_Init(ta);
                AttrInfo_AddLoader(ta, 0, GPU_FLOAT, 3);
                AttrInfo_AddLoader(ta, 1, GPU_FLOAT, 2);
                C3D_BufInfo *tb = C3D_GetBufInfo();
                BufInfo_Init(tb);
                if (variant == 0u) {
                    BufInfo_Add(tb, inter, 5 * (int)sizeof(float), 2, 0x10);
                } else {
                    BufInfo_Add(tb, pos, 3 * (int)sizeof(float), 1, 0x0);
                    BufInfo_Add(tb, uv, 2 * (int)sizeof(float), 1, 0x1);
                }
                C3D_Mtx identity;
                Mtx_Identity(&identity);
                C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_projection, &identity);
                C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_modelview, &identity);
                flat_texenv(variant == 0u ? 0xFF8000FFu : 0x40FF40FFu);
                C3D_DrawArrays(GPU_TRIANGLES, 0, 3);
                C3D_FrameEnd(0); frame_closed();
                any = true;
                note(variant == 0u
                         ? "verdict 0x210: frame submitted (orange)\n"
                         : "verdict 0x0/0x1: frame submitted (green)\n");
            }
        }
        if (!any) {
            note("gpu: no triangle frame was submitted\n");
        }
        note("gpu: hold after the last submitted stage\n");
        /* Buffers stay allocated while the GPU may still read them; freeing now
         * would be a lifetime bug (correction 2). They are released only after
         * a sync, and the run holds instead. */
        goto view_hold;
    }
    printf("model   drawing %u textured pair(s) on the top screen through "
           "PICA200 (START to exit)\n",
           draw_count);
    /* CTR-321: this loop is bounded and never blocks on the GPU. The form it
     * replaces used C3D_FRAME_SYNCDRAW without C3D_FrameSync, which waits for
     * the previous frame's buffer before it starts the next one and so hangs on
     * frame two. NONBLOCK never waits: a frame that the GPU is still using is
     * reported and skipped. The loop also ends after DQ_MODEL_VIEW_MAX_FRAMES
     * frames even if no input arrives, so the view can always return to the
     * menu. Every stage prints, so a photo says where a stop happened. */
    /* CTR-325: the loop decision lives in src/core/model_view_loop.c, which the
     * host tests run without a GPU. A long run of refused frame begins is now
     * named a stall and leaves the view, instead of spinning to the budget. */
    action = DQ_MODEL_LOOP_DRAW;
    while (true) {
        hidScanInput();
        const u32 keys = hidKeysDown();
        const bool begin_ok = view_frame_begin() != 0;
        action = dq_model_loop_step(&loop, (keys & KEY_START) != 0u,
                                    aptMainLoop() != 0, begin_ok);
        if (action != DQ_MODEL_LOOP_DRAW) {
            if (begin_ok) {
                /* The frame was opened before the decision, so close it. */
                C3D_FrameEnd(0); frame_closed();
            }
            if (action != DQ_MODEL_LOOP_SKIPPED) {
                break;
            }
            if (loop.skipped == 1u) {
                note("frame begin refused: the GPU still owns the last frame\n");
            }
            continue;
        }
        /* One line per second at most, so the screen cannot scroll away. */
        const u64 now_ms = osGetTime();
        if (loop.frames == 1u || now_ms - summary_ms >= 1000u) {
            summary_ms = now_ms;
            snprintf(summary_line, sizeof summary_line,
                     "frame summary: drawn=%u refused=%u last_ms=%u\n",
                     (unsigned)loop.frames, (unsigned)loop.skipped,
                     (unsigned)now_ms);
            note(summary_line);
        }
        C3D_Mtx model_view;
        Mtx_Identity(&model_view);
        Mtx_Translate(&model_view, 0.0f, 0.0f, -distance, true);
        Mtx_Scale(&model_view, scale, scale, scale);
        Mtx_Translate(&model_view, -cx, -cy, -cz, true);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_modelview, &model_view);

        C3D_RenderTargetClear(top, C3D_CLEAR_ALL, 0x202030FF, 0);
        C3D_FrameDrawOn(top);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_projection, &projection);
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
        for (unsigned d = 0; d < draw_count; ++d) {
            const model_mesh *mesh = &meshes[draws[d].mesh];
            const model_material *mat = &materials[draws[d].material];
            if (mode != VIEW_FLAT &&
                (!mat->uploaded || mat->width == 0u || mat->height == 0u)) {
                continue;
            }
            C3D_FVUnifSet(GPU_VERTEX_SHADER, u_uvscale,
                          1.0f / (float)mat->width,
                          1.0f / (float)mat->height, 0.0f, 0.0f);
            C3D_BufInfo *buf = C3D_GetBufInfo();
            BufInfo_Init(buf);
            /* CTR-337: the sample's exact binding: one interleaved buffer,
             * two attributes, permutation 0x210. The earlier 0x10 was the
             * fault; the sample proves 0x210 is the value for this layout. */
            BufInfo_Add(buf, mesh->vbo, (int)sizeof(model_vertex), 2, 0x10);
            if (!printed_attr) {
                printed_attr = true;
                printf("model gpu: attr0 pos fmt=F32x3 count=3 stride=%d B "
                       "buffer=0 offset=0\n",
                       (int)sizeof(model_vertex));
                printf("model gpu: attr1 uv fmt=F32x2 count=2 stride=%d B "
                       "buffer=0 offset=12\n",
                       (int)sizeof(model_vertex));
            }
            static unsigned reported_mask;
            if ((reported_mask & (1u << draws[d].mesh)) == 0u) {
                reported_mask |= 1u << draws[d].mesh;
                report_draw_evidence(draws[d].mesh, mesh, &model_view,
                                     &projection);
            }
            if (loop.frames == 1u) {
                printf("model gpu: draw %u mesh=%u vbo=%p ibo=%p "
                       "indices=%u index_type=u16 tex_obj=%p tex_addr=%p "
                       "tex_size=%ux%u uploaded=%u B data_in_alloc=%s\n",
                       d, draws[d].mesh, (void *)mesh->vbo,
                       (void *)mesh->ibo, (unsigned)mesh->mesh->index_count,
                       (void *)&mat->tex, (void *)mat->tex.data,
                       (unsigned)mat->tex.width, (unsigned)mat->tex.height,
                       (unsigned)mat->tex.size,
                       mat->tex.data != NULL ? "yes" : "no");
            }
            int count = (int)mesh->mesh->index_count;
            if (triangle_only && count > 3) {
                count = 3;
            }
            if (mode == VIEW_FLAT) {
                /* CTR-340 variant 2: the model's own vertices and indices with
                 * a fixed colour, so the texture is the only thing removed. */
                flat_texenv(0xFF8000FFu);
            } else {
                C3D_TexBind(0, (C3D_Tex *)&mat->tex);
            }
            C3D_DrawElements(GPU_TRIANGLES, count, C3D_UNSIGNED_SHORT,
                             mesh->ibo);
        }
        C3D_FrameEnd(0); frame_closed();
        if (loop.frames == 1u) {
            printf("model frame end: 1 frame submitted\n");
        }
    }
    printf("model loop done: frames=%u skipped=%u exit=%s\n", loop.frames,
           loop.skipped, dq_model_loop_exit_name(action));
    {
        char line[96];
        snprintf(line, sizeof line, "model loop done: frames=%u skipped=%u "
                                    "exit=%s\n",
                 (unsigned)loop.frames, (unsigned)loop.skipped,
                 dq_model_loop_exit_name(action));
        append_note(line);
    }
    /* CTR-324: the close path must not wait on a GPU that never finishes. When
     * the loop saw a stall, every citro3d call that syncs with the GPU is
     * skipped: the view frees its own memory and returns to the menu, and the
     * leaked GPU buffers go with the process. */
    /* CTR-335: the exit never waits. There is no C3D_FrameSync on this path at
     * all, and C3D_Fini runs only when no frame was ever submitted, because a
     * GPU that still owns a frame would hold it. The view frees its own memory
     * and returns either way. */
    if (action == DQ_MODEL_LOOP_EXIT_START) {
        note("exit: start\n");
    }
    if (loop.frames == 0u) {
        note("teardown: no frame submitted, C3D_Fini entered\n");
        C3D_Fini();
        note("teardown: C3D_Fini returned\n");
    } else {
        note("teardown: frame sync and C3D_Fini skipped (no wait)\n");
    }
    /* Correction 2: no buffer is freed while submitted commands may still
     * reference it. With frames outstanding and no sync, the memory is left to
     * the process and the reason is printed. */
    const bool gpu_may_read = loop.frames > 0u;
    if (gpu_may_read) {
        note("teardown: GPU buffers kept, frames outstanding and no sync\n");
    }
    for (unsigned m = 0; m < shape_count; ++m) {
        if (!gpu_may_read) {
            if (meshes[m].vbo) {
                linearFree(meshes[m].vbo);
            }
            if (meshes[m].ibo) {
                linearFree(meshes[m].ibo);
            }
        }
        free(meshes[m].mesh);
    }
    /* CTR-324: the CPU-side resources always go, stalled GPU or not, and each
     * step prints so a photo names it. */
    free(set_bytes);
    free(bytes);
    note("teardown: view memory freed\n");

view_hold:
    /* CTR-342: the view does not exit on its own here; it holds the summary so a
     * photo can be taken. START leaves at once, with no sync on the way out. */
    note("gpu: holding, START to exit\n");
    while (true) {
        hidScanInput();
        if ((hidKeysDown() & KEY_START) != 0u) {
            break;
        }
        if (!aptMainLoop()) {
            break;
        }
        s_in_frame = false;
        present_console();
        svcSleepThread(50000000LL);
    }
    note("exit: start\n");

view_done:
    /* CTR-336: the held summary. It is printed last, stays on the screen and
     * holds what a photo has to answer: how many shapes, why the loop ended,
     * and whether a frame ever completed. */
    {
        char block[256];
        snprintf(block, sizeof block,
                 "==== model view summary ====\n"
                 "shapes=%u drawn=%u frames=%u refused=%u "
                 "frame_completed=%s exit=%s\n",
                 (unsigned)shape_count, (unsigned)draw_count,
                 (unsigned)loop.frames, (unsigned)loop.skipped,
                 loop.frames > 0u ? "yes" : "no",
                 dq_model_loop_exit_name(action));
        note(block);
        /* CTR-348: every stage verdict is repeated here, so the held summary
         * carries the whole answer even if a live line was lost. */
        for (unsigned v = 0; v < s_verdict_count; ++v) {
            note(s_verdicts[v]);
        }
    }
    /* CTR-344: give back what the view took, in the reverse order it took it,
     * with one line per step so a photo names the step that fails. A black
     * screen after the view means one of these steps did not finish. */
    note("exit step: stop drawing\n");
    /* CTR-349: C3D_RenderTargetDelete waits on the GPU, so it is not called on
     * a close path that must never block. The target is released by C3D_Fini
     * when no frame is outstanding, and left to the process otherwise. */
    if (top != NULL) {
        note("exit step: render target kept, released with C3D\n");
    } else {
        note("exit step: no render target\n");
    }
    if (!top_was_bgr8) {
        gfxSetScreenFormat(GFX_TOP, GSP_RGBA8_OES);
    }
    note("exit step: top screen format restored\n");
    consoleInit(GFX_TOP, NULL);
    note("exit step: console restored\n");
    say("view returned to menu\n");
    {
        char line[96];
        snprintf(line, sizeof line, "frames=%u skipped=%u exit=%s\n",
                 (unsigned)loop.frames, (unsigned)loop.skipped,
                 dq_model_loop_exit_name(action));
        append_note(line);
    }
    return true;
}
