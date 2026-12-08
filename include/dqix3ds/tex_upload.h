/* Linear RGBA8 into the layout a PICA200 `GPU_RGBA8` texture is sampled from.
 *
 * This exists because the obvious upload is wrong: copying rows of RGBA8 into
 * `tex->data` renders as noise, not as the image. Two properties of the layout
 * have to be honoured, and both were measured against devkitPro's `tex3ds`
 * converter rather than assumed (CTR-173):
 *
 *   1. A pixel occupies four bytes in the order A, B, G, R — i.e. the 32-bit
 *      word is RGBA read little-endian.
 *   2. Memory is a grid of 8x8 blocks in row-major order, and inside a block
 *      the pixels are in Morton order with x in the even bits and y in the odd
 *      bits.
 *
 * The module is libctru-free so the host tests can pin the byte layout down; the
 * CTR view only hands the result to `C3D_TexFlush`.
 */
#ifndef DQIX3DS_TEX_UPLOAD_H
#define DQIX3DS_TEX_UPLOAD_H

#include <stddef.h>
#include <stdint.h>

/* Bytes a GPU_RGBA8 texture of `tex_width` x `tex_height` occupies. Both are
 * powers of two (the PICA requires it) and at least 8. */
size_t dq_tex_rgba8_bytes(uint32_t tex_width, uint32_t tex_height);

/* Converts `width` x `height` linear RGBA8 pixels (row-major, top-left origin)
 * into `out`, which must hold `dq_tex_rgba8_bytes(tex_width, tex_height)` bytes.
 * `tex_width` and `tex_height` are the padded power-of-two extent; the caller
 * zeroes nothing first, because this fills the whole buffer: pixels outside the
 * image become transparent black. Pixels that fall outside the texture extent
 * are skipped rather than written past the end.
 */
void dq_tex_rgba8_tiled(const uint8_t *rgba, uint32_t width, uint32_t height,
                        uint32_t tex_width, uint32_t tex_height, uint8_t *out);

#endif /* DQIX3DS_TEX_UPLOAD_H */
