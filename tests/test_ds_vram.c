/* Palette RAM and OAM tests.
 *
 * These two stores exist so the startup's first clears land in real memory.
 * The tests pin the contract that matters for that: writes read back, the
 * +0x400 window is the same bytes, the two devices are independent, and the
 * modeled window ends where it should.
 */
#include "harness.h"

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/ds_vram.h"
#include "dqix3ds/memory.h"

#include <stdint.h>
#include <string.h>

#define RAM_BASE 0x02000000u

static bool attach_vram(dq_bus *bus, uint8_t *ram, size_t size,
                        dq_ds_vram *vram) {
    if (!dq_bus_init(bus, ram, size, RAM_BASE)) {
        return false;
    }
    dq_ds_vram_init(vram);
    return dq_ds_vram_attach(vram, bus) == DQ_DS_VRAM_REGION_COUNT;
}

TEST_CASE(test_ds_vram_palette_storage) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_vram vram;
    CHECK(attach_vram(&bus, ram, sizeof ram, &vram));
    CHECK_EQ_INT(bus.io_count, (int)DQ_DS_VRAM_REGION_COUNT);
    CHECK_EQ_INT(DQ_DS_VRAM_REGION_COUNT, 2);

    CHECK(dq_bus_write32(&bus, DQ_DS_PALETTE_BASE, 0x11223344u));
    uint32_t word = 0;
    CHECK(dq_bus_read32(&bus, DQ_DS_PALETTE_BASE, &word));
    CHECK_EQ_INT(word, 0x11223344u);
    CHECK_EQ_INT(vram.palette[0], 0x44);
    CHECK_EQ_INT(vram.palette[3], 0x11);

    /* Halfword entries are how a palette is normally written. */
    CHECK(dq_bus_write16(&bus, DQ_DS_PALETTE_BASE + 0x20u, 0x7C1Fu));
    uint16_t half = 0;
    CHECK(dq_bus_read16(&bus, DQ_DS_PALETTE_BASE + 0x20u, &half));
    CHECK_EQ_INT(half, 0x7C1Fu);

    /* VRAM is a device, not RAM: an unaligned access faults instead of being
     * composed bytewise, as for any I/O region. */
    CHECK(!dq_bus_read32(&bus, DQ_DS_PALETTE_BASE + 1u, &word));
    CHECK(dq_bus_read16(&bus, DQ_DS_PALETTE_BASE + 2u, &half));
    CHECK_EQ_INT(half, 0x1122u);
    CHECK(vram.palette_writes >= 2u);
}

TEST_CASE(test_ds_vram_window_ends_at_the_store) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_vram vram;
    CHECK(attach_vram(&bus, ram, sizeof ram, &vram));

    /* A store is real memory. */
    CHECK(dq_bus_write32(&bus, DQ_DS_PALETTE_BASE + 0x10u, 0xAABBCCDDu));
    uint32_t word = 0;
    CHECK(dq_bus_read32(&bus, DQ_DS_PALETTE_BASE + 0x10u, &word));
    CHECK_EQ_INT(word, 0xAABBCCDDu);

    /* The DS mirrors the upper kilobyte, but nothing has shown the game needs
     * that window, so it is not modeled: the access faults rather than being
     * silently redirected into the store. */
    const uint32_t faults = bus.fault_count;
    CHECK(!dq_bus_read32(&bus, DQ_DS_PALETTE_BASE + DQ_DS_VRAM_BYTES + 0x10u,
                         &word));
    CHECK(!dq_bus_write32(&bus, DQ_DS_OAM_BASE + DQ_DS_VRAM_BYTES, 0u));
    CHECK_EQ_INT(bus.fault_count, faults + 2u);
}

TEST_CASE(test_ds_vram_devices_are_independent) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_vram vram;
    CHECK(attach_vram(&bus, ram, sizeof ram, &vram));

    CHECK(dq_bus_write32(&bus, DQ_DS_PALETTE_BASE, 0xDEADBEEFu));
    CHECK(dq_bus_write32(&bus, DQ_DS_OAM_BASE, 0x00000000u));
    uint32_t word = 0;
    CHECK(dq_bus_read32(&bus, DQ_DS_OAM_BASE, &word));
    CHECK_EQ_INT(word, 0u);
    CHECK(dq_bus_read32(&bus, DQ_DS_PALETTE_BASE, &word));
    CHECK_EQ_INT(word, 0xDEADBEEFu);
    CHECK_EQ_INT(vram.oam_writes, 1u);
    CHECK_EQ_INT(vram.palette_writes, 1u);
}

