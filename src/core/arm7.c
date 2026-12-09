#include "dqix3ds/arm7.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 0x04000000-0x04000FFF and 0x04100000: the ARM7's own MMIO. Plain storage for
 * most registers, decoded for the IPC, IRQ and FIFO ones the boot path uses
 * (CTR-283). Nothing here invents a device: a register keeps what was written
 * and the flags are derived from the FIFO state that actually exists. */

static uint32_t io_load(const dq_arm7 *a7, uint32_t offset, unsigned width) {
    uint32_t value = 0u;
    for (unsigned i = 0u; i < width; ++i) {
        value |= (uint32_t)a7->io[(offset + i) & (DQ_ARM7_IO_SIZE - 1u)] << (8u * i);
    }
    return value;
}

static void io_store(dq_arm7 *a7, uint32_t offset, uint32_t value,
                     unsigned width) {
    for (unsigned i = 0u; i < width; ++i) {
        a7->io[(offset + i) & (DQ_ARM7_IO_SIZE - 1u)] =
            (uint8_t)(value >> (8u * i));
    }
}

static uint32_t arm7_io_read(void *context, uint32_t address,
                            unsigned width) {
    dq_arm7 *a7 = (dq_arm7 *)context;
    const uint32_t offset = address - DQ_ARM7_IO_BASE;
    switch (address & ~3u) {
        case 0x04000180u: /* IPCSYNC: bits 0-3 received, 8-11 to send */
            return io_load(a7, 0x180u, width);
        case 0x04000184u: { /* IPCFIFOCNT */
            uint32_t cnt = a7->fifo_enable ? 0x8000u : 0u;
            if (a7->fifo_to_arm9_count == 0u) {
                cnt |= 1u; /* send FIFO empty */
            }
            if (a7->fifo_from_arm9_count == 0u) {
                cnt |= 0x100u; /* receive FIFO empty */
            }
            return cnt;
        }
        case 0x04000188u: /* send FIFO, write-only port: reads 0 */
            return 0u;
        case 0x04000208u:
            return a7->ime;
        case 0x04000210u:
            return a7->ie;
        case 0x04000214u:
            return a7->iflag;
        case 0x04000244u: /* WRAMCNT lives in the low byte of this word */
            return a7->wramcnt;
        default:
            return io_load(a7, offset, width);
    }
}

static void arm7_io_write(void *context, uint32_t address, uint32_t value,
                          unsigned width) {
    dq_arm7 *a7 = (dq_arm7 *)context;
    const uint32_t offset = address - DQ_ARM7_IO_BASE;
    switch (address & ~3u) {
        case 0x04000180u: /* only the send nibble is writable */
            io_store(a7, 0x180u, (io_load(a7, 0x180u, 2u) & 0x00FFu) |
                                   (value & 0x0F00u), 2u);
            return;
        case 0x04000184u:
            if ((value & 0x8000u) != 0u) {
                a7->fifo_enable = true;
            } else {
                a7->fifo_enable = false;
            }
            if ((value & 0x0008u) != 0u) {
                a7->fifo_to_arm9_count = 0u;
                a7->fifo_to_arm9_read = 0u;
            }
            io_store(a7, 0x184u, value & 0x0404u, 2u); /* recv-irq enable */
            return;
        case 0x04000188u: /* send FIFO: appended, never silently dropped */
            if (a7->fifo_enable && a7->fifo_to_arm9_count < 8u) {
                a7->fifo_to_arm9[(a7->fifo_to_arm9_read +
                                  a7->fifo_to_arm9_count) % 8u] = value;
                a7->fifo_to_arm9_count++;
            }
            return;
        case 0x04000208u:
            a7->ime = value & 1u;
            io_store(a7, 0x208u, a7->ime, 4u);
            return;
        case 0x04000244u: { /* WRAMCNT is byte 3 of this word, i.e. 0x04000247 */
            const uint8_t wramcnt =
                (width == 4u) ? (uint8_t)((value >> 24) & 3u)
                              : (uint8_t)(value & 3u);
            a7->wramcnt = wramcnt;
            io_store(a7, 0x247u, a7->wramcnt, 1u);
            return;
        }
        case 0x04000210u:
            a7->ie = value;
            return;
        case 0x04000214u: /* write 1 acknowledges; there is no source yet */
            a7->iflag &= ~value;
            return;
        default:
            io_store(a7, offset, value, width);
            return;
    }
}

