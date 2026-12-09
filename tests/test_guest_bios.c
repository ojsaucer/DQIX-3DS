/* BIOS service tests.
 *
 * CpuSet (SWI 0x0B) and WaitByLoop (SWI 0x03) are modelled. The contract is the
 * hardware's: count and width from the control word, fill reads one unit and
 * repeats it, copy moves count units; WaitByLoop has no observable state, so it
 * retires without touching a register or memory. An unmodelled service reports
 * false so the caller keeps its boundary stop instead of running a fabricated
 * result.
 */
#include "harness.h"

#include "dqix3ds/guest_bios.h"

#include <stdint.h>
#include <string.h>

#define RAM_BASE 0x02000000u
#define RAM_SIZE 0x100u

typedef struct test_ram {
    uint8_t bytes[RAM_SIZE];
} test_ram;

static uint32_t ram_read(void *context, uint32_t address, unsigned width) {
    test_ram *ram = (test_ram *)context;
    const uint32_t offset = address - RAM_BASE;
    uint32_t value = 0;
    for (unsigned i = 0; i < width; i++) {
        value |= (uint32_t)ram->bytes[offset + i] << (8u * i);
    }
    return value;
}

static void ram_write(void *context, uint32_t address, unsigned width,
                      uint32_t value) {
    test_ram *ram = (test_ram *)context;
    const uint32_t offset = address - RAM_BASE;
    for (unsigned i = 0; i < width; i++) {
        ram->bytes[offset + i] = (uint8_t)(value >> (8u * i));
    }
}

static dq_bios_mem ram_ops(test_ram *ram) {
    dq_bios_mem mem;
    mem.context = ram;
    mem.read = ram_read;
    mem.write = ram_write;
    return mem;
}

TEST_CASE(test_bios_cpuset_fills_32bit) {
    test_ram ram;
    memset(&ram, 0, sizeof ram);
    const dq_bios_mem mem = ram_ops(&ram);

    /* The reset path's own call: source = a zero word on the stack,
     * destination 0x0211214C is outside this small window, so use a local
     * address and the same control word. */
    uint32_t regs[16] = {0};
    regs[0] = RAM_BASE + 0x00u; /* source word: zero */
    regs[1] = RAM_BASE + 0x40u;
    regs[2] = 0x05000001u; /* fill, 32-bit, count 1 */
    /* The source word is what the caller stored there: zero. */

    CHECK(dq_bios_swi(DQ_BIOS_SWI_CPUSET, regs, &mem));
    CHECK_EQ_INT(ram.bytes[0x40], 0);
    CHECK_EQ_INT(ram.bytes[0x41], 0);
    CHECK_EQ_INT(ram.bytes[0x42], 0);
    CHECK_EQ_INT(ram.bytes[0x43], 0);
    CHECK_EQ_INT(ram.bytes[0x44], 0); /* count 1: nothing past the unit */

    /* Count 3 fills three words with the same value. */
    ram.bytes[0x00] = 0x78u;
    ram.bytes[0x01] = 0x56u;
    ram.bytes[0x02] = 0x34u;
    ram.bytes[0x03] = 0x12u;
    regs[1] = RAM_BASE + 0x50u;
    regs[2] = 0x05000003u;
    CHECK(dq_bios_swi(DQ_BIOS_SWI_CPUSET, regs, &mem));
    for (unsigned i = 0; i < 3; i++) {
        const uint32_t at = 0x50u + 4u * i;
        CHECK_EQ_INT(ram.bytes[at], 0x78);
        CHECK_EQ_INT(ram.bytes[at + 1u], 0x56);
        CHECK_EQ_INT(ram.bytes[at + 2u], 0x34);
        CHECK_EQ_INT(ram.bytes[at + 3u], 0x12);
    }
    CHECK_EQ_INT(ram.bytes[0x5Cu], 0);
}

TEST_CASE(test_bios_cpuset_copies_and_width) {
    test_ram ram;
    memset(&ram, 0, sizeof ram);
    const dq_bios_mem mem = ram_ops(&ram);

    for (unsigned i = 0; i < 8; i++) {
        ram.bytes[0x10u + i] = (uint8_t)(0xA0u + i);
    }
    uint32_t regs[16] = {0};
    regs[0] = RAM_BASE + 0x10u;
    regs[1] = RAM_BASE + 0x30u;
    regs[2] = 0x00000004u; /* copy, 16-bit, count 4 */
    CHECK(dq_bios_swi(DQ_BIOS_SWI_CPUSET, regs, &mem));
    for (unsigned i = 0; i < 8; i++) {
        CHECK_EQ_INT(ram.bytes[0x30u + i], 0xA0u + i);
    }
    CHECK_EQ_INT(ram.bytes[0x38u], 0);

    /* Unaligned pointers are aligned down to the unit width. */
    regs[0] = RAM_BASE + 0x11u;
    regs[1] = RAM_BASE + 0x60u;
    regs[2] = 0x00000002u;
    CHECK(dq_bios_swi(DQ_BIOS_SWI_CPUSET, regs, &mem));
    CHECK_EQ_INT(ram.bytes[0x60u], 0xA0u);
    CHECK_EQ_INT(ram.bytes[0x61u], 0xA1u);

    /* Count zero moves nothing. */
    regs[2] = 0x05000000u;
    CHECK(dq_bios_swi(DQ_BIOS_SWI_CPUSET, regs, &mem));
    CHECK_EQ_INT(ram.bytes[0x70u], 0);
}

