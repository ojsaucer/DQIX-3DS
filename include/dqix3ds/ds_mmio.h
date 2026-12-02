/* DS ARM9 I/O registers, as far as the real reset path needs them.
 *
 * The NitroSDK crt0 at 0x02000800 touches exactly two registers before it runs
 * any other code: it writes 0 to IME (0x04000208) to mask interrupts, then
 * polls VCOUNT (0x04000006) until the line counter reads 0. Those two are all
 * this module models, each as its own bus region:
 *
 *   0x04000006 VCOUNT   16-bit  reads 0, writes ignored (counted)
 *   0x04000208 IME      32-bit  bit 0 stored, other bits dropped
 *
 * Everything else in 0x04000000-0x04000FFF is left unmapped on purpose, so the
 * bus records a fault at the exact address of a device that does not exist yet
 * (DISPCNT, timers at 0x04000100, DMA at 0x040000B0, sound, card, IPC) instead
 * of handing generated code a fabricated zero that hides the gap. A register
 * is added here when a run needs it, not because the I/O page has room.
 *
 * Not modeled: beam/VBlank timing, IRQ delivery, DMA, the ARM7 block, or any
 * timing effect of a register write. VCOUNT reading 0 is a model choice: the
 * startup's wait loop then takes its exit on the first poll, which is what a
 * real VBlank edge looks like, but no frame counter is implied.
 */
#ifndef DQIX3DS_DS_MMIO_H
#define DQIX3DS_DS_MMIO_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_DS_IO_BASE 0x04000000u
#define DQ_DS_IO_SIZE 0x00001000u

#define DQ_DS_REG_VCOUNT 0x04000006u
#define DQ_DS_REG_IME 0x04000208u

/* One bus region per modeled register. */
#define DQ_DS_IO_REGION_COUNT 2u

typedef struct dq_ds_io {
    uint32_t ime; /* bit 0 only */

    /* Diagnostics: every access that reached a modeled register. */
    uint32_t reads;
    uint32_t writes;
    uint32_t ignored_writes; /* writes hardware defines as no-ops (VCOUNT) */
} dq_ds_io;

/* Zeroes the register file. Call before attaching, and on guest reset. */
void dq_ds_io_init(dq_ds_io *io);

/* Attaches one region per modeled register to `bus`. Returns the number of
 * regions attached: DQ_DS_IO_REGION_COUNT on success, fewer when the bus
 * refused a region (overlap or a full table). Callers that require the whole
 * block must compare against DQ_DS_IO_REGION_COUNT rather than treating any
 * non-zero value as success. */
unsigned dq_ds_io_attach(dq_ds_io *io, dq_bus *bus);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_DS_MMIO_H */