/* 0x03000000-0x03FFFFFF: melonDS ARM7Write32/ARM7Read32 (src/NDS.cpp:2650-2662)
 * send this range to shared WRAM when the ARM7 owns a bank, and otherwise to
 * ARM7 WRAM masked to its 64 KiB (`ARM7WRAM[addr & 0xFFFF]`). At boot WRAMCNT
 * gives the ARM7 no bank, so this is a mirror of the same 64 KiB: the BIOS's
 * `str r0,[r4,r1]` with r4 = 0x04000000 and r1 = 0xFFFFFE00 writes ARM7 RAM at
 * 0xFE00, not an unmapped address. The write is kept, exactly as melonDS keeps
 * it (CTR-285). */
/* melonDS NDS.cpp:1249-1288 MapSharedWRAM: cases 1-3 give the ARM7 a bank of
 * the 32 KiB shared WRAM, addressed as `SharedWRAM[base + (addr & mask)]`;
 * case 0 gives it none, and the range then falls back to ARM7 WRAM
 * `[addr & 0xFFFF]` (NDS.cpp:2650-2662). */
static bool arm7_shared_bank(const dq_arm7 *a7, uint32_t *base,
                             uint32_t *mask) {
    switch (a7->wramcnt & 3u) {
        case 1u:
            *base = 0u;
            *mask = 0x3FFFu;
            return true;
        case 2u:
            *base = 0x4000u;
            *mask = 0x3FFFu;
            return true;
        case 3u:
            *base = 0u;
            *mask = 0x7FFFu;
            return true;
        default:
            return false;
    }
}

static uint32_t arm7_wram_mirror_read(void *context, uint32_t address,
                                      unsigned width) {
    dq_arm7 *a7 = (dq_arm7 *)context;
    uint32_t base = 0u, mask = 0u;
    uint32_t value = 0u;
    if (arm7_shared_bank(a7, &base, &mask)) {
        const uint32_t index = base + (address & mask);
        for (unsigned i = 0u; i < width; ++i) {
            const uint32_t at = base + ((index - base + i) & mask);
            value |= (uint32_t)a7->shared_wram[at] << (8u * i);
        }
        return value;
    }
    const uint32_t offset = (address - 0x03000000u) & (DQ_ARM7_RAM_SIZE - 1u);
    for (unsigned i = 0u; i < width; ++i) {
        value |= (uint32_t)a7->ram[(offset + i) & (DQ_ARM7_RAM_SIZE - 1u)]
                 << (8u * i);
    }
    return value;
}

static void arm7_wram_mirror_write(void *context, uint32_t address,
                                   uint32_t value, unsigned width) {
    dq_arm7 *a7 = (dq_arm7 *)context;
    /* Development aid: DQ_TRACE_WRAM8000=1 names the writer of the word the
     * melonDS oracle shows as ARM code (TASKS CTR-302). No ROM data. */
    if (((address - 0x03000000u) & (DQ_ARM7_RAM_SIZE - 1u)) == 0x8000u &&
        getenv("DQ_TRACE_WRAM8000") != NULL) {
        /* uint32_t is `unsigned long` on arm-none-eabi, so the %X arguments
         * are cast: -Wformat otherwise warns on every one of them (CTR-373). */
        fprintf(stderr, "[TRACE] ARM7 write %08X = %08X pc=%08X lr=%08X wramcnt=%u width=%u\n",
                (unsigned)address, (unsigned)value, (unsigned)a7->cpu.r[15],
                (unsigned)a7->cpu.r[14], (unsigned)a7->wramcnt, width);
    }
    uint32_t base = 0u, mask = 0u;
    if (arm7_shared_bank(a7, &base, &mask)) {
        const uint32_t index = address & mask;
        for (unsigned i = 0u; i < width; ++i) {
            a7->shared_wram[base + ((index + i) & mask)] =
                (uint8_t)(value >> (8u * i));
        }
        return;
    }
    const uint32_t offset = (address - 0x03000000u) & (DQ_ARM7_RAM_SIZE - 1u);
    for (unsigned i = 0u; i < width; ++i) {
        a7->ram[(offset + i) & (DQ_ARM7_RAM_SIZE - 1u)] =
            (uint8_t)(value >> (8u * i));
    }
}

