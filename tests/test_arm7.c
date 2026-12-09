/* CTR-282: the ARM7 core's state, RAM window and first real-BIOS step. */
#include "harness.h"

#include <stdio.h>
#include <string.h>

#include "dqix3ds/arm7.h"

/* CTR-290: 0x02380000 is main RAM; the ARM7 private 64 KiB is 0x03800000. */
static uint8_t g_main_ram[0x400000];
static void attach_main(dq_arm7 *a7) {
    CHECK(dq_arm7_attach_main_ram(a7, g_main_ram, sizeof g_main_ram));
}

static void put_word(dq_arm7 *a7, uint32_t addr, uint32_t word) {
    CHECK(dq_bus_write32(&a7->bus, addr, word));
}

TEST_CASE(test_arm7_ram_and_alias) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&a7);
    /* 0x02380000 is main RAM and 0x03800000 is the ARM7's own 64 KiB: they are
     * different memories (CTR-290), so bytes written to one are not the
     * other's. Each keeps its own value. */
    CHECK(dq_bus_write32(&a7.bus, DQ_ARM7_RAM_ALIAS + 0x10u, 0x1234ABCDu));
    uint32_t back = 0u;
    CHECK(dq_bus_read32(&a7.bus, DQ_ARM7_RAM_ALIAS + 0x10u, &back));
    CHECK(back == 0x1234ABCDu);
    CHECK(dq_bus_read32(&a7.bus, DQ_ARM7_RAM_BASE + 0x10u, &back));
    CHECK(back != 0x1234ABCDu);
    /* 0x03810000 and up is the WRAM mirror (melonDS NDS.cpp:2650-2662), so a
     * genuinely unmapped address is used instead. */
    CHECK(!dq_bus_read32(&a7.bus, 0x05000000u, &back));
}

TEST_CASE(test_arm7_runs_arm_and_stores) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&a7);
/* mov r0,#0x42 ; ldr r1,[pc,#4] ; str r0,[r1] ; b . ; .word 0x03800000 */
    put_word(&a7, DQ_ARM7_RAM_ALIAS + 0x0u, 0xE3A00042u);
    put_word(&a7, DQ_ARM7_RAM_ALIAS + 0x4u, 0xE59F1004u);
    put_word(&a7, DQ_ARM7_RAM_ALIAS + 0x8u, 0xE5810000u);
    put_word(&a7, DQ_ARM7_RAM_ALIAS + 0xCu, 0xEAFFFFFEu);
    put_word(&a7, DQ_ARM7_RAM_ALIAS + 0x10u, DQ_ARM7_RAM_BASE);
    CHECK(dq_arm7_step(&a7));
    CHECK(dq_arm7_step(&a7));
    CHECK(dq_arm7_step(&a7));
    uint32_t value = 0u;
    CHECK(dq_bus_read32(&a7.bus, DQ_ARM7_RAM_BASE, &value));
    CHECK(value == 0x42u);
    CHECK(a7.insns == 3u);
    CHECK(!dq_arm7_refused(&a7));
    /* The fourth instruction is a branch to itself: it executes, PC stays. */
    uint32_t before = 0u;
    CHECK(dq_cpu_get_reg(&a7.cpu, 15u, &before));
    CHECK(dq_arm7_step(&a7));
    uint32_t after = 0u;
    CHECK(dq_cpu_get_reg(&a7.cpu, 15u, &after));
    CHECK(after == before);
}

TEST_CASE(test_arm7_real_bios_names_its_first_stop) {
    FILE *fp = fopen("roms/bios7.bin", "rb");
    if (fp == NULL) {
        /* No BIOS on this host: the run is skipped, not passed. */
        return;
    }
    static uint8_t bios[16384];
    const size_t got = fread(bios, 1, sizeof bios, fp);
    fclose(fp);
    CHECK(got == sizeof bios);

    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, bios, (uint32_t)got, 0x0u));
    /* Step the real BIOS from its reset vector and record where the current
     * subset ends: a named refusal here is the ARM7 core's next work item. */
    for (unsigned i = 0; i < 64u; ++i) {
        if (!dq_arm7_step(&a7)) {
            break;
        }
    }
    printf("arm7 bios: pc=0x%08X insns=%u result=%s\n", (unsigned)a7.last_pc,
           (unsigned)a7.insns, a7.last_result);
    CHECK(a7.last_result != NULL);
    CHECK(a7.last_pc != 0u || a7.insns > 0u);
}

