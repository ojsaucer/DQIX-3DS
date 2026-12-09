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
 *   0x04000204 EXMEMCNT        16-bit  slot access rights; stored and read back
 *   0x040000B0 DMA0..DMA3      12-byte channels; an immediate enable retires
 *   0x04000208 IME             32-bit  bit 0; gates delivery (guest_irq)
 *   0x04000100 TIMER0 counter  16-bit  live counter; a write sets reload+counter
 *   0x04000102 TIMER0 control  16-bit  prescaler/cascade/IRQ-enable/start
 *   0x04000210 IE              32-bit  enabled mask (guest_irq)
 *   0x04000214 IF              32-bit  pending bits; writes are write-1-to-clear
 *   0x04000240 VRAMCNT_A..H     8 bytes stored and read back (VRAMCNT_H)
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
 *   InitializeGamecardBusOwnership 0x020C6D7C: `ldrh r3,[ip]` with ip =
 *     0x04000204 (0x020C6E00), `orr r3,r3,#0x800` and `strh`
 *     (0x020C6E0C/0x020C6E10), then `ldrh`, `orr r3,r3,#0x80` and `strh`
 *     (0x020C6E14/0x020C6E18/0x020C6E1C) - the NDS and GBA slots handed to
 *     the ARM7. The second read must see the first write, so EXMEMCNT stores
 *     what the ARM9 wrote.
 *
 * Timer, IE, IME and IF state lives in `dq_guest_irq` (guest_irq.h), not in
 * this file: the register callbacks are a thin router over that module, so
 * there is exactly one source of truth for a counter, a mask or a pending bit.
 *
 * What is modelled here and what is not:
 *
 *   - TIMER0 advances and can overflow (guest_irq's divider, prescaler and
 *     reload), raises its IF bit when IRQ-on-overflow is set, and IE/IME gate
 *     the request. IF writes are the hardware write-1-to-clear acknowledge.
 *   - `dq_ds_io_step` is the single delivery point: it advances the timers and
 *     reports the gated request, its lowest source, and whether CPSR.I lets it
 *     through. It records a delivery in the diagnostics but does not enter the
 *     exception: vector fetch, SPSR save, mode switch and LR_irq are G1's job
 *     (docs/re/M2_IRQ_AUDIT.md) and the entry constants live in guest_irq.h.
 *   - VBlank/HBlank/VCOUNT-match, keypad, IPC and DMA interrupt sources, timer
 *     cascade, and the BIOS trampoline at DTCM+3FFC are not modelled; the IF
 *     bits they own are never raised here.
 *
 * Everything else in 0x04000000-0x04000FFF is left unmapped on purpose, so the
 * bus records a fault at the exact address of a device that does not exist yet
 * (TIMER1+ at 0x04000104, the sub engine's other registers, sound at
 * 0x04000400, card, GPU)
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
 * Not modeled: beam/VBlank timing, IRQ delivery (the request is decided but no
 * exception is entered), VBlank/HBlank/special-timed DMA and the DMA interrupt
 * (immediate-start memory-to-memory DMA is retired, see the block below), the
 * ARM7 block, or any timing effect of a register write. VCOUNT reading 0 is a
 * model choice: the startup's wait loop then takes its exit on the first poll,
 * which is what a real VBlank edge looks like, but no frame counter is implied.
 */
#ifndef DQIX3DS_DS_MMIO_H
#define DQIX3DS_DS_MMIO_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/guest_irq.h"
#include "dqix3ds/ipc.h"
#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_DS_IO_BASE 0x04000000u
#define DQ_DS_IO_SIZE 0x00001000u

#define DQ_DS_REG_DISPCNT 0x04000000u
#define DQ_DS_REG_DISPCNTSUB 0x04001000u
#define DQ_DS_REG_DISPSTAT 0x04000004u
/* DISPSTAT bits the model uses (GBATEK, "DISPSTAT"): bit 0 is the VBlank status
 * flag hardware sets at VBlank start, and bit 3 enables the VBlank interrupt.
 * Bits 4-5 are the HBlank and VCount enables: stored, never raised, because no
 * HBlank or VCount source exists yet (CTR-276). */
