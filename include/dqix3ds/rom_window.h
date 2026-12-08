/* Read-only image windows: the game card and the ARM9 BIOS.
 *
 * Why this exists: the reset path's own synchronous DMA copies the ROM header
 * from the card (`SAD = 0x08000080`) and then polls the channel's enable bit at
 * `0x020C9D58`. With no card window the transfer is refused, the enable bit
 * stays set, and the guest spins there forever (CTR-205 measured exactly that).
 * With a card present the same host run completes the reset path in 600,262
 * instructions, then stops on the next unmapped read: `0xFFFF0020`, a BIOS9
 * access at PC `0x020CA41C` (CTR-207).
 *
 * One window type serves both: a base address, a size, and either caller bytes
 * (host tools, tests) or a file opened read-only (the console's SD card). The
 * bytes are always the owner's own dump. Nothing here embeds, copies into the
 * repository or ships them; a missing file is "no window", which refuses the
 * access instead of fabricating an image.
 *
 * Only reads are served, and only inside the image: a write, or an access past
 * the end, is refused and counted, so a bad offset is a named fault rather than
 * a plausible zero.
 */
#ifndef DQIX3DS_ROM_WINDOW_H
#define DQIX3DS_ROM_WINDOW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The DS card image is decoded at 0x08000000; the ARM9 BIOS is visible at
 * 0xFFFF0000 (4 KiB on the DS). */
#define DQ_ROM_CARD_BASE 0x08000000u
#define DQ_ROM_BIOS9_BASE 0xFFFF0000u

typedef struct dq_rom_window {
    uint32_t base; /* guest base address of the window */
    /* Resident image (memory source), or NULL when streaming from `file`. */
    const uint8_t *bytes;
    size_t size;
    /* Streaming source; owned by this object once opened. */
    FILE *file;
    /* Diagnostics: accesses served, accesses refused (outside the image, no
     * source, or a write). */
    uint32_t reads;
    uint32_t refused;
} dq_rom_window;

typedef struct dq_rom_stats {
    bool present;     /* an image is attached (file opened or bytes given) */
    uint32_t base;    /* guest base address */
    uint32_t size;    /* image size in bytes */
    uint32_t reads;   /* accesses served */
    uint32_t refused; /* accesses refused */
} dq_rom_stats;

/* Zeroes the object. Safe on a zeroed object. */
void dq_rom_window_init(dq_rom_window *window);

/* Attaches caller-owned bytes at `base`; nothing is copied and `bytes` must
 * outlive the window. Rejects NULL/zero bytes, an image larger than 4 GiB and a
 * window that would run past the end of the address space. */
bool dq_rom_window_attach_memory(dq_rom_window *window, uint32_t base,
                                 const uint8_t *bytes, size_t size);

/* Opens `path` read-only at `base` and serves accesses by seeking. Returns false
 * when the file cannot be opened or is empty (that call is "no window", not a
 * zero-filled one). `*out_size` (optional) receives the image size. */
bool dq_rom_window_open(dq_rom_window *window, uint32_t base, const char *path,
                        size_t *out_size);

/* Closes a streaming source and detaches any memory image. */
void dq_rom_window_close(dq_rom_window *window);

bool dq_rom_window_present(const dq_rom_window *window);
uint32_t dq_rom_window_base(const dq_rom_window *window);
size_t dq_rom_window_size(const dq_rom_window *window);
dq_rom_stats dq_rom_window_stats(const dq_rom_window *window);

/* Serves one little-endian access at an absolute guest address (so the caller
 * passes 0x08000080, not 0x80). Unaligned and byte-composed accesses are
 * allowed, as on the real bus. Returns false and counts a refusal for a
 * direction, an address outside the image, an impossible width or no attached
 * source; *out is left unchanged on refusal. */
bool dq_rom_window_read(dq_rom_window *window, uint32_t address, unsigned width,
                        uint32_t *out);

/* Attaches the window to a guest bus as a read-only region at its base, sized
 * to the image. Returns false (and attaches nothing) when no image is present,
 * so a bus without that window refuses the access as unmapped rather than
 * answering zeroes. */
bool dq_rom_window_attach_bus(dq_rom_window *window, dq_bus *bus);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_ROM_WINDOW_H */
