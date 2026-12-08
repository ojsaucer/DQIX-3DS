/* First authentic PICA200 frame (CTR-168 step 3).
 *
 * Draws one of the game's own `.spr` sprites on the bottom screen through
 * citro2d, i.e. through the PICA200, with no game code running and no game
 * data in the repository: the sprite is read from the owner's SD card at
 * runtime. The top screen keeps the libctru console for diagnostics, including
 * a hash of the decoded pixels, so a screenshot and the report can be compared
 * against the host decoder.
 *
 * This module is opt-in: dq_spr_view_wanted() reports whether the file exists,
 * and main() only takes this path when it does.
 */
#include "dqix3ds/ctr/spr_view.h"

#include "dqix3ds/spr.h"

#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DQ_SPR_VIEW_MAX_BYTES (512u * 1024u)
#define DQ_SPR_VIEW_SCALE 8.0f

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
    if (size <= 0 || (unsigned long)size > DQ_SPR_VIEW_MAX_BYTES) {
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

static uint64_t fnv1a(const uint8_t *bytes, size_t length) {
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < length; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

bool dq_spr_view_wanted(void) {
    FILE *file = fopen(DQ_SPR_VIEW_PATH, "rb");
    if (file == NULL) {
        return false;
    }
    fclose(file);
    return true;
}

/* Uploads an RGBA8 image into a PICA texture. The PICA wants power-of-two
 * extents, so the sprite is padded to the next power of two and the sub-texture
 * tells citro2d which part of it to draw. */
static bool upload_texture(const dq_spr_image *image, C3D_Tex *tex,
                           Tex3DS_SubTexture *sub) {
    uint32_t width = 8;
    uint32_t height = 8;
    while (width < image->width) {
        width <<= 1;
    }
    while (height < image->height) {
        height <<= 1;
    }
    if (!C3D_TexInit(tex, (u16)width, (u16)height, GPU_RGBA8)) {
        return false;
    }
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    uint8_t *dst = (uint8_t *)tex->data;
    const uint32_t dst_stride = (uint32_t)tex->width * 4u;
    memset(dst, 0, (size_t)dst_stride * tex->height);
    for (uint32_t y = 0; y < image->height; ++y) {
        memcpy(dst + (size_t)y * dst_stride, image->rgba + (size_t)y * image->width * 4u,
               (size_t)image->width * 4u);
    }
    C3D_TexFlush(tex);
    sub->width = (u16)image->width;
    sub->height = (u16)image->height;
    sub->left = 0.0f;
    sub->top = 1.0f;
    sub->right = (float)image->width / (float)width;
    sub->bottom = 1.0f - (float)image->height / (float)height;
    return true;
}

void dq_spr_view_run(void) {
    size_t size = 0;
    uint8_t *bytes = read_whole_file(DQ_SPR_VIEW_PATH, &size);
    if (bytes == NULL) {
        printf("sprite  %s unreadable\n", DQ_SPR_VIEW_PATH);
        return;
    }
    dq_spr_image image;
    char why[96] = "";
    const dq_spr_result result =
        dq_spr_decode(bytes, size, 0u, &image, why, sizeof why);
    free(bytes);
    if (result != DQ_SPR_OK) {
        printf("sprite  %s: %s (%s)\n", DQ_SPR_VIEW_PATH,
               dq_spr_result_name(result), why);
        return;
    }
    const uint64_t hash =
        fnv1a(image.rgba, (size_t)image.width * image.height * 4u);
    printf("sprite  %s %ux%u rgba_fnv=0x%016llX\n", DQ_SPR_VIEW_PATH,
           (unsigned)image.width, (unsigned)image.height,
           (unsigned long long)hash);
    printf("sprite  drawing on the bottom screen with citro2d\n");

    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    C3D_RenderTarget *bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    C3D_Tex tex;
    Tex3DS_SubTexture sub;
    memset(&tex, 0, sizeof tex);
    memset(&sub, 0, sizeof sub);
    bool uploaded = upload_texture(&image, &tex, &sub);
    if (uploaded) {
        C2D_Image view = {&tex, &sub};
        C2D_Sprite sprite;
        C2D_SpriteFromImage(&sprite, view);
        C2D_SpriteSetCenter(&sprite, 0.5f, 0.5f);
        C2D_SpriteSetPos(&sprite, 160.0f, 120.0f);
        C2D_SpriteSetScale(&sprite, DQ_SPR_VIEW_SCALE, DQ_SPR_VIEW_SCALE);
        while (aptMainLoop()) {
            hidScanInput();
            if ((hidKeysDown() & KEY_START) != 0u) {
                break;
            }
            C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
            C2D_TargetClear(bottom, C2D_Color32(24, 24, 40, 255));
            C2D_SceneBegin(bottom);
            C2D_DrawSprite(&sprite);
            C3D_FrameEnd(0);
        }
        C3D_TexDelete(&tex);
    } else {
        printf("sprite  texture upload failed\n");
    }
    C3D_Fini();
    dq_spr_image_free(&image);
    printf("sprite  view exited\n");
}
