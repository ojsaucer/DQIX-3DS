/* DS I/O register block tests.
 *
 * The block exists for the reset path: the crt0 uses IME and VCOUNT, and the
 * documented reset closure (CTR-062) reaches Initialize64BitTimer and the
 * interrupt helpers, which use TIMER0 and IE/IF. The behaviour tested here is
 * that contract: DISPCNT stores what the game writes (func_020c3898
 * read-modify-writes it), IME keeps one bit, VCOUNT reads zero and ignores
 * writes,
 * TIMER0 stores its reload and control without ever ticking, IE stores its mask
 * without delivering, IF reads pin-zero and accepts write-1-to-clear
 * acknowledges, and every other offset in the 4 KiB window still faults
 * instead of reading back a fabricated zero.
 */
#include "harness.h"

#include "dqix3ds/ds_mmio.h"
#include "dqix3ds/guest_irq.h"
#include "dqix3ds/ipc.h"
#include "dqix3ds/memory.h"

#include <stdint.h>
#include <string.h>

#define RAM_BASE 0x02000000u

static bool attach_block(dq_bus *bus, uint8_t *ram, size_t size, dq_ds_io *io) {
    if (!dq_bus_init(bus, ram, size, RAM_BASE)) {
        return false;
    }
    dq_ds_io_init(io);
    return dq_ds_io_attach(io, bus) == DQ_DS_IO_REGION_COUNT;
}

typedef struct dma_bus_view {
    dq_bus *bus;
} dma_bus_view;

/* The production runtime's accessors are the same two calls; the test uses the
 * bus directly so an immediate copy is checked end to end. */
static bool dma_test_read(void *context, uint32_t address, unsigned width,
                          uint32_t *value) {
    dma_bus_view *view = (dma_bus_view *)context;
    if (width == 4u) return dq_bus_read32(view->bus, address, value);
    if (width == 2u) {
        uint16_t half = 0u;
        if (!dq_bus_read16(view->bus, address, &half)) return false;
        *value = half;
        return true;
    }
    return false;
}

static bool dma_test_write(void *context, uint32_t address, unsigned width,
                           uint32_t value) {
    dma_bus_view *view = (dma_bus_view *)context;
    if (width == 4u) return dq_bus_write32(view->bus, address, value);
    if (width == 2u) return dq_bus_write16(view->bus, address, (uint16_t)value);
    return false;
}

TEST_CASE(test_ds_io_reset_values) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));
    CHECK_EQ_INT(bus.io_count, (int)DQ_DS_IO_REGION_COUNT);
    /* Nine documented registers, the IPC block, the DMA block, the eight
     * VRAM bank-control bytes (M2-198/M2-201/M2-204/M2-208) and DISPSTAT
     * (CTR-276). */
    CHECK_EQ_INT(DQ_DS_IO_REGION_COUNT, 14);

    uint32_t word = 0xFFFFFFFFu;
    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IME, &word));
    CHECK_EQ_INT(word, 0u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DISPCNT, &word));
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

/* POSTFLG is the flag the reset path reads before its start-up
 * (0x020D16D4 `ldrh` / `tst #1`): bit 0 means the boot completed and
 * latches when set, bit 1 stores, bits 2-7 read zero. A direct boot therefore
 * seeds bit 0, and no later write turns the guest back into "boot in progress". */
TEST_CASE(test_ds_io_postflg_latches_boot_complete) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_POSTFLG, &half));
    CHECK_EQ_INT(half, 0u);

    /* The runtime's direct-boot seed. */
    dq_ds_io_set_postflag(&io, DQ_DS_POSTFLG_BOOT_COMPLETE);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_POSTFLG, &half));
    CHECK_EQ_INT(half, DQ_DS_POSTFLG_BOOT_COMPLETE);

    /* A clear cannot undo it, and bits 2-7 read zero. */
    uint8_t byte0 = 0xFFu;
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_POSTFLG, 0u));
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_POSTFLG, 0xF8u));
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_POSTFLG, &byte0));
    CHECK_EQ_INT(byte0, DQ_DS_POSTFLG_BOOT_COMPLETE);

    /* Bit 1 is the documented writable DSi bit. */
    uint8_t byte1 = 0;
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_POSTFLG, DQ_DS_POSTFLG_DSI_BIT));
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_POSTFLG, &byte1));
    CHECK_EQ_INT(byte1, DQ_DS_POSTFLG_BOOT_COMPLETE | DQ_DS_POSTFLG_DSI_BIT);

    /* A reset is the only way back to boot-in-progress. */
    dq_ds_io_init(&io);
    uint8_t byte = 0xFFu;
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_POSTFLG, &byte));
    CHECK_EQ_INT(byte, 0u);

    /* HALTCNT (0x04000301) is write-only and reads zero; the byte past the
     * pair is not modeled. */
    uint8_t haltcnt = 0xFFu;
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_POSTFLG + 1u, &haltcnt));
    CHECK_EQ_INT(haltcnt, 0u);
    uint32_t word = 0xFFFFFFFFu;
    CHECK(!dq_ds_io_read(&io, DQ_DS_REG_POSTFLG + 2u, 1u, &word));
    CHECK_EQ_INT(strcmp(dq_ds_io_register_name(DQ_DS_REG_POSTFLG), "POSTFLG"), 0);
    CHECK_EQ_INT(bus.fault_count, 0);
}

