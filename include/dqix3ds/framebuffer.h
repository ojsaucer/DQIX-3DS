/* Mapping from landscape image coordinates to the CTR portrait framebuffer.
 *
 * The 3DS framebuffers are stored portrait (240 px wide) and scanned out
 * rotated 90 degrees counter-clockwise (libctru include/3ds/gfx.h). A
 * landscape pixel (x, y) of a 400x240 top or 320x240 bottom image therefore
 * occupies pixel index x * 240 + (239 - y).
 *
 * Kept in core (libctru-free) so the rotation is unit-tested rather than
 * trusted: a wrong mapping is a rotated or mirrored screen on hardware.
 */
#ifndef DQIX3DS_FRAMEBUFFER_H
#define DQIX3DS_FRAMEBUFFER_H

#include <stdint.h>

/* landscape_height is also the portrait width (240 for both screens). */
uint32_t dq_fb_offset(uint32_t x, uint32_t y, uint32_t landscape_height);

/* Total pixels in a portrait framebuffer of the given landscape dimensions. */
uint32_t dq_fb_pixel_count(uint32_t landscape_width, uint32_t landscape_height);

/* Copies a landscape RGB565 image into the portrait framebuffer that will be
 * scanned out, with nearest-neighbour sampling when the sizes differ.
 *
 * `dst` must hold out_width * out_height pixels; the destination layout is the
 * one derived above (stride = out_height, row base = out_height - 1 - y).
 * Sampling uses 16.16 stepping and 16x16 tiles: no division in the pixel loop,
 * which is what made the first hardware run 33 ms per frame. out_height is
 * capped at 240 (both CTR screens) so the row table stays small.
 * Returns without writing when any size is zero, a pointer is NULL, or the
 * output does not fit the portrait buffer. */
void dq_fb_blit_rgb565(uint16_t *dst, const uint16_t *src, uint32_t src_width,
                       uint32_t src_height, uint32_t out_width,
                       uint32_t out_height);

#endif /* DQIX3DS_FRAMEBUFFER_H */
