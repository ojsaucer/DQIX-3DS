/* DS palette RAM and OAM, as the startup's first clears need them.
 *
 * The crt0 clears 1 KiB at 0x05000000 (palette RAM) and 1 KiB at 0x07000000
 * (OAM) with a word-fill loop before it calls any function. Each is modeled as
 * one 1 KiB store region.
 *
 * The store is real memory, not a discard: a word written at 0x05000000 reads
 * back unchanged. The DS also mirrors the upper kilobyte at 0x05000400, but
 * nothing has shown the game needs that window, so it is left out: an access at
 * or past DQ_DS_VRAM_BYTES faults and names the gap instead of being
 * silently redirected into the store.
 *
 * Accesses must be naturally aligned, like any I/O region: an unaligned access
 * faults instead of being composed bytewise, which is the stricter and more
 * faithful reading of a device that is 16 bits wide. Not modeled: the 16-bit
 * access rule itself (byte and word accesses are accepted, because the startup
 * uses a word fill), the other VRAM banks at 0x06000000, bank mapping at
 * 0x04000240, display timing, or any effect of writing while the display is
 * enabled.
 */
#ifndef DQIX3DS_DS_VRAM_H
#define DQIX3DS_DS_VRAM_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_DS_PALETTE_BASE 0x05000000u
#define DQ_DS_OAM_BASE 0x07000000u

/* The 1 KiB store. The DS mirrors it; that window is not needed yet. */
#define DQ_DS_VRAM_BYTES 0x00000400u
#define DQ_DS_VRAM_WINDOW DQ_DS_VRAM_BYTES

#define DQ_DS_VRAM_REGION_COUNT 2u

typedef struct dq_ds_vram {
    uint8_t palette[DQ_DS_VRAM_BYTES];
    uint8_t oam[DQ_DS_VRAM_BYTES];

    /* Diagnostics: accesses that reached each device. */
    uint32_t palette_reads;
    uint32_t palette_writes;
    uint32_t oam_reads;
    uint32_t oam_writes;
} dq_ds_vram;

/* Zeroes both stores. Call before attaching, and on guest reset. */
void dq_ds_vram_init(dq_ds_vram *vram);

/* Attaches palette RAM and OAM. Returns the number of regions attached:
 * DQ_DS_VRAM_REGION_COUNT on success, fewer when the bus refused one. */
unsigned dq_ds_vram_attach(dq_ds_vram *vram, dq_bus *bus);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_DS_VRAM_H */
