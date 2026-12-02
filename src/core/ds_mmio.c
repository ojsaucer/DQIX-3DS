#include "dqix3ds/ds_mmio.h"

#include <string.h>

static uint32_t width_mask(unsigned width) {
    return width == 4u ? UINT32_MAX : ((1u << (8u * width)) - 1u);
}

static uint32_t lane_shift(uint32_t base, uint32_t address) {
    return (address - base) * 8u;
}

/* Byte lanes are how I/O registers behave: a 16-bit write to DISPCNT+2 sets the
 * high half and leaves the low half alone. Natural alignment is enforced by the
 * bus before a callback is reached, so `shift` is always a whole register
 * half/byte offset here. */
static uint32_t read_lane(uint32_t value, uint32_t base, uint32_t address,
                          unsigned width) {
    return (value >> lane_shift(base, address)) & width_mask(width);
}

static uint32_t write_lane(uint32_t value, uint32_t current, uint32_t base,
                           uint32_t address, unsigned width) {
    const uint32_t shift = lane_shift(base, address);
    const uint32_t mask = width_mask(width) << shift;
    return (current & ~mask) | ((value << shift) & mask);
}

static uint32_t reg_dispcnt_read(void *context, uint32_t address,
                                 unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return read_lane(io->dispcnt, DQ_DS_REG_DISPCNT, address, width);
}

static void reg_dispcnt_write(void *context, uint32_t address, uint32_t value,
                              unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->dispcnt =
        write_lane(value, io->dispcnt, DQ_DS_REG_DISPCNT, address, width);
}

static uint32_t reg_dispstat_read(void *context, uint32_t address,
                                  unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return read_lane((uint32_t)io->dispstat, DQ_DS_REG_DISPSTAT, address,
                     width);
}

static void reg_dispstat_write(void *context, uint32_t address, uint32_t value,
                               unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->dispstat = (uint16_t)write_lane(value, (uint32_t)io->dispstat,
                                        DQ_DS_REG_DISPSTAT, address, width);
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
    return read_lane(io->ime, DQ_DS_REG_IME, address, width) & 1u;
}

static void reg_ime_write(void *context, uint32_t address, uint32_t value,
                          unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->ime = write_lane(value, io->ime, DQ_DS_REG_IME, address, width) & 1u;
}

static uint32_t reg_ie_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return read_lane(io->ie, DQ_DS_REG_IE, address, width);
}

static void reg_ie_write(void *context, uint32_t address, uint32_t value,
                         unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    io->ie = write_lane(value, io->ie, DQ_DS_REG_IE, address, width);
}

static uint32_t reg_if_read(void *context, uint32_t address, unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->reads++;
    return read_lane(io->if_, DQ_DS_REG_IF, address, width);
}

/* IF is acknowledged by writing ones: the written bits are cleared. */
static void reg_if_write(void *context, uint32_t address, uint32_t value,
                         unsigned width) {
    dq_ds_io *io = (dq_ds_io *)context;
    io->writes++;
    const uint32_t shift = lane_shift(DQ_DS_REG_IF, address);
    io->if_ &= ~((value & width_mask(width)) << shift);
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
        {DQ_DS_REG_DISPCNT, 4u, reg_dispcnt_read, reg_dispcnt_write, io},
        {DQ_DS_REG_DISPSTAT, 2u, reg_dispstat_read, reg_dispstat_write, io},
        {DQ_DS_REG_VCOUNT, 2u, reg_vcount_read, reg_vcount_write, io},
        {DQ_DS_REG_IME, 4u, reg_ime_read, reg_ime_write, io},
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