#define DQ_DS_DISPSTAT_VBLANK_FLAG (1u << 0)
#define DQ_DS_DISPSTAT_VBLANK_IRQ (1u << 3)
#define DQ_DS_DISPSTAT_ENABLE_MASK 0x0038u
#define DQ_DS_REG_VCOUNT 0x04000006u
/* GBATEK 2.4.3: bits 0-7 are GBA-slot timing and access right (bit 7:
 * 0=ARM9, 1=ARM7), bit 11 is the NDS-slot access right, bits 8-10 and 12 are
 * "not used (always zero)", bit 13 is "not used (always set ?)", bit 14 is
 * the main-memory interface mode and bit 15 the access priority. The mask
 * keeps every bit whose value is unambiguous and drops 8-10/12; bit 13 is
 * stored rather than invented. */
#define DQ_DS_REG_EXMEMCNT 0x04000204u
#define DQ_DS_EXMEMCNT_READ_MASK 0xE8FFu
#define DQ_DS_REG_IME 0x04000208u

/* TIMER0 counter (+0) and control (+2). One 4-byte region covers both
 * halfwords, and the bus only hands a modeled region naturally aligned
 * accesses, so the control half is at the region base + 2. */
#define DQ_DS_REG_TIMER0_COUNT 0x04000100u
#define DQ_DS_REG_TIMER0_CONTROL 0x04000102u
#define DQ_DS_REG_IE 0x04000210u
#define DQ_DS_REG_IF 0x04000214u

/* VRAM bank control, 0x04000240..0x04000247 (VRAMCNT_A..H). The video init the
 * reset path reaches after DISPCNTSUB writes VRAMCNT_H as a single byte at
 * 0x020C9C04; the eight bytes are one block that stores what the ARM9 writes
 * and reads it back. No bank is mapped, no address is redirected and no
 * display effect is modeled, so a read returns only what the game wrote. */
#define DQ_DS_REG_VRAMCNT 0x04000240u
#define DQ_DS_VRAMCNT_SIZE 8u

/* POSTFLG, 0x04000300: a one-byte post-boot flag. GBATEK (DS Power
 * Control) documents bit 0 as "Post Boot Flag (0=Boot in progress, 1=Boot
 * completed)", bit 1 as read/writeable on the NDS9, bits 2-7 as "not used
 * (always zero)", and bit 0 of both CPUs' registers as impossible to clear
 * once set except by a reset. The reset path reads it here before its
 * start-up: `0x020D16CC ldr r1,=0x04000300; 0x020D16D4 ldrh r1,[r1];
 * 0x020D16DC tst r1,#1; popeq` — it returns early while bit 0 is clear,
 * which is GBATEK's "NDS games somewhat refuse to run when POSTFLG=0".
 * The port jumps straight to the ARM9 entry the way a direct boot does, so
 * bit 0 is set before the guest runs, exactly as melonDS's SetupDirectBoot
 * (`PostFlag9 = 0x01`) and the ndsrecomp runner (`g_postflg[i] = 0x01`) do. */
#define DQ_DS_REG_POSTFLG 0x04000300u
/* POSTFLG plus HALTCNT (0x04000301), which GBATEK lists as write-only. They
 * are one 2-byte region because the guest itself reads a halfword at
 * 0x020D16D4: POSTFLG is the low byte and HALTCNT's readable value is
 * documented as none, so that byte reads zero here and a write to it does not
 * store anything (halting the CPU is not modeled). */
#define DQ_DS_POSTFLG_SIZE 2u
#define DQ_DS_POSTFLG_BOOT_COMPLETE 0x01u
#define DQ_DS_POSTFLG_DSI_BIT 0x02u

