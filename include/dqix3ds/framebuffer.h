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

#endif /* DQIX3DS_FRAMEBUFFER_H */
