/* CTR-282: the ARM7 core's state, RAM window and first real-BIOS step. */
#include "harness.h"

#include <stdio.h>
#include <string.h>

#include "dqix3ds/arm7.h"

static void put_word(dq_arm7 *a7, uint32_t addr, uint32_t word) {
    CHECK(dq_bus_write32(&a7->bus, addr, word));
}

TEST_CASE(test_arm7_ram_and_alias) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
    /* The header address and the ARM7's own address are the same 64 KiB. */
    CHECK(dq_bus_write32(&a7.bus, DQ_ARM7_RAM_ALIAS + 0x10u, 0x1234ABCDu));
    uint32_t back = 0u;
    CHECK(dq_bus_read32(&a7.bus, DQ_ARM7_RAM_BASE + 0x10u, &back));
    CHECK(back == 0x1234ABCDu);
    /* Outside the 64 KiB is not mapped by this bus. */
    CHECK(!dq_bus_read32(&a7.bus, DQ_ARM7_RAM_BASE + DQ_ARM7_RAM_SIZE, &back));
}

TEST_CASE(test_arm7_runs_arm_and_stores) {
    static dq_arm7 a7;
    CHECK(dq_arm7_init(&a7, NULL, 0u, DQ_ARM7_ENTRY));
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

void test_arm7_all(void) {
    test_arm7_ram_and_alias();
    test_arm7_runs_arm_and_stores();
    test_arm7_real_bios_names_its_first_stop();
}