/* The DMA block: four channels, 12 bytes each (SAD +0, DAD +4, CNT_L +8,
 * CNT_H +10). ResetDMAChannel (0x020C9F2C) reads CNT_H, clears 0x3A00 and
 * 0x8000 and writes the halfword back, then zeroes SAD/DAD/CNT_L while the
 * channel is idle. Every access in that sequence is inside
 * 0x040000B0..0x040000DF.
 *
 * The block now also retires an immediate-start transfer, because the reset
 * path enables one. `DMAMemcpySynchronous16Bit` (0x020C9CFC) computes the
 * channel register base, waits for enable clear, calls the ITCM helper at
 * 0x01FF84C0 with (channel, source, destination, control), and then waits for
 * enable clear again at 0x020C9D58. The helper writes SAD and DAD as words and
 * CNT_L/CNT_H as one 32-bit store at +8 (`0x01FF84F8 str r4,[r3,#8]`), so the
 * write that enables the channel is the same write that sets its length. Its
 * control word is `(byte_count >> 1) | 0x8000` (0x020C9D40/0x020C9D50):
 * 16-bit units, increment both addresses, immediate start, no repeat, no IRQ.
 *
 * Modelled from GBATEK, "DS DMA Transfers": CNT_H bits 5-6 destination address
 * control, 7-8 source address control, 9 repeat, 10 transfer size (0=16-bit,
 * 1=32-bit), 12-13 start timing (0=immediately), 14 IRQ on end, 15 enable.
 * A write that raises enable on a channel whose start timing is `immediately`
 * copies CNT_L units through the callbacks below and then clears enable, which
 * is exactly the edge the guest polls for. A transfer that is not immediate,
 * is not naturally aligned, uses a prohibited address control, sets IRQ-on-end
 * (the DMA interrupt is not modelled), or whose memory callback refuses an
 * address is **not** fabricated and not partially claimed: it increments
 * `dma_refusals`, leaves enable set, and the guest's own wait then reaches the
 * harness bound. Refusals are counted so a run can report them. */
#define DQ_DS_REG_DMA0 0x040000B0u
#define DQ_DS_REG_DMA1 0x040000BCu
#define DQ_DS_REG_DMA2 0x040000C8u
#define DQ_DS_REG_DMA3 0x040000D4u
#define DQ_DS_DMA_CHANNEL_COUNT 4u
#define DQ_DS_DMA_CHANNEL_SIZE 12u
#define DQ_DS_DMA_SIZE (DQ_DS_DMA_CHANNEL_COUNT * DQ_DS_DMA_CHANNEL_SIZE)

/* CNT_H control bits (GBATEK, "DS DMA Transfers"). */
#define DQ_DS_DMA_ENABLE 0x8000u
#define DQ_DS_DMA_IRQ_ON_END 0x4000u
#define DQ_DS_DMA_START_MASK 0x3000u
#define DQ_DS_DMA_START_IMMEDIATE 0x0000u
#define DQ_DS_DMA_SIZE_32BIT 0x0400u
#define DQ_DS_DMA_SRC_CONTROL_MASK 0x0180u
#define DQ_DS_DMA_DST_CONTROL_MASK 0x0060u

/* The ARM9 IPC block: IPCSYNC, IPCFIFOCNT, IPCFIFOSEND are contiguous.
 * IPCFIFORECV lives at 0x04100000, outside this page. */
/* Literal addresses: device_census.py reads these defines to mirror this
 * file's tables, and it only understands hex literals. */
#define DQ_DS_REG_IPCSYNC 0x04000180u
#define DQ_DS_REG_IPCFIFOCNT 0x04000184u
#define DQ_DS_REG_IPCFIFOSEND 0x04000188u
#define DQ_DS_REG_IPC_SIZE 12u

/* One bus region per modeled register or register block. */
/* 13 with the IPC receive port at 0x04100000, which sits outside the 0x0400xxxx
 * page and is a read-only pop of the FIFO (CTR-213). */