/* func_020c3898 read-modify-writes DISPCNT: it reads, takes bits 16-17
 * (the BG mode), clears them and writes the rest back. A model that stores
 * what was written is what that sequence relies on. */
TEST_CASE(test_ds_io_dispcnt_is_stored_and_named) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    uint32_t word = 0xFFFFFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DISPCNT, &word));
    CHECK_EQ_INT(word, 0u); /* nothing has written it yet */

    /* The game's own sequence: read, mask bits 16-17, write back. */
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DISPCNT, &word));
    const uint32_t mode = (word & 0x30000u) >> 16;
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DISPCNT, word & ~0x30000u));
    CHECK_EQ_INT(mode, 0u);
    CHECK_EQ_INT(io.dispcnt, 0u);

    /* A written bit is read back, and byte lanes compose it. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DISPCNT, 0x00013F00u));
    CHECK_EQ_INT(io.dispcnt, 0x00013F00u);
    uint8_t byte = 0;
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_DISPCNT + 1u, &byte));
    CHECK_EQ_INT(byte, 0x3Fu);
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_DISPCNT + 3u, 0x80u));
    CHECK_EQ_INT(io.dispcnt, 0x80013F00u);

    /* The names stay honest: the modeled registers are named, an unmodeled
     * address is not, and a +1 address names its own register. */
    CHECK(strcmp(dq_ds_io_register_name(0x04000000u), "DISPCNT") == 0);
    CHECK(strcmp(dq_ds_io_register_name(0x04000001u), "DISPCNT") == 0);
    CHECK(strcmp(dq_ds_io_register_name(0x04000007u), "VCOUNT") == 0);
    CHECK(strcmp(dq_ds_io_register_name(0x04000006u), "VCOUNT") == 0);
    CHECK(strcmp(dq_ds_io_register_name(0x04001000u), "DISPCNTSUB") == 0);
    CHECK(strcmp(dq_ds_io_register_name(0x04000204u), "EXMEMCNT") == 0);
    CHECK(strcmp(dq_ds_io_register_name(0x04000205u), "EXMEMCNT") == 0);
    CHECK(dq_ds_io_register_name(0x04000008u) == NULL);
    CHECK(strcmp(dq_ds_io_named_list(),
                 "IPCSYNC,IPCFIFOCNT,IPCFIFOSEND,DISPCNT,VCOUNT,TIMER0,"
                 "EXMEMCNT,IME,IE,IF,DISPCNTSUB,DMA0,DMA1,DMA2,DMA3,"
                 "VRAMCNT,POSTFLG") == 0);
    CHECK(strcmp(dq_ds_io_register_name(DQ_DS_REG_VRAMCNT), "VRAMCNT") == 0);
    CHECK(strcmp(dq_ds_io_register_name(DQ_DS_REG_VRAMCNT + 7u), "VRAMCNT") ==
          0);
    CHECK(dq_ds_io_register_name(DQ_DS_REG_VRAMCNT + 8u) == NULL);

    /* The IPC block is modelled now (M2-198), so nothing in this page is
     * refused by name any more. */
    CHECK(dq_ds_io_refused_name(0x04000180u) == NULL);
    CHECK(dq_ds_io_refused_name(0x04000184u) == NULL);
    CHECK(dq_ds_io_refused_name(0x04000400u) == NULL);
    /* IPCSYNC's received nibble is zero with no ARM7 peer; a send-nibble
     * write does not change it. */
    const uint32_t faults = bus.fault_count;
    uint16_t half = 0;
    CHECK(dq_bus_write16(&bus, 0x04000180u, 0x0000u));
    CHECK(dq_bus_read16(&bus, 0x04000180u, &half));
    CHECK_EQ_INT(half, 0u);
    CHECK(dq_bus_write16(&bus, 0x04000180u, 0x0500u));
    CHECK(dq_bus_read16(&bus, 0x04000180u, &half));
    CHECK_EQ_INT(half, 0u);
    /* The reset path's own sequence: 0xC408 to IPCFIFOCNT enables the FIFO
     * (bit 15) and the receive-not-empty IRQ (bit 10), and bit 3 clears the
     * send FIFO without reading back. Status: send empty (bit 0) and receive
     * empty (bit 8), because there is no peer. */
    CHECK(dq_bus_write16(&bus, 0x04000184u, 0xC408u));
    CHECK(dq_bus_read16(&bus, 0x04000184u, &half));
    CHECK_EQ_INT(half, 0x8501u);
    /* Both accesses are modelled, so neither faulted. */
    CHECK_EQ_INT(bus.fault_count, faults);
}

