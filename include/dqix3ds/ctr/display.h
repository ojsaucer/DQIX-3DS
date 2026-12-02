/* Native dual-screen presentation for the faithful (software) renderer.
 *
 * M1 scope: the bottom screen is presented from an RGB565 surface; the top
 * screen keeps libctru's console for diagnostics. Both paths use the same
 * mapping function, so switching the top screen to native output later is a
 * build/runtime flag, not a rewrite.
 *
 * The 3DS framebuffer is stored portrait (240 wide) and scanned out rotated
 * 90 degrees counter-clockwise (libctru gfx.h). A landscape pixel (x,y) of a
 * 400x240 (top) or 320x240 (bottom) image therefore lives at
 *     index = x * 240 + (239 - y)
 * in the portrait framebuffer.
 */
#ifndef DQIX3DS_CTR_DISPLAY_H
#define DQIX3DS_CTR_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

typedef struct dq_surface {
    uint16_t *pixels;   /* RGB565, row-major, top-left origin */
    uint32_t width;
    uint32_t height;
} dq_surface;

/* Initialises gfx, selects RGB565 for the native screens and leaves the top
 * screen available for the console. Returns false only on argument errors;
 * libctru's gfxInit range-checks itself. */
bool dq_display_init(void);

/* Presents a surface on the bottom screen, nearest-neighbour scaled to
 * 320x240. Does not flush or swap; call dq_display_commit() once per frame. */
void dq_display_present_bottom(const dq_surface *surface);

/* Presents on the top screen. Only valid after dq_display_enable_top_native();
 * the console must not be using the top screen at that point. */
void dq_display_present_top(const dq_surface *surface);

/* Switches the top screen to RGB565 for native output (M2+). */
void dq_display_enable_top_native(void);

/* Flushes the data cache for written framebuffers and swaps both screens. */
void dq_display_commit(bool top, bool bottom);

/* Physical framebuffer geometry as reported by libctru (diagnostics). */
bool dq_display_framebuffer_geometry(bool top, uint32_t *width, uint32_t *height);

void dq_display_shutdown(void);

#endif /* DQIX3DS_CTR_DISPLAY_H */