#define DQ_DS_IO_REGION_COUNT 14u

/* Guest memory for a DMA transfer. This block does not own memory, so whoever
 * owns the bus supplies these accessors: the production runtime points them at
 * its dq_bus, and the CTR-016 harness points them at its own window resolver,
 * so both sides retire the same copy. `width` is 2 or 4 and naturally aligned.
 * Returning false refuses the transfer (no bytes are written past that point)
 * rather than inventing a device read. */
typedef bool (*dq_ds_dma_read_fn)(void *context, uint32_t address,
                                  unsigned width, uint32_t *value);
typedef bool (*dq_ds_dma_write_fn)(void *context, uint32_t address,
                                   unsigned width, uint32_t value);

/* Why a DMA enable could not be retired. Every refusal leaves enable set, so
 * the guest's own wait reaches a measured bound instead of running on invented
 * data; the name says which condition stopped it. Stable, machine-parsable
 * ("start-mode", "irq-on-end", "no-memory", "zero-length", "misaligned",
 * "source-control", "access"), never NULL. */
typedef enum dq_ds_dma_refusal {
    DQ_DS_DMA_REFUSED_NONE = 0,
    DQ_DS_DMA_REFUSED_START_MODE,
    DQ_DS_DMA_REFUSED_IRQ_ON_END,
    DQ_DS_DMA_REFUSED_NO_MEMORY,
    DQ_DS_DMA_REFUSED_ZERO_LENGTH,
    DQ_DS_DMA_REFUSED_MISALIGNED,
    DQ_DS_DMA_REFUSED_SOURCE_CONTROL,
    DQ_DS_DMA_REFUSED_ACCESS
} dq_ds_dma_refusal;

typedef struct dq_ds_io {
    uint32_t dispcnt;    /* stored; no display effect is modeled */
    uint16_t dispstat;   /* enable bits stored; bit 0 is the VBlank flag */
    uint32_t dispcntsub; /* the sub engine's DISPCNT; same contract */
    uint32_t exmemcnt;   /* slot access rights; stored, reserved bits dropped */
    uint8_t dma_regs[DQ_DS_DMA_SIZE]; /* channels 0-3; enable retires a copy */

    /* Memory accessors for immediate DMA. Cleared by dq_ds_io_init, so a
     * caller that wants transfers must install them afterwards. */
    dq_ds_dma_read_fn dma_read;
    dq_ds_dma_write_fn dma_write;
    void *dma_context;
    uint32_t vramcnt[DQ_DS_VRAMCNT_SIZE / 4u]; /* banks A-H; stored, no mapping */
    uint8_t postflg; /* bit 0 latches; bit 1 stored; bits 2-7 always zero */

    /* Timers, IE, IME and IF: the guest_irq module is the only store. */
    dq_guest_irq irq;

    /* IPC: the ipc module is the only store (no ARM7 peer, CTR-173). */
    dq_ipc ipc;

    /* Diagnostics: every access that reached a modeled register. */
    uint32_t reads;
    uint32_t writes;
    uint32_t ignored_writes; /* writes hardware defines as no-ops (VCOUNT) */
    uint32_t interrupt_acks; /* IF write-1-to-clear acknowledges */
    uint32_t dma_transfers;  /* immediate transfers retired */
    uint32_t dma_units;      /* 16/32-bit units copied by them */
    uint32_t dma_refusals;   /* enables that could not be retired honestly */
    /* Why the most recent enable was refused. A count alone cannot say whether
     * a guest spinning on enable is waiting on a VBlank start, a missing
     * memory owner or a misaligned address (CTR-205). */
    dq_ds_dma_refusal dma_refused;
    /* For DQ_DS_DMA_REFUSED_ACCESS: the address whose access failed and its
     * direction, so the missing map entry is named rather than guessed. */
    uint32_t dma_refused_addr;
    bool dma_refused_write;

    /* The delivery point's own counters. `deliveries` counts steps whose
     * request was deliverable (IME, IE and CPSR.I permitting); the exception
     * entry that would consume it does not exist yet (G1). */
    uint32_t deliveries;
    uint32_t last_source; /* IF bit of the last deliverable request, or 0 */
    uint32_t last_vector; /* DQ_GUEST_IRQ_VECTOR when a delivery was recorded */
} dq_ds_io;