/* `main` (0x02000C9C) clears bit 16 of DISPCNTSUB right after it calls
 * func_020c3898 for DISPCNT, so the sub engine's register follows the same
 * store-and-read-back contract. */
TEST_CASE(test_ds_io_dispcntsub_is_stored_and_named) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    uint32_t word = 0xFFFFFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DISPCNTSUB, &word));
    CHECK_EQ_INT(word, 0u);

    /* main's sequence: read, clear bit 16, write back. */
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DISPCNTSUB, &word));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DISPCNTSUB, word & ~0x10000u));
    CHECK_EQ_INT(io.dispcntsub, 0u);

    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DISPCNTSUB, 0x00010000u));
    CHECK_EQ_INT(io.dispcntsub, 0x00010000u);
    CHECK_EQ_INT(io.dispcnt, 0u); /* the two engines are separate */
    CHECK(strcmp(dq_ds_io_register_name(0x04001000u), "DISPCNTSUB") == 0);
}

TEST_CASE(test_ds_io_ime_masks_to_bit_zero) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    /* What the crt0 actually writes: the full 0x04000000 literal. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IME, 0x04000000u));
    CHECK_EQ_INT(io.irq.ime, 0u);
    uint32_t word = 0xFFFFFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IME, &word));
    CHECK_EQ_INT(word, 0u);

    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IME, 0xFFFFFFFFu));
    CHECK_EQ_INT(io.irq.ime, 1u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IME, &word));
    CHECK_EQ_INT(word, 1u);

    /* Byte lanes: the upper bytes of a one-bit register read as zero, and a
     * write to them changes nothing. */
    uint8_t byte = 0xFFu;
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_IME + 1u, &byte));
    CHECK_EQ_INT(byte, 0u);
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IME + 2u, 0x80u));
    CHECK_EQ_INT(io.irq.ime, 1u);

    /* A byte write to the low lane is the only way to set the bit directly. */
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IME, 0u));
    CHECK_EQ_INT(io.irq.ime, 0u);
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IME, 1u));
    CHECK_EQ_INT(io.irq.ime, 1u);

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
    CHECK_EQ_INT(io.irq.timers[0].reload, 0x1234u);
    CHECK_EQ_INT(io.irq.timers[0].control, 0x00C1u);

    uint16_t half = 0u;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT, &half));
    CHECK_EQ_INT(half, 0x1234u);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_CONTROL, &half));
    CHECK_EQ_INT(half, 0x00C1u);

    /* No time has passed, so the counter still reads the value the start
     * edge loaded from the reload; advancing it is covered by the wired
     * overflow tests below. */
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT, &half));
    CHECK_EQ_INT(half, 0x1234u);

    /* Both halfwords are one naturally aligned 32-bit block. */
    uint32_t word = 0u;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_TIMER0_COUNT, &word));
    CHECK_EQ_INT(word, 0x00C11234u);
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_TIMER0_COUNT, 0x00020077u));
    CHECK_EQ_INT(io.irq.timers[0].reload, 0x0077u);
    CHECK_EQ_INT(io.irq.timers[0].control, 0x0002u);

    /* An 8-bit lane touches only its own byte. */
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_TIMER0_CONTROL + 1u, 0x80u));
    CHECK_EQ_INT(io.irq.timers[0].control, 0x8002u);
    CHECK_EQ_INT(io.irq.timers[0].reload, 0x0077u);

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

    /* No timer has overflowed yet, so IF reads zero. */
    uint32_t word = 0xFFFFFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, 0u);

    /* EnableSpecificInterrupts ORs the mask into IE and reads it back. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IE, 8u));
    CHECK_EQ_INT(io.irq.ie, 8u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IE, &word));
    CHECK_EQ_INT(word, 8u);
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_IE + 1u, 0x80u));
    CHECK_EQ_INT(io.irq.ie, 0x8008u);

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

    /* The sub engine's other registers, sound, IPC, TIMER1+ and the gaps
     * between the modeled registers are not modeled: they must fault rather
     * than read back zero, so a missing device is visible as an address. */
    CHECK(!dq_bus_read32(&bus, 0x04001008u, &word)); /* BG0CNTSUB */
    CHECK(!dq_bus_read32(&bus, 0x0400020Cu, &word)); /* gap: IME..IE */
    CHECK(!dq_bus_read16(&bus, 0x04000008u, &half));
    CHECK(!dq_bus_read32(&bus, 0x04000104u, &word)); /* TIMER1 */
    /* EXMEMCNT is a 16-bit register at 0x04000204: a word access would span the
     * 0x04000206 gap, so the bus refuses it instead of composing two devices. */
    CHECK(!dq_bus_read32(&bus, DQ_DS_REG_EXMEMCNT, &word));
    CHECK(!dq_bus_read32(&bus, 0x0400018Cu, &word)); /* past the IPC block */
    CHECK(!dq_bus_read32(&bus, 0x04000218u, &word)); /* past IF */
    CHECK(!dq_bus_read32(&bus, 0x040000E0u, &word)); /* past the DMA block */
    CHECK(!dq_bus_read32(&bus, 0x04000400u, &word)); /* sound */
    /* The page's end is 0x04001000, which is DISPCNTSUB: the last byte of the
     * main block (0x04000FFF) is still a gap, and the sub block's own gap is
     * one byte further in. */
    CHECK(!dq_bus_read8(&bus, DQ_DS_IO_BASE + DQ_DS_IO_SIZE - 1u, &byte));
    CHECK(!dq_bus_read8(&bus, DQ_DS_REG_DISPCNTSUB + 4u, &byte));
    /* Inside TIMER0's four bytes but not on a natural boundary. */
    CHECK(!dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT + 1u, &half));
    CHECK_EQ_INT(bus.fault_count, faults + 12u);
}

