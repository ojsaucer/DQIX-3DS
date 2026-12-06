#include "dqix3ds/ds_mmio.h"

#include <string.h>

static uint32_t width_mask(unsigned width) {
    return width == 4u ? UINT32_MAX : ((1u << (8u * width)) - 1u);
}

static uint32_t lane_shift(uint32_t base, uint32_t address) {
    return (address - base) * 8u;
}

/* Composes a naturally aligned lane access inside one small register block.
 * The bus rejects an unaligned MMIO access before these callbacks run, and
 * `width` is one of 1, 2, 4, so the shift is always inside the block. */
static uint32_t block_read(uint32_t block, uint32_t base, uint32_t address,
                           unsigned width) {
    return (block >> lane_shift(base, address)) & width_mask(width);
}

static uint32_t block_write(uint32_t block, uint32_t base, uint32_t address,
                            unsigned width, uint32_t value) {
    const uint32_t shift = lane_shift(base, address);
    const uint32_t mask = width_mask(width) << shift;
    return (block & ~mask) | ((value & width_mask(width)) << shift);
}

/* VCOUNT is a live line counter on hardware. No beam is modeled, so it reads 0
 * and the startup's wait-for-VBlank loop exits on its first poll. Writes are
 * defined as ignored by hardware; they are counted, not faulted. */
static uint32_t reg_vcount_read(void *context, uint32_t address,
                                unsigned width) {
    (void)address;
    (void)width;
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return 0;
}

static void reg_vcount_write(void *context, uint32_t address, uint32_t value,
                             unsigned width) {
    (void)address;
    (void)value;
    (void)width;
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->ignored_writes++;
}

/* IME is one bit. The crt0 writes the full literal 0x04000000 into it, which
 * hardware accepts and masks; so do we, and a read returns only bit 0. */
static uint32_t reg_ime_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    const uint32_t shift = lane_shift(DQ_DS_REG_IME, address);
    return ((io->ime >> shift) & width_mask(width)) & 1u;
}

static void reg_ime_write(void *context, uint32_t address, uint32_t value,
                          unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    if (address == DQ_DS_REG_IME && width >= 1u) {
        /* Only bit 0 exists; every other lane is dropped. */
        io->ime = value & 1u;
    }
}

/* TIMER0's counter and control. Initialize64BitTimer writes the control and
 * the reload and GetCurrentTimestamp reads the counter, so both halfwords are
 * stored. No divider is modeled: the counter reads back the reload instead of
 * advancing, so a value written here never turns into ticks, an overflow or an
 * IRQ. Control flags are kept for read-back only. */
static uint32_t timer0_block(const dq_ds_io *io) {
    return (uint32_t)io->timer_reload | ((uint32_t)io->timer_control << 16);
}

static uint32_t reg_timer0_read(void *context, uint32_t address,
                                unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return block_read(timer0_block(io), DQ_DS_REG_TIMER0_COUNT, address,
                       width);
}

static void reg_timer0_write(void *context, uint32_t address, uint32_t value,
                             unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    const uint32_t block = block_write(timer0_block(io),
                                       DQ_DS_REG_TIMER0_COUNT, address,
                                       width, value);
    io->timer_reload = (uint16_t)(block & 0xFFFFu);
    io->timer_control = (uint16_t)(block >> 16);
}

/* IE is the enabled-interrupt mask. It is stored and read back, but no handler
 * is ever delivered, because no IRQ is modeled. */
static uint32_t reg_ie_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return block_read(io->ie, DQ_DS_REG_IE, address, width);
}

static void reg_ie_write(void *context, uint32_t address, uint32_t value,
                         unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->ie = block_write(io->ie, DQ_DS_REG_IE, address, width, value);
}

/* IF holds the pending-request flags on hardware. No source is modeled (no
 * timer overflow, VBlank or IPC edge), so it always reads 0. A write is the
 * hardware's write-1-to-clear acknowledge: it is accepted and counted, and it
 * clears bits that are always already clear. */
static uint32_t reg_if_read(void *context, uint32_t address, unsigned width) {
    (void)address;
    (void)width;
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return 0;
}

static void reg_if_write(void *context, uint32_t address, uint32_t value,
                         unsigned width) {
    (void)address;
    (void)value;
    (void)width;
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->interrupt_acks++;
}

void dq_ds_io_init(dq_ds_io *io) {
    if (io) {
        memset(io, 0, sizeof *io);
    }
}

unsigned dq_ds_io_attach(dq_ds_io *io, dq_bus *bus) {
    if (!io || !bus) {
        return 0;
    }
    const dq_bus_io_region regions[DQ_DS_IO_REGION_COUNT] = {
        {DQ_DS_REG_VCOUNT, 2u, reg_vcount_read, reg_vcount_write, io},
        {DQ_DS_REG_IME, 4u, reg_ime_read, reg_ime_write, io},
        {DQ_DS_REG_TIMER0_COUNT, 4u, reg_timer0_read, reg_timer0_write, io},
        {DQ_DS_REG_IE, 4u, reg_ie_read, reg_ie_write, io},
        {DQ_DS_REG_IF, 4u, reg_if_read, reg_if_write, io},
    };

    unsigned attached = 0;
    for (unsigned i = 0; i < DQ_DS_IO_REGION_COUNT; i++) {
        if (!dq_bus_attach_io(bus, &regions[i])) {
            break;
        }
        attached++;
    }
    return attached;
}
