#include "harness.h"

#include "dqix3ds/memory.h"

#include <stdint.h>

#define RAM_BASE 0x02000000u
#define IO_BASE 0x04000000u

typedef struct {
    uint32_t value;
    uint32_t reads;
    uint32_t writes;
    uint32_t last_address;
    unsigned last_width;
} io_probe;

static uint32_t probe_read(void *context, uint32_t address, unsigned width) {
    io_probe *probe = (io_probe *)context;
    probe->reads++;
    probe->last_address = address;
    probe->last_width = width;
    return probe->value;
}

static void probe_write(void *context, uint32_t address, uint32_t value,
                        unsigned width) {
    io_probe *probe = (io_probe *)context;
    probe->writes++;
    probe->last_address = address;
    probe->last_width = width;
    probe->value = value;
}

TEST_CASE(test_bus_init_and_bounds) {
    uint8_t ram[64] = {0};
    dq_bus bus;
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));
    CHECK_EQ_INT(bus.ram_base, RAM_BASE);
    CHECK_EQ_INT(bus.ram_size, sizeof ram);
    CHECK_EQ_INT(bus.io_count, 0);
    CHECK_EQ_INT(bus.read_count, 0);
    CHECK_EQ_INT(bus.write_count, 0);
    CHECK_EQ_INT(bus.fault_count, 0);

    CHECK(!dq_bus_init(&bus, NULL, sizeof ram, RAM_BASE));
    CHECK_EQ_INT(bus.ram_size, 0);
    CHECK(!dq_bus_init(&bus, ram, 0, RAM_BASE));
    CHECK(!dq_bus_init(&bus, ram, sizeof ram, 0xFFFFFFF0u));

    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));
    uint8_t byte = 0xAA;
    CHECK(dq_bus_read8(&bus, RAM_BASE - 1u, &byte) == false);
    CHECK_EQ_INT(byte, 0xAA);
    CHECK(dq_bus_read8(&bus, RAM_BASE + sizeof ram, &byte) == false);
    CHECK_EQ_INT(byte, 0xAA);
    CHECK(dq_bus_read16(&bus, RAM_BASE + sizeof ram - 1u, NULL) == false);
    CHECK(dq_bus_read32(&bus, RAM_BASE + sizeof ram - 4u, NULL) == false);
    CHECK_EQ_INT(bus.fault_count, 4);

    CHECK(dq_bus_read8(&bus, RAM_BASE, &byte));
    CHECK_EQ_INT(byte, 0);
    CHECK_EQ_INT(bus.read_count, 5);
    CHECK_EQ_INT(bus.fault_count, 4);
    CHECK(dq_bus_write8(&bus, RAM_BASE + sizeof ram - 1u, 0x5A));
    CHECK_EQ_INT(ram[sizeof ram - 1u], 0x5A);
    CHECK_EQ_INT(bus.write_count, 1);
}

TEST_CASE(test_bus_endian_and_unaligned) {
    uint8_t ram[64];
    dq_bus bus;
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));

    CHECK(dq_bus_write32(&bus, RAM_BASE, 0x11223344u));
    CHECK_EQ_INT(ram[0], 0x44);
    CHECK_EQ_INT(ram[1], 0x33);
    CHECK_EQ_INT(ram[2], 0x22);
    CHECK_EQ_INT(ram[3], 0x11);

    uint8_t byte = 0;
    uint16_t half = 0;
    uint32_t word = 0;
    CHECK(dq_bus_read8(&bus, RAM_BASE, &byte));
    CHECK_EQ_INT(byte, 0x44);
    CHECK(dq_bus_read16(&bus, RAM_BASE + 1u, &half));
    CHECK_EQ_INT(half, 0x2233);
    CHECK(dq_bus_read32(&bus, RAM_BASE, &word));
    CHECK_EQ_INT(word, 0x11223344u);

    /* The bus is byte-lane little-endian and supports unaligned accesses. */
    CHECK(dq_bus_write32(&bus, RAM_BASE + 1u, 0x01020304u));
    CHECK_EQ_INT(ram[1], 0x04);
    CHECK_EQ_INT(ram[2], 0x03);
    CHECK_EQ_INT(ram[3], 0x02);
    CHECK_EQ_INT(ram[4], 0x01);
    CHECK(dq_bus_read32(&bus, RAM_BASE + 1u, &word));
    CHECK_EQ_INT(word, 0x01020304u);

    CHECK(dq_bus_write16(&bus, RAM_BASE + 3u, 0xBEEFu));
    CHECK_EQ_INT(ram[3], 0xEF);
    CHECK_EQ_INT(ram[4], 0xBE);
    CHECK(dq_bus_read16(&bus, RAM_BASE + 3u, &half));
    CHECK_EQ_INT(half, 0xBEEF);
}