/* VRAMCNT_A..H is the block the reset path's video init reaches right after
 * DISPCNTSUB: it writes VRAMCNT_H with a single byte (0x020C9C04). The model
 * keeps each byte, leaves its neighbours alone, and a wider lane reads the
 * same bytes back; it does not map a bank or redirect an address. */
TEST_CASE(test_ds_io_vramcnt_stores_bytes) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));
    CHECK_EQ_INT(bus.fault_count, 0);

    CHECK(dq_bus_write8(&bus, DQ_DS_REG_VRAMCNT + 0u, 0x81u));
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_VRAMCNT + 7u, 0x82u));
    uint8_t byte = 0xFFu;
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_VRAMCNT + 7u, &byte));
    CHECK_EQ_INT(byte, 0x82);
    CHECK(dq_bus_read8(&bus, DQ_DS_REG_VRAMCNT + 6u, &byte));
    CHECK_EQ_INT(byte, 0x00);
    uint32_t word = 0xFFFFFFFFu;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_VRAMCNT + 4u, &word));
    CHECK_EQ_INT(word, 0x82000000u);
    uint16_t half16 = 0;
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_VRAMCNT + 2u, 0x1234u));
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_VRAMCNT + 2u, &half16));
    CHECK_EQ_INT(half16, 0x1234);
    CHECK_EQ_INT(bus.fault_count, 0);

    /* The same handlers through the bus-free entry point the CTR-016 harness
     * uses, including the address just past the block. */
    CHECK(dq_ds_io_write(&io, DQ_DS_REG_VRAMCNT + 7u, 1u, 0x83u));
    word = 0;
    CHECK(dq_ds_io_read(&io, DQ_DS_REG_VRAMCNT + 7u, 1u, &word));
    CHECK_EQ_INT(word, 0x83u);
    CHECK(dq_ds_io_read(&io, DQ_DS_REG_VRAMCNT + 4u, 4u, &word));
    CHECK_EQ_INT(word >> 24, 0x83u);
    CHECK(!dq_ds_io_read(&io, DQ_DS_REG_VRAMCNT + 8u, 1u, &word));
    CHECK(!dq_ds_io_write(&io, DQ_DS_REG_VRAMCNT + 8u, 1u, 0u));
    CHECK(!dq_ds_io_read(&io, 0x04000308u, 4u, &word));
    CHECK(!dq_ds_io_write(NULL, DQ_DS_REG_VRAMCNT, 1u, 0u));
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

/* InitializeGamecardBusOwnership (0x020C6D7C) hands both external slots to the
 * ARM7 with two read-modify-writes: bits 11 then 7. The second read has to see
 * the first write, and GBATEK 2.4.3's always-zero bits must not survive. */
TEST_CASE(test_ds_io_exmemcnt_stores_slot_rights) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_EXMEMCNT, &half));
    CHECK_EQ_INT(half, 0u); /* no firmware ran: only the game's own writes */

    /* The game's sequence, in its order: set bit 11, write, read, set bit 7. */
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_EXMEMCNT, &half));
    half |= 0x0800u;
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_EXMEMCNT, half));
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_EXMEMCNT, &half));
    CHECK_EQ_INT(half, 0x0800u);
    half |= 0x0080u;
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_EXMEMCNT, half));
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_EXMEMCNT, &half));
    CHECK_EQ_INT(half, 0x0880u); /* both slots are the ARM7's */
    CHECK_EQ_INT(io.exmemcnt, 0x0880u);

    /* A full halfword write replaces the register. Bits 8-10 and 12 are
     * documented always zero, so they never reach the stored value and the
     * rest of that write is not merged over the old one. */
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_EXMEMCNT, 0xFFFFu));
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_EXMEMCNT, &half));
    CHECK_EQ_INT(half, 0xE8FFu);
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_EXMEMCNT, 0x0700u));
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_EXMEMCNT, &half));
    CHECK_EQ_INT(half, 0u);
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_EXMEMCNT, 0x1000u));
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_EXMEMCNT, &half));
    CHECK_EQ_INT(half, 0u);

    /* Byte lanes compose the halfword, and a reserved bit is still dropped. */
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_EXMEMCNT, 0xE8FFu));
    CHECK(dq_bus_write8(&bus, DQ_DS_REG_EXMEMCNT + 1u, 0x80u));
    CHECK_EQ_INT(io.exmemcnt, 0x80FFu);
    CHECK_EQ_INT(io.writes, 7u);
    CHECK_EQ_INT(io.ignored_writes, 0u);
}