static uint32_t arm7_fifo_read(void *context, uint32_t address,
                               unsigned width) {
    dq_arm7 *a7 = (dq_arm7 *)context;
    (void)address;
    (void)width;
    if (!a7->fifo_enable || a7->fifo_from_arm9_count == 0u) {
        return 0u;
    }
    const uint32_t value = a7->fifo_from_arm9[a7->fifo_from_arm9_read % 8u];
    a7->fifo_from_arm9_read++;
    a7->fifo_from_arm9_count--;
    return value;
}

bool dq_arm7_init(dq_arm7 *a7, const void *bios, uint32_t bios_size,
                  uint32_t entry) {
    if (a7 == NULL) {
        return false;
    }
    memset(a7, 0, sizeof *a7);
    if (bios_size > 0u && bios == NULL) {
        return false;
    }
    if (bios_size > DQ_ARM7_BIOS_BASE + 0x4000u) {
        return false;
    }
    a7->bios = (const uint8_t *)bios;
    a7->bios_size = bios_size;
    a7->entry = entry;
    if (!dq_bus_init(&a7->bus, a7->ram, sizeof a7->ram, DQ_ARM7_RAM_BASE)) {
        return false;
    }
    /* 0x02380000 is main RAM, not the private 64 KiB: crt0 zero-fills
     * 0x03800000..0x0380FF00 while running from 0x02380000, so the two must
     * not be the same bytes. The caller attaches main RAM separately. */
    if (bios_size > 0u) {
        /* A RAM window is the only bus view without a device behind it; the
         * BIOS is treated as read-only by convention (nothing writes here). */
        if (!dq_bus_attach_ram_window(&a7->bus, (void *)(uintptr_t)bios,
                                      bios_size, DQ_ARM7_BIOS_BASE)) {
            return false;
        }
    }
    /* The ARM7's own MMIO and the receive FIFO port. */
    const dq_bus_io_region io = {DQ_ARM7_IO_BASE, DQ_ARM7_IO_SIZE,
                                 arm7_io_read, arm7_io_write, a7};
    if (!dq_bus_attach_io(&a7->bus, &io)) {
        return false;
    }
    const dq_bus_io_region fifo = {DQ_ARM7_FIFO_BASE, 4u, arm7_fifo_read, NULL,
                                   a7};
    if (!dq_bus_attach_io(&a7->bus, &fifo)) {
        return false;
    }
    /* Two halves so the 64 KiB RAM window at 0x03800000 is not overlapped;
     * that window already shows the same bytes. */
    const dq_bus_io_region wram_lo = {0x03000000u, 0x00800000u,
                                      arm7_wram_mirror_read,
                                      arm7_wram_mirror_write, a7};
    const dq_bus_io_region wram_hi = {0x03810000u, 0x007F0000u,
                                      arm7_wram_mirror_read,
                                      arm7_wram_mirror_write, a7};
    if (!dq_bus_attach_io(&a7->bus, &wram_lo) ||
        !dq_bus_attach_io(&a7->bus, &wram_hi)) {
        return false;
    }
    if (!dq_cpu_init(&a7->cpu)) {
        return false;
    }
    if (!dq_interp_init(&a7->interp, &a7->cpu, &a7->bus)) {
        return false;
    }
    a7->last_result = "ok";
    return dq_arm7_reset(a7);
}

bool dq_arm7_reset(dq_arm7 *a7) {
    if (a7 == NULL) {
        return false;
    }
    if (!dq_cpu_init(&a7->cpu)) {
        return false;
    }
    if (!dq_cpu_set_reg(&a7->cpu, 15u, a7->entry)) {
        return false;
    }
    a7->interp.executed = 0u;
    a7->interp.stop_pc = 0u;
    a7->interp.detail = NULL;
    a7->insns = 0u;
    a7->cycles = 0u;
    a7->last_pc = a7->entry;
    a7->last_result = "ok";
    return true;
}

void dq_arm7_run_cycles(dq_arm7 *a7, uint32_t cycles) {
    if (a7 == NULL) {
        return;
    }
    for (uint32_t i = 0u; i < cycles; ++i) {
        if (!dq_arm7_step(a7)) {
            return;
        }
        a7->cycles++;
    }
}

