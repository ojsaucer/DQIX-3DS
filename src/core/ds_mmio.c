#include "dqix3ds/ds_mmio.h"

#include <string.h>

static uint32_t width_mask(unsigned width) {
    return width == 4u ? UINT32_MAX : ((1u << (8u * width)) - 1u);
}

static uint32_t lane_shift(uint32_t base, uint32_t address) {
    return (address - base) * 8u;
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