TEST_CASE(test_ds_vram_window_bounds) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_vram vram;
    CHECK(attach_vram(&bus, ram, sizeof ram, &vram));

    uint8_t byte = 0;
    uint32_t faults = bus.fault_count;
    CHECK(!dq_bus_read8(&bus, DQ_DS_PALETTE_BASE + DQ_DS_VRAM_WINDOW, &byte));
    CHECK(!dq_bus_read8(&bus, DQ_DS_OAM_BASE + DQ_DS_VRAM_WINDOW, &byte));
    CHECK(!dq_bus_read8(&bus, 0x06000000u, &byte)); /* LCDC VRAM: unmodeled */
    CHECK_EQ_INT(bus.fault_count, faults + 3u);

    /* The last mapped byte of each window is inside. */
    CHECK(dq_bus_write8(&bus, DQ_DS_PALETTE_BASE + DQ_DS_VRAM_WINDOW - 1u,
                        0x5Au));
    CHECK(dq_bus_read8(&bus, DQ_DS_PALETTE_BASE + DQ_DS_VRAM_BYTES - 1u, &byte));
    CHECK_EQ_INT(byte, 0x5Au);
    CHECK(dq_bus_write8(&bus, DQ_DS_OAM_BASE + DQ_DS_VRAM_WINDOW - 1u, 0xA5u));
    CHECK(dq_bus_read8(&bus, DQ_DS_OAM_BASE + DQ_DS_VRAM_BYTES - 1u, &byte));
    CHECK_EQ_INT(byte, 0xA5u);
}

TEST_CASE(test_ds_vram_attach_rejects_second_block) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_vram vram;
    dq_ds_vram other;
    CHECK(attach_vram(&bus, ram, sizeof ram, &vram));

    dq_ds_vram_init(&other);
    CHECK_EQ_INT(dq_ds_vram_attach(&other, &bus), 0);
    CHECK_EQ_INT(bus.io_count, (int)DQ_DS_VRAM_REGION_COUNT);
    CHECK_EQ_INT(dq_ds_vram_attach(NULL, &bus), 0);
    CHECK_EQ_INT(dq_ds_vram_attach(&vram, NULL), 0);
}

static uint32_t fixture_read(void *context, uint32_t address, unsigned width) {
    (void)context;
    (void)address;
    (void)width;
    return 0u;
}

/* CTR-247: on the console `dq_game_runtime_init` refused at its `vram` step
 * because the bus I/O table was already holding ds_io's 13 regions plus the
 * card and BIOS9 windows, leaving room for palette but not OAM. This pins the
 * device's own attach order: with those 15 regions present, both VRAM blocks
 * must still attach. */
TEST_CASE(test_ds_vram_attach_fits_the_device_budget) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_vram vram;
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));

    const unsigned before_vram = DQ_DS_IO_REGION_COUNT + 2u;
    for (unsigned i = 0; i < before_vram; ++i) {
        dq_bus_io_region region;
        memset(&region, 0, sizeof region);
        region.base = 0x04000000u + i * 0x100u;
        region.size = 4u;
        region.read = fixture_read;
        CHECK(dq_bus_attach_io(&bus, &region));
    }
    CHECK_EQ_INT(bus.io_count, (int)before_vram);

    dq_ds_vram_init(&vram);
    CHECK_EQ_INT(dq_ds_vram_attach(&vram, &bus), DQ_DS_VRAM_REGION_COUNT);
    CHECK_EQ_INT(bus.io_count,
                 (int)(before_vram + DQ_DS_VRAM_REGION_COUNT));
}

void test_ds_vram_all(void);
void test_ds_vram_all(void) {
    test_ds_vram_palette_storage();
    test_ds_vram_window_ends_at_the_store();
    test_ds_vram_devices_are_independent();
    test_ds_vram_window_bounds();
    test_ds_vram_attach_rejects_second_block();
    test_ds_vram_attach_fits_the_device_budget();
}
