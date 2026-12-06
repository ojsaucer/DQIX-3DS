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
 *   0x04000000 DISPCNT         32-bit  stored and read back (CTR-156)
 *   0x04001000 DISPCNTSUB      32-bit  stored and read back (CTR-156)
 *
 * `main` (0x02000C9C) is the evidence for both: it calls func_020c3898 and
 * then reads the word at its own literal 0x04001000 (0x02000CB8 `ldr r1,[pc,
 * #2104]` -> 0x020014F8 holds 0x04001000), clears bit 16 and writes it back
 * (0x02000CBC/0x02000CC0/0x02000CC4). The SDK header names it
 * (`#define DISPCNTSUB (*(volatile unsigned int*)0x04001000)`).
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
 *   func_020c3898 (0x020C3898, CTR-156) is a read-modify-write of DISPCNT:
 *     `ldr ip, [lr]` (0x020C38A0), `and r2, ip, #0x30000` (0x020C38A8) to
 *     take the BG-mode bits, `bic r0, ip, #0x30000` (0x020C38C0) and
 *     `str r0, [lr]` (0x020C38C4) to write the rest back. The register is
 *     named by the SDK header (`references/dqix-decomp/include/NitroSDK/`
 *     `HWRegisters.h`: `#define DISPCNT (*(volatile unsigned int *)
 *     0x04000000)`), so it is a 32-bit register, and a model that stores
 *     what was written is the behaviour this sequence relies on.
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
 * (TIMER1+ at 0x04000104, the IPC block at 0x04000180/0x04000184/0x04000188,
 * DMA at 0x040000B0, the sub engine's other registers, sound, card, GPU)
 * instead of handing generated code a fabricated zero that hides the gap. A
 * register is added here when a run needs it, not because the I/O page has
 * room.
 *
 * The IPC block is the one place where "not modeled" and "not a device" differ:
 * the map names those registers (IPCSYNC at 0x04000180, IPCFIFOCNT at
 * 0x04000184, IPCFIFOSEND at 0x04000188), and the reset path writes
 * IPCFIFOCNT (0xC408 at 0x020CAD78) and then polls IPCSYNC's received nibble
 * (0x020CADA4 `ldrh r0,[r3]` with r3 = 0x04000180, `ands #15`). They are
 * named, and they are refused: `dq_ds_io_refused_name` says which, so a
 * refusal never reads as an address nobody recognises.
 *
 * DISPCNT's stored value starts at zero because this loader does not run the
 * DS firmware: the reset path hands over from the ARM9 image directly, so no
 * earlier boot code has set the register. That is a **model boundary, not a
 * hardware claim** - on a real DS the firmware sets up the display before
 * handing over. Its stored bits are the game's own writes, and nothing here
 * interprets them (no engine, layer, mode or frame effect).
 *
 * `dq_ds_io_register_name` / `dq_ds_io_named_list` are what a host tool
 * prints to stay honest about which registers are modeled and which address
 * is refused.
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

#define DQ_DS_REG_DISPCNT 0x04000000u
#define DQ_DS_REG_DISPCNTSUB 0x04001000u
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
#define DQ_DS_IO_REGION_COUNT 7u

typedef struct dq_ds_io {
    uint32_t dispcnt;    /* stored; no display effect is modeled */
    uint32_t dispcntsub; /* the sub engine's DISPCNT; same contract */
    uint32_t ime;     /* bit 0 only */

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

/* The name of the modeled register at `address`, or NULL when that address is
 * not modeled. A host tool prints this so a refusal names the address instead
 * of implying it is a different device. */
const char *dq_ds_io_register_name(uint32_t address);

/* The modeled register names in address order, comma-separated. */
const char *dq_ds_io_named_list(void);

/* The DS map's name for a register at `address` that this block deliberately
 * does NOT model (the IPC block today), or NULL when the address has no name
 * here at all. It never names a modeled register: those answer through
 * `dq_ds_io_register_name`. A refusal is then reported as a named device that
 * is refused, which is a different fact from an unnamed address. */
const char *dq_ds_io_refused_name(uint32_t address);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_DS_MMIO_H */
