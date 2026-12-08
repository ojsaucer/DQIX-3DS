/* Read-only card (game card / ROM) window at 0x08000000.
 *
 * Why this exists: the reset path's own synchronous DMA copies the ROM header
 * from the card (`SAD = 0x08000080`, 32 halfwords) and then polls the channel's
 * enable bit at `0x020C9D58`. With no card window the transfer is refused, the
 * enable bit stays set, and the guest spins there forever (CTR-205 measured
 * exactly that: `refused=access at=0x08000080 w=0`, then a 2,000,000-instruction
 * bound with no progress). With a card present the same host run completes the
 * reset path in 600,262 instructions and matches the reference interpreter in
 * every compared category.
 *
 * The bytes are the owner's own ROM. Nothing here embeds, copies into the
 * repository or ships them: the console build opens a file the owner put on the
 * SD card, and the host tools pass a path. A missing file is "no card", which
 * refuses the read rather than fabricating a header.
 *
 * Only reads are served, and only inside the image: a write, or an access past
 * the end, is refused and counted, so a bad offset is a named fault instead of a
 * plausible zero.
 */
#ifndef DQIX3DS_CARD_WINDOW_H
#define DQIX3DS_CARD_WINDOW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The DS card image is decoded at 0x08000000. */
#define DQ_CARD_BASE 0x08000000u

typedef struct dq_card_window {
    /* Resident image (memory source), or NULL when streaming from `file`. */
    const uint8_t *bytes;
    size_t size;
    /* Streaming source; owned by this object once opened. */
    FILE *file;
    /* Diagnostics: accesses served, accesses refused (outside the image, no
     * source, or a write). */
    uint32_t reads;
    uint32_t refused;
} dq_card_window;

typedef struct dq_card_stats {
    bool present;     /* an image is attached (file opened or bytes given) */
    uint32_t size;    /* image size in bytes */
    uint32_t reads;   /* accesses served */
    uint32_t refused; /* accesses refused */
} dq_card_stats;

/* Zeroes the object. Safe on a zeroed object. */
void dq_card_window_init(dq_card_window *card);

/* Attaches caller-owned bytes; nothing is copied and `bytes` must outlive the
 * window. Rejects NULL/zero bytes and an image larger than 4 GiB. */
bool dq_card_window_attach_memory(dq_card_window *card, const uint8_t *bytes,
                                  size_t size);

/* Opens `path` read-only and serves accesses by seeking. Returns false when the
 * file cannot be opened or is empty (that call is "no card", not a zero-filled
 * one). `*out_size` (optional) receives the image size. */
bool dq_card_window_open(dq_card_window *card, const char *path,
                         size_t *out_size);

/* Closes a streaming source and detaches any memory image. */
void dq_card_window_close(dq_card_window *card);

bool dq_card_window_present(const dq_card_window *card);
size_t dq_card_window_size(const dq_card_window *card);
dq_card_stats dq_card_window_stats(const dq_card_window *card);

/* Serves one little-endian access at an absolute guest address (so the caller
 * passes 0x08000080, not 0x80). Unaligned and byte-composed accesses are
 * allowed, as on the card bus. Returns false and counts a refusal for a write
 * direction, an address outside the image, or no attached source; *out is left
 * unchanged on refusal. */
bool dq_card_window_read(dq_card_window *card, uint32_t address, unsigned width,
                         uint32_t *out);

/* Attaches the window to a guest bus as a read-only region at DQ_CARD_BASE,
 * sized to the image. Returns false (and attaches nothing) when no image is
 * present, so a bus without a card refuses the access as unmapped rather than
 * answering zeroes. */
bool dq_card_window_attach_bus(dq_card_window *card, dq_bus *bus);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_CARD_WINDOW_H */