TEST_CASE(test_arm7_ipc_and_irq_registers) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&a7);

    /* IPCSYNC keeps the send nibble in bits 8-11. */
    CHECK(dq_bus_write16(&a7.bus, 0x04000180u, 0x0A00u));
    uint16_t sync = 0u;
    CHECK(dq_bus_read16(&a7.bus, 0x04000180u, &sync));
    CHECK(sync == 0x0A00u);

    /* The send FIFO takes words only while enabled and reports not-empty. */
    CHECK(dq_bus_write16(&a7.bus, 0x04000184u, 0x8000u));
    CHECK(dq_bus_write32(&a7.bus, 0x04000188u, 0xDEADBEEFu));
    CHECK(a7.fifo_to_arm9_count == 1u);
    CHECK(a7.fifo_to_arm9[0] == 0xDEADBEEFu);
    uint16_t cnt = 0u;
    CHECK(dq_bus_read16(&a7.bus, 0x04000184u, &cnt));
    CHECK((cnt & 1u) == 0u);

    /* ARM9-to-ARM7 words come out of 0x04100000 and empty the FIFO. */
    a7.fifo_from_arm9[0] = 0x12345678u;
    a7.fifo_from_arm9_count = 1u;
    uint32_t word = 0u;
    CHECK(dq_bus_read32(&a7.bus, 0x04100000u, &word));
    CHECK(word == 0x12345678u);
    CHECK(a7.fifo_from_arm9_count == 0u);

    /* IE keeps what was written; IF acknowledges a written 1. */
    CHECK(dq_bus_write32(&a7.bus, 0x04000210u, 0x0000FFFFu));
    CHECK(a7.ie == 0x0000FFFFu);
    a7.iflag = 0xFu;
    CHECK(dq_bus_write32(&a7.bus, 0x04000214u, 0x3u));
    CHECK(a7.iflag == 0xCu);
    CHECK(dq_bus_write32(&a7.bus, 0x04000208u, 1u));
    CHECK(a7.ime == 1u);
}

TEST_CASE(test_arm7_wram_mirror_is_arm7_ram) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    attach_main(&a7);
/* melonDS NDS.cpp:2650-2662: 0x03000000-0x03FFFFFF is ARM7 WRAM masked to
     * 64 KiB when the ARM7 owns no shared-WRAM bank, which is the boot state. */
    CHECK(dq_bus_write32(&a7.bus, 0x03FFFE00u, 0x0BADF00Du));
    uint32_t back = 0u;
    CHECK(dq_bus_read32(&a7.bus, DQ_ARM7_RAM_BASE + 0xFE00u, &back));
    CHECK(back == 0x0BADF00Du);
    CHECK(dq_bus_read32(&a7.bus, 0x03FFFE00u, &back));
    CHECK(back == 0x0BADF00Du);
    /* Through the private 64 KiB itself, at the offset the mirror selects. */
    CHECK(dq_bus_read32(&a7.bus, DQ_ARM7_RAM_BASE + 0xFE00u, &back));
    CHECK(back == 0x0BADF00Du);
}

TEST_CASE(test_arm7_shared_wram_split) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    /* melonDS NDS.cpp:1281-1288 case 3: the ARM7 owns all 32 KiB. */
    CHECK(dq_bus_write8(&a7.bus, 0x04000247u, 3u));
    CHECK_EQ_INT(a7.wramcnt, 3u);
    CHECK(dq_bus_write32(&a7.bus, 0x037F8000u, 0x11223344u));
    uint32_t back = 0u;
    CHECK(dq_bus_read32(&a7.bus, 0x037F8000u, &back));
    CHECK_EQ_INT(back, 0x11223344u);
    /* It is shared WRAM, not the private 64 KiB. */
    CHECK(dq_bus_read32(&a7.bus, DQ_ARM7_RAM_BASE + 0x8000u, &back));
    CHECK(back != 0x11223344u);
    /* Case 0 (NDS.cpp:1260-1265) takes the bank away again. */
    CHECK(dq_bus_write8(&a7.bus, 0x04000247u, 0u));
    CHECK(dq_bus_read32(&a7.bus, 0x037F8000u, &back));
    CHECK_EQ_INT(back, 0u);
}

void test_arm7_all(void) {
    test_arm7_ram_and_alias();
    test_arm7_runs_arm_and_stores();
    test_arm7_ipc_and_irq_registers();
    test_arm7_wram_mirror_is_arm7_ram();
    test_arm7_shared_wram_split();
    test_arm7_real_bios_names_its_first_stop();
}