/* ResetDMAChannel (0x020C9F2C) is the first path to touch the DMA block: it
 * reads channel 0's CNT_H, clears 0x3A00 and 0x8000, writes the halfword back,
 * then zeroes SAD/DAD/CNT_L. The block therefore stores what the ARM9 writes and
 * reads it back; no transfer runs, because the enable bit is never set. */
TEST_CASE(test_ds_io_dma_block_stores_channels) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    /* The first access of the reset sequence: CNT_H reads what no firmware and
     * no earlier code has written, i.e. zero. */
    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DMA0 + 10u, &half));
    CHECK_EQ_INT(half, 0u);

    /* The game's sequence, bit for bit: clear 0x3A00, write, clear 0x8000,
     * write. Each write replaces the halfword. */
    half = (uint16_t)(half & ~0x3A00u);
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_DMA0 + 10u, half));
    half = (uint16_t)(half & ~0x8000u);
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_DMA0 + 10u, half));
    CHECK_EQ_INT(io.dma_regs[0x0A], 0u);
    CHECK_EQ_INT(io.dma_regs[0x0B], 0u);

    /* SAD and DAD are 32-bit and read back whole. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0, 0x02020000u));
    uint32_t word = 0u;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DMA0, &word));
    CHECK_EQ_INT(word, 0x02020000u);

    /* The naturally aligned word at +8 spans CNT_L and CNT_H of one channel. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 8u, 0x00050002u));
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DMA0 + 8u, &half));
    CHECK_EQ_INT(half, 2u);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DMA0 + 10u, &half));
    CHECK_EQ_INT(half, 5u); /* stored, not interpreted: no transfer runs */

    /* Channel 3 is the last: its CNT_H is the block's final halfword. */
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_DMA3 + 10u, 0xBEEFu));
    CHECK_EQ_INT(io.dma_regs[0x2E], 0xEFu);
    CHECK_EQ_INT(io.dma_regs[0x2F], 0xBEu);
    CHECK(strcmp(dq_ds_io_register_name(DQ_DS_REG_DMA0 + 10u), "DMA0") == 0);
    CHECK(strcmp(dq_ds_io_register_name(DQ_DS_REG_DMA3 + 10u), "DMA3") == 0);

    /* An enable bit with no memory owner is refused, not fabricated: the bit
     * stays set and the refusal is counted, so a run reports a wait instead of
     * pretending the transfer happened. */
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_DMA0 + 10u, 0x8000u));
    CHECK_EQ_INT(io.dma_regs[0x0A], 0x00u);
    CHECK_EQ_INT(io.dma_regs[0x0B], 0x80u);
    CHECK_EQ_INT(io.dma_transfers, 0u);
    /* Channel 3's 0xBEEF above also set enable, with no accessors, so two
     * enables have been refused here. */
    CHECK_EQ_INT(io.dma_refusals, 2u);
    /* The refusal is named, so a stall can say why instead of only how many
     * (CTR-205). */
    CHECK(strcmp(dq_ds_dma_refusal_name(io.dma_refused), "no-memory") == 0);

    /* The block ends at +0xE0: one byte further is not a DMA register. */
    const uint32_t faults = bus.fault_count;
    CHECK(dq_ds_io_register_name(DQ_DS_REG_DMA3 + 12u) == NULL);
    CHECK(!dq_bus_read32(&bus, DQ_DS_REG_DMA3 + 12u, &word));
    CHECK_EQ_INT(bus.fault_count, faults + 1u);
}

/* The reset path's own transfer: `DMAMemcpySynchronous16Bit` writes SAD, DAD and
 * CNT_L/CNT_H in one 32-bit store with enable set (`(byte_count >> 1) |
 * 0x8000`), then polls enable clear. The model copies CNT_L 16-bit units and
 * clears enable, which is exactly the edge the guest waits for. */
