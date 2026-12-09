/* Where the native renderer's draw data comes from (objectives item 9).
 *
 * Today the PICA200 view reads a model from a file the owner staged. The game
 * does not: it builds its own draw data in RAM and its rendering operations
 * consume it there. The integration point has to be guest memory, so the first
 * step is to make the renderer able to take its bytes from the guest bus with
 * the same decode path it already has.
 *
 * `dq_render_guest_copy` is the smallest honest form of that: it writes the
 * bytes into guest memory through the modeled bus and then reads them back
 * through the same bus into a buffer the renderer owns. A wrong result shows up
 * at once (the read-back differs, or the copy is short), and a test can prove
 * the bytes came from guest memory by changing guest memory and watching the
 * decode change with it.
 *
 * This is the bridge, not the whole path: the guest-side call that fills that
 * memory with its own render commands is the next step, and is described in
 * docs/architecture/RENDER_INTEGRATION.md.
 */
#ifndef DQIX3DS_RENDER_SOURCE_H
#define DQIX3DS_RENDER_SOURCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum dq_render_source_result {
    DQ_RENDER_SOURCE_OK = 0,
    DQ_RENDER_SOURCE_ERR_ARG,     /* NULL buffer, bus or zero size */
    DQ_RENDER_SOURCE_ERR_BUS,     /* the guest bus refused a write or a read */
    DQ_RENDER_SOURCE_ERR_MISMATCH /* what came back is not what was written */
} dq_render_source_result;

const char *dq_render_source_name(dq_render_source_result result);

/* Writes `size` bytes to guest memory at `addr`, reads them back, and returns
 * the read-back in a malloc'd buffer of `size` bytes (the caller frees it).
 * The read-back is verified byte for byte before it is returned, so a bus that
 * swallows a write cannot look like a successful stage. */
uint8_t *dq_render_guest_copy(dq_bus *bus, uint32_t addr, const uint8_t *bytes,
                              size_t size, dq_render_source_result *result);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_RENDER_SOURCE_H */