/* Sets POSTFLG's boot-complete bit (bit 0), which then latches: the model
 * has no way to clear it except `dq_ds_io_init`. The runtime seeds it at
 * direct boot, before the guest runs (see DQ_DS_REG_POSTFLG). */
void dq_ds_io_set_postflag(dq_ds_io *io, uint8_t value);

/* Installs the memory accessors an immediate DMA transfer copies through. Pass
 * NULL to remove them; an enabled transfer with no accessors is refused and
 * counted, never silently dropped. */
void dq_ds_io_set_dma_memory(dq_ds_io *io, dq_ds_dma_read_fn read,
                             dq_ds_dma_write_fn write, void *context);

/* Zeroes the register file. Call before attaching, and on guest reset. */
void dq_ds_io_init(dq_ds_io *io);

/* Advances the guest timers by `guest_cycles`. The runtime calls this through
 * `dq_ds_io_step`; it is separate so a caller that only wants time to pass
 * (no delivery decision) does not have to fabricate a CPSR.I value. */
void dq_ds_io_advance(dq_ds_io *io, uint32_t guest_cycles);

/* One VBlank tick: sets the DISPSTAT status flag, and raises IF bit 0 when the
 * guest enabled the VBlank interrupt there (DISPSTAT bit 3). Hardware sets the
 * flag regardless of the enable and clears it at VBlank end; this model has no
 * VBlank end, so the flag stays set until the guest writes DISPSTAT again. A
 * raised bit is a request only: IE, IME and CPSR.I still gate delivery. The
 * frame loop calls this once per presented frame through the runtime. */
void dq_ds_io_vblank(dq_ds_io *io);

/* The single delivery point. Advances the timers by `guest_cycles` and returns
 * the gated request, its lowest source and whether CPSR.I allows delivery. A
 * deliverable request is recorded in the diagnostics; entering the exception
 * is deferred to G1, so nothing here fetches a vector, saves SPSR or switches
 * mode. The caller still owns acknowledging the source it handles. */
dq_guest_irq_step_info dq_ds_io_step(dq_ds_io *io, uint32_t guest_cycles,
                                     bool cpsr_i);

/* Attaches one region per modeled register or block to `bus`. Returns the
 * number of regions attached: DQ_DS_IO_REGION_COUNT on success, fewer when the
 * bus refused a region (overlap or a full table). Callers that require the
 * whole block must compare against DQ_DS_IO_REGION_COUNT rather than treating
 * any non-zero value as success. */
unsigned dq_ds_io_attach(dq_ds_io *io, dq_bus *bus);

/* The same register handlers the attached regions call, reachable without a
 * dq_bus. A host consumer that maps the I/O page itself (the CTR-016 harness)
 * routes an access here first, so there is one implementation of every
 * register's behaviour rather than a second copy beside this file. Returns
 * false when the address is not a modeled register; `value` is untouched then
 * and the caller decides what an unmodeled access means. `width` is 1, 2 or 4
 * and must be naturally aligned, exactly as the bus requires. */
bool dq_ds_io_read(dq_ds_io *io, uint32_t address, unsigned width,
                   uint32_t *value);
bool dq_ds_io_write(dq_ds_io *io, uint32_t address, unsigned width,
                    uint32_t value);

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

/* Stable name for a DMA refusal reason (see dq_ds_dma_refusal). */
const char *dq_ds_dma_refusal_name(dq_ds_dma_refusal reason);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_DS_MMIO_H */