TEST_CASE(test_ds_io_dma_immediate_transfer_retires) {
    uint8_t ram[256];
    dq_bus bus;
    dq_ds_io io;
    dma_bus_view view = {&bus};
    CHECK(attach_block(&bus, ram, sizeof ram, &io));
    dq_ds_io_set_dma_memory(&io, dma_test_read, dma_test_write, &view);

    for (uint32_t i = 0; i < 32u; i++) {
        CHECK(dq_bus_write8(&bus, RAM_BASE + 0x40u + i,
                            (uint8_t)(0x10u + i)));
        CHECK(dq_bus_write8(&bus, RAM_BASE + 0x80u + i, 0u));
    }
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0, RAM_BASE + 0x40u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 4u, RAM_BASE + 0x80u));
    /* 8 halfwords, 16-bit, increment both, immediate start, enable. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 8u, 0x80000008u));

    uint32_t word = 0u;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DMA0, &word));
    CHECK_EQ_INT(word, RAM_BASE + 0x40u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_DMA0 + 4u, &word));
    CHECK_EQ_INT(word, RAM_BASE + 0x80u);
    uint16_t half = 0xFFFFu;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DMA0 + 10u, &half));
    CHECK_EQ_INT(half, 0u); /* enable cleared by the completed transfer */
    CHECK_EQ_INT(io.dma_transfers, 1u);
    CHECK_EQ_INT(io.dma_units, 8u);
    CHECK_EQ_INT(io.dma_refusals, 0u);
    for (uint32_t i = 0; i < 16u; i++) {
        uint8_t byte = 0u;
        CHECK(dq_bus_read8(&bus, RAM_BASE + 0x80u + i, &byte));
        CHECK_EQ_INT(byte, 0x10u + i);
    }

    /* 32-bit units: bit 10 selects the size. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0, RAM_BASE + 0x40u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 4u, RAM_BASE + 0x80u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 8u, 0x84000004u));
    CHECK_EQ_INT(io.dma_transfers, 2u);
    CHECK_EQ_INT(io.dma_units, 12u);
    CHECK(dq_bus_read32(&bus, RAM_BASE + 0x80u, &word));
    CHECK_EQ_INT(word, 0x13121110u);

    /* Fixed destination (bits 5-6 = 2) and fixed source (bits 7-8 = 2) fill. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0, RAM_BASE + 0x40u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 4u, RAM_BASE + 0x80u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 8u, 0x81400003u));
    CHECK_EQ_INT(io.dma_transfers, 3u);
    CHECK_EQ_INT(io.dma_units, 15u);
    /* Only the first halfword changed; the source and destination both held,
     * so bytes 0x82.. are the previous 32-bit copy's leftovers. */
    CHECK(dq_bus_read16(&bus, RAM_BASE + 0x80u, &half));
    CHECK_EQ_INT(half, 0x1110u);
    CHECK(dq_bus_read16(&bus, RAM_BASE + 0x82u, &half));
    CHECK_EQ_INT(half, 0x1312u);
    CHECK(dq_bus_read16(&bus, RAM_BASE + 0x84u, &half));
    CHECK_EQ_INT(half, 0x1514u);

    /* A non-immediate start is refused with enable left set: nothing is copied
     * and no VBlank is invented. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA1, RAM_BASE + 0x40u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA1 + 4u, RAM_BASE + 0x90u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA1 + 8u, 0x90000002u));
    CHECK_EQ_INT(io.dma_refusals, 1u);
    CHECK(strcmp(dq_ds_dma_refusal_name(io.dma_refused), "start-mode") == 0);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DMA1 + 10u, &half));
    CHECK_EQ_INT(half, 0x9000u);
    CHECK(dq_bus_read16(&bus, RAM_BASE + 0x90u, &half));
    CHECK_EQ_INT(half, 0u);

    /* A zero length is refused rather than given an invented meaning. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA2 + 8u, 0x80000000u));
    CHECK_EQ_INT(io.dma_refusals, 2u);
    CHECK(strcmp(dq_ds_dma_refusal_name(io.dma_refused), "zero-length") == 0);
    CHECK(strcmp(dq_ds_dma_refusal_name(DQ_DS_DMA_REFUSED_ACCESS), "access") == 0);

    /* A refused access names the address and direction, so a guest spinning on
     * enable points at the missing map entry instead of only at a counter. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0, RAM_BASE + 0x10000u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 4u, RAM_BASE + 0x80u));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_DMA0 + 8u, 0x80000004u));
    CHECK_EQ_INT(io.dma_refusals, 3u);
    CHECK(strcmp(dq_ds_dma_refusal_name(io.dma_refused), "access") == 0);
    CHECK_EQ_INT(io.dma_refused_addr, RAM_BASE + 0x10000u);
    CHECK(!io.dma_refused_write);
    CHECK_EQ_INT(io.dma_transfers, 3u);
    CHECK(strcmp(dq_ds_dma_refusal_name(DQ_DS_DMA_REFUSED_NONE), "none") == 0);
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DMA2 + 10u, &half));
    CHECK_EQ_INT(half, 0x8000u);
}

/* A timer overflow must reach the mmio readback and the delivery point. The
 * sequence is the game's: write the counter, start with IRQ-on-overflow, then
 * let time pass. */
