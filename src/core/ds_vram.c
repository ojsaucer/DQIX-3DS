#include "dqix3ds/ds_vram.h"

#include <string.h>

static uint32_t store_read(const uint8_t *store, uint32_t base, uint32_t address,
                           unsigned width) {
    const uint32_t offset = address - base;
    uint32_t value = 0;
    for (unsigned i = 0; i < width; i++) {
        value |= (uint32_t)store[offset + i] << (8u * i);
    }
    return value;
}

static void store_write(uint8_t *store, uint32_t base, uint32_t address,
                        uint32_t value, unsigned width) {
    const uint32_t offset = address - base;
    for (unsigned i = 0; i < width; i++) {
        store[offset + i] = (uint8_t)(value >> (8u * i));
    }
}

static uint32_t palette_read(void *context, uint32_t address, unsigned width) {
    dq_ds_vram *vram = (dq_ds_vram *)context;
    vram->palette_reads++;
    return store_read(vram->palette, DQ_DS_PALETTE_BASE, address, width);
}

static void palette_write(void *context, uint32_t address, uint32_t value,
                          unsigned width) {
    dq_ds_vram *vram = (dq_ds_vram *)context;
    vram->palette_writes++;
    store_write(vram->palette, DQ_DS_PALETTE_BASE, address, value, width);
}

static uint32_t oam_read(void *context, uint32_t address, unsigned width) {
    dq_ds_vram *vram = (dq_ds_vram *)context;
    vram->oam_reads++;
    return store_read(vram->oam, DQ_DS_OAM_BASE, address, width);
}

static void oam_write(void *context, uint32_t address, uint32_t value,
                      unsigned width) {
    dq_ds_vram *vram = (dq_ds_vram *)context;
    vram->oam_writes++;
    store_write(vram->oam, DQ_DS_OAM_BASE, address, value, width);
}

void dq_ds_vram_init(dq_ds_vram *vram) {
    if (vram) {
        memset(vram, 0, sizeof *vram);
    }
}

unsigned dq_ds_vram_attach(dq_ds_vram *vram, dq_bus *bus) {
    if (!vram || !bus) {
        return 0;
    }
    const dq_bus_io_region regions[DQ_DS_VRAM_REGION_COUNT] = {
        {DQ_DS_PALETTE_BASE, DQ_DS_VRAM_WINDOW, palette_read, palette_write,
         vram},
        {DQ_DS_OAM_BASE, DQ_DS_VRAM_WINDOW, oam_read, oam_write, vram},
    };

    unsigned attached = 0;
    for (unsigned i = 0; i < DQ_DS_VRAM_REGION_COUNT; i++) {
        if (!dq_bus_attach_io(bus, &regions[i])) {
            break;
        }
        attached++;
    }
    return attached;
}