TEST_CASE(test_bus_unaligned_mmio_faults) {
    uint8_t ram[16];
    dq_bus bus;
    io_probe probe = {.value = 0x12345678u};
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));
    dq_bus_io_region region = {
        .base = IO_BASE,
        .size = 16,
        .read = probe_read,
        .write = probe_write,
        .context = &probe,
    };
    CHECK(dq_bus_attach_io(&bus, &region));

    uint16_t half = 0;
    uint32_t word = 0;
    CHECK(!dq_bus_read16(&bus, IO_BASE + 1u, &half));
    CHECK(!dq_bus_write16(&bus, IO_BASE + 1u, 0x1234u));
    CHECK(!dq_bus_read32(&bus, IO_BASE + 2u, &word));
    CHECK(!dq_bus_write32(&bus, IO_BASE + 2u, 0x12345678u));
    CHECK_EQ_INT(probe.reads, 0);
    CHECK_EQ_INT(probe.writes, 0);
    CHECK_EQ_INT(bus.fault_count, 4);

    /* Aligned MMIO still reaches the callback with its original width. */
    CHECK(dq_bus_read32(&bus, IO_BASE + 4u, &word));
    CHECK_EQ_INT(word, 0x12345678u);
    CHECK_EQ_INT(probe.reads, 1);
    CHECK_EQ_INT(probe.last_width, 4);
}

TEST_CASE(test_bus_region_rejection) {
    uint8_t ram[64];
    io_probe probe = {0};
    dq_bus bus;
    dq_bus empty = {0};
    dq_bus_io_region before_init = {
        .base = IO_BASE,
        .size = 4,
        .read = probe_read,
        .context = &probe,
    };
    CHECK(!dq_bus_attach_io(&empty, &before_init));
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));

    dq_bus_io_region region = {
        .base = RAM_BASE + 16u,
        .size = 8,
        .read = probe_read,
        .write = probe_write,
        .context = &probe,
    };
    CHECK(!dq_bus_attach_io(&bus, &region));

    region.base = RAM_BASE + sizeof ram;
    region.size = 4;
    CHECK(dq_bus_attach_io(&bus, &region));
    CHECK_EQ_INT(bus.io_count, 1);

    dq_bus_io_region duplicate = region;
    CHECK(!dq_bus_attach_io(&bus, &duplicate));

    region.base = 0x04100000u;
    region.size = 0;
    CHECK(!dq_bus_attach_io(&bus, &region));
    region.size = 4;
    region.read = NULL;
    region.write = NULL;
    CHECK(!dq_bus_attach_io(&bus, &region));
    region.read = probe_read;
    region.base = 0xFFFFFFF0u;
    region.size = 0x20;
    CHECK(!dq_bus_attach_io(&bus, &region));

    /* The region table is bounded, not dynamically grown. */
    dq_bus full;
    CHECK(dq_bus_init(&full, ram, sizeof ram, RAM_BASE));
    for (unsigned i = 0; i < DQ_BUS_MAX_IO_REGIONS; i++) {
        dq_bus_io_region entry = {
            .base = IO_BASE + i * 0x10u,
            .size = 4,
            .read = probe_read,
            .context = &probe,
        };
        CHECK(dq_bus_attach_io(&full, &entry));
    }
    dq_bus_io_region overflow = {
        .base = IO_BASE + DQ_BUS_MAX_IO_REGIONS * 0x10u,
        .size = 4,
        .read = probe_read,
        .context = &probe,
    };
    CHECK(!dq_bus_attach_io(&full, &overflow));
    CHECK_EQ_INT(full.io_count, DQ_BUS_MAX_IO_REGIONS);
}

