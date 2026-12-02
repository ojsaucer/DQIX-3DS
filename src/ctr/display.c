#include "dqix3ds/ctr/display.h"

#include "dqix3ds/framebuffer.h"

#include <3ds.h>
#include <string.h>

#define DQ_TOP_W 400u
#define DQ_TOP_H 240u
#define DQ_BOTTOM_W 320u
#define DQ_BOTTOM_H 240u

static bool s_initialised;
static bool s_top_native;

bool dq_display_init(void) {
    if (s_initialised) {
        return true;
    }
    /* Both screens start as RGB565: the console switches its own screen to
     * RGB565 in consoleInit (source/console.c), and allocating BGR8 first
     * would waste ~0.5 MiB of linear heap because gfxInit only grows its
     * buffers, never shrinks them. */
    gfxInit(GSP_RGB565_OES, GSP_RGB565_OES, false);
    s_initialised = true;
    return true;
}

void dq_display_enable_top_native(void) {
    if (!s_initialised || s_top_native) {
        return;
    }
    gfxSetScreenFormat(GFX_TOP, GSP_RGB565_OES);
    s_top_native = true;
}

static void present(gfxScreen_t screen, const dq_surface *surface,
                    uint32_t out_width, uint32_t out_height) {
    if (!s_initialised || !surface) {
        return;
    }
    if (gfxGetScreenFormat(screen) != GSP_RGB565_OES) {
        return;
    }
    u16 fb_width = 0;
    u16 fb_height = 0;
    u8 *framebuffer = gfxGetFramebuffer(screen, GFX_LEFT, &fb_width, &fb_height);
    if (!framebuffer || fb_width == 0) {
        return;
    }
    dq_fb_blit_rgb565((uint16_t *)framebuffer, surface->pixels, surface->width,
                      surface->height, out_width, out_height);
    /* Flush only the buffer just written. gfxFlushBuffers() also cleans the
     * top console buffer, which does not change during the benchmark and cost
     * a full 1 MiB clean + invalidate per frame. */
    GSPGPU_FlushDataCache(framebuffer, (u32)((uint32_t)fb_width * fb_height * 2u));
}

void dq_display_present_bottom(const dq_surface *surface) {
    present(GFX_BOTTOM, surface, DQ_BOTTOM_W, DQ_BOTTOM_H);
}

void dq_display_present_top(const dq_surface *surface) {
    if (!s_top_native) {
        return;
    }
    present(GFX_TOP, surface, DQ_TOP_W, DQ_TOP_H);
}

void dq_display_commit(bool top, bool bottom) {
    if (!s_initialised) {
        return;
    }
    /* Present() already flushed the buffers it wrote. Console text is flushed
     * by the caller after printing (gfxFlushBuffers). */
    if (top && s_top_native) {
        gfxScreenSwapBuffers(GFX_TOP, false);
    }
    if (bottom) {
        gfxScreenSwapBuffers(GFX_BOTTOM, false);
    }
}

bool dq_display_framebuffer_geometry(bool top, uint32_t *width, uint32_t *height) {
    if (!s_initialised) {
        return false;
    }
    u16 w = 0;
    u16 h = 0;
    u8 *fb = gfxGetFramebuffer(top ? GFX_TOP : GFX_BOTTOM, GFX_LEFT, &w, &h);
    if (!fb) {
        return false;
    }
    if (width) {
        *width = w;
    }
    if (height) {
        *height = h;
    }
    return true;
}

void dq_display_shutdown(void) {
    if (!s_initialised) {
        return;
    }
    gfxExit();
    s_initialised = false;
    s_top_native = false;
}
