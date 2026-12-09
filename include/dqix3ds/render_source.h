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

/* The one entry point every render-source reader goes through (CTR-311).
 *
 * A staged file and a guest buffer differ only in where the bytes live, so a
 * caller asks this function and gets the same contract: a malloc'd buffer of
 * `*size` bytes on success, NULL plus a named result on failure. Today the
 * file path is what the standalone viewer uses; the guest path is the shape a
 * game-filled buffer takes once workstream C proves the buffer and its filler.
 * Keeping both here means the viewer is one source of two, not the only one. */
typedef enum dq_render_source_kind {
    DQ_RENDER_SOURCE_FILE = 0,
    DQ_RENDER_SOURCE_GUEST
} dq_render_source_kind;

typedef struct dq_render_source {
    dq_render_source_kind kind;
    const char *path;   /* file source: the path to read, borrowed */
    dq_bus *bus;        /* guest source: the bus to read through, borrowed */
    uint32_t addr;      /* guest source: first byte */
    size_t size;        /* guest source: byte count, capped by max_size */
} dq_render_source;

bool dq_render_source_file(dq_render_source *source, const char *path);
bool dq_render_source_guest(dq_render_source *source, dq_bus *bus,
                            uint32_t addr, size_t size);

/* Reads the whole source. `max_size` bounds a file (0 means no bound). The
 * guest form returns a verified copy, so a bus that swallows a write cannot
 * look like a successful read. */
uint8_t *dq_render_source_read(const dq_render_source *source, size_t max_size,
                               size_t *size_out,
                               dq_render_source_result *result);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_RENDER_SOURCE_H */
