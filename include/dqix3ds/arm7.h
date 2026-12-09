/* The ARM7 side of the DS: its own core state, RAM and BIOS window.
 *
 * Why: the ARM9 stops in `func_020ce270` because it waits on an IPC reply the
 * ARM7 sends. A modelled peer cannot answer that honestly, so the port needs
 * the real ARM7 program. This module owns the second CPU's state and memory:
 *
 *   - 64 KiB of ARM7 RAM, visible at 0x03800000 and aliased at 0x02380000
 *     (where the NDS header puts the ARM7 entry, before the BIOS copies it);
 *   - the ARM7 BIOS (16 KiB) as a read-only-looking window at 0x00000000;
 *   - a `dq_bus` so the existing interpreter can execute ARM instructions.
 *
 * Execution is through `dq_interp`, which refuses by name what it does not
 * implement. That is deliberate: the first refusal is the evidence of what the
 * ARM7 core still needs (Thumb and SWI are refused today), not a silent skip.
 *
 * Not modelled yet: IPC on the ARM7 side, ARM7 MMIO, IRQ entry on the ARM7,
 * ARM7-to-ARM9 FIFO, and the 33.5 MHz interleave with the ARM9. The struct
 * keeps the cycle counter so the interleave has somewhere to start.
 */
#ifndef DQIX3DS_ARM7_H
#define DQIX3DS_ARM7_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/guest_cpu.h"
#include "dqix3ds/guest_interp.h"
#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DQ_ARM7_RAM_SIZE (64u * 1024u)
#define DQ_ARM7_RAM_BASE 0x03800000u
#define DQ_ARM7_RAM_ALIAS 0x02380000u
#define DQ_ARM7_BIOS_BASE 0x00000000u
/* The ARM7 program is loaded into MAIN RAM at 0x02380000 (shared with the
 * ARM9), while 0x03800000 is the ARM7's own 64 KiB. They are different
 * memories: crt0 zero-fills 0x03800000..0x0380FF00 and keeps running from
 * 0x02380000, so aliasing the two erases the program (CTR-290). */
#define DQ_ARM7_ENTRY 0x02380000u
#define DQ_ARM7_MAIN_RAM_BASE 0x02000000u
#define DQ_ARM7_IO_BASE 0x04000000u
#define DQ_ARM7_IO_SIZE 0x1000u
#define DQ_ARM7_FIFO_BASE 0x04100000u
/* ARM9 67 MHz to ARM7 33.5 MHz: one ARM7 cycle per two ARM9 cycles. */
#define DQ_ARM9_CLOCK_HZ 67027968u
#define DQ_ARM7_CLOCK_HZ 33513984u

typedef struct dq_arm7 {
    dq_guest_cpu cpu;
    dq_bus bus;
    dq_interp interp;
    uint8_t ram[DQ_ARM7_RAM_SIZE];
    const uint8_t *bios; /* caller-owned, read-only, not copied */
    uint32_t bios_size;
    void *main_ram;      /* caller-owned; not copied, may be NULL */
    uint32_t main_ram_size;
    uint32_t entry;      /* where reset puts the PC */
    uint64_t insns;      /* instructions the interpreter executed */
    uint64_t cycles;     /* ARM7 cycles accounted by the caller */
    /* 0x04000000-0x04000FFF: plain storage for every register the boot path
     * touches, with the IPC, IRQ and FIFO registers decoded in software. */
    uint8_t io[DQ_ARM7_IO_SIZE];
    /* Shared WRAM (32 KiB) and the WRAMCNT byte that decides who sees it
     * (melonDS NDS.cpp:1249-1288 MapSharedWRAM). */
    uint8_t shared_wram[0x8000];
    uint8_t wramcnt;
    uint32_t ie;   /* 0x04000210 */
    uint32_t iflag;/* 0x04000214, a write of 1 acknowledges a bit */
    uint32_t ime;  /* 0x04000208 */
    /* ARM7-to-ARM9 and ARM9-to-ARM7 FIFOs, one word each end. */
    uint32_t fifo_to_arm9[8];
    uint32_t fifo_to_arm9_count;
    uint32_t fifo_to_arm9_read;
    uint32_t fifo_from_arm9[8];
    uint32_t fifo_from_arm9_count;
    uint32_t fifo_from_arm9_read;
    bool fifo_enable;
    /* What ended the last step, for the report: "ok", "stop", "budget",
     * "unimplemented: <name>", "bus: <name>". */
    const char *last_result;
    uint32_t last_pc;
} dq_arm7;

/* Binds BIOS bytes and RAM, then resets. `bios` may be NULL only with
 * `bios_size` 0, which gives a core with no BIOS window (tests use RAM only).
 * Returns false (and leaves the struct zeroed) for a NULL core, a BIOS larger
 * than the 16 KiB window, or a bus that refuses its windows. */
bool dq_arm7_init(dq_arm7 *a7, const void *bios, uint32_t bios_size,
                  uint32_t entry);

/* Gives the core a window on main RAM at 0x02000000 (the ARM9's memory).
 * Call before reset/run; the caller keeps the storage alive. */
bool dq_arm7_attach_main_ram(dq_arm7 *a7, void *ram, uint32_t size);

/* Reset: Supervisor/ARM, I and F set, PC = entry, RAM untouched (the caller
 * owns the loaded image), counters cleared. */
bool dq_arm7_reset(dq_arm7 *a7);

/* Executes one instruction through the interpreter. The interpreter refuses
 * Thumb and SWI by name; `last_result` names what happened. */
bool dq_arm7_step(dq_arm7 *a7);

/* Steps until `budget` instructions ran, a refusal, or `stop_pc`.
 * `a7->insns` and `a7->last_pc` describe where it ended. */
bool dq_arm7_run(dq_arm7 *a7, uint32_t budget, uint32_t stop_pc);

/* One shared clock for both cores (CTR-288): the ARM9 runs at 67,027,968 Hz
 * and the ARM7 at exactly half, the DS's 2:1 ratio. This spends an ARM7 cycle
 * budget one instruction per cycle (a lower bound: real instructions take one
 * or more cycles), so a caller can interleave the two cores from one clock
 * instead of stepping each on its own schedule. */
void dq_arm7_run_cycles(dq_arm7 *a7, uint32_t cycles);

/* True when the last step was a named refusal (the ARM7 core needs it). */
bool dq_arm7_refused(const dq_arm7 *a7);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_ARM7_H */