TEST_CASE(test_bus_mmio_callbacks) {
    uint8_t ram[16];
    dq_bus bus;
    io_probe probe = {.value = 0x12345678u};
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));

    dq_bus_io_region region = {
        .base = IO_BASE,
        .size = 16,
        .read = probe_read,
        .write = probe_write,
        .context = &probe,
    };
    CHECK(dq_bus_attach_io(&bus, &region));

    CHECK(dq_bus_write32(&bus, IO_BASE + 4u, 0xAABBCCDDu));
    CHECK_EQ_INT(probe.writes, 1);
    CHECK_EQ_INT(probe.last_address, IO_BASE + 4u);
    CHECK_EQ_INT(probe.last_width, 4);
    CHECK_EQ_INT(probe.value, 0xAABBCCDDu);

    uint16_t half = 0;
    CHECK(dq_bus_read16(&bus, IO_BASE + 4u, &half));
    CHECK_EQ_INT(half, 0xCCDDu);
    CHECK_EQ_INT(probe.reads, 1);
    CHECK_EQ_INT(probe.last_width, 2);

    uint8_t byte = 0;
    CHECK(dq_bus_read8(&bus, IO_BASE + 15u, &byte));
    CHECK_EQ_INT(byte, 0xDDu);
    CHECK_EQ_INT(probe.last_address, IO_BASE + 15u);

    /* An access may not split across the end of an IO region. */
    CHECK(!dq_bus_read16(&bus, IO_BASE + 15u, &half));
    CHECK(!dq_bus_write16(&bus, IO_BASE + 15u, 0x1234u));
    CHECK(!dq_bus_read8(&bus, IO_BASE + 16u, &byte));
    CHECK_EQ_INT(bus.fault_count, 3);

    /* Read-only regions reject writes and write-only regions reject reads. */
    io_probe other = {.value = 0xCAFEBABEu};
    dq_bus io_bus;
    CHECK(dq_bus_init(&io_bus, ram, sizeof ram, RAM_BASE));
    dq_bus_io_region read_only = {
        .base = IO_BASE,
        .size = 4,
        .read = probe_read,
        .context = &other,
    };
    CHECK(dq_bus_attach_io(&io_bus, &read_only));
    uint32_t full = 0;
    CHECK(dq_bus_read32(&io_bus, IO_BASE, &full));
    CHECK_EQ_INT(full, 0xCAFEBABEu);
    CHECK(!dq_bus_write32(&io_bus, IO_BASE, 1));
    CHECK_EQ_INT(io_bus.fault_count, 1);

    dq_bus write_bus;
    CHECK(dq_bus_init(&write_bus, ram, sizeof ram, RAM_BASE));
    dq_bus_io_region write_only = {
        .base = IO_BASE,
        .size = 4,
        .write = probe_write,
        .context = &other,
    };
    CHECK(dq_bus_attach_io(&write_bus, &write_only));
    CHECK(!dq_bus_read32(&write_bus, IO_BASE, &full));
    CHECK(dq_bus_write32(&write_bus, IO_BASE, 0x55u));
    CHECK_EQ_INT(write_bus.fault_count, 1);
}

TEST_CASE(test_bus_counters) {
    uint8_t ram[16] = {0};
    dq_bus bus;
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));
    uint8_t byte = 0;
    uint32_t word = 0;
    CHECK(dq_bus_read8(&bus, RAM_BASE, &byte));
    CHECK(dq_bus_read8(&bus, RAM_BASE + sizeof ram, &byte) == false);
    CHECK(dq_bus_write16(&bus, RAM_BASE, 0x1234u));
    CHECK(dq_bus_write32(&bus, RAM_BASE + sizeof ram - 2u, 1u) == false);
    CHECK_EQ_INT(bus.read_count, 2);
    CHECK_EQ_INT(bus.write_count, 2);
    CHECK_EQ_INT(bus.fault_count, 2);
    CHECK(dq_bus_read32(&bus, RAM_BASE, &word));
    CHECK_EQ_INT(word, 0x00001234u);
    CHECK_EQ_INT(bus.read_count, 3);
}