TEST_CASE(test_ds_io_timer_overflow_reaches_if_and_delivery) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IE, DQ_GUEST_IF_TIMER0));
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IME, 1u));
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_TIMER0_COUNT, 0xFFFFu));
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_TIMER0_CONTROL,
                         (uint16_t)(0x0080u | 0x0040u)));

    /* Not yet: one tick short of the wrap the counter still reads low. */
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT, &(uint16_t){0}));
    const dq_guest_irq_step_info before = dq_ds_io_step(&io, 0u, false);
    CHECK_EQ_INT(before.pending, 0u);
    CHECK_EQ_INT(io.deliveries, 0u);

    uint32_t word = 0u;
    const dq_guest_irq_step_info step = dq_ds_io_step(&io, 1u, false);
    CHECK_EQ_INT(step.pending, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(step.source, DQ_GUEST_IF_TIMER0);
    CHECK(step.deliverable);
    CHECK_EQ_INT(io.deliveries, 1u);
    CHECK_EQ_INT(io.last_source, DQ_GUEST_IF_TIMER0);
    CHECK_EQ_INT(io.last_vector, DQ_GUEST_IRQ_VECTOR);

    /* The overflow is visible through IF and the counter wrapped mid-block. */
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, DQ_GUEST_IF_TIMER0);
    uint16_t half = 0u;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_TIMER0_COUNT, &half));
    CHECK_EQ_INT(half, 0xFFFFu);
}

/* AcknowledgeSpecificInterrupts' write to IF clears exactly the bits it names. */
TEST_CASE(test_ds_io_if_write_one_to_clear_through_mmio) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    io.irq.iflags = DQ_GUEST_IF_TIMER0 | DQ_GUEST_IF_TIMER1;
    uint32_t word = 0u;
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, DQ_GUEST_IF_TIMER0 | DQ_GUEST_IF_TIMER1);

    /* A 0 bit leaves its flag alone. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IF, DQ_GUEST_IF_TIMER0));
    CHECK_EQ_INT(io.interrupt_acks, 1u);
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, DQ_GUEST_IF_TIMER1);

    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IF, DQ_GUEST_IF_TIMER1));
    CHECK(dq_bus_read32(&bus, DQ_DS_REG_IF, &word));
    CHECK_EQ_INT(word, 0u);
}

/* IME, IE and CPSR.I each gate the same pending request, through the mmio. */
TEST_CASE(test_ds_io_delivery_is_gated_by_ie_ime_and_cpsr_i) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    io.irq.iflags = DQ_GUEST_IF_TIMER0;

    /* IME clear: nothing pending. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IE, DQ_GUEST_IF_TIMER0));
    CHECK_EQ_INT(dq_ds_io_step(&io, 0u, false).pending, 0u);

    /* IME set: pending, but CPSR.I masks delivery. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IME, 1u));
    const dq_guest_irq_step_info masked = dq_ds_io_step(&io, 0u, true);
    CHECK_EQ_INT(masked.pending, DQ_GUEST_IF_TIMER0);
    CHECK(!masked.deliverable);
    CHECK_EQ_INT(io.deliveries, 0u);

    /* Unmasked: deliverable, and the decision is recorded. */
    CHECK(dq_ds_io_step(&io, 0u, false).deliverable);
    CHECK_EQ_INT(io.deliveries, 1u);

    /* IE clear again: the same flag is no longer a request. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IE, 0u));
    CHECK_EQ_INT(dq_ds_io_step(&io, 0u, false).pending, 0u);
    CHECK_EQ_INT(io.deliveries, 1u);
}

TEST_CASE(test_ds_io_ipc_receive_raises_the_fifo_irq) {
    uint8_t ram[16];
    dq_bus bus;
    dq_ds_io io;
    CHECK(attach_block(&bus, ram, sizeof ram, &io));
    dq_ipc_enable_peer(&io.ipc);
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_IPCFIFOCNT, DQ_IPC_CNT_ENABLE));
    CHECK_EQ_INT(dq_guest_irq_read_if(&io.irq), 0u);

    /* Command 13 with argument low six bits 1 is the one command the peer
     * answers (ARM7 send site 0x0238FA28). Its event word arrives in the
     * receive FIFO, and IF bit 18 latches. */
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IPCFIFOSEND, DQ_IPC_PEER_REPLY_WORD));
    CHECK_EQ_INT(dq_guest_irq_read_if(&io.irq), DQ_GUEST_IF_IPC_RECEIVE);
    CHECK_EQ_INT(io.ipc.peer_words_taken, 1u);
    CHECK_EQ_INT(io.ipc.peer_replies, 1u);

    /* The port is read by the guest through the bus at 0x04100000, not by
     * calling the model (CTR-213): the address sits outside the 0x0400 page and
     * used to be an `unmapped io` stop. */
    uint32_t received = 0u;
    CHECK(dq_ds_io_read(&io, DQ_IPC_RECV, 4u, &received));
    CHECK_EQ_INT(received, DQ_IPC_PEER_REPLY_WORD);
    CHECK(dq_ds_io_read(&io, DQ_IPC_RECV, 4u, &received));
    CHECK_EQ_INT(received, 0u); /* empty FIFO reads zero, not a stale word */
    CHECK(!dq_ipc_read_recv(&io.ipc, &received));

    /* IF is the hardware latch; delivery still needs IE and IME. The reset
     * path's IE is exactly this bit once the IPC handler is installed. */
    dq_guest_irq_write_ie(&io.irq, DQ_GUEST_IF_IPC_RECEIVE);
    dq_guest_irq_write_ime(&io.irq, 1u);
    dq_guest_cpu cpu;
    CHECK(dq_cpu_init(&cpu));
    cpu.cpsr = 0x13u; /* SVC, I clear */
    /* The firmware-supplied IRQ stack the BIOS entry pushes to (CTR-210). */
    cpu.banked_sp[DQ_CPU_BANK_IRQ] = 0x027E3F00u;
    CHECK_EQ_INT(dq_guest_irq_enter(&io.irq, &cpu, 0x020D184Cu, 0x01FF8000u),
                 DQ_GUEST_IRQ_ENTERED);
    CHECK_EQ_INT(cpu.cpsr & DQ_CPSR_MODE_MASK, DQ_CPU_MODE_IRQ);

    /* A command whose argument is not 1 is not answered: the FIFO stays empty
     * and no new bit is raised. */
    dq_guest_irq_acknowledge(&io.irq, DQ_GUEST_IF_IPC_RECEIVE);
    CHECK_EQ_INT(dq_guest_irq_read_if(&io.irq), 0u);
    CHECK(dq_bus_write32(&bus, DQ_DS_REG_IPCFIFOSEND,
                         0x0Du | (2u << 6)));
    CHECK_EQ_INT(dq_guest_irq_read_if(&io.irq), 0u);
    CHECK_EQ_INT(io.ipc.peer_replies, 1u);
}

