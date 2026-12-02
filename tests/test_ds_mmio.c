/* DS I/O register block tests.
 *
 * The block exists for the reset path, but the behaviour tested here is the
 * register contract: which offsets are mapped, how widths and byte lanes
 * behave, and that everything else in the 4 KiB window still faults instead of
 * reading back a fabricated zero.
 */
#include "harness.h"

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/memory.h"

#include <stdint.h>

#define RAM_BASE 0x02000000u

static bool attach_block(dq_bus *bus, uint8_t *ram, size_t size, dq_ds_io *io) {
    if (!dq_bus_init(bus, ram, size, RAM_BASE)) {
        return false;
    }
    dq_ds_io_init(io);
    return dq_ds_io_attach(io, bus) == DQ_DS_IO_REGION_COUNT;
}

TEST_CASE(test_ds_io_reset_values) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));
    CHECK_EQ_INT(bus.io_count, (int)DQ_DS_IO_REGION_COUNT);

    uint32_t word = 0xFFFFFFFFu;
    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IME, &word));
    CHECK_EQ_INT(word, 0u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IE, &word));
    CHECK_EQ_INT(word, 0u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, 0u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DISPCNT, &word));
    CHECK_EQ_INT(word, 0u);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DISPSTAT, &half));
    CHECK_EQ_INT(half, 0u);
    CHECK_EQ_INT(bus.fault_count, 0);
}

TEST_CASE(test_ds_io_ime_masks_to_bit_zero) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    /* What the crt0 actually writes: the full 0x04000000 literal. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IME, 0x04000000u));
    CHECK_EQ_INT(io.ime, 0u);
    uint32_t word = 0xFFFFFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IME, &word));
    CHECK_EQ_INT(word, 0u);

    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IME, 0xFFFFFFFFu));
    CHECK_EQ_INT(io.ime, 1u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IME, &word));
    CHECK_EQ_INT(word, 1u);

    /* Byte lanes: the high bytes of a one-bit register read as zero. */
    uint8_t byte = 0xFFu;
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_IME + 1u, &byte));
    CHECK_EQ_INT(byte, 0u);
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IME + 2u, 0x80u));
    CHECK_EQ_INT(io.ime, 1u);
}

TEST_CASE(test_ds_io_vcount_reads_zero_and_ignores_writes) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    /* The startup's wait loop: ldrh/cmp/bne exits on the first poll. */
    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_VCOUNT, &half));
    CHECK_EQ_INT(half, 0u);

    /* A write is defined as ignored by hardware: accepted, counted, no fault. */
    const uint32_t faults = bus.fault_count;
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_VCOUNT, 191u));
    CHECK_EQ_INT(io.ignored_writes, 1u);
    CHECK_EQ_INT(bus.fault_count, faults);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_VCOUNT, &half));
    CHECK_EQ_INT(half, 0u);
    CHECK(io.reads >= 2u);
}

TEST_CASE(test_ds_io_if_acknowledges_written_bits) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IE, 0x0000A000u));
    uint32_t word = 0u;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IE, &word));
    CHECK_EQ_INT(word, 0x0000A000u);

    /* IF bits are raised by hardware events and only cleared by writing ones,
     * so a write can never set one. Seed it as a device would. */
    io.if_ = 0x0000000Fu;
    uint32_t word16 = 0;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word16));
    CHECK_EQ_INT(word16, 0x0000000Fu);
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IF, 0x00000005u));
    CHECK_EQ_INT(io.if_, 0x0000000Au);
    /* A halfword acknowledge clears only the bits it names. */
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_IF + 2u, 0xFFFFu));
    CHECK_EQ_INT(io.if_, 0x0000000Au);
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IF, 0x0000FFFFu));
    CHECK_EQ_INT(io.if_, 0u);
}

TEST_CASE(test_ds_io_dispcnt_byte_lanes) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DISPCNT, 0x01000304u));
    CHECK_EQ_INT(io.dispcnt, 0x01000304u);

    /* A byte write to +1 replaces only bits 8-15. */
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_DISPCNT + 1u, 0xABu));
    CHECK_EQ_INT(io.dispcnt, 0x0100AB04u);

    /* A halfword write to +2 replaces only bits 16-31. */
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_DISPCNT + 2u, 0x1234u));
    CHECK_EQ_INT(io.dispcnt, 0x1234AB04u);

    uint8_t byte = 0;
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_DISPCNT + 1u, &byte));
    CHECK_EQ_INT(byte, 0xABu);
    uint16_t half = 0;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DISPCNT + 2u, &half));
    CHECK_EQ_INT(half, 0x1234u);

    CHECK(dq_bus_write16(&bus, DQ_DS_REG_DISPSTAT, 0x0008u));
    CHECK_EQ_INT(io.dispstat, 0x0008u);
}

TEST_CASE(test_ds_io_unmapped_offsets_fault) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    uint32_t word = 0;
    uint16_t half = 0;
    uint8_t byte = 0;
    const uint32_t faults = bus.fault_count;

    /* Timers, DMA, sound and IPC are not modeled: they must fault rather than
     * read back zero, so a missing device is visible. */
    CHECK(!dq_bus_read32(&bus, 0x04000100u, &word));
    CHECK(!dq_bus_write32(&bus, 0x040000B0u, 0u));
    CHECK(!dq_bus_read16(&bus, 0x04000008u, &half));
    CHECK(!dq_bus_read32(&bus, 0x0400020Cu, &word));
    CHECK(!dq_bus_read8(&bus, DQ_DS_IO_BASE + DQ_DS_IO_SIZE, &byte));
    /* Inside DISPCNT's four bytes but not on a natural boundary. */
    CHECK(!dq_bus_read16(&bus, DQ_DS_REG_DISPCNT + 1u, &half));
    CHECK_EQ_INT(bus.fault_count, faults + 6u);
}

TEST_CASE(test_ds_io_attach_rejects_second_block) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    dq_ds_io other;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    dq_ds_io_init(&other);
    CHECK_EQ_INT(dq_ds_io_attach(&other, &bus), 0);
    CHECK_EQ_INT(bus.io_count, (int)DQ_DS_IO_REGION_COUNT);
    CHECK_EQ_INT(dq_ds_io_attach(NULL, &bus), 0);
    CHECK_EQ_INT(dq_ds_io_attach(&io, NULL), 0);
}

void test_ds_mmio_all(void);
void test_ds_mmio_all(void) {
    test_ds_io_reset_values();
    test_ds_io_ime_masks_to_bit_zero();
    test_ds_io_vcount_reads_zero_and_ignores_writes();
    test_ds_io_if_acknowledges_written_bits();
    test_ds_io_dispcnt_byte_lanes();
    test_ds_io_unmapped_offsets_fault();
    test_ds_io_attach_rejects_second_block();
}