TEST_CASE(test_bus_ram_alias) {
    uint8_t ram[64];
    dq_bus bus;
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));

    /* The DS mirror shape: a second window onto the same bytes. */
    CHECK(dq_bus_attach_ram_alias(&bus, 0x02400000u, sizeof ram, 0u));
    CHECK_EQ_INT(bus.alias_count, 1);

    CHECK(dq_bus_write32(&bus, 0x02400010u, 0x11223344u));
    CHECK_EQ_INT(ram[0x10], 0x44);
    CHECK_EQ_INT(ram[0x13], 0x11);

    uint32_t word = 0;
    CHECK(dq_bus_read32(&bus, RAM_BASE + 0x10u, &word));
    CHECK_EQ_INT(word, 0x11223344u);

    CHECK(dq_bus_write8(&bus, RAM_BASE + 1u, 0x5A));
    uint8_t byte = 0;
    CHECK(dq_bus_read8(&bus, 0x02400001u, &byte));
    CHECK_EQ_INT(byte, 0x5A);

    /* Aliases are RAM: unaligned and byte-composed like the primary window. */
    CHECK(dq_bus_write32(&bus, 0x02400003u, 0x01020304u));
    CHECK(dq_bus_read32(&bus, RAM_BASE + 3u, &word));
    CHECK_EQ_INT(word, 0x01020304u);

    /* Past the end of the alias window faults, and changes nothing. */
    const uint32_t before = bus.fault_count;
    CHECK(!dq_bus_read8(&bus, 0x02400000u + sizeof ram, &byte));
    CHECK_EQ_INT(bus.fault_count, before + 1u);

    /* An alias may start part-way into RAM. */
    CHECK(dq_bus_attach_ram_alias(&bus, 0x02800000u, 16u, 32u));
    CHECK(dq_bus_write32(&bus, 0x02800000u, 0xAABBCCDDu));
    CHECK(dq_bus_read32(&bus, RAM_BASE + 32u, &word));
    CHECK_EQ_INT(word, 0xAABBCCDDu);
}

TEST_CASE(test_bus_ram_alias_rejection) {
    uint8_t ram[64];
    dq_bus bus;
    io_probe probe = {0};
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));

    CHECK(!dq_bus_attach_ram_alias(&bus, 0x02400000u, 0u, 0u));
    CHECK(!dq_bus_attach_ram_alias(&bus, 0x02400000u, sizeof ram, 1u));
    CHECK(!dq_bus_attach_ram_alias(&bus, RAM_BASE + 4u, 8u, 0u));
    CHECK(!dq_bus_attach_ram_alias(&bus, 0xFFFFFFF0u, 0x20u, 0u));
    CHECK_EQ_INT(bus.alias_count, 0);

    CHECK(dq_bus_attach_ram_alias(&bus, 0x02400000u, sizeof ram, 0u));
    CHECK(!dq_bus_attach_ram_alias(&bus, 0x02400020u, 8u, 0u));
    CHECK_EQ_INT(bus.alias_count, 1);

    /* IO regions and aliases reject each other in both orders. */
    dq_bus_io_region region = {
        .base = 0x02400000u,
        .size = 4u,
        .read = probe_read,
        .context = &probe,
    };
    CHECK(!dq_bus_attach_io(&bus, &region));
    region.base = 0x03000000u;
    CHECK(dq_bus_attach_io(&bus, &region));
    CHECK(!dq_bus_attach_ram_alias(&bus, 0x03000000u, 8u, 0u));

    /* The alias table is bounded, not dynamically grown. */
    dq_bus full;
    CHECK(dq_bus_init(&full, ram, sizeof ram, RAM_BASE));
    for (unsigned i = 0; i < DQ_BUS_MAX_RAM_ALIASES; i++) {
        CHECK(dq_bus_attach_ram_alias(&full, 0x02400000u + i * 0x1000u,
                                      sizeof ram, 0u));
    }
    CHECK(!dq_bus_attach_ram_alias(&full,
                                   0x02400000u + DQ_BUS_MAX_RAM_ALIASES * 0x1000u,
                                   sizeof ram, 0u));
    CHECK_EQ_INT(full.alias_count, (int)DQ_BUS_MAX_RAM_ALIASES);
}