TEST_CASE(test_bios_waitbyloop_retires_without_effects) {
    test_ram ram;
    memset(&ram, 0, sizeof ram);
    const dq_bios_mem mem = ram_ops(&ram);
    uint32_t regs[16] = {0};
    regs[0] = 1;      /* start */
    regs[1] = 0x1000; /* end */
    regs[15] = 0x02000468u;

    CHECK(dq_bios_swi(DQ_BIOS_SWI_WAITBYLOOP, regs, &mem));
    CHECK_EQ_INT(regs[0], 1u);
    CHECK_EQ_INT(regs[1], 0x1000u);
    CHECK_EQ_INT(regs[15], 0x02000468u);
    CHECK_EQ_INT(ram.bytes[0], 0);
}

TEST_CASE(test_bios_lz77_expands_literal_and_back_reference) {
    test_ram ram;
    memset(&ram, 0, sizeof ram);
    const dq_bios_mem mem = ram_ops(&ram);

    /* "AAAA" in GBATEK's LZ77 stream: header type 0x10, size 4, one flags byte
     * whose bit 7 is a literal (0x41) and bit 6 a back reference of length 3
     * at distance 1 (both bytes zero). */
    ram.bytes[0x00] = 0x10u;
    ram.bytes[0x01] = 0x04u;
    ram.bytes[0x02] = 0x00u;
    ram.bytes[0x03] = 0x00u;
    ram.bytes[0x04] = 0x40u;
    ram.bytes[0x05] = 0x41u;
    ram.bytes[0x06] = 0x00u;
    ram.bytes[0x07] = 0x00u;

    uint32_t regs[16] = {0};
    regs[0] = RAM_BASE + 0x00u;
    regs[1] = RAM_BASE + 0x80u;
    CHECK(dq_bios_swi(DQ_BIOS_SWI_LZ77_WRAM, regs, &mem));
    for (unsigned i = 0; i < 4; i++) {
        CHECK_EQ_INT(ram.bytes[0x80u + i], 0x41);
    }
    CHECK_EQ_INT(ram.bytes[0x84u], 0); /* the header's size, not more */

    /* The Vram form writes the same bytes in 16-bit units. */
    memset(&ram.bytes[0x80], 0, 8);
    regs[1] = RAM_BASE + 0xC0u;
    CHECK(dq_bios_swi(DQ_BIOS_SWI_LZ77_VRAM, regs, &mem));
    CHECK_EQ_INT(ram.bytes[0xC0u], 0x41);
    CHECK_EQ_INT(ram.bytes[0xC1u], 0x41);
    CHECK_EQ_INT(ram.bytes[0xC2u], 0x41);
    CHECK_EQ_INT(ram.bytes[0xC3u], 0x41);

    /* A stream of another type is refused instead of decoded as if it were
     * LZ77, and it writes nothing. */
    ram.bytes[0x00] = 0x40u;
    regs[1] = RAM_BASE + 0xE0u;
    CHECK(!dq_bios_swi(DQ_BIOS_SWI_LZ77_WRAM, regs, &mem));
    CHECK_EQ_INT(ram.bytes[0xE0u], 0);
}

TEST_CASE(test_bios_unmodelled_service_is_refused) {
    test_ram ram;
    memset(&ram, 0, sizeof ram);
    const dq_bios_mem mem = ram_ops(&ram);
    uint32_t regs[16] = {0};
    regs[0] = RAM_BASE;
    regs[1] = RAM_BASE + 0x40u;
    regs[2] = 0x05000001u;

    CHECK(!dq_bios_swi(0x0Cu, regs, &mem)); /* CpuFastSet: not modelled yet */
    CHECK(!dq_bios_swi(0x06u, regs, &mem)); /* Div: not modelled yet */
    CHECK_EQ_INT(ram.bytes[0x40], 0);

    dq_bios_mem broken = mem;
    broken.read = NULL;
    CHECK(!dq_bios_swi(DQ_BIOS_SWI_CPUSET, regs, &broken));
    CHECK(!dq_bios_swi(DQ_BIOS_SWI_CPUSET, NULL, &mem));
    CHECK(!dq_bios_swi(DQ_BIOS_SWI_CPUSET, regs, NULL));
}

void test_guest_bios_all(void);
void test_guest_bios_all(void) {
    test_bios_cpuset_fills_32bit();
    test_bios_cpuset_copies_and_width();
    test_bios_lz77_expands_literal_and_back_reference();
    test_bios_waitbyloop_retires_without_effects();
    test_bios_unmodelled_service_is_refused();
}
