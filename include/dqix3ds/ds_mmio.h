/* DS ARM9 I/O registers, as far as the real reset path needs them.
 *
 * The NitroSDK crt0 at 0x02000800 touches exactly two registers before it runs
 * any other code: it writes 0 to IME (0x04000208) to mask interrupts, then
 * polls VCOUNT (0x04000006) until the line counter reads 0.
 *
 * Past that entry body the documented reset closure (CTR-062) reaches the SDK
 * interrupt and timer helpers, which are the next devices on the path. Each is
 * modelled with the behaviour its function actually relies on, never with an
 * invented side effect:
 *
 *   0x04000006 VCOUNT          16-bit  reads 0, writes ignored (counted)
 *   0x04000208 IME             32-bit  bit 0 stored, other bits dropped
 *   0x04000100 TIMER0 counter  16-bit  reload stored, reads it back
 *   0x04000102 TIMER0 control  16-bit  flags stored, no timing effect
 *   0x04000210 IE              32-bit  mask stored, no delivery
 *   0x04000214 IF              32-bit  reads 0; writes are acknowledges
 *
 * Evidence for the four added registers (local USA image, disassembly):
 *
 *   Initialize64BitTimer 0x020C8C6C: strh 0 -> 0x04000102 (0x020C8CA4),
 *     strh 0 -> 0x04000100 (0x020C8CAC), strh 0xC1 -> 0x04000102
 *     (0x020C8CB8). 0xC1 is start|irq-on-overflow|prescale-64 in the decomp's
 *     Timing.cpp.
 *   GetCurrentTimestamp 0x020C8D5C: ldrh [0x04000100] (0x020C8D70) and
 *     ldr [0x04000214] (0x020C8D98, via lr+0x114) to fold a pending timer
 *     overflow into the high half.
 *   EnableSpecificInterrupts 0x020C6CBC: ldrh [0x04000208] (0x020C6CC4),
 *     strh 0 (0x020C6CC8), ldr [0x04000210], orr, str (0x020C6CCC/0x020C6CD4),
 *     then restores IME (0x020C6CE0).
 *   AcknowledgeSpecificInterrupts 0x020C6D1C: same IME window
 *     (0x020C6D24/0x020C6D28/0x020C6D3C), reads IF (0x020C6D2C) and writes
 *     the mask to IF (0x020C6D30) as a write-1-to-clear acknowledge.
 *
 * What is modelled and what is deliberately not:
 *
 *   - No divider, clock, beam, VBlank edge, timer overflow or IRQ delivery is
 *     modelled. TIMER0's counter therefore reads back its reload value instead
 *     of advancing, its control flags have no timing effect, IE stores the mask
 *     without ever enabling a handler, and IF always reads 0 because nothing
 *     sets a pending bit. A write to IF is a valid write-1-to-clear acknowledge
 *     of nothing: accepted, counted, no fault.
 *   - These four registers stop being addresses the run reports as a missing
 *     device; they are not a claim that interrupts work. IRQ/VBlank/IPC
 *     delivery stays queued in docs/re/HLE_CONTRACTS.md.
 *
 * Everything else in 0x04000000-0x04000FFF is left unmapped on purpose, so the
 * bus records a fault at the exact address of a device that does not exist yet
 * (DISPCNT, TIMER1+ at 0x04000104, IPCSYNC, DMA at 0x040000B0, sound, card,
 * GPU) instead of handing generated code a fabricated zero that hides the gap.
 * A register is added here when a run needs it, not because the I/O page has
 * room.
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

/* TIMER0 counter (+0) and control (+2). One 4-byte region covers both
 * halfwords, and the bus only hands a modeled region naturally aligned
 * accesses, so the control half is at the region base + 2. */
#define DQ_DS_REG_TIMER0_COUNT 0x04000100u
#define DQ_DS_REG_TIMER0_CONTROL 0x04000102u
#define DQ_DS_REG_IE 0x04000210u
#define DQ_DS_REG_IF 0x04000214u

/* One bus region per modeled register or register block. */
#define DQ_DS_IO_REGION_COUNT 5u

typedef struct dq_ds_io {
    uint32_t ime; /* bit 0 only */

    /* TIMER0: the reload value and the control flags, both stored. No divider
     * is modeled, so the counter reads back the reload instead of advancing,
     * and no value here starts a timer or raises an overflow. */
    uint16_t timer_reload;
    uint16_t timer_control;

    /* IE keeps the enabled mask; IF never reports a pending flag because no
     * source is modeled. Neither delivers an interrupt. */
    uint32_t ie;

    /* Diagnostics: every access that reached a modeled register. */
    uint32_t reads;
    uint32_t writes;
    uint32_t ignored_writes; /* writes hardware defines as no-ops (VCOUNT) */
    uint32_t interrupt_acks; /* IF write-1-to-clear acknowledges (nothing
                                is ever pending, so they clear nothing) */
} dq_ds_io;

/* Zeroes the register file. Call before attaching, and on guest reset. */
void dq_ds_io_init(dq_ds_io *io);

/* Attaches one region per modeled register or block to `bus`. Returns the
 * number of regions attached: DQ_DS_IO_REGION_COUNT on success, fewer when the
 * bus refused a region (overlap or a full table). Callers that require the
 * whole block must compare against DQ_DS_IO_REGION_COUNT rather than treating
 * any non-zero value as success. */
unsigned dq_ds_io_attach(dq_ds_io *io, dq_bus *bus);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_DS_MMIO_H */