static uint32_t arm7_main_read(void *context, uint32_t address,
                               unsigned width) {
    dq_arm7 *a7 = (dq_arm7 *)context;
    const uint32_t mask = a7->main_ram_size - 1u;
    const uint32_t offset = (address - DQ_ARM7_MAIN_RAM_BASE) & mask;
    uint32_t value = 0u;
    for (unsigned i = 0u; i < width; ++i) {
        value |= (uint32_t)((const uint8_t *)a7->main_ram)[(offset + i) & mask]
                 << (8u * i);
    }
    return value;
}

static void arm7_main_write(void *context, uint32_t address, uint32_t value,
                            unsigned width) {
    dq_arm7 *a7 = (dq_arm7 *)context;
    const uint32_t mask = a7->main_ram_size - 1u;
    const uint32_t offset = (address - DQ_ARM7_MAIN_RAM_BASE) & mask;
    for (unsigned i = 0u; i < width; ++i) {
        ((uint8_t *)a7->main_ram)[(offset + i) & mask] =
            (uint8_t)(value >> (8u * i));
    }
}

bool dq_arm7_attach_main_ram(dq_arm7 *a7, void *ram, uint32_t size) {
    if (a7 == NULL || ram == NULL || size == 0u ||
        (size & (size - 1u)) != 0u) {
        return false;
    }
    /* melonDS ARM7Write32 (src/NDS.cpp:2641-2652) maps both 0x02000000 and
     * 0x02800000 onto main RAM masked by its size, so the ARM7 sees a 16 MiB
     * window. DQ9's crt0 copies its IRQ table to 0x027FFA80 and then tests the
     * mirror by writing 0x02FFFFFA and reading 0x02BFFFFA: both land in the
     * same word only when the window is this wide. */
    const dq_bus_io_region region = {DQ_ARM7_MAIN_RAM_BASE, 0x01000000u,
                                     arm7_main_read, arm7_main_write, a7};
    a7->main_ram = ram;
    a7->main_ram_size = size;
    if (!dq_bus_attach_io(&a7->bus, &region)) {
        return false;
    }
    /* The program can live anywhere in that window: put the PC where the
     * caller asked, in main RAM. */
    a7->cpu.r[15] = a7->entry;
    return true;
}

bool dq_arm7_step(dq_arm7 *a7) {
    if (a7 == NULL) {
        return false;
    }
    (void)dq_cpu_get_reg(&a7->cpu, 15u, &a7->last_pc);
    const dq_interp_result result = dq_interp_step(&a7->interp);
    switch (result) {
        case DQ_INTERP_OK:
            a7->insns++;
            a7->last_result = "ok";
            return true;
        case DQ_INTERP_STOP:
            a7->last_result = "stop";
            return false;
        case DQ_INTERP_BUDGET:
            a7->last_result = "budget";
            return false;
        case DQ_INTERP_FAULT_UNIMPLEMENTED:
            a7->last_pc = a7->interp.fault_pc;
            a7->last_result = a7->interp.detail != NULL ? a7->interp.detail
                                                        : "unimplemented";
            return false;
        case DQ_INTERP_FAULT_BUS:
            a7->last_pc = a7->interp.fault_pc;
            a7->last_result = "bus";
            return false;
    }
    a7->last_result = "unimplemented";
    return false;
}

bool dq_arm7_run(dq_arm7 *a7, uint32_t budget, uint32_t stop_pc) {
    if (a7 == NULL) {
        return false;
    }
    a7->interp.stop_pc = stop_pc;
    for (uint32_t i = 0u; i < budget; ++i) {
        if (!dq_arm7_step(a7)) {
            return false;
        }
    }
    a7->last_result = "budget";
    (void)dq_cpu_get_reg(&a7->cpu, 15u, &a7->last_pc);
    return true;
}

bool dq_arm7_refused(const dq_arm7 *a7) {
    if (a7 == NULL || a7->last_result == NULL) {
        return false;
    }
    return strcmp(a7->last_result, "ok") != 0 &&
           strcmp(a7->last_result, "stop") != 0 &&
           strcmp(a7->last_result, "budget") != 0;
}