/* The ITCM: a window with its own bytes, never a view of main RAM. */
TEST_CASE(test_bus_ram_window) {
    uint8_t ram[64] = {0};
    uint8_t itcm[32] = {0};
    dq_bus bus;
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));
    CHECK(dq_bus_attach_ram_window(&bus, itcm, sizeof itcm, 0x01FF8000u));
    CHECK_EQ_INT(bus.window_count, 1);

    /* A write lands in the window's own store, not in main RAM. */
    CHECK(dq_bus_write8(&bus, 0x01FF8004u, 0x5Au));
    CHECK_EQ_INT(itcm[4], 0x5A);
    CHECK_EQ_INT(ram[4], 0);
    uint8_t byte = 0;
    CHECK(dq_bus_read8(&bus, 0x01FF8004u, &byte));
    CHECK_EQ_INT(byte, 0x5A);

    /* Byte lanes and unaligned accesses compose exactly as on main RAM. */
    CHECK(dq_bus_write32(&bus, 0x01FF8011u, 0x11223344u));
    CHECK_EQ_INT(itcm[0x11], 0x44);
    CHECK_EQ_INT(itcm[0x14], 0x11);
    uint16_t half = 0;
    CHECK(dq_bus_read16(&bus, 0x01FF8013u, &half));
    CHECK_EQ_INT(half, 0x1122);

    /* Outside every window stays a named fault that changes nothing. */
    CHECK(!dq_bus_write8(&bus, 0x01FF7FFFu, 0xFFu));
    CHECK(!dq_bus_read8(&bus, 0x01FF801Fu + 1u + 0x20u, &byte));
}

TEST_CASE(test_bus_ram_window_rejection) {
    uint8_t ram[64] = {0};
    uint8_t itcm[32] = {0};
    uint8_t other[16] = {0};
    dq_bus bus;
    CHECK(dq_bus_init(&bus, ram, sizeof ram, RAM_BASE));
    CHECK(!dq_bus_attach_ram_window(&bus, NULL, sizeof itcm, 0x01FF8000u));
    CHECK(!dq_bus_attach_ram_window(&bus, itcm, 0u, 0x01FF8000u));
    CHECK(!dq_bus_attach_ram_window(&bus, itcm, sizeof itcm, RAM_BASE + 4u));
    CHECK(dq_bus_attach_ram_window(&bus, itcm, sizeof itcm, 0x01FF8000u));
    CHECK(!dq_bus_attach_ram_window(&bus, other, sizeof other, 0x01FF8000u));
    CHECK(!dq_bus_attach_ram_window(&bus, other, sizeof other,
                                     0x01FF8000u + sizeof itcm - 8u));
    CHECK(!dq_bus_attach_ram_alias(&bus, 0x01FF8000u + 8u, 8u, 0u));
    CHECK(dq_bus_attach_ram_alias(&bus, 0x02400000u, sizeof ram, 0u));
    CHECK(!dq_bus_attach_ram_alias(&bus, 0x01FF8000u + 8u, 8u, 0u));
    CHECK(!dq_bus_attach_ram_alias(&bus, 0x01FF8000u, sizeof itcm, 0u));

    /* The window table is bounded, not dynamically grown. */
    dq_bus full;
    CHECK(dq_bus_init(&full, ram, sizeof ram, RAM_BASE));
    for (unsigned i = 0; i < DQ_BUS_MAX_RAM_WINDOWS; i++) {
        CHECK(dq_bus_attach_ram_window(&full, itcm, 16u,
                                       0x01FF8000u + i * 0x20u));
    }
    CHECK(!dq_bus_attach_ram_window(
        &full, other, sizeof other,
        0x01FF8000u + DQ_BUS_MAX_RAM_WINDOWS * 0x20u));
    CHECK_EQ_INT(full.window_count, (int)DQ_BUS_MAX_RAM_WINDOWS);
}

void test_memory_all(void);
void test_memory_all(void) {
    test_bus_init_and_bounds();
    test_bus_endian_and_unaligned();
    test_bus_unaligned_mmio_faults();
    test_bus_region_rejection();
    test_bus_mmio_callbacks();
    test_bus_counters();
    test_bus_ram_alias();
    test_bus_ram_alias_rejection();
    test_bus_ram_window();
    test_bus_ram_window_rejection();
}
