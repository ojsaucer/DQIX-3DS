/* DS I/O register block tests.
 *
 * The block exists for the reset path: the crt0 uses IME and VCOUNT, and the
 * documented reset closure (CTR-062) reaches Initialize64BitTimer and the
 * interrupt helpers, which use TIMER0 and IE/IF. The behaviour tested here is
 * that contract: IME keeps one bit, VCOUNT reads zero and ignores writes,
 * TIMER0 stores its reload and control without ever ticking, IE stores its mask
 * without delivering, IF reads pin-zero and accepts write-1-to-clear
 * acknowledges, and every other offset in the 4 KiB window still faults
 * instead of reading back a fabricated zero.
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
    CHECK_EQ_INT(DQ_DS_IO_REGION_COUNT, 5);

    uint32_t word = 0xFFFFFFFFu;
    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IME, &word));
    CHECK_EQ_INT(word, 0u);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_VCOUNT, &half));
    CHECK_EQ_INT(half, 0u);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT, &half));
    CHECK_EQ_INT(half, 0u);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_CONTROL, &half));
    CHECK_EQ_INT(half, 0u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IE, &word));
    CHECK_EQ_INT(word, 0u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, 0u);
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

    /* Byte lanes: the upper bytes of a one-bit register read as zero, and a
     * write to them changes nothing. */
    uint8_t byte = 0xFFu;
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_IME + 1u, &byte));
    CHECK_EQ_INT(byte, 0u);
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IME + 2u, 0x80u));
    CHECK_EQ_INT(io.ime, 1u);

    /* A byte write to the low lane is the only way to set the bit directly. */
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IME, 0u));
    CHECK_EQ_INT(io.ime, 0u);
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IME, 1u));
    CHECK_EQ_INT(io.ime, 1u);

    /* The SDK's interrupt helpers guard with a 16-bit access at this base. */
    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_IME, &half));
    CHECK_EQ_INT(half, 1u);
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

TEST_CASE(test_ds_io_timer0_stores_reload_and_control) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    /* Initialize64BitTimer's sequence: control 0, counter 0, then
     * control = start|irq-on-overflow|prescale-64 = 0xC1. */
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_TIMER0_CONTROL, 0u));
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_TIMER0_COUNT, 0x1234u));
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_TIMER0_CONTROL, 0x00C1u));
    CHECK_EQ_INT(io.timer_reload, 0x1234u);
    CHECK_EQ_INT(io.timer_control, 0x00C1u);

    uint16_t half = 0u;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT, &half));
    CHECK_EQ_INT(half, 0x1234u);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_CONTROL, &half));
    CHECK_EQ_INT(half, 0x00C1u);

    /* No divider is modeled: the counter reads back the reload, so a started
     * timer never advances and can never overflow. */
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT, &half));
    CHECK_EQ_INT(half, 0x1234u);

    /* Both halfwords are one naturally aligned 32-bit block. */
    uint32_t word = 0u;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_TIMER0_COUNT, &word));
    CHECK_EQ_INT(word, 0x00C11234u);
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_TIMER0_COUNT, 0x00020077u));
    CHECK_EQ_INT(io.timer_reload, 0x0077u);
    CHECK_EQ_INT(io.timer_control, 0x0002u);

    /* An 8-bit lane touches only its own byte. */
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_TIMER0_CONTROL + 1u, 0x80u));
    CHECK_EQ_INT(io.timer_control, 0x8002u);
    CHECK_EQ_INT(io.timer_reload, 0x0077u);

    /* An unaligned halfword inside the block is still a fault. */
    const uint32_t faults = bus.fault_count;
    CHECK(!dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT + 1u, &half));
    CHECK_EQ_INT(bus.fault_count, faults + 1u);
}

TEST_CASE(test_ds_io_interrupt_masks_stored_but_never_fire) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    /* Nothing sets a pending flag, so IF always reads zero. */
    uint32_t word = 0xFFFFFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, 0u);

    /* EnableSpecificInterrupts ORs the mask into IE and reads it back. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IE, 8u));
    CHECK_EQ_INT(io.ie, 8u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IE, &word));
    CHECK_EQ_INT(word, 8u);
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IE + 1u, 0x80u));
    CHECK_EQ_INT(io.ie, 0x8008u);

    /* AcknowledgeSpecificInterrupts writes the mask to IF: a valid
     * write-1-to-clear of nothing. Accepted, counted, no fault. */
    const uint32_t faults = bus.fault_count;
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IF, 0x8008u));
    CHECK_EQ_INT(io.interrupt_acks, 1u);
    CHECK_EQ_INT(bus.fault_count, faults);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, 0u);

    /* The IE mask does not deliver anything: no handler ran, no fault. */
    CHECK_EQ_INT(bus.fault_count, faults);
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

    /* DISPCNT, DMA, sound, IPC, TIMER1+ and the gaps between the modeled
     * registers are not modeled: they must fault rather than read back zero, so
     * a missing device is visible as an address. */
    CHECK(!dq_bus_read32(&bus, 0x04000000u, &word)); /* DISPCNT */
    CHECK(!dq_bus_read32(&bus, 0x0400020Cu, &word)); /* gap: IME..IE */
    CHECK(!dq_bus_read16(&bus, 0x04000008u, &half));
    CHECK(!dq_bus_read32(&bus, 0x04000104u, &word)); /* TIMER1 */
    CHECK(!dq_bus_read32(&bus, 0x04000180u, &word)); /* IPCSYNC */
    CHECK(!dq_bus_read32(&bus, 0x04000218u, &word)); /* past IF */
    CHECK(!dq_bus_write32(&bus, 0x040000B0u, 0u));   /* DMA */
    CHECK(!dq_bus_read32(&bus, 0x04000400u, &word)); /* sound */
    CHECK(!dq_bus_read8(&bus, DQ_DS_IO_BASE + DQ_DS_IO_SIZE, &byte));
    /* Inside TIMER0's four bytes but not on a natural boundary. */
    CHECK(!dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT + 1u, &half));
    CHECK_EQ_INT(bus.fault_count, faults + 10u);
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
    test_ds_io_timer0_stores_reload_and_control();
    test_ds_io_interrupt_masks_stored_but_never_fire();
    test_ds_io_unmapped_offsets_fault();
    test_ds_io_attach_rejects_second_block();
}