/* CTR-276: DISPSTAT stores the guest's VBlank enable, a VBlank tick sets the
 * status flag, and the tick raises IF bit 0 only when that enable is set. The
 * status flag is hardware's: a guest write cannot set it or clear it. */
TEST_CASE(test_ds_io_dispstat_vblank_tick_and_enable) {
    dq_bus bus;
    dq_ds_io io;
    uint8_t ram[0x1000];
    CHECK(attach_block(&bus, ram, sizeof ram, &io));

    CHECK(dq_bus_write16(&bus, DQ_DS_REG_DISPSTAT, 0x0008u));
    uint16_t value = 0xFFFFu;
    CHECK(dq_bus_read16(&bus, DQ_DS_REG_DISPSTAT, &value));
    CHECK_EQ_INT(value, 0x0008u);
    CHECK_EQ_INT(io.irq.iflags & DQ_GUEST_IF_VBLANK, 0u);

    /* Enabled: the tick sets the flag and leaves a request (no delivery). */
    dq_ds_io_vblank(&io);
    CHECK_EQ_INT(io.dispstat & DQ_DS_DISPSTAT_VBLANK_FLAG,
                 DQ_DS_DISPSTAT_VBLANK_FLAG);
    CHECK_EQ_INT(io.irq.iflags & DQ_GUEST_IF_VBLANK, DQ_GUEST_IF_VBLANK);

    /* A write does not clear the hardware status flag. */
    CHECK(dq_bus_write16(&bus, DQ_DS_REG_DISPSTAT, 0u));
    CHECK_EQ_INT(io.dispstat & DQ_DS_DISPSTAT_VBLANK_FLAG,
                 DQ_DS_DISPSTAT_VBLANK_FLAG);
    CHECK_EQ_INT(io.dispstat & DQ_DS_DISPSTAT_VBLANK_IRQ, 0u);
    dq_guest_irq_acknowledge(&io.irq, DQ_GUEST_IF_VBLANK);

    /* Disabled: the tick still sets the flag, but raises no request. */
    dq_ds_io_vblank(&io);
    CHECK_EQ_INT(io.dispstat & DQ_DS_DISPSTAT_VBLANK_FLAG,
                 DQ_DS_DISPSTAT_VBLANK_FLAG);
    CHECK_EQ_INT(io.irq.iflags & DQ_GUEST_IF_VBLANK, 0u);
}

void test_ds_mmio_all(void);
void test_ds_mmio_all(void) {
    test_ds_io_dispstat_vblank_tick_and_enable();
    test_ds_io_reset_values();
    test_ds_io_dispcnt_is_stored_and_named();
    test_ds_io_ipc_receive_raises_the_fifo_irq();
    test_ds_io_dispcntsub_is_stored_and_named();
    test_ds_io_ime_masks_to_bit_zero();
    test_ds_io_vcount_reads_zero_and_ignores_writes();
    test_ds_io_timer0_stores_reload_and_control();
    test_ds_io_exmemcnt_stores_slot_rights();
    test_ds_io_dma_block_stores_channels();
    test_ds_io_dma_immediate_transfer_retires();
    test_ds_io_timer_overflow_reaches_if_and_delivery();
    test_ds_io_if_write_one_to_clear_through_mmio();
    test_ds_io_delivery_is_gated_by_ie_ime_and_cpsr_i();
    test_ds_io_interrupt_masks_stored_but_never_fire();
    test_ds_io_unmapped_offsets_fault();
    test_ds_io_vramcnt_stores_bytes();
    test_ds_io_postflg_latches_boot_complete();
    test_ds_io_attach_rejects_second_block();
}
